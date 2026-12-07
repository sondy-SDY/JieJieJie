#include "qr.h"
#include "glass_ui.h"
#include "i18n.h"
#include "theme.h"

#include <array>

namespace feather {
namespace {

// ---------------------------------------------------------------------------
// GF(256) Arithmetic (primitive polynomial x^8 + x^4 + x^3 + x^2 + 1 = 0x11D)
// ---------------------------------------------------------------------------

struct Gf256Tables {
  std::array<uint8_t, 512> exp{};
  std::array<uint8_t, 256> log{};

  Gf256Tables() {
    int x = 1;
    for (int i = 0; i < 255; ++i) {
      exp[static_cast<size_t>(i)] = static_cast<uint8_t>(x);
      log[static_cast<size_t>(x)] = static_cast<uint8_t>(i);
      x <<= 1;
      if (x & 0x100) x ^= 0x11D;
    }
    for (int i = 255; i < 512; ++i) {
      exp[static_cast<size_t>(i)] = exp[static_cast<size_t>(i - 255)];
    }
  }
};

const Gf256Tables& Gf() {
  static const Gf256Tables tables;
  return tables;
}

uint8_t GfMul(uint8_t a, uint8_t b) {
  if (a == 0 || b == 0) return 0;
  return Gf().exp[static_cast<size_t>(Gf().log[a]) + static_cast<size_t>(Gf().log[b])];
}

uint8_t GfDiv(uint8_t a, uint8_t b) {
  if (a == 0 || b == 0) return 0;
  return Gf().exp[static_cast<size_t>(Gf().log[a]) + 255u - static_cast<size_t>(Gf().log[b])];
}

uint8_t GfPow(uint8_t a, int power) {
  if (power == 0) return 1;
  if (a == 0) return 0;
  int idx = (static_cast<int>(Gf().log[a]) * power) % 255;
  if (idx < 0) idx += 255;
  return Gf().exp[static_cast<size_t>(idx)];
}

std::vector<uint8_t> RsComputeRemainder(const std::vector<uint8_t>& data, int ecCount) {
  // Generator polynomial g(x) = prod_{i=0..ecCount-1} (x - alpha^i), stored high-to-low without leading 1.
  std::vector<uint8_t> gen(static_cast<size_t>(ecCount), 0);
  gen.back() = 1;
  uint8_t root = 1;
  for (int i = 0; i < ecCount; ++i) {
    for (size_t j = 0; j < gen.size(); ++j) {
      gen[j] = GfMul(gen[j], root);
      if (j + 1 < gen.size()) gen[j] ^= gen[j + 1];
    }
    root = GfMul(root, 2);
  }

  std::vector<uint8_t> rem(static_cast<size_t>(ecCount), 0);
  for (uint8_t byte : data) {
    const uint8_t factor = byte ^ rem[0];
    std::memmove(rem.data(), rem.data() + 1, static_cast<size_t>(ecCount - 1));
    rem.back() = 0;
    if (factor != 0) {
      for (size_t j = 0; j < rem.size(); ++j) {
        rem[j] ^= GfMul(gen[j], factor);
      }
    }
  }
  return rem;
}

uint8_t PolyEvalAsc(const std::vector<uint8_t>& poly, uint8_t x) {
  uint8_t acc = 0;
  for (size_t i = poly.size(); i-- > 0;) {
    acc = GfMul(acc, x) ^ poly[i];
  }
  return acc;
}

// Corrects in-place codeword (high-degree first: data followed by EC bytes).
bool RsCorrectBlock(std::vector<uint8_t>& codeword, int ecCount) {
  const int n = static_cast<int>(codeword.size());
  if (ecCount <= 0 || ecCount >= n) return false;

  // Compute syndromes S_j = eval(codeword, alpha^j) for j = 0..ecCount-1.
  std::vector<uint8_t> synd(static_cast<size_t>(ecCount), 0);
  bool hasError = false;
  for (int j = 0; j < ecCount; ++j) {
    const uint8_t alphaJ = Gf().exp[static_cast<size_t>(j)];
    uint8_t val = 0;
    for (int i = 0; i < n; ++i) {
      val = GfMul(val, alphaJ) ^ codeword[static_cast<size_t>(i)];
    }
    synd[static_cast<size_t>(j)] = val;
    if (val != 0) hasError = true;
  }
  if (!hasError) return true;

  // Berlekamp-Massey to find error locator polynomial Lambda(z) = 1 + L1*z + ... + LL*z^L
  std::vector<uint8_t> lambda{1};
  std::vector<uint8_t> prevLambda{1};
  int L = 0;
  int m = 1;
  uint8_t b = 1;

  for (int k = 0; k < ecCount; ++k) {
    uint8_t d = synd[static_cast<size_t>(k)];
    for (int i = 1; i <= L; ++i) {
      if (i < static_cast<int>(lambda.size())) {
        d ^= GfMul(lambda[static_cast<size_t>(i)], synd[static_cast<size_t>(k - i)]);
      }
    }
    if (d == 0) {
      ++m;
    } else {
      std::vector<uint8_t> temp = lambda;
      const uint8_t coef = GfDiv(d, b);
      if (lambda.size() < prevLambda.size() + static_cast<size_t>(m)) {
        lambda.resize(prevLambda.size() + static_cast<size_t>(m), 0);
      }
      for (size_t i = 0; i < prevLambda.size(); ++i) {
        lambda[i + static_cast<size_t>(m)] ^= GfMul(coef, prevLambda[i]);
      }
      if (2 * L <= k) {
        L = k + 1 - L;
        prevLambda = std::move(temp);
        b = d;
        m = 1;
      } else {
        ++m;
      }
    }
  }

  while (lambda.size() > 1 && lambda.back() == 0) lambda.pop_back();
  const int errorCount = static_cast<int>(lambda.size()) - 1;
  if (errorCount <= 0 || errorCount * 2 > ecCount) return false;

  // Chien search: find all k in [0..n-1] such that Lambda(alpha^(-k)) == 0.
  std::vector<int> errorPowers;
  errorPowers.reserve(static_cast<size_t>(errorCount));
  for (int k = 0; k < n; ++k) {
    const uint8_t xInv = GfPow(2, -k);
    if (PolyEvalAsc(lambda, xInv) == 0) {
      errorPowers.push_back(k);
    }
  }
  if (static_cast<int>(errorPowers.size()) != errorCount) return false;

  // Error evaluator Omega(z) = (S(z) * Lambda(z)) mod z^ecCount
  std::vector<uint8_t> omega(static_cast<size_t>(ecCount), 0);
  for (int i = 0; i < ecCount; ++i) {
    uint8_t sum = 0;
    for (int j = 0; j < static_cast<int>(lambda.size()) && j <= i; ++j) {
      sum ^= GfMul(lambda[static_cast<size_t>(j)], synd[static_cast<size_t>(i - j)]);
    }
    omega[static_cast<size_t>(i)] = sum;
  }

  // Formal derivative Lambda'(z) in characteristic 2: coeff of z^(i-1) is Lambda[i] for odd i.
  std::vector<uint8_t> lambdaPrime(lambda.size() > 1 ? lambda.size() - 1 : 1, 0);
  for (size_t i = 1; i < lambda.size(); i += 2) {
    lambdaPrime[i - 1] = lambda[i];
  }

  // Forney algorithm (FCR = 0): e_k = X_k * Omega(X_k^-1) / Lambda'(X_k^-1)
  for (int k : errorPowers) {
    const uint8_t xk = GfPow(2, k);
    const uint8_t xInv = GfPow(2, -k);
    const uint8_t denom = PolyEvalAsc(lambdaPrime, xInv);
    if (denom == 0) return false;
    const uint8_t numer = GfMul(xk, PolyEvalAsc(omega, xInv));
    const uint8_t errVal = GfDiv(numer, denom);
    const int pos = n - 1 - k;
    if (pos < 0 || pos >= n) return false;
    codeword[static_cast<size_t>(pos)] ^= errVal;
  }

  // Verify all syndromes are now zero.
  for (int j = 0; j < ecCount; ++j) {
    const uint8_t alphaJ = Gf().exp[static_cast<size_t>(j)];
    uint8_t val = 0;
    for (int i = 0; i < n; ++i) {
      val = GfMul(val, alphaJ) ^ codeword[static_cast<size_t>(i)];
    }
    if (val != 0) return false;
  }
  return true;
}

// ---------------------------------------------------------------------------
// ISO/IEC 18004 Tables for QR Versions 1..10
// ---------------------------------------------------------------------------

constexpr int kMinQrVersion = 1;
constexpr int kMaxQrVersion = 10;

struct EcBlockSpec {
  int totalCodewords;
  int ecPerBlock;
  int g1Blocks;
  int g1DataCw;
  int g2Blocks;
  int g2DataCw;

