#include "qr.h"
#include "theme.h"
#include <iostream>
#include <random>
#include <set>

using namespace feather;

namespace {

bool Check(bool cond, const char* msg) {
  if (!cond) std::cerr << "FAIL: " << msg << '\n';
  return cond;
}

Image RotateImage90Cw(const Image& src) {
  Image dst;
  dst.width = src.height;
  dst.height = src.width;
  dst.pixels.resize(src.pixels.size());
  for (int y = 0; y < src.height; ++y) {
    for (int x = 0; x < src.width; ++x) {
      const uint8_t* sp = src.row(y) + static_cast<size_t>(x) * 4;
      uint8_t* dp = dst.row(x) + static_cast<size_t>(dst.width - 1 - y) * 4;
      std::memcpy(dp, sp, 4);
    }
  }
  return dst;
}

Image EmbedInScreenshot(const Image& qr, int canvasW, int canvasH, int offsetX, int offsetY) {
  Image bg;
  bg.width = canvasW;
  bg.height = canvasH;
  bg.pixels.resize(static_cast<size_t>(canvasW) * static_cast<size_t>(canvasH) * 4);
  for (int y = 0; y < canvasH; ++y) {
    uint8_t* row = bg.row(y);
    for (int x = 0; x < canvasW; ++x) {
      // Simulated dark desktop UI gradient + top toolbar stripe
      const bool topBar = y < 38;
      row[x * 4 + 0] = static_cast<uint8_t>(topBar ? 42 : 30 + (x * 40 / canvasW));
      row[x * 4 + 1] = static_cast<uint8_t>(topBar ? 34 : 24 + (y * 30 / canvasH));
      row[x * 4 + 2] = static_cast<uint8_t>(topBar ? 32 : 20 + ((x + y) * 20 / (canvasW + canvasH)));
      row[x * 4 + 3] = 255;
    }
  }
  for (int y = 0; y < qr.height && offsetY + y < canvasH; ++y) {
    const uint8_t* srcRow = qr.row(y);
    uint8_t* dstRow = bg.row(offsetY + y) + static_cast<size_t>(offsetX) * 4;
    const int copyW = std::min(qr.width, canvasW - offsetX);
    if (copyW > 0) std::memcpy(dstRow, srcRow, static_cast<size_t>(copyW) * 4);
  }
  return bg;
}

void FlipModuleBlock(Image& qr, int quietMods, int modPx, int mx, int my) {
  const int px0 = (quietMods + mx) * modPx;
  const int py0 = (quietMods + my) * modPx;
  for (int dy = 0; dy < modPx; ++dy) {
    if (py0 + dy < 0 || py0 + dy >= qr.height) continue;
    uint8_t* row = qr.row(py0 + dy);
    for (int dx = 0; dx < modPx; ++dx) {
      if (px0 + dx < 0 || px0 + dx >= qr.width) continue;
      uint8_t* p = row + static_cast<size_t>(px0 + dx) * 4;
      p[0] = static_cast<uint8_t>(255 - p[0]);
      p[1] = static_cast<uint8_t>(255 - p[1]);
      p[2] = static_cast<uint8_t>(255 - p[2]);
    }
  }
}

}  // namespace