  int totalDataCodewords() const { return g1Blocks * g1DataCw + g2Blocks * g2DataCw; }
  int totalBlocks() const { return g1Blocks + g2Blocks; }
};

// Indexed by [version - 1][static_cast<int>(ecLevel)] where Low=0, Medium=1, Quartile=2, High=3.
constexpr std::array<std::array<EcBlockSpec, 4>, 10> kEcSpecs = {{
  // Version 1 (21x21, 26 CW)
  {{
    {26, 7, 1, 19, 0, 0},
    {26, 10, 1, 16, 0, 0},
    {26, 13, 1, 13, 0, 0},
    {26, 17, 1, 9, 0, 0}
  }},
  // Version 2 (25x25, 44 CW)
  {{
    {44, 10, 1, 34, 0, 0},
    {44, 16, 1, 28, 0, 0},
    {44, 22, 1, 22, 0, 0},
    {44, 28, 1, 16, 0, 0}
  }},
  // Version 3 (29x29, 70 CW)
  {{
    {70, 15, 1, 55, 0, 0},
    {70, 26, 1, 44, 0, 0},
    {70, 18, 2, 17, 0, 0},
    {70, 22, 2, 13, 0, 0}
  }},
  // Version 4 (33x33, 100 CW)
  {{
    {100, 20, 1, 80, 0, 0},
    {100, 18, 2, 32, 0, 0},
    {100, 26, 2, 24, 0, 0},
    {100, 16, 4, 9, 0, 0}
  }},
  // Version 5 (37x37, 134 CW)
  {{
    {134, 26, 1, 108, 0, 0},
    {134, 24, 2, 43, 0, 0},
    {134, 18, 2, 15, 2, 16},
    {134, 22, 2, 11, 2, 12}
  }},
  // Version 6 (41x41, 172 CW)
  {{
    {172, 18, 2, 68, 0, 0},
    {172, 16, 4, 27, 0, 0},
    {172, 24, 4, 19, 0, 0},
    {172, 28, 4, 15, 0, 0}
  }},
  // Version 7 (45x45, 196 CW)
  {{
    {196, 20, 2, 78, 0, 0},
    {196, 18, 4, 31, 0, 0},
    {196, 18, 2, 14, 4, 15},
    {196, 26, 4, 13, 1, 14}
  }},
  // Version 8 (49x49, 242 CW)
  {{
    {242, 24, 2, 97, 0, 0},
    {242, 22, 2, 38, 2, 39},
    {242, 22, 4, 18, 2, 19},
    {242, 26, 4, 14, 2, 15}
  }},
  // Version 9 (53x53, 292 CW)
  {{
    {292, 30, 2, 116, 0, 0},
    {292, 22, 3, 36, 2, 37},
    {292, 20, 4, 16, 4, 17},
    {292, 24, 4, 12, 4, 13}
  }},
  // Version 10 (57x57, 346 CW)
  {{
    {346, 18, 2, 68, 2, 69},
    {346, 26, 4, 43, 1, 44},
    {346, 24, 6, 19, 2, 20},
    {346, 28, 6, 15, 2, 16}
  }}
}};

std::vector<int> AlignmentCenters(int version) {
  switch (version) {
    case 1: return {};
    case 2: return {6, 18};
    case 3: return {6, 22};
    case 4: return {6, 26};
    case 5: return {6, 30};
    case 6: return {6, 34};
    case 7: return {6, 22, 38};
    case 8: return {6, 24, 42};
    case 9: return {6, 26, 46};
    case 10: return {6, 28, 50};
    default: return {};
  }
}

int EcFormatBits(QrEcLevel ec) {
  switch (ec) {
    case QrEcLevel::Low: return 1;       // 01
    case QrEcLevel::Medium: return 0;    // 00
    case QrEcLevel::Quartile: return 3;  // 11
    case QrEcLevel::High: return 2;      // 10
    default: return 0;
  }
}

QrEcLevel EcFromFormatBits(int bits) {
  switch (bits & 3) {
    case 1: return QrEcLevel::Low;
    case 0: return QrEcLevel::Medium;
    case 3: return QrEcLevel::Quartile;
    case 2: return QrEcLevel::High;
    default: return QrEcLevel::Medium;
  }
}

uint16_t ComputeFormatBits(QrEcLevel ec, int maskId) {
  const int data = (EcFormatBits(ec) << 3) | (maskId & 7);
  int rem = data << 10;
  for (int i = 4; i >= 0; --i) {
    if (rem & (1 << (i + 10))) rem ^= (0x537 << i);
  }
  return static_cast<uint16_t>(((data << 10) | rem) ^ 0x5412);
}

uint32_t ComputeVersionBits(int version) {
  int rem = version << 12;
  for (int i = 5; i >= 0; --i) {
    if (rem & (1 << (i + 12))) rem ^= (0x1F25 << i);
  }
  return static_cast<uint32_t>((version << 12) | rem);
}

bool MaskBit(int maskId, int row, int col) {
  switch (maskId) {
    case 0: return ((row + col) % 2) == 0;
    case 1: return (row % 2) == 0;
    case 2: return (col % 3) == 0;
    case 3: return ((row + col) % 3) == 0;
    case 4: return (((row / 2) + (col / 3)) % 2) == 0;
    case 5: return (((row * col) % 2) + ((row * col) % 3)) == 0;
    case 6: return ((((row * col) % 2) + ((row * col) % 3)) % 2) == 0;
    case 7: return ((((row + col) % 2) + ((row * col) % 3)) % 2) == 0;
    default: return false;
  }
}

int PopCount32(uint32_t x) {
  int count = 0;
  while (x) {
    x &= (x - 1);
    ++count;
  }
  return count;
}

// ---------------------------------------------------------------------------
// QR Matrix Representation & Function Pattern Layout
// ---------------------------------------------------------------------------

struct QrMatrix {
  int size{0};
  std::vector<uint8_t> modules;
  std::vector<uint8_t> isFunction;

  explicit QrMatrix(int n = 0)
      : size(n),
        modules(static_cast<size_t>(n) * static_cast<size_t>(n), 0),
        isFunction(static_cast<size_t>(n) * static_cast<size_t>(n), 0) {}

  uint8_t at(int x, int y) const { return modules[static_cast<size_t>(y) * size + x]; }
  uint8_t& at(int x, int y) { return modules[static_cast<size_t>(y) * size + x]; }
  uint8_t fn(int x, int y) const { return isFunction[static_cast<size_t>(y) * size + x]; }

  void SetFunction(int x, int y, bool dark) {
    if (x < 0 || y < 0 || x >= size || y >= size) return;
    modules[static_cast<size_t>(y) * size + x] = dark ? 1u : 0u;
    isFunction[static_cast<size_t>(y) * size + x] = 1u;
  }
};

void MarkFunctionPatterns(QrMatrix& mat, int version) {
  const int n = mat.size;

  // Timing patterns
  for (int i = 0; i < n; ++i) {
    mat.SetFunction(6, i, (i % 2) == 0);
    mat.SetFunction(i, 6, (i % 2) == 0);
  }

  // 3 Finder patterns + 1-module separators
  const auto drawFinder = [&](int cx, int cy) {
    for (int dy = -4; dy <= 4; ++dy) {
      for (int dx = -4; dx <= 4; ++dx) {
        const int x = cx + dx;
        const int y = cy + dy;
        if (x < 0 || y < 0 || x >= n || y >= n) continue;
        const int dist = std::max(std::abs(dx), std::abs(dy));
        const bool dark = (dist != 2 && dist != 4);
        mat.SetFunction(x, y, dark);
      }
    }
  };
  drawFinder(3, 3);
  drawFinder(n - 4, 3);
  drawFinder(3, n - 4);

  // Alignment patterns
  const auto centers = AlignmentCenters(version);
  for (size_t i = 0; i < centers.size(); ++i) {
    for (size_t j = 0; j < centers.size(); ++j) {
      if ((i == 0 && j == 0) ||
          (i == 0 && j + 1 == centers.size()) ||
          (i + 1 == centers.size() && j == 0)) {
        continue;
      }
      const int cx = centers[i];
      const int cy = centers[j];
      for (int dy = -2; dy <= 2; ++dy) {
        for (int dx = -2; dx <= 2; ++dx) {
          const int dist = std::max(std::abs(dx), std::abs(dy));
          mat.SetFunction(cx + dx, cy + dy, dist != 1);
        }
      }
    }
  }

  // Reserve format info slots + dark module
  for (int i = 0; i <= 8; ++i) {
    if (i != 6) {
      mat.SetFunction(i, 8, false);
      mat.SetFunction(8, i, false);
    }
  }
  for (int i = 0; i < 8; ++i) {
    mat.SetFunction(n - 1 - i, 8, false);
    mat.SetFunction(8, n - 1 - i, false);
  }
  mat.SetFunction(8, n - 8, true);  // Dark module

  // Version info blocks (Version 7+)
  if (version >= 7) {
    const uint32_t verBits = ComputeVersionBits(version);
    for (int i = 0; i < 18; ++i) {
      const bool dark = ((verBits >> i) & 1u) != 0;
      const int a = n - 11 + (i % 3);
      const int b = i / 3;
      mat.SetFunction(b, a, dark);
      mat.SetFunction(a, b, dark);
    }
  }
}

void WriteFormatBits(QrMatrix& mat, QrEcLevel ec, int maskId) {
  const int n = mat.size;
  const uint16_t bits = ComputeFormatBits(ec, maskId);

  // Copy 1: around top-left finder
  static constexpr std::array<int, 15> kCopy1X = {0, 1, 2, 3, 4, 5, 7, 8, 8, 8, 8, 8, 8, 8, 8};
  static constexpr std::array<int, 15> kCopy1Y = {8, 8, 8, 8, 8, 8, 8, 8, 7, 5, 4, 3, 2, 1, 0};
  for (int i = 0; i < 15; ++i) {
    const bool dark = ((bits >> (14 - i)) & 1u) != 0;
    mat.SetFunction(kCopy1X[static_cast<size_t>(i)], kCopy1Y[static_cast<size_t>(i)], dark);
  }

  // Copy 2: bottom-left col 8 (bits 14..8) + top-right row 8 (bits 7..0)
  for (int i = 0; i < 7; ++i) {
    const bool dark = ((bits >> (14 - i)) & 1u) != 0;
    mat.SetFunction(8, n - 1 - i, dark);
  }
  for (int i = 0; i < 8; ++i) {
    const bool dark = ((bits >> (7 - i)) & 1u) != 0;
    mat.SetFunction(n - 8 + i, 8, dark);
  }
  mat.SetFunction(8, n - 8, true);
}

// ---------------------------------------------------------------------------
// QR Encoder (ISO/IEC 18004 Versions 1..10, Byte/Alphanumeric/Numeric)
// ---------------------------------------------------------------------------

constexpr std::string_view kAlphanumericTable = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ $%*+-./:";

int AlphanumericIndex(char ch) {
  const size_t pos = kAlphanumericTable.find(ch);
  return pos == std::string_view::npos ? -1 : static_cast<int>(pos);
}

struct BitWriter {
  std::vector<uint8_t> bytes;
  uint8_t current{0};
  int bitCount{0};

  void AppendBits(uint32_t value, int count) {
    for (int i = count - 1; i >= 0; --i) {
      current = static_cast<uint8_t>((current << 1) | ((value >> i) & 1u));
      if (++bitCount == 8) {
        bytes.push_back(current);
        current = 0;
        bitCount = 0;
      }
    }
  }

  int TotalBits() const { return static_cast<int>(bytes.size()) * 8 + bitCount; }
};

enum class EncodeMode : uint8_t { Numeric, Alphanumeric, Byte };

int CharCountBits(EncodeMode mode, int version) {
  const bool v10 = version >= 10;
  switch (mode) {
    case EncodeMode::Numeric: return v10 ? 12 : 10;
    case EncodeMode::Alphanumeric: return v10 ? 11 : 9;
    case EncodeMode::Byte:
    default: return v10 ? 16 : 8;
  }
}

bool CanEncodeNumeric(std::string_view data) {
  if (data.empty()) return false;
  for (char c : data) {
    if (c < '0' || c > '9') return false;
  }
  return true;
}

bool CanEncodeAlphanumeric(std::string_view data) {
  if (data.empty()) return false;
  for (char c : data) {
    if (AlphanumericIndex(c) < 0) return false;
  }
  return true;
}

int PayloadBitLength(EncodeMode mode, int version, size_t len) {
  int bits = 4 + CharCountBits(mode, version);
  if (mode == EncodeMode::Numeric) {
    bits += static_cast<int>((len / 3) * 10);
    if (len % 3 == 2) bits += 7;
    else if (len % 3 == 1) bits += 4;
  } else if (mode == EncodeMode::Alphanumeric) {
    bits += static_cast<int>((len / 2) * 11 + (len % 2) * 6);
  } else {
    bits += static_cast<int>(len * 8);
  }
  return bits;
}

int ComputeMaskPenalty(const QrMatrix& mat) {
  const int n = mat.size;
  int penalty = 0;

  // Rule 1: runs of 5+ identical modules in rows and columns
  for (int y = 0; y < n; ++y) {
    uint8_t prev = mat.at(0, y);
    int run = 1;
    for (int x = 1; x < n; ++x) {
      if (mat.at(x, y) == prev) {
        ++run;
      } else {
        if (run >= 5) penalty += 3 + (run - 5);
        prev = mat.at(x, y);
        run = 1;
      }
    }
    if (run >= 5) penalty += 3 + (run - 5);
  }
  for (int x = 0; x < n; ++x) {
    uint8_t prev = mat.at(x, 0);
    int run = 1;
    for (int y = 1; y < n; ++y) {
      if (mat.at(x, y) == prev) {
        ++run;
      } else {
        if (run >= 5) penalty += 3 + (run - 5);
        prev = mat.at(x, y);
        run = 1;
      }
    }
    if (run >= 5) penalty += 3 + (run - 5);
  }

  // Rule 2: 2x2 blocks of same color
  for (int y = 0; y + 1 < n; ++y) {
    for (int x = 0; x + 1 < n; ++x) {
      const uint8_t c = mat.at(x, y);
      if (c == mat.at(x + 1, y) && c == mat.at(x, y + 1) && c == mat.at(x + 1, y + 1)) {
        penalty += 3;
      }
    }
  }

  // Rule 3: finder-like 1:1:3:1:1 patterns flanked by 4 light modules
  const auto matchRule3 = [](const uint8_t* seq) -> bool {
    static constexpr uint8_t patA[11] = {1, 0, 1, 1, 1, 0, 1, 0, 0, 0, 0};
    static constexpr uint8_t patB[11] = {0, 0, 0, 0, 1, 0, 1, 1, 1, 0, 1};
    bool a = true, b = true;
    for (int i = 0; i < 11; ++i) {
      if (seq[i] != patA[i]) a = false;
      if (seq[i] != patB[i]) b = false;
    }
    return a || b;
  };
  for (int y = 0; y < n; ++y) {
    for (int x = 0; x + 10 < n; ++x) {
      uint8_t seq[11];
      for (int i = 0; i < 11; ++i) seq[i] = mat.at(x + i, y);
      if (matchRule3(seq)) penalty += 40;
    }
  }
  for (int x = 0; x < n; ++x) {
    for (int y = 0; y + 10 < n; ++y) {
      uint8_t seq[11];
      for (int i = 0; i < 11; ++i) seq[i] = mat.at(x, y + i);
      if (matchRule3(seq)) penalty += 40;
    }
  }

  // Rule 4: dark module balance
  int dark = 0;
  for (uint8_t m : mat.modules) dark += m;
  const int total = n * n;
  const int percent = (dark * 100) / total;
  const int k = std::abs(percent - 50) / 5;
  penalty += k * 10;

  return penalty;
}

std::optional<QrMatrix> EncodeQrMatrix(std::string_view payload, QrEcLevel ec) {
  // Choose the most compact mode that keeps UTF-8 exact and fits in Versions 1..10.
  EncodeMode mode = EncodeMode::Byte;
  if (CanEncodeNumeric(payload)) mode = EncodeMode::Numeric;
  else if (CanEncodeAlphanumeric(payload)) mode = EncodeMode::Alphanumeric;

  int version = 0;
  const int ecIdx = static_cast<int>(ec);
  for (int v = kMinQrVersion; v <= kMaxQrVersion; ++v) {
    const int capBits = kEcSpecs[static_cast<size_t>(v - 1)][static_cast<size_t>(ecIdx)].totalDataCodewords() * 8;
    if (PayloadBitLength(mode, v, payload.size()) <= capBits) {
      version = v;
      break;
    }
  }
  if (version == 0) return std::nullopt;

  const EcBlockSpec spec = kEcSpecs[static_cast<size_t>(version - 1)][static_cast<size_t>(ecIdx)];
  const int dataCwTotal = spec.totalDataCodewords();

  BitWriter bw;
  if (mode == EncodeMode::Numeric) {
    bw.AppendBits(0x1, 4);
    bw.AppendBits(static_cast<uint32_t>(payload.size()), CharCountBits(mode, version));
    for (size_t i = 0; i < payload.size(); i += 3) {
      const size_t rem = std::min<size_t>(3, payload.size() - i);
      uint32_t val = 0;
      for (size_t j = 0; j < rem; ++j) val = val * 10u + static_cast<uint32_t>(payload[i + j] - '0');
      bw.AppendBits(val, rem == 3 ? 10 : (rem == 2 ? 7 : 4));
    }
  } else if (mode == EncodeMode::Alphanumeric) {
    bw.AppendBits(0x2, 4);
    bw.AppendBits(static_cast<uint32_t>(payload.size()), CharCountBits(mode, version));
    for (size_t i = 0; i < payload.size(); i += 2) {
      if (i + 1 < payload.size()) {
        const uint32_t val = static_cast<uint32_t>(AlphanumericIndex(payload[i]) * 45 +
                                                   AlphanumericIndex(payload[i + 1]));
        bw.AppendBits(val, 11);
      } else {
        bw.AppendBits(static_cast<uint32_t>(AlphanumericIndex(payload[i])), 6);
      }
    }
  } else {
    bw.AppendBits(0x4, 4);
    bw.AppendBits(static_cast<uint32_t>(payload.size()), CharCountBits(mode, version));
    for (unsigned char ch : payload) bw.AppendBits(ch, 8);
  }

  // Terminator + byte alignment + pad codewords (0xEC, 0x11)
  const int dataBitsTotal = dataCwTotal * 8;
  const int termBits = std::min(4, dataBitsTotal - bw.TotalBits());
  if (termBits > 0) bw.AppendBits(0, termBits);
  if (bw.bitCount > 0) bw.AppendBits(0, 8 - bw.bitCount);
  uint8_t padByte = 0xEC;
  while (static_cast<int>(bw.bytes.size()) < dataCwTotal) {
    bw.bytes.push_back(padByte);
    padByte = (padByte == 0xEC) ? 0x11 : 0xEC;
  }

  // Split into RS blocks & compute EC bytes
  const int totalBlocks = spec.totalBlocks();
  std::vector<std::vector<uint8_t>> dataBlocks(static_cast<size_t>(totalBlocks));
  std::vector<std::vector<uint8_t>> ecBlocks(static_cast<size_t>(totalBlocks));
  size_t offset = 0;
  for (int b = 0; b < totalBlocks; ++b) {
    const int len = (b < spec.g1Blocks) ? spec.g1DataCw : spec.g2DataCw;
    dataBlocks[static_cast<size_t>(b)].assign(bw.bytes.begin() + static_cast<ptrdiff_t>(offset),
                                              bw.bytes.begin() + static_cast<ptrdiff_t>(offset + len));
    offset += static_cast<size_t>(len);
    ecBlocks[static_cast<size_t>(b)] = RsComputeRemainder(dataBlocks[static_cast<size_t>(b)], spec.ecPerBlock);
  }

  // Interleave data codewords, then EC codewords
  std::vector<uint8_t> finalCw;
  finalCw.reserve(static_cast<size_t>(spec.totalCodewords));
  const int maxDataLen = std::max(spec.g1DataCw, spec.g2DataCw);
  for (int i = 0; i < maxDataLen; ++i) {
    for (int b = 0; b < totalBlocks; ++b) {
      if (i < static_cast<int>(dataBlocks[static_cast<size_t>(b)].size())) {
        finalCw.push_back(dataBlocks[static_cast<size_t>(b)][static_cast<size_t>(i)]);
      }
    }
  }
  for (int i = 0; i < spec.ecPerBlock; ++i) {
    for (int b = 0; b < totalBlocks; ++b) {
      finalCw.push_back(ecBlocks[static_cast<size_t>(b)][static_cast<size_t>(i)]);
    }
  }

  // Build matrix and place data modules in zig-zag order
  const int n = 17 + 4 * version;
  QrMatrix base(n);
  MarkFunctionPatterns(base, version);

  size_t bitIdx = 0;
  const size_t totalBits = finalCw.size() * 8;
  bool upward = true;
  for (int right = n - 1; right >= 1; right -= 2) {
    if (right == 6) right = 5;
    for (int step = 0; step < n; ++step) {
      const int y = upward ? (n - 1 - step) : step;
      for (int dx = 0; dx < 2; ++dx) {
        const int x = right - dx;
        if (base.fn(x, y)) continue;
        bool dark = false;
        if (bitIdx < totalBits) {
          dark = ((finalCw[bitIdx >> 3] >> (7 - (bitIdx & 7))) & 1u) != 0;
          ++bitIdx;
        }
        base.at(x, y) = dark ? 1u : 0u;
      }
    }
    upward = !upward;
  }

  // Evaluate all 8 mask patterns and pick lowest penalty
  int bestPenalty = (std::numeric_limits<int>::max)();
  QrMatrix bestMatrix;
  for (int mask = 0; mask < 8; ++mask) {
    QrMatrix candidate = base;
    for (int y = 0; y < n; ++y) {
      for (int x = 0; x < n; ++x) {
        if (!candidate.fn(x, y) && MaskBit(mask, y, x)) {
          candidate.at(x, y) ^= 1u;
        }
      }
    }
    WriteFormatBits(candidate, ec, mask);
    const int penalty = ComputeMaskPenalty(candidate);
    if (penalty < bestPenalty) {
      bestPenalty = penalty;
      bestMatrix = std::move(candidate);
    }
  }
  return bestMatrix;
}

// ---------------------------------------------------------------------------
// QR Matrix Decoder (Format BCH + Unmask + RS Decode + Bitstream Parser)
// ---------------------------------------------------------------------------

struct BitReader {
  const std::vector<uint8_t>& bytes;
  size_t bitPos{0};