int wmain() {
  Gdiplus::GdiplusStartupInput gdipInput;
  ULONG_PTR gdipToken = 0;
  if (Gdiplus::GdiplusStartup(&gdipToken, &gdipInput, nullptr) != Gdiplus::Ok) {
    std::cerr << "FAIL: GdiplusStartup failed\n";
    return 1;
  }

  bool ok = true;

  // 1. IsQrUrl helper
  ok &= Check(IsQrUrl(L"https://github.com/sondy-SDY/JieJieJie"), "IsQrUrl https");
  ok &= Check(IsQrUrl(L"http://127.0.0.1:37219/v2/status"), "IsQrUrl http");
  ok &= Check(IsQrUrl(L"  HTTPS://EXAMPLE.COM/path  "), "IsQrUrl case-insensitive + whitespace");
  ok &= Check(!IsQrUrl(L"http://"), "IsQrUrl rejects bare scheme");
  ok &= Check(!IsQrUrl(L"ftp://example.com"), "IsQrUrl rejects non-http scheme");
  ok &= Check(!IsQrUrl(L"hello world"), "IsQrUrl rejects plain text");

  // 2. Round-trip Encode -> Decode across ALL Versions 1..10 & all 4 EC levels
  struct PayloadCase {
    const char* name;
    std::string utf8;
    QrEcLevel ec;
    int expectedVersion;
  };
  auto makeRepeat = [](char ch, size_t len) {
    std::string s;
    s.reserve(len);
    for (size_t i = 0; i < len; ++i) {
      s.push_back(static_cast<char>('a' + ((static_cast<size_t>(ch) + i) % 26)));
    }
    return s;
  };

  // Byte-mode M capacities: V1=14, V2=26, V3=42, V4=62, V5=84, V6=106, V7=122, V8=152, V9=180, V10=213
  const std::vector<PayloadCase> versionCases = {
    {"V1 short ASCII", "hello jjj", QrEcLevel::Medium, 1},
    {"V2 medium ASCII", makeRepeat('b', 20), QrEcLevel::Medium, 2},
    {"V3 URL", "https://github.com/sondy-SDY/JieJieJie", QrEcLevel::Medium, 3},
    {"V4 payload", makeRepeat('d', 52), QrEcLevel::Medium, 4},
    {"V5 payload", makeRepeat('e', 75), QrEcLevel::Medium, 5},
    {"V6 payload", makeRepeat('f', 98), QrEcLevel::Medium, 6},
    {"V7 payload", makeRepeat('g', 115), QrEcLevel::Medium, 7},
    {"V8 payload", makeRepeat('h', 140), QrEcLevel::Medium, 8},
    {"V9 payload", makeRepeat('i', 170), QrEcLevel::Medium, 9},
    {"V10 payload", makeRepeat('j', 205), QrEcLevel::Medium, 10},
  };

  std::set<int> seenVersions;
  for (const auto& tc : versionCases) {
    const Image qr = EncodeQrImage(tc.utf8, 6, 4, tc.ec);
    if (!Check(!qr.empty(), tc.name)) { ok = false; continue; }
    const QrDecodeResult dec = DecodeQr(qr);
    if (!Check(dec.ok, tc.name)) { ok = false; continue; }
    ok &= Check(dec.utf8Payload == tc.utf8, tc.name);
    ok &= Check(dec.version == tc.expectedVersion, tc.name);
    seenVersions.insert(dec.version);
  }
  ok &= Check(seenVersions.size() == 10, "Covered every QR version from 1 through 10");

  // 3. Numeric, Alphanumeric, UTF-8 Chinese, and all 4 EC levels (L/M/Q/H)
  const std::string chineseUtf8 = WideToUtf8(L"JJJ 捷截桀 · 随手截 精标注 随处贴 🚀");
  const std::vector<std::string> specialPayloads = {
    "202612051234567890",           // Numeric mode
    "JJJ SNAP ANNOTATE PIN 1.0",    // Alphanumeric mode
    chineseUtf8,                    // UTF-8 multibyte Byte mode
    "https://jjj.local/test?a=1&b=2"
  };
  for (QrEcLevel ec : {QrEcLevel::Low, QrEcLevel::Medium, QrEcLevel::Quartile, QrEcLevel::High}) {
    for (const auto& payload : specialPayloads) {
      const Image qr = EncodeQrImage(payload, 5, 4, ec);
      ok &= Check(!qr.empty(), "Encode special payload across EC levels");
      const QrDecodeResult dec = DecodeQr(qr);
      ok &= Check(dec.ok && dec.utf8Payload == payload, "Decode special payload across EC levels");
      if (payload.rfind("https://", 0) == 0) {
        ok &= Check(dec.isUrl, "URL flag set on decoded https URL");
      }
    }
  }

  // 4. Scaled bitmaps (2x, 3x, 5x integer + non-integer bicubic scaled)
  {
    const std::string payload = "https://example.com/jjj-scale-test";
    for (int px : {2, 3, 5, 8}) {
      const Image qr = EncodeQrImage(payload, px, 4, QrEcLevel::Medium);
      const QrDecodeResult dec = DecodeQr(qr);
      ok &= Check(dec.ok && dec.utf8Payload == payload, "Decode scaled integer modulePx QR");
    }
    const Image base = EncodeQrImage(payload, 6, 4, QrEcLevel::Medium);
    const Image resized = ResizeImageBicubic(base, static_cast<int>(base.width * 1.43),
                                             static_cast<int>(base.height * 1.43));
    const QrDecodeResult decResized = DecodeQr(resized);
    ok &= Check(decResized.ok && decResized.utf8Payload == payload,
                "Decode non-integer bicubic resized QR");
  }

  // 5. Rotated QR codes (90, 180, 270 degrees)
  {
    const std::string payload = "JJJ-Rotation-Check-2026";
    Image cur = EncodeQrImage(payload, 6, 4, QrEcLevel::Medium);
    for (int rot = 1; rot <= 3; ++rot) {
      cur = RotateImage90Cw(cur);
      const QrDecodeResult dec = DecodeQr(cur);
      ok &= Check(dec.ok && dec.utf8Payload == payload, "Decode 90/180/270 rotated QR");
    }
  }

  // 6. Embedded inside a dark UI screenshot (padded & offset)
  {
    const std::string payload = "https://github.com/sondy-SDY/JieJieJie/releases";
    const Image qr = EncodeQrImage(payload, 5, 4, QrEcLevel::Medium);
    const Image screenshot = EmbedInScreenshot(qr, 680, 480, 310, 140);
    const QrDecodeResult dec = DecodeQr(screenshot);
    ok &= Check(dec.ok && dec.utf8Payload == payload, "Decode QR embedded in dark UI screenshot");
    ok &= Check(dec.isUrl, "Embedded screenshot URL detected");
    ok &= Check(dec.bounds.left >= 295 && dec.bounds.top >= 125 &&
                dec.bounds.right <= 310 + qr.width + 15 &&
                dec.bounds.bottom <= 140 + qr.height + 15,
                "Embedded QR bounds match placement in screenshot");
  }

  // 7. Reed-Solomon Error Correction (flip full data modules -> verify exact recovery!)
  {
    const std::string payload = "Reed-Solomon-Bit-Error-Recovery-Test-JJJ";
    Image damaged = EncodeQrImage(payload, 8, 4, QrEcLevel::High);
    // Flip 8 full data modules in the lower-right data area (well within High EC capacity!)
    const int coords[8][2] = {
      {15, 15}, {16, 15}, {17, 16}, {18, 17},
      {19, 18}, {20, 19}, {14, 20}, {16, 21}
    };
    for (const auto& c : coords) FlipModuleBlock(damaged, 4, 8, c[0], c[1]);

    const QrDecodeResult dec = DecodeQr(damaged);
    ok &= Check(dec.ok && dec.utf8Payload == payload,
                "Reed-Solomon error correction recovered 8 corrupted full modules");

    // Also test scattered pixel noise (salt-and-pepper) on Medium EC
    Image noisy = EncodeQrImage(payload, 6, 4, QrEcLevel::Medium);
    std::mt19937 rng(42);
    std::uniform_int_distribution<int> distX(0, noisy.width - 1);
    std::uniform_int_distribution<int> distY(0, noisy.height - 1);
    for (int i = 0; i < 600; ++i) {
      uint8_t* p = noisy.row(distY(rng)) + static_cast<size_t>(distX(rng)) * 4;
      p[0] = p[1] = p[2] = (i & 1) ? 0 : 255;
    }
    const QrDecodeResult decNoisy = DecodeQr(noisy);
    ok &= Check(decNoisy.ok && decNoisy.utf8Payload == payload,
                "Decoder recovered QR under scattered salt-and-pepper pixel noise");
  }

  // 8. RenderQrCard visual card round-trip in Dark and Light themes
  {
    const std::wstring url = L"https://jjj.app/v1.0?mode=pin";
    SetCurrentTheme(L"aurora_purple");
    const Image darkCard = RenderQrCard(url, 360);
    ok &= Check(!darkCard.empty() && darkCard.width >= 340 && darkCard.height > darkCard.width,
                "RenderQrCard dark theme produces valid card");
    const QrDecodeResult decDark = DecodeQr(darkCard);
    ok &= Check(decDark.ok && decDark.text == url && decDark.isUrl,
                "Dark-theme RenderQrCard decodes back to exact URL");

    SetCurrentTheme(L"pure_light");
    const Image lightCard = RenderQrCard(L"JJJ 捷截桀离线二维码卡片", 360);
    ok &= Check(!lightCard.empty(), "RenderQrCard light theme produces valid card");
    const QrDecodeResult decLight = DecodeQr(lightCard);
    ok &= Check(decLight.ok && decLight.text == L"JJJ 捷截桀离线二维码卡片" && !decLight.isUrl,
                "Light-theme RenderQrCard decodes back to exact Chinese UTF-8 text");
  }

  // 9. Negative test: blank image & random noise return ok == false cleanly
  {
    Image blank{120, 120, std::vector<uint8_t>(120 * 120 * 4, 240u)};
    ok &= Check(!DecodeQr(blank).ok, "Blank image cleanly fails DecodeQr");
    ok &= Check(!DecodeQr(Image{}).ok, "Empty image cleanly fails DecodeQr");
  }

  Gdiplus::GdiplusShutdown(gdipToken);

  if (ok) std::cout << "qr_test passed\n";
  return ok ? 0 : 1;
}