  size_t Remaining() const { return bytes.size() * 8 - bitPos; }

  bool ReadBits(int count, uint32_t& out) {
    if (count < 0 || static_cast<size_t>(count) > Remaining()) return false;
    uint32_t value = 0;
    for (int i = 0; i < count; ++i) {
      const uint8_t bit = (bytes[bitPos >> 3] >> (7 - (bitPos & 7))) & 1u;
      value = (value << 1) | bit;
      ++bitPos;
    }
    out = value;
    return true;
  }
};

struct DecodedFormat {
  bool ok{false};
  QrEcLevel ec{QrEcLevel::Medium};
  int maskId{0};
  int hamming{99};
};

DecodedFormat MatchFormatWord(uint16_t raw15) {
  DecodedFormat best;
  for (int ecBits = 0; ecBits < 4; ++ecBits) {
    const QrEcLevel ec = EcFromFormatBits(ecBits);
    for (int mask = 0; mask < 8; ++mask) {
      const uint16_t expected = ComputeFormatBits(ec, mask);
      const int dist = PopCount32(static_cast<uint32_t>(raw15 ^ expected));
      if (dist < best.hamming) {
        best.hamming = dist;
        best.ec = ec;
        best.maskId = mask;
      }
    }
  }
  best.ok = best.hamming <= 3;
  return best;
}

DecodedFormat ReadFormatInfo(const QrMatrix& mat) {
  const int n = mat.size;
  static constexpr std::array<int, 15> kCopy1X = {0, 1, 2, 3, 4, 5, 7, 8, 8, 8, 8, 8, 8, 8, 8};
  static constexpr std::array<int, 15> kCopy1Y = {8, 8, 8, 8, 8, 8, 8, 8, 7, 5, 4, 3, 2, 1, 0};

  uint16_t copy1 = 0;
  for (int i = 0; i < 15; ++i) {
    copy1 = static_cast<uint16_t>((copy1 << 1) |
        (mat.at(kCopy1X[static_cast<size_t>(i)], kCopy1Y[static_cast<size_t>(i)]) & 1u));
  }

  uint16_t copy2 = 0;
  for (int i = 0; i < 7; ++i) {
    copy2 = static_cast<uint16_t>((copy2 << 1) | (mat.at(8, n - 1 - i) & 1u));
  }
  for (int i = 0; i < 8; ++i) {
    copy2 = static_cast<uint16_t>((copy2 << 1) | (mat.at(n - 8 + i, 8) & 1u));
  }

  const DecodedFormat f1 = MatchFormatWord(copy1);
  const DecodedFormat f2 = MatchFormatWord(copy2);
  if (f1.ok && (!f2.ok || f1.hamming <= f2.hamming)) return f1;
  return f2;
}

bool DecodeDataSegments(const std::vector<uint8_t>& dataBytes, int version, std::string& utf8Out) {
  BitReader br{dataBytes, 0};
  utf8Out.clear();
  bool sawSegment = false;

  while (br.Remaining() >= 4) {
    uint32_t mode = 0;
    if (!br.ReadBits(4, mode)) break;
    if (mode == 0x0) break;  // Terminator

    if (mode == 0x7) {
      // ECI Assignment Number (skip cleanly; UTF-8 is ECI 26)
      uint32_t first = 0;
      if (!br.ReadBits(8, first)) return false;
      if ((first & 0x80u) == 0) {
        // 1-byte ECI
      } else if ((first & 0xC0u) == 0x80u) {
        uint32_t extra = 0;
        if (!br.ReadBits(8, extra)) return false;
      } else if ((first & 0xE0u) == 0xC0u) {
        uint32_t extra = 0;
        if (!br.ReadBits(16, extra)) return false;
      } else {
        return false;
      }
      continue;
    }

    if (mode == 0x1) {
      // Numeric mode
      uint32_t count = 0;
      if (!br.ReadBits(CharCountBits(EncodeMode::Numeric, version), count)) return false;
      sawSegment = true;
      while (count >= 3) {
        uint32_t v = 0;
        if (!br.ReadBits(10, v) || v >= 1000) return false;
        utf8Out.push_back(static_cast<char>('0' + (v / 100)));
        utf8Out.push_back(static_cast<char>('0' + ((v / 10) % 10)));
        utf8Out.push_back(static_cast<char>('0' + (v % 10)));
        count -= 3;
      }
      if (count == 2) {
        uint32_t v = 0;
        if (!br.ReadBits(7, v) || v >= 100) return false;
        utf8Out.push_back(static_cast<char>('0' + (v / 10)));
        utf8Out.push_back(static_cast<char>('0' + (v % 10)));
      } else if (count == 1) {
        uint32_t v = 0;
        if (!br.ReadBits(4, v) || v >= 10) return false;
        utf8Out.push_back(static_cast<char>('0' + v));
      }
    } else if (mode == 0x2) {
      // Alphanumeric mode
      uint32_t count = 0;
      if (!br.ReadBits(CharCountBits(EncodeMode::Alphanumeric, version), count)) return false;
      sawSegment = true;
      while (count >= 2) {
        uint32_t v = 0;
        if (!br.ReadBits(11, v) || v >= 45u * 45u) return false;
        utf8Out.push_back(kAlphanumericTable[v / 45]);
        utf8Out.push_back(kAlphanumericTable[v % 45]);
        count -= 2;
      }
      if (count == 1) {
        uint32_t v = 0;
        if (!br.ReadBits(6, v) || v >= 45u) return false;
        utf8Out.push_back(kAlphanumericTable[v]);
      }
    } else if (mode == 0x4) {
      // Byte mode (UTF-8 / raw bytes)
      uint32_t count = 0;
      if (!br.ReadBits(CharCountBits(EncodeMode::Byte, version), count)) return false;
      sawSegment = true;
      utf8Out.reserve(utf8Out.size() + count);
      for (uint32_t i = 0; i < count; ++i) {
        uint32_t b = 0;
        if (!br.ReadBits(8, b)) return false;
        utf8Out.push_back(static_cast<char>(b));
      }
    } else if (mode == 0x8) {
      // Kanji mode (13-bit Shift-JIS pairs) - decode safely if present
      uint32_t count = 0;
      if (!br.ReadBits(version >= 10 ? 10 : 8, count)) return false;
      sawSegment = true;
      for (uint32_t i = 0; i < count; ++i) {
        uint32_t v = 0;
        if (!br.ReadBits(13, v)) return false;
        const uint32_t assembled = ((v / 0xC0u) << 8) | (v % 0xC0u);
        const uint32_t sjis = assembled + (assembled < 0x1F00u ? 0x8140u : 0xC140u);
        char sjisBuf[2]{static_cast<char>((sjis >> 8) & 0xFFu), static_cast<char>(sjis & 0xFFu)};
        wchar_t wide[4]{};
        const int wlen = MultiByteToWideChar(932, 0, sjisBuf, 2, wide, _countof(wide));
        if (wlen > 0) utf8Out += WideToUtf8(std::wstring_view(wide, static_cast<size_t>(wlen)));
      }
    } else {
      return false;
    }
  }
  return sawSegment;
}

bool TryDecodeQrMatrix(const QrMatrix& rawMat, int version, std::string& payloadOut) {
  const int n = 17 + 4 * version;
  if (rawMat.size != n) return false;

  const DecodedFormat fmt = ReadFormatInfo(rawMat);
  if (!fmt.ok) return false;

  // Verify function-pattern mask layout
  QrMatrix maskMap(n);
  MarkFunctionPatterns(maskMap, version);

  const EcBlockSpec spec = kEcSpecs[static_cast<size_t>(version - 1)][static_cast<size_t>(fmt.ec)];

  // Read interleaved codewords in zig-zag order
  std::vector<uint8_t> rawCw;
  rawCw.reserve(static_cast<size_t>(spec.totalCodewords));
  uint8_t curByte = 0;
  int bitCount = 0;
  bool upward = true;
  for (int right = n - 1; right >= 1; right -= 2) {
    if (right == 6) right = 5;
    for (int step = 0; step < n; ++step) {
      const int y = upward ? (n - 1 - step) : step;
      for (int dx = 0; dx < 2; ++dx) {
        const int x = right - dx;
        if (maskMap.fn(x, y)) continue;
        uint8_t bit = rawMat.at(x, y) & 1u;
        if (MaskBit(fmt.maskId, y, x)) bit ^= 1u;
        curByte = static_cast<uint8_t>((curByte << 1) | bit);
        if (++bitCount == 8) {
          rawCw.push_back(curByte);
          curByte = 0;
          bitCount = 0;
          if (static_cast<int>(rawCw.size()) >= spec.totalCodewords) break;
        }
      }
      if (static_cast<int>(rawCw.size()) >= spec.totalCodewords) break;
    }
    if (static_cast<int>(rawCw.size()) >= spec.totalCodewords) break;
    upward = !upward;
  }
  if (static_cast<int>(rawCw.size()) < spec.totalCodewords) return false;

  // De-interleave blocks
  const int totalBlocks = spec.totalBlocks();
  std::vector<std::vector<uint8_t>> blocks(static_cast<size_t>(totalBlocks));
  for (int b = 0; b < totalBlocks; ++b) {
    const int dataLen = (b < spec.g1Blocks) ? spec.g1DataCw : spec.g2DataCw;
    blocks[static_cast<size_t>(b)].resize(static_cast<size_t>(dataLen + spec.ecPerBlock), 0);
  }

  size_t srcIdx = 0;
  const int maxDataLen = std::max(spec.g1DataCw, spec.g2DataCw);
  for (int i = 0; i < maxDataLen; ++i) {
    for (int b = 0; b < totalBlocks; ++b) {
      const int dataLen = (b < spec.g1Blocks) ? spec.g1DataCw : spec.g2DataCw;
      if (i < dataLen) {
        blocks[static_cast<size_t>(b)][static_cast<size_t>(i)] = rawCw[srcIdx++];
      }
    }
  }
  for (int i = 0; i < spec.ecPerBlock; ++i) {
    for (int b = 0; b < totalBlocks; ++b) {
      const int dataLen = (b < spec.g1Blocks) ? spec.g1DataCw : spec.g2DataCw;
      blocks[static_cast<size_t>(b)][static_cast<size_t>(dataLen + i)] = rawCw[srcIdx++];
    }
  }

  // Reed-Solomon error-correct every block and assemble final data stream
  std::vector<uint8_t> correctedData;
  correctedData.reserve(static_cast<size_t>(spec.totalDataCodewords()));
  for (int b = 0; b < totalBlocks; ++b) {
    if (!RsCorrectBlock(blocks[static_cast<size_t>(b)], spec.ecPerBlock)) return false;
    const int dataLen = (b < spec.g1Blocks) ? spec.g1DataCw : spec.g2DataCw;
    correctedData.insert(correctedData.end(),
                         blocks[static_cast<size_t>(b)].begin(),
                         blocks[static_cast<size_t>(b)].begin() + dataLen);
  }

  return DecodeDataSegments(correctedData, version, payloadOut);
}

QrMatrix RotateMatrix90(const QrMatrix& src) {
  const int n = src.size;
  QrMatrix dst(n);
  for (int y = 0; y < n; ++y) {
    for (int x = 0; x < n; ++x) {
      dst.at(n - 1 - y, x) = src.at(x, y);
    }
  }
  return dst;
}

QrMatrix TransposeMatrix(const QrMatrix& src) {
  const int n = src.size;
  QrMatrix dst(n);
  for (int y = 0; y < n; ++y) {
    for (int x = 0; x < n; ++x) {
      dst.at(y, x) = src.at(x, y);
    }
  }
  return dst;
}

bool TryDecodeAllOrientations(const QrMatrix& mat, int version, std::string& payloadOut) {
  QrMatrix current = mat;
  for (int r = 0; r < 4; ++r) {
    if (TryDecodeQrMatrix(current, version, payloadOut)) return true;
    current = RotateMatrix90(current);
  }
  current = TransposeMatrix(mat);
  for (int r = 0; r < 4; ++r) {
    if (TryDecodeQrMatrix(current, version, payloadOut)) return true;
    current = RotateMatrix90(current);
  }
  return false;
}

// ---------------------------------------------------------------------------
// Image Binarization, Finder Detection (1:1:3:1:1), Homography & Grid Sampler
// ---------------------------------------------------------------------------

struct BinaryImage {
  int width{0};
  int height{0};
  std::vector<uint8_t> dark;  // 1 = dark, 0 = light

  uint8_t at(int x, int y) const {
    if (x < 0 || y < 0 || x >= width || y >= height) return 0;
    return dark[static_cast<size_t>(y) * width + x];
  }
};

std::vector<uint8_t> ToGrayscale(const Image& image) {
  std::vector<uint8_t> gray(static_cast<size_t>(image.width) * static_cast<size_t>(image.height));
  for (int y = 0; y < image.height; ++y) {
    const uint8_t* row = image.row(y);
    uint8_t* dst = gray.data() + static_cast<size_t>(y) * image.width;
    for (int x = 0; x < image.width; ++x) {
      const unsigned b = row[x * 4 + 0];
      const unsigned g = row[x * 4 + 1];
      const unsigned r = row[x * 4 + 2];
      const unsigned a = row[x * 4 + 3];
      unsigned luma = (299u * r + 587u * g + 114u * b) / 1000u;
      if (a < 255u) {
        luma = (luma * a + 255u * (255u - a)) / 255u;
      }
      dst[x] = static_cast<uint8_t>(luma);
    }
  }
  return gray;
}

BinaryImage BinarizeAdaptive(const std::vector<uint8_t>& gray, int w, int h,
                             int windowRadius, int bias) {
  // Integral image of size (w+1) x (h+1)
  const int sw = w + 1;
  std::vector<uint64_t> sat(static_cast<size_t>(sw) * static_cast<size_t>(h + 1), 0);
  for (int y = 0; y < h; ++y) {
    uint64_t rowSum = 0;
    const uint8_t* src = gray.data() + static_cast<size_t>(y) * w;
    uint64_t* dst = sat.data() + static_cast<size_t>(y + 1) * sw;
    const uint64_t* prev = sat.data() + static_cast<size_t>(y) * sw;
    for (int x = 0; x < w; ++x) {
      rowSum += src[x];
      dst[x + 1] = prev[x + 1] + rowSum;
    }
  }

  BinaryImage bin{w, h, std::vector<uint8_t>(static_cast<size_t>(w) * static_cast<size_t>(h), 0)};
  for (int y = 0; y < h; ++y) {
    const int y0 = std::max(0, y - windowRadius);
    const int y1 = std::min(h, y + windowRadius + 1);
    const uint64_t* rowTop = sat.data() + static_cast<size_t>(y0) * sw;
    const uint64_t* rowBot = sat.data() + static_cast<size_t>(y1) * sw;
    const uint8_t* src = gray.data() + static_cast<size_t>(y) * w;
    uint8_t* dst = bin.dark.data() + static_cast<size_t>(y) * w;
    for (int x = 0; x < w; ++x) {
      const int x0 = std::max(0, x - windowRadius);
      const int x1 = std::min(w, x + windowRadius + 1);
      const uint64_t sum = rowBot[x1] - rowTop[x1] - rowBot[x0] + rowTop[x0];
      const uint64_t area = static_cast<uint64_t>(x1 - x0) * static_cast<uint64_t>(y1 - y0);
      const int mean = static_cast<int>(sum / area);
      dst[x] = (static_cast<int>(src[x]) < mean - bias) ? 1u : 0u;
    }
  }
  return bin;
}

BinaryImage BinarizeOtsu(const std::vector<uint8_t>& gray, int w, int h) {
  std::array<uint64_t, 256> hist{};
  for (uint8_t v : gray) ++hist[v];
  const double total = static_cast<double>(gray.size());
  double sumAll = 0.0;
  for (int i = 0; i < 256; ++i) sumAll += static_cast<double>(i) * static_cast<double>(hist[static_cast<size_t>(i)]);

  double sumB = 0.0;
  double wB = 0.0;
  double maxVar = -1.0;
  int threshold = 128;
  for (int t = 0; t < 256; ++t) {
    wB += static_cast<double>(hist[static_cast<size_t>(t)]);
    if (wB <= 0.0) continue;
    const double wF = total - wB;
    if (wF <= 0.0) break;
    sumB += static_cast<double>(t) * static_cast<double>(hist[static_cast<size_t>(t)]);
    const double mB = sumB / wB;
    const double mF = (sumAll - sumB) / wF;
    const double between = wB * wF * (mB - mF) * (mB - mF);
    if (between > maxVar) {
      maxVar = between;
      threshold = t;
    }
  }

  BinaryImage bin{w, h, std::vector<uint8_t>(gray.size(), 0)};
  for (size_t i = 0; i < gray.size(); ++i) {
    bin.dark[i] = (gray[i] <= threshold) ? 1u : 0u;
  }
  return bin;
}

bool CheckFinderRatio(const int state[5]) {
  int total = 0;
  for (int i = 0; i < 5; ++i) {
    if (state[i] <= 0) return false;
    total += state[i];
  }
  if (total < 7) return false;
  const double mod = static_cast<double>(total) / 7.0;
  const double maxVar = mod * 0.55;
  return std::abs(mod - state[0]) <= maxVar &&
         std::abs(mod - state[1]) <= maxVar &&
         std::abs(3.0 * mod - state[2]) <= 3.0 * maxVar &&
         std::abs(mod - state[3]) <= maxVar &&
         std::abs(mod - state[4]) <= maxVar;
}

double CenterFromEnd(const int state[5], int endPos) {
  return static_cast<double>(endPos - state[4] - state[3]) - static_cast<double>(state[2]) * 0.5;
}

double CrossCheckVertical(const BinaryImage& bin, int startY, int centerX,
                          int maxCount, int origTotal) {
  int state[5]{};
  int y = startY;
  while (y >= 0 && bin.at(centerX, y)) { ++state[2]; --y; }
  if (y < 0) return -1.0;
  while (y >= 0 && !bin.at(centerX, y) && state[1] <= maxCount) { ++state[1]; --y; }
  if (y < 0 || state[1] > maxCount) return -1.0;
  while (y >= 0 && bin.at(centerX, y) && state[0] <= maxCount) { ++state[0]; --y; }
  if (state[0] > maxCount) return -1.0;

  y = startY + 1;
  while (y < bin.height && bin.at(centerX, y)) { ++state[2]; ++y; }
  if (y >= bin.height) return -1.0;
  while (y < bin.height && !bin.at(centerX, y) && state[3] < maxCount) { ++state[3]; ++y; }
  if (y >= bin.height || state[3] >= maxCount) return -1.0;
  while (y < bin.height && bin.at(centerX, y) && state[4] < maxCount) { ++state[4]; ++y; }
  if (state[4] >= maxCount) return -1.0;

  const int total = state[0] + state[1] + state[2] + state[3] + state[4];
  if (5 * std::abs(total - origTotal) >= 2 * origTotal) return -1.0;
  return CheckFinderRatio(state) ? CenterFromEnd(state, y) : -1.0;
}

double CrossCheckHorizontal(const BinaryImage& bin, int startX, int centerY,
                            int maxCount, int origTotal) {
  int state[5]{};
  int x = startX;
  while (x >= 0 && bin.at(x, centerY)) { ++state[2]; --x; }
  if (x < 0) return -1.0;
  while (x >= 0 && !bin.at(x, centerY) && state[1] <= maxCount) { ++state[1]; --x; }
  if (x < 0 || state[1] > maxCount) return -1.0;
  while (x >= 0 && bin.at(x, centerY) && state[0] <= maxCount) { ++state[0]; --x; }
  if (state[0] > maxCount) return -1.0;

  x = startX + 1;
  while (x < bin.width && bin.at(x, centerY)) { ++state[2]; ++x; }
  if (x >= bin.width) return -1.0;
  while (x < bin.width && !bin.at(x, centerY) && state[3] < maxCount) { ++state[3]; ++x; }
  if (x >= bin.width || state[3] >= maxCount) return -1.0;
  while (x < bin.width && bin.at(x, centerY) && state[4] < maxCount) { ++state[4]; ++x; }
  if (state[4] >= maxCount) return -1.0;

  const int total = state[0] + state[1] + state[2] + state[3] + state[4];
  if (5 * std::abs(total - origTotal) >= 2 * origTotal) return -1.0;
  return CheckFinderRatio(state) ? CenterFromEnd(state, x) : -1.0;
}

bool CrossCheckDiagonal(const BinaryImage& bin, int centerY, int centerX) {
  int state[5]{};
  int i = 0;
  while (centerY >= i && centerX >= i && bin.at(centerX - i, centerY - i)) { ++state[2]; ++i; }
  if (state[2] == 0) return false;
  while (centerY >= i && centerX >= i && !bin.at(centerX - i, centerY - i)) { ++state[1]; ++i; }
  if (state[1] == 0) return false;
  while (centerY >= i && centerX >= i && bin.at(centerX - i, centerY - i)) { ++state[0]; ++i; }
  if (state[0] == 0) return false;

  i = 1;
  while (centerY + i < bin.height && centerX + i < bin.width && bin.at(centerX + i, centerY + i)) {
    ++state[2]; ++i;
  }
  while (centerY + i < bin.height && centerX + i < bin.width && !bin.at(centerX + i, centerY + i)) {
    ++state[3]; ++i;
  }
  if (state[3] == 0) return false;
  while (centerY + i < bin.height && centerX + i < bin.width && bin.at(centerX + i, centerY + i)) {
    ++state[4]; ++i;
  }
  if (state[4] == 0) return false;
  return CheckFinderRatio(state);
}

struct FinderCandidate {
  double x{0.0};
  double y{0.0};
  double moduleSize{0.0};
  int count{1};
};

std::vector<FinderCandidate> DetectFinderPatterns(const BinaryImage& bin) {
  std::vector<FinderCandidate> candidates;
  const int rowStep = (bin.height <= 700) ? 1 : 2;

  const auto handlePossible = [&](const int state[5], int y, int endX) {
    const int total = state[0] + state[1] + state[2] + state[3] + state[4];
    double cx = CenterFromEnd(state, endX);
    const int ix = static_cast<int>(cx);
    if (ix < 0 || ix >= bin.width) return;
    double cy = CrossCheckVertical(bin, y, ix, state[2], total);
    if (cy < 0.0) return;
    const int iy = static_cast<int>(cy);
    if (iy < 0 || iy >= bin.height) return;
    cx = CrossCheckHorizontal(bin, ix, iy, state[2], total);
    if (cx < 0.0) return;
    if (!CrossCheckDiagonal(bin, iy, static_cast<int>(cx))) return;

    const double estMod = static_cast<double>(total) / 7.0;
    for (auto& c : candidates) {
      const double maxDiff = std::max(1.5, std::max(estMod, c.moduleSize) * 1.5);
      if (std::abs(c.x - cx) <= maxDiff && std::abs(c.y - cy) <= maxDiff &&
          std::abs(c.moduleSize - estMod) <= std::max(1.5, c.moduleSize * 0.6)) {
        const double totalCount = static_cast<double>(c.count + 1);
        c.x = (c.x * c.count + cx) / totalCount;
        c.y = (c.y * c.count + cy) / totalCount;
        c.moduleSize = (c.moduleSize * c.count + estMod) / totalCount;
        ++c.count;
        return;
      }
    }
    candidates.push_back(FinderCandidate{cx, cy, estMod, 1});
  };

  for (int y = 0; y < bin.height; y += rowStep) {
    int state[5]{};
    int cur = 0;
    for (int x = 0; x < bin.width; ++x) {
      if (bin.at(x, y)) {
        if ((cur & 1) == 1) ++cur;
        ++state[cur];
      } else {
        if ((cur & 1) == 0) {
          if (cur == 4) {
            if (CheckFinderRatio(state)) {
              handlePossible(state, y, x);
              cur = 0;
              state[0] = state[1] = state[2] = state[3] = state[4] = 0;
            } else {
              state[0] = state[2];
              state[1] = state[3];
              state[2] = state[4];
              state[3] = 1;
              state[4] = 0;
              cur = 3;
            }
          } else {
            ++cur;
            ++state[cur];
          }
        } else {
          ++state[cur];
        }
      }
    }
    if (cur == 4 && CheckFinderRatio(state)) {
      handlePossible(state, y, bin.width);
    }
  }

  std::sort(candidates.begin(), candidates.end(), [](const FinderCandidate& a, const FinderCandidate& b) {
    if (a.count != b.count) return a.count > b.count;
    return a.moduleSize > b.moduleSize;
  });
  if (candidates.size() > 24) candidates.resize(24);
  return candidates;
}

struct Point2D {
  double x{0.0};
  double y{0.0};
};

double Dist2D(Point2D a, Point2D b) {
  return std::hypot(a.x - b.x, a.y - b.y);
}

struct Homography {
  double h[9]{1, 0, 0, 0, 1, 0, 0, 0, 1};

  Point2D Map(double u, double v) const {
    const double denom = h[6] * u + h[7] * v + h[8];
    if (std::abs(denom) < 1e-12) return {0.0, 0.0};
    return {(h[0] * u + h[1] * v + h[2]) / denom,
            (h[3] * u + h[4] * v + h[5]) / denom};
  }
};

// Solves 4-point projective transform from (u_i, v_i) -> (x_i, y_i) via Gaussian elimination.
bool ComputeHomography(const Point2D src[4], const Point2D dst[4], Homography& out) {
  double A[8][9]{};
  for (int i = 0; i < 4; ++i) {
    const double u = src[i].x, v = src[i].y;
    const double x = dst[i].x, y = dst[i].y;
    A[2 * i][0] = u;  A[2 * i][1] = v;  A[2 * i][2] = 1.0;
    A[2 * i][6] = -u * x; A[2 * i][7] = -v * x; A[2 * i][8] = x;

    A[2 * i + 1][3] = u;  A[2 * i + 1][4] = v;  A[2 * i + 1][5] = 1.0;
    A[2 * i + 1][6] = -u * y; A[2 * i + 1][7] = -v * y; A[2 * i + 1][8] = y;
  }

  for (int col = 0; col < 8; ++col) {
    int pivot = col;
    for (int row = col + 1; row < 8; ++row) {
      if (std::abs(A[row][col]) > std::abs(A[pivot][col])) pivot = row;
    }
    if (std::abs(A[pivot][col]) < 1e-12) return false;
    if (pivot != col) {
      for (int c = col; c < 9; ++c) std::swap(A[col][c], A[pivot][c]);
    }
    const double div = A[col][col];
    for (int c = col; c < 9; ++c) A[col][c] /= div;
    for (int row = 0; row < 8; ++row) {
      if (row == col) continue;
      const double factor = A[row][col];
      for (int c = col; c < 9; ++c) A[row][c] -= factor * A[col][c];
    }
  }

  for (int i = 0; i < 8; ++i) out.h[i] = A[i][8];
  out.h[8] = 1.0;
  return true;
}

Homography BuildAffineTransform(Point2D tl, Point2D tr, Point2D bl, int n) {
  const double span = static_cast<double>(n - 7);
  const double ux = (tr.x - tl.x) / span;
  const double uy = (tr.y - tl.y) / span;
  const double vx = (bl.x - tl.x) / span;
  const double vy = (bl.y - tl.y) / span;
  const double ox = tl.x - 3.5 * ux - 3.5 * vx;
  const double oy = tl.y - 3.5 * uy - 3.5 * vy;
  Homography H;
  H.h[0] = ux; H.h[1] = vx; H.h[2] = ox;
  H.h[3] = uy; H.h[4] = vy; H.h[5] = oy;
  H.h[6] = 0.0; H.h[7] = 0.0; H.h[8] = 1.0;
  return H;
}

std::optional<Point2D> FindAlignmentPatternNear(const BinaryImage& bin, Point2D est, double modSize) {
  const int radius = std::clamp(static_cast<int>(std::round(modSize * 5.0)), 6, 48);
  const int xMin = std::max(0, static_cast<int>(est.x) - radius);
  const int xMax = std::min(bin.width - 1, static_cast<int>(est.x) + radius);
  const int yMin = std::max(0, static_cast<int>(est.y) - radius);
  const int yMax = std::min(bin.height - 1, static_cast<int>(est.y) + radius);
  const double tol = std::max(1.0, modSize * 0.6);

  double bestDist = 1e9;
  std::optional<Point2D> best;
  for (int y = yMin; y <= yMax; ++y) {
    // Look for 1:1:1 dark-light-dark or light-dark-light center in 5x5 alignment pattern:
    // Actually alignment pattern row through center is dark(1)-light(1)-dark(1)-light(1)-dark(1).
    int run[3]{};
    int state = 0;  // 0=light, 1=center dark, 2=light
    for (int x = xMin; x <= xMax; ++x) {
      const bool d = bin.at(x, y) != 0;
      if (state == 0) {
        if (!d) ++run[0];
        else if (run[0] > 0) { state = 1; run[1] = 1; }
      } else if (state == 1) {
        if (d) ++run[1];
        else { state = 2; run[2] = 1; }
      } else {
        if (!d) {
          ++run[2];
        } else {
          if (std::abs(run[0] - modSize) <= tol &&
              std::abs(run[1] - modSize) <= tol &&
              std::abs(run[2] - modSize) <= tol) {
            const double cx = static_cast<double>(x - run[2]) - static_cast<double>(run[1]) * 0.5;
            const int ix = static_cast<int>(cx);
            // Verify vertically at ix
            int up = 0, down = 0;
            while (y - up >= 0 && bin.at(ix, y - up)) ++up;
            while (y + down < bin.height && bin.at(ix, y + down)) ++down;
            const int vDark = up + down - 1;
            if (std::abs(vDark - modSize) <= tol) {
              const double cy = static_cast<double>(y - up + 1) + static_cast<double>(vDark) * 0.5;
              const double dist = Dist2D(Point2D{cx, cy}, est);
              if (dist < bestDist) {
                bestDist = dist;
                best = Point2D{cx, cy};
              }
            }
          }
          run[0] = run[2];
          run[1] = 1;
          run[2] = 0;
          state = 1;
        }
      }
    }
  }
  return best;
}

QrMatrix SampleGrid(const BinaryImage& bin, const Homography& H, int n, bool majoritySample) {
  QrMatrix mat(n);
  static constexpr double kOffsets[5][2] = {
    {0.50, 0.50}, {0.32, 0.50}, {0.68, 0.50}, {0.50, 0.32}, {0.50, 0.68}
  };
  for (int y = 0; y < n; ++y) {
    for (int x = 0; x < n; ++x) {
      if (majoritySample) {
        int votes = 0;
        for (const auto& off : kOffsets) {
          const Point2D p = H.Map(static_cast<double>(x) + off[0], static_cast<double>(y) + off[1]);
          votes += bin.at(static_cast<int>(std::floor(p.x)), static_cast<int>(std::floor(p.y)));
        }
        mat.at(x, y) = (votes >= 3) ? 1u : 0u;
      } else {
        const Point2D p = H.Map(static_cast<double>(x) + 0.5, static_cast<double>(y) + 0.5);
        mat.at(x, y) = bin.at(static_cast<int>(std::floor(p.x)), static_cast<int>(std::floor(p.y)));
      }
    }
  }
  return mat;
}

RECT ComputeBoundsFromTransform(const Homography& H, int n, int imgW, int imgH) {
  const Point2D corners[4] = {
    H.Map(0.0, 0.0),
    H.Map(static_cast<double>(n), 0.0),
    H.Map(static_cast<double>(n), static_cast<double>(n)),
    H.Map(0.0, static_cast<double>(n))
  };
  double minX = corners[0].x, maxX = corners[0].x;
  double minY = corners[0].y, maxY = corners[0].y;
  for (int i = 1; i < 4; ++i) {
    minX = std::min(minX, corners[i].x);
    maxX = std::max(maxX, corners[i].x);
    minY = std::min(minY, corners[i].y);
    maxY = std::max(maxY, corners[i].y);
  }
  return RECT{
    std::clamp(static_cast<LONG>(std::floor(minX)), 0L, static_cast<LONG>(imgW)),
    std::clamp(static_cast<LONG>(std::floor(minY)), 0L, static_cast<LONG>(imgH)),
    std::clamp(static_cast<LONG>(std::ceil(maxX)), 0L, static_cast<LONG>(imgW)),
    std::clamp(static_cast<LONG>(std::ceil(maxY)), 0L, static_cast<LONG>(imgH))
  };
}

struct TripletCandidate {
  Point2D tl;
  Point2D tr;
  Point2D bl;
  double modSize{1.0};
  double score{0.0};
};

std::vector<TripletCandidate> BuildTriplets(const std::vector<FinderCandidate>& finders) {
  std::vector<TripletCandidate> triplets;
  const size_t k = finders.size();
  for (size_t i = 0; i < k; ++i) {
    for (size_t j = i + 1; j < k; ++j) {
      for (size_t m = j + 1; m < k; ++m) {
        const double maxMod = std::max({finders[i].moduleSize, finders[j].moduleSize, finders[m].moduleSize});
        const double minMod = std::min({finders[i].moduleSize, finders[j].moduleSize, finders[m].moduleSize});
        if (minMod <= 0.0 || maxMod / minMod > 1.75) continue;

        Point2D pts[3] = {
          {finders[i].x, finders[i].y},
          {finders[j].x, finders[j].y},
          {finders[m].x, finders[m].y}
        };
        const double d01 = Dist2D(pts[0], pts[1]);
        const double d12 = Dist2D(pts[1], pts[2]);
        const double d20 = Dist2D(pts[2], pts[0]);
        Point2D tl, p1, p2;
        double leg1 = 0.0, leg2 = 0.0;
        if (d12 >= d01 && d12 >= d20) {
          tl = pts[0]; p1 = pts[1]; p2 = pts[2]; leg1 = d01; leg2 = d20;
        } else if (d20 >= d01 && d20 >= d12) {
          tl = pts[1]; p1 = pts[0]; p2 = pts[2]; leg1 = d01; leg2 = d12;
        } else {
          tl = pts[2]; p1 = pts[0]; p2 = pts[1]; leg1 = d20; leg2 = d12;
        }
        if (leg1 < 10.0 || leg2 < 10.0) continue;

        const double legRatio = std::abs(leg1 - leg2) / std::max(leg1, leg2);
        if (legRatio > 0.25) continue;

        const double v1x = p1.x - tl.x, v1y = p1.y - tl.y;
        const double v2x = p2.x - tl.x, v2y = p2.y - tl.y;
        const double cosTheta = (v1x * v2x + v1y * v2y) / (leg1 * leg2);
        if (std::abs(cosTheta) > 0.30) continue;

        // Orient so (TR - TL) x (BL - TL) > 0 in screen coordinates (+X right, +Y down)
        const double cross = v1x * v2y - v1y * v2x;
        Point2D tr = cross > 0.0 ? p1 : p2;
        Point2D bl = cross > 0.0 ? p2 : p1;

        const double avgMod = (finders[i].moduleSize + finders[j].moduleSize + finders[m].moduleSize) / 3.0;
        const double estN = (0.5 * (leg1 + leg2)) / avgMod + 7.0;
        if (estN < 18.0 || estN > 62.0) continue;

        const double votes = static_cast<double>(finders[i].count + finders[j].count + finders[m].count);
        const double score = legRatio * 2.0 + std::abs(cosTheta) * 2.0 +
                             (maxMod / minMod - 1.0) - std::min(1.0, votes * 0.02);
        triplets.push_back(TripletCandidate{tl, tr, bl, avgMod, score});
      }
    }
  }
  std::sort(triplets.begin(), triplets.end(), [](const TripletCandidate& a, const TripletCandidate& b) {
    return a.score < b.score;
  });
  if (triplets.size() > 24) triplets.resize(24);
  return triplets;
}

QrDecodeResult DecodeFromBinary(const BinaryImage& bin) {
  QrDecodeResult res;
  const auto finders = DetectFinderPatterns(bin);
  if (finders.size() < 3) return res;

  const auto triplets = BuildTriplets(finders);
  for (const auto& t : triplets) {
    const double avgDist = 0.5 * (Dist2D(t.tl, t.tr) + Dist2D(t.tl, t.bl));
    const double estN = avgDist / t.modSize + 7.0;
    const int estVer = std::clamp(static_cast<int>(std::lround((estN - 17.0) / 4.0)),
                                  kMinQrVersion, kMaxQrVersion);

    std::vector<int> candidateVersions{estVer};
    if (estVer > kMinQrVersion) candidateVersions.push_back(estVer - 1);
    if (estVer < kMaxQrVersion) candidateVersions.push_back(estVer + 1);

    for (int version : candidateVersions) {
      const int n = 17 + 4 * version;
      const Homography affineH = BuildAffineTransform(t.tl, t.tr, t.bl, n);

      std::vector<Homography> transforms;
      transforms.push_back(affineH);

      if (version >= 2) {
        const Point2D estAlign = affineH.Map(static_cast<double>(n) - 6.5, static_cast<double>(n) - 6.5);
        if (auto foundAlign = FindAlignmentPatternNear(bin, estAlign, t.modSize)) {
          const Point2D srcPts[4] = {
            {3.5, 3.5},
            {static_cast<double>(n) - 3.5, 3.5},
            {3.5, static_cast<double>(n) - 3.5},
            {static_cast<double>(n) - 6.5, static_cast<double>(n) - 6.5}
          };
          const Point2D dstPts[4] = {t.tl, t.tr, t.bl, *foundAlign};
          Homography projH;
          if (ComputeHomography(srcPts, dstPts, projH)) {
            transforms.push_back(projH);
          }
        }
      }

      for (const auto& H : transforms) {
        for (bool majority : {t.modSize >= 2.2, !(t.modSize >= 2.2)}) {
          QrMatrix sampled = SampleGrid(bin, H, n, majority);
          std::string payload;
          if (TryDecodeAllOrientations(sampled, version, payload)) {
            res.ok = true;
            res.utf8Payload = std::move(payload);
            res.text = Utf8ToWide(res.utf8Payload);
            if (res.text.empty() && !res.utf8Payload.empty()) {
              // Fallback for non-UTF8 Latin-1 byte payloads
              res.text.reserve(res.utf8Payload.size());
              for (unsigned char ch : res.utf8Payload) res.text.push_back(static_cast<wchar_t>(ch));
            }
            res.version = version;
            res.bounds = ComputeBoundsFromTransform(H, n, bin.width, bin.height);
            res.isUrl = IsQrUrl(res.text);
            return res;
          }
        }
      }
    }
  }
  return res;
}

struct ScopedGdiplus {
  ULONG_PTR token{0};
  bool started{false};

  ScopedGdiplus() {
    Gdiplus::Bitmap probe(1, 1, PixelFormat32bppARGB);
    if (probe.GetLastStatus() == Gdiplus::GdiplusNotInitialized) {
      Gdiplus::GdiplusStartupInput input;
      if (Gdiplus::GdiplusStartup(&token, &input, nullptr) == Gdiplus::Ok) {
        started = true;
      }
    }
  }
  ~ScopedGdiplus() {
    if (started) Gdiplus::GdiplusShutdown(token);
  }
};

}  // namespace

bool IsQrUrl(std::wstring_view text) {
  const size_t first = text.find_first_not_of(L" \t\r\n");
  if (first == std::wstring_view::npos) return false;
  const size_t last = text.find_last_not_of(L" \t\r\n");
  const std::wstring_view trimmed = text.substr(first, last - first + 1);
  auto startsWithCI = [&](std::wstring_view prefix) {
    if (trimmed.size() <= prefix.size()) return false;
    for (size_t i = 0; i < prefix.size(); ++i) {
      if (std::towlower(trimmed[i]) != std::towlower(prefix[i])) return false;
    }
    return true;
  };
  return startsWithCI(L"http://") || startsWithCI(L"https://");
}

Image EncodeQrImage(std::string_view utf8Payload, int modulePx, int quietModules, QrEcLevel ec) {
  if (utf8Payload.empty()) return {};
  modulePx = std::clamp(modulePx, 1, 64);
  quietModules = std::clamp(quietModules, 0, 16);

  auto matrixOpt = EncodeQrMatrix(utf8Payload, ec);
  if (!matrixOpt) return {};
  const QrMatrix& mat = *matrixOpt;

  const int totalModules = mat.size + quietModules * 2;
  const int dim = totalModules * modulePx;
  Image img;
  img.width = dim;
  img.height = dim;
  img.pixels.assign(static_cast<size_t>(dim) * static_cast<size_t>(dim) * 4, 255u);

  for (int my = 0; my < mat.size; ++my) {
    for (int mx = 0; mx < mat.size; ++mx) {
      if (!mat.at(mx, my)) continue;
      const int px0 = (mx + quietModules) * modulePx;
      const int py0 = (my + quietModules) * modulePx;
      for (int dy = 0; dy < modulePx; ++dy) {
        uint8_t* row = img.row(py0 + dy) + static_cast<size_t>(px0) * 4;
        for (int dx = 0; dx < modulePx; ++dx) {
          row[dx * 4 + 0] = 0;
          row[dx * 4 + 1] = 0;
          row[dx * 4 + 2] = 0;
          row[dx * 4 + 3] = 255;
        }
      }
    }
  }
  return img;
}

QrDecodeResult DecodeQr(const Image& image) {
  QrDecodeResult fail;
  if (image.empty() || image.width < 21 || image.height < 21) {
    fail.error = std::wstring(TrDual(L"Image too small for QR decoding.", L"图片尺寸过小，无法识别二维码。"));
    return fail;
  }

  const std::vector<uint8_t> gray = ToGrayscale(image);

  // Pass 1: Global Otsu threshold (fastest & crispest for screenshots and generated QR codes)
  {
    BinaryImage bin = BinarizeOtsu(gray, image.width, image.height);
    QrDecodeResult r = DecodeFromBinary(bin);
    if (r.ok) return r;
  }

  // Pass 2: Local adaptive threshold (handles dark UI surroundings, uneven illumination, embedded QRs)
  const int minDim = std::min(image.width, image.height);
  const int rad1 = std::clamp(minDim / 10, 10, 48);
  {
    BinaryImage bin = BinarizeAdaptive(gray, image.width, image.height, rad1, 8);
    QrDecodeResult r = DecodeFromBinary(bin);
    if (r.ok) return r;
  }

  // Pass 3: Tighter adaptive window for compact QR codes embedded inside large screenshots
  const int rad2 = std::clamp(minDim / 24, 7, 22);
  if (rad2 != rad1) {
    BinaryImage bin = BinarizeAdaptive(gray, image.width, image.height, rad2, 6);
    QrDecodeResult r = DecodeFromBinary(bin);
    if (r.ok) return r;
  }

  // Pass 4: Try inverted polarity (light-on-dark QR codes)
  {
    BinaryImage bin = BinarizeOtsu(gray, image.width, image.height);
    for (uint8_t& px : bin.dark) px ^= 1u;
    QrDecodeResult r = DecodeFromBinary(bin);
    if (r.ok) return r;
  }

  fail.error = std::wstring(TrDual(L"No readable QR code found.", L"未检测到可解码的二维码。"));
  return fail;
}

Image RenderQrCard(std::wstring_view text, int targetWidth) {
  if (text.empty()) return {};
  ScopedGdiplus gdiplusGuard;

  targetWidth = std::clamp(targetWidth, 220, 1024);
  const std::string utf8 = WideToUtf8(text);

  // Compute optimal integer module size so the QR fits cleanly on a pure-white quiet-zone plate.
  auto matrixOpt = EncodeQrMatrix(utf8, QrEcLevel::Medium);
  if (!matrixOpt) matrixOpt = EncodeQrMatrix(utf8, QrEcLevel::Low);
  if (!matrixOpt) return {};

  const int quiet = 4;
  const int totalMods = matrixOpt->size + quiet * 2;
  const int outerPad = 20;
  const int platePad = 12;
  const int maxQrArea = std::max(80, targetWidth - outerPad * 2 - platePad * 2);
  const int modulePx = std::max(2, maxQrArea / totalMods);
  Image qrImg = EncodeQrImage(utf8, modulePx, quiet, QrEcLevel::Medium);
  if (qrImg.empty()) qrImg = EncodeQrImage(utf8, modulePx, quiet, QrEcLevel::Low);
  if (qrImg.empty()) return {};

  const int plateSize = qrImg.width + platePad * 2;
  const int width = std::max(targetWidth, plateSize + outerPad * 2);
  const int headerH = 34;
  const int captionH = 56;
  const int height = outerPad + headerH + plateSize + 14 + captionH + outerPad;

  Image card;
  card.width = width;
  card.height = height;
  card.pixels.assign(static_cast<size_t>(width) * static_cast<size_t>(height) * 4, 0u);

  Gdiplus::Bitmap canvas(width, height, card.stride(), PixelFormat32bppARGB, card.pixels.data());
  if (canvas.GetLastStatus() != Gdiplus::Ok) return qrImg;

  {
    Gdiplus::Graphics g(&canvas);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);

    const Theme& theme = CurrentTheme();
    Gdiplus::LinearGradientBrush bg(
        Gdiplus::PointF(0.0f, 0.0f),
        Gdiplus::PointF(static_cast<float>(width), static_cast<float>(height)),
        Gdiplus::Color(255, theme.bgGradientStart.GetR(), theme.bgGradientStart.GetG(), theme.bgGradientStart.GetB()),
        Gdiplus::Color(255, theme.bgGradientEnd.GetR(), theme.bgGradientEnd.GetG(), theme.bgGradientEnd.GetB()));
    g.FillRectangle(&bg, 0, 0, width, height);

    Gdiplus::Pen rim(theme.borderColor, 1.0f);
    g.DrawRectangle(&rim, 0.5f, 0.5f, static_cast<float>(width - 1), static_cast<float>(height - 1));

    // Header row: brand mark + QR label + URL badge
    DrawBrandMark(g, Gdiplus::RectF(static_cast<float>(outerPad), static_cast<float>(outerPad + 2), 20.0f, 20.0f), theme);
    Gdiplus::Font titleFont(UiFontFamily(), 13.0f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::SolidBrush titleBrush(theme.textPrimary);
    Gdiplus::StringFormat leftFmt;
    leftFmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    std::wstring headerLabel(TrDual(L"QR Code", L"二维码卡片"));
    g.DrawString(headerLabel.c_str(), -1, &titleFont,
                 Gdiplus::RectF(static_cast<float>(outerPad + 28), static_cast<float>(outerPad),
                                static_cast<float>(width - outerPad * 2 - 80), 24.0f),
                 &leftFmt, &titleBrush);

    std::wstring tagText = IsQrUrl(text) ? L"URL" : (L"V" + std::to_wstring((matrixOpt->size - 17) / 4));
    Gdiplus::Font tagFont(MonoFontFamily(), 10.5f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::RectF tagRect(static_cast<float>(width - outerPad - 46), static_cast<float>(outerPad + 3), 46.0f, 18.0f);
    auto tagPath = CreateThemePath(tagRect, 6.0f, theme.chamfered);
    Gdiplus::SolidBrush tagBg(theme.surfaceHover);
    g.FillPath(&tagBg, tagPath.get());
    Gdiplus::StringFormat centerFmt;
    centerFmt.SetAlignment(Gdiplus::StringAlignmentCenter);
    centerFmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    Gdiplus::SolidBrush tagBrush(theme.textAccent);
    g.DrawString(tagText.c_str(), -1, &tagFont, tagRect, &centerFmt, &tagBrush);

    // Pure-white quiet-zone plate for maximum scan reliability in any theme
    const int plateX = (width - plateSize) / 2;
    const int plateY = outerPad + headerH;
    auto platePath = CreateThemePath(
        Gdiplus::RectF(static_cast<float>(plateX), static_cast<float>(plateY),
                       static_cast<float>(plateSize), static_cast<float>(plateSize)),
        10.0f, false);
    Gdiplus::SolidBrush whiteBrush(Gdiplus::Color(255, 255, 255, 255));
    g.FillPath(&whiteBrush, platePath.get());

    // Copy crisp nearest-neighbor QR pixels directly onto the white plate
    Gdiplus::Bitmap qrBmp(qrImg.width, qrImg.height, qrImg.stride(), PixelFormat32bppARGB, qrImg.pixels.data());
    g.SetInterpolationMode(Gdiplus::InterpolationModeNearestNeighbor);
    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    g.DrawImage(&qrBmp, plateX + platePad, plateY + platePad, qrImg.width, qrImg.height);

    // Caption area
    const float capY = static_cast<float>(plateY + plateSize + 12);
    Gdiplus::Font capFont(IsQrUrl(text) ? MonoFontFamily() : UiFontFamily(),
                          11.5f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::SolidBrush capBrush(theme.textSecondary);
    Gdiplus::StringFormat capFmt;
    capFmt.SetAlignment(Gdiplus::StringAlignmentCenter);
    capFmt.SetLineAlignment(Gdiplus::StringAlignmentNear);
    capFmt.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
    std::wstring caption(text);
    if (caption.size() > 140) {
      caption.resize(137);
      caption += L"...";
    }
    g.DrawString(caption.c_str(), static_cast<INT>(caption.size()), &capFont,
                 Gdiplus::RectF(static_cast<float>(outerPad), capY,
                                static_cast<float>(width - outerPad * 2), static_cast<float>(captionH)),
                 &capFmt, &capBrush);
  }

  return card;
}

}  // namespace feather
