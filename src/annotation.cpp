#include "annotation.h"
#include "i18n.h"
#include "theme.h"

#include <array>
#include <cmath>
#include <numeric>

namespace feather {
namespace {

RECT ClampRectToImage(RECT r, int width, int height) {
  r = NormalizeRect(POINT{r.left, r.top}, POINT{r.right, r.bottom});
  r.left = std::clamp<LONG>(r.left, 0, width);
  r.top = std::clamp<LONG>(r.top, 0, height);
  r.right = std::clamp<LONG>(r.right, 0, width);
  r.bottom = std::clamp<LONG>(r.bottom, 0, height);
  return r;
}

Gdiplus::Color ToGdipColor(COLORREF color, BYTE alpha = 255) {
  return Gdiplus::Color(alpha, GetRValue(color), GetGValue(color), GetBValue(color));
}

Gdiplus::Color ContrastingInk(Gdiplus::Color bg, BYTE alpha = 255) {
  const double lum = RelativeLuminance(Gdiplus::Color(255, bg.GetR(), bg.GetG(), bg.GetB()));
  return lum > 0.42 ? Gdiplus::Color(alpha, 16, 20, 30) : Gdiplus::Color(alpha, 250, 252, 255);
}

std::unique_ptr<Gdiplus::GraphicsPath> CreateRoundedRectPath(const Gdiplus::RectF& rect, float radius) {
  auto path = std::make_unique<Gdiplus::GraphicsPath>();
  const float maxR = std::min(rect.Width, rect.Height) * 0.5f;
  const float r = std::clamp(radius, 0.0f, maxR);
  if (r < 0.5f) {
    path->AddRectangle(rect);
    return path;
  }
  const float d = r * 2.0f;
  path->AddArc(rect.X, rect.Y, d, d, 180.0f, 90.0f);
  path->AddArc(rect.GetRight() - d, rect.Y, d, d, 270.0f, 90.0f);
  path->AddArc(rect.GetRight() - d, rect.GetBottom() - d, d, d, 0.0f, 90.0f);
  path->AddArc(rect.X, rect.GetBottom() - d, d, d, 90.0f, 90.0f);
  path->CloseFigure();
  return path;
}

std::wstring FormatStepLabel(int number, StepSequenceStyle style) {
  const int n = std::max(1, number);
  if (style == StepSequenceStyle::Numeric) {
    return std::to_wstring(n);
  }
  const wchar_t base = (style == StepSequenceStyle::UpperAlpha) ? L'A' : L'a';
  std::wstring out;
  int v = n;
  while (v > 0) {
    --v;
    out.push_back(static_cast<wchar_t>(base + (v % 26)));
    v /= 26;
  }
  std::reverse(out.begin(), out.end());
  return out;
}

std::pair<POINT, POINT> ResolveEndpoints(const AnnotationObject& obj) {
  if (obj.points.size() >= 2) {
    return {obj.points.front(), obj.points.back()};
  }
  if (obj.points.size() == 1) {
    return {obj.points.front(), obj.points.front()};
  }
  return {POINT{obj.bounds.left, obj.bounds.top}, POINT{obj.bounds.right, obj.bounds.bottom}};
}

RECT StepBadgeVisualRect(const AnnotationObject& obj) {
  const RECT norm = NormalizeRect(POINT{obj.bounds.left, obj.bounds.top},
                                  POINT{obj.bounds.right, obj.bounds.bottom});
  const int diameter = std::max(26, static_cast<int>(std::lround(obj.style.fontSize * 1.55f)));
  const std::wstring label = FormatStepLabel(obj.stepNumber, obj.style.stepStyle);
  const int extraW = label.size() > 2 ? static_cast<int>((label.size() - 2) * (diameter / 3)) : 0;
  if (RectWidth(norm) >= 12 && RectHeight(norm) >= 12) {
    if (extraW == 0) return norm;
    const int cx = (norm.left + norm.right) / 2;
    const int w = std::max<int>(RectWidth(norm), RectHeight(norm) + extraW);
    return RECT{cx - w / 2, norm.top, cx + (w - w / 2), norm.bottom};
  }
  POINT center{};
  if (!obj.points.empty()) {
    center = obj.points.front();
  } else {
    center = POINT{(norm.left + norm.right) / 2, (norm.top + norm.bottom) / 2};
  }
  const int halfW = (diameter + extraW) / 2;
  const int halfH = diameter / 2;
  return RECT{center.x - halfW, center.y - halfH, center.x + halfW, center.y + halfH};
}

RECT TextVisualRect(const AnnotationObject& obj) {
  RECT r = NormalizeRect(POINT{obj.bounds.left, obj.bounds.top},
                         POINT{obj.bounds.right, obj.bounds.bottom});
  if (RectWidth(r) >= 8 && RectHeight(r) >= 8) return r;
  const float fontSize = std::clamp(obj.style.fontSize, 10.0f, 120.0f);
  const int estW = std::max(
      48, static_cast<int>(std::lround(std::max<size_t>(1, obj.text.size()) * fontSize * 0.65f)) + 20);
  const int estH = std::max(24, static_cast<int>(std::lround(fontSize * 1.5f)) + 12);
  POINT origin{r.left, r.top};
  if (r.left == 0 && r.top == 0 && r.right == 0 && r.bottom == 0 && !obj.points.empty()) {
    origin = obj.points.front();
  }
  return RECT{origin.x, origin.y, origin.x + estW, origin.y + estH};
}

RECT ObjectVisualBounds(const AnnotationObject& obj) {
  switch (obj.kind) {
    case ToolKind::Pen:
    case ToolKind::Highlighter:
    case ToolKind::Eraser:
    case ToolKind::Line:
    case ToolKind::Arrow:
    case ToolKind::DoubleArrow: {
      if (!obj.points.empty()) {
        LONG minX = obj.points.front().x;
        LONG maxX = minX;
        LONG minY = obj.points.front().y;
        LONG maxY = minY;
        for (const POINT& pt : obj.points) {
          minX = std::min(minX, pt.x);
          maxX = std::max(maxX, pt.x);
          minY = std::min(minY, pt.y);
          maxY = std::max(maxY, pt.y);
        }
        return RECT{minX, minY, maxX, maxY};
      }
      return NormalizeRect(POINT{obj.bounds.left, obj.bounds.top},
                           POINT{obj.bounds.right, obj.bounds.bottom});
    }
    case ToolKind::StepBadge:
      return StepBadgeVisualRect(obj);
    case ToolKind::Text:
    case ToolKind::Callout:
      return TextVisualRect(obj);
    default:
      return NormalizeRect(POINT{obj.bounds.left, obj.bounds.top},
                           POINT{obj.bounds.right, obj.bounds.bottom});
  }
}

double DistancePointToSegment(POINT p, POINT a, POINT b) {
  const double vx = static_cast<double>(b.x - a.x);
  const double vy = static_cast<double>(b.y - a.y);
  const double wx = static_cast<double>(p.x - a.x);
  const double wy = static_cast<double>(p.y - a.y);
  const double lenSq = vx * vx + vy * vy;
  if (lenSq < 1e-6) return std::hypot(wx, wy);
  const double t = std::clamp((wx * vx + wy * vy) / lenSq, 0.0, 1.0);
  const double px = static_cast<double>(a.x) + t * vx;
  const double py = static_cast<double>(a.y) + t * vy;
  return std::hypot(static_cast<double>(p.x) - px, static_cast<double>(p.y) - py);
}

bool PointInInflatedRect(POINT pt, const RECT& r, int pad) {
  return pt.x >= r.left - pad && pt.x <= r.right + pad &&
         pt.y >= r.top - pad && pt.y <= r.bottom + pad;
}

bool HitTestObject(const AnnotationObject& obj, POINT pt, int tolerancePx) {
  if (!obj.visible) return false;
  const int tol = std::max(1, tolerancePx);
  const double strokePad = std::max(2.0, static_cast<double>(obj.style.strokeWidth) * 0.5);

  switch (obj.kind) {
    case ToolKind::Select:
      return false;

    case ToolKind::Pen:
    case ToolKind::Highlighter:
    case ToolKind::Eraser: {
      const double effectiveWidth =
          (obj.kind == ToolKind::Highlighter && obj.style.strokeWidth < 10.0f)
              ? static_cast<double>(obj.style.strokeWidth) * 3.0
              : static_cast<double>(obj.style.strokeWidth);
      const double maxDist = static_cast<double>(tol) + effectiveWidth * 0.5;
      if (obj.points.empty()) {
        return PointInInflatedRect(pt, ObjectVisualBounds(obj), tol);
      }
      if (obj.points.size() == 1) {
        return std::hypot(static_cast<double>(pt.x - obj.points[0].x),
                          static_cast<double>(pt.y - obj.points[0].y)) <= maxDist;
      }
      for (size_t i = 1; i < obj.points.size(); ++i) {
        if (DistancePointToSegment(pt, obj.points[i - 1], obj.points[i]) <= maxDist) {
          return true;
        }
      }
      return false;
    }

    case ToolKind::Line:
    case ToolKind::Arrow:
    case ToolKind::DoubleArrow: {
      const auto [a, b] = ResolveEndpoints(obj);
      const double extra = (obj.kind == ToolKind::Line) ? 0.0 : 4.0;
      return DistancePointToSegment(pt, a, b) <= static_cast<double>(tol) + strokePad + extra;
    }

    case ToolKind::Rect:
    case ToolKind::RoundRect: {
      const RECT r = ObjectVisualBounds(obj);
      const int outerTol = tol + static_cast<int>(std::ceil(strokePad));
      if (!PointInInflatedRect(pt, r, outerTol)) return false;
      if (obj.style.filled) return true;
      const RECT inner{r.left + outerTol, r.top + outerTol, r.right - outerTol, r.bottom - outerTol};
      if (inner.left < inner.right && inner.top < inner.bottom) {
        return !(pt.x > inner.left && pt.x < inner.right && pt.y > inner.top && pt.y < inner.bottom);
      }
      return true;
    }

    case ToolKind::Ellipse: {
      const RECT r = ObjectVisualBounds(obj);
      const double rx = std::max(1.0, static_cast<double>(RectWidth(r)) * 0.5);
      const double ry = std::max(1.0, static_cast<double>(RectHeight(r)) * 0.5);
      const double cx = static_cast<double>(r.left) + rx;
      const double cy = static_cast<double>(r.top) + ry;
      const double margin = static_cast<double>(tol) + strokePad;
      const double ox = (static_cast<double>(pt.x) - cx) / (rx + margin);
      const double oy = (static_cast<double>(pt.y) - cy) / (ry + margin);
      if (ox * ox + oy * oy > 1.0) return false;
      if (obj.style.filled) return true;
      const double irx = rx - margin;
      const double iry = ry - margin;
      if (irx > 1.0 && iry > 1.0) {
        const double ix = (static_cast<double>(pt.x) - cx) / irx;
        const double iy = (static_cast<double>(pt.y) - cy) / iry;
        return ix * ix + iy * iy >= 1.0;
      }
      return true;
    }

    case ToolKind::Callout: {
      const RECT r = TextVisualRect(obj);
      if (PointInInflatedRect(pt, r, tol)) return true;
      if (!obj.points.empty()) {
        const POINT center{(r.left + r.right) / 2, (r.top + r.bottom) / 2};
        if (DistancePointToSegment(pt, center, obj.points.front()) <= static_cast<double>(tol) + 6.0) {
          return true;
        }
      }
      return false;
    }

    case ToolKind::Text:
    case ToolKind::StepBadge:
    case ToolKind::Mosaic:
    case ToolKind::GaussianBlur:
    case ToolKind::SolidRedact:
    case ToolKind::Spotlight:
    case ToolKind::Crop:
      return PointInInflatedRect(pt, ObjectVisualBounds(obj), tol);
  }
  return false;
}

// ---------------------------------------------------------------------------
// Fast 3-Pass Separable Box Blur (Gaussian Approximation)
// ---------------------------------------------------------------------------

std::array<int, 3> ComputeBoxRadiiForGaussian(int radius) {
  const double sigma = std::max(0.85, static_cast<double>(radius) * 0.62);
  const double wIdeal = std::sqrt((12.0 * sigma * sigma / 3.0) + 1.0);
  int wl = static_cast<int>(std::floor(wIdeal));
  if (wl % 2 == 0) --wl;
  wl = std::max(3, wl);
  const int wu = wl + 2;
  const double mIdeal =
      (12.0 * sigma * sigma - 3.0 * wl * wl - 12.0 * wl - 9.0) / (-4.0 * wl - 4.0);
  const int m = std::clamp(static_cast<int>(std::lround(mIdeal)), 0, 3);
  std::array<int, 3> radii{};
  for (int i = 0; i < 3; ++i) {
    const int width = (i < m) ? wl : wu;
    radii[static_cast<size_t>(i)] = std::max(1, (width - 1) / 2);
  }
  return radii;
}

void BoxBlurHorizontalRGBA(const uint8_t* src, uint8_t* dst, int w, int h, int r) {
  const int span = r * 2 + 1;
  const int half = span / 2;
  for (int y = 0; y < h; ++y) {
    const uint8_t* rowIn = src + static_cast<size_t>(y) * static_cast<size_t>(w) * 4;
    uint8_t* rowOut = dst + static_cast<size_t>(y) * static_cast<size_t>(w) * 4;
    int sumB = 0, sumG = 0, sumR = 0, sumA = 0;
    for (int k = -r; k <= r; ++k) {
      const int sx = std::clamp(k, 0, w - 1);
      const uint8_t* p = rowIn + static_cast<size_t>(sx) * 4;
      sumB += p[0];
      sumG += p[1];
      sumR += p[2];
      sumA += p[3];
    }
    for (int x = 0; x < w; ++x) {
      uint8_t* out = rowOut + static_cast<size_t>(x) * 4;
      out[0] = static_cast<uint8_t>((sumB + half) / span);
      out[1] = static_cast<uint8_t>((sumG + half) / span);
      out[2] = static_cast<uint8_t>((sumR + half) / span);
      out[3] = static_cast<uint8_t>((sumA + half) / span);

      const int removeX = std::clamp(x - r, 0, w - 1);
      const int addX = std::clamp(x + r + 1, 0, w - 1);
      const uint8_t* pRem = rowIn + static_cast<size_t>(removeX) * 4;
      const uint8_t* pAdd = rowIn + static_cast<size_t>(addX) * 4;
      sumB += static_cast<int>(pAdd[0]) - static_cast<int>(pRem[0]);
      sumG += static_cast<int>(pAdd[1]) - static_cast<int>(pRem[1]);
      sumR += static_cast<int>(pAdd[2]) - static_cast<int>(pRem[2]);
      sumA += static_cast<int>(pAdd[3]) - static_cast<int>(pRem[3]);
    }
  }
}

void BoxBlurVerticalRGBA(const uint8_t* src, uint8_t* dst, int w, int h, int r) {
  const int span = r * 2 + 1;
  const int half = span / 2;
  const size_t stride = static_cast<size_t>(w) * 4;
  for (int x = 0; x < w; ++x) {
    const size_t xOff = static_cast<size_t>(x) * 4;
    int sumB = 0, sumG = 0, sumR = 0, sumA = 0;
    for (int k = -r; k <= r; ++k) {
      const int sy = std::clamp(k, 0, h - 1);
      const uint8_t* p = src + static_cast<size_t>(sy) * stride + xOff;
      sumB += p[0];
      sumG += p[1];
      sumR += p[2];
      sumA += p[3];
    }
    for (int y = 0; y < h; ++y) {
      uint8_t* out = dst + static_cast<size_t>(y) * stride + xOff;
      out[0] = static_cast<uint8_t>((sumB + half) / span);
      out[1] = static_cast<uint8_t>((sumG + half) / span);
      out[2] = static_cast<uint8_t>((sumR + half) / span);
      out[3] = static_cast<uint8_t>((sumA + half) / span);

      const int removeY = std::clamp(y - r, 0, h - 1);
      const int addY = std::clamp(y + r + 1, 0, h - 1);
      const uint8_t* pRem = src + static_cast<size_t>(removeY) * stride + xOff;
      const uint8_t* pAdd = src + static_cast<size_t>(addY) * stride + xOff;
      sumB += static_cast<int>(pAdd[0]) - static_cast<int>(pRem[0]);
      sumG += static_cast<int>(pAdd[1]) - static_cast<int>(pRem[1]);
      sumR += static_cast<int>(pAdd[2]) - static_cast<int>(pRem[2]);
      sumA += static_cast<int>(pAdd[3]) - static_cast<int>(pRem[3]);
    }
  }
}

// ---------------------------------------------------------------------------
// Offline PII Detection Engine
// ---------------------------------------------------------------------------

bool IsAsciiAlpha(wchar_t c) {
  return (c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z');
}

bool IsAsciiDigit(wchar_t c) { return c >= L'0' && c <= L'9'; }

bool IsAsciiAlnum(wchar_t c) { return IsAsciiAlpha(c) || IsAsciiDigit(c); }

bool IsTokenChar(wchar_t c) {
  return IsAsciiAlnum(c) || c == L'_' || c == L'-';
}

bool IsJwtChar(wchar_t c) { return IsTokenChar(c); }

bool IsBearerTokenChar(wchar_t c) {
  return IsAsciiAlnum(c) || c == L'.' || c == L'_' || c == L'~' ||
         c == L'+' || c == L'/' || c == L'-' || c == L'=';
}

bool IsEmailLocalChar(wchar_t c) {
  return IsAsciiAlnum(c) || c == L'.' || c == L'_' || c == L'%' || c == L'+' || c == L'-';
}

bool IsEmailDomainChar(wchar_t c) {
  return IsAsciiAlnum(c) || c == L'.' || c == L'-';
}

bool StartsWithCaseInsensitive(std::wstring_view s, size_t pos, std::wstring_view prefix) {
  if (pos + prefix.size() > s.size()) return false;
  for (size_t i = 0; i < prefix.size(); ++i) {
    if (std::towlower(s[pos + i]) != std::towlower(prefix[i])) return false;
  }
  return true;
}

bool LuhnValid(std::wstring_view digits) {
  if (digits.size() < 13 || digits.size() > 19) return false;
  int sum = 0;
  bool doubleIt = false;
  for (size_t idx = digits.size(); idx > 0; --idx) {
    const wchar_t c = digits[idx - 1];
    if (!IsAsciiDigit(c)) return false;
    int d = static_cast<int>(c - L'0');
    if (doubleIt) {
      d *= 2;
      if (d > 9) d -= 9;
    }
    sum += d;
    doubleIt = !doubleIt;
  }
  return (sum % 10) == 0;
}

struct TextSpan {
  size_t start{};
  size_t end{};
  std::wstring category;
};

bool OverlapsAny(const std::vector<TextSpan>& spans, size_t start, size_t end) {
  for (const auto& s : spans) {
    if (!(end <= s.start || start >= s.end)) return true;
  }
  return false;
}

void AddSpanIfDisjoint(std::vector<TextSpan>& spans, size_t start, size_t end,
                       std::wstring_view category) {
  if (end <= start) return;
  if (OverlapsAny(spans, start, end)) return;
  spans.push_back(TextSpan{start, end, std::wstring(category)});
}

void ScanSecrets(std::wstring_view text, std::vector<TextSpan>& spans) {
  const size_t n = text.size();
  for (size_t i = 0; i < n; ++i) {
    const bool boundaryBefore = (i == 0 || !IsTokenChar(text[i - 1]));

    // 1. Bearer <token>
    if (boundaryBefore && StartsWithCaseInsensitive(text, i, L"bearer")) {
      size_t j = i + 6;
      if (j < n && (text[j] == L' ' || text[j] == L'\t')) {
        while (j < n && (text[j] == L' ' || text[j] == L'\t')) ++j;
        const size_t tokStart = j;
        bool hasAlnum = false;
        while (j < n && IsBearerTokenChar(text[j])) {
          if (IsAsciiAlnum(text[j])) hasAlnum = true;
          ++j;
        }
        if (hasAlnum && j - tokStart >= 12) {
          AddSpanIfDisjoint(spans, i, j, L"secret");
          i = j - 1;
          continue;
        }
      }
    }

    // 2. JWT: eyJ... . ... . ...
    if (boundaryBefore && i + 3 < n && text.substr(i, 3) == L"eyJ") {
      size_t p1 = i;
      while (p1 < n && IsJwtChar(text[p1])) ++p1;
      if (p1 - i >= 9 && p1 < n && text[p1] == L'.') {
        size_t p2 = p1 + 1;
        while (p2 < n && IsJwtChar(text[p2])) ++p2;
        if (p2 - (p1 + 1) >= 6 && p2 < n && text[p2] == L'.') {
          size_t p3 = p2 + 1;
          while (p3 < n && IsJwtChar(text[p3])) ++p3;
          if (p3 - (p2 + 1) >= 6) {
            AddSpanIfDisjoint(spans, i, p3, L"secret");
            i = p3 - 1;
            continue;
          }
        }
      }
    }

    if (!boundaryBefore) continue;

    // 3. sk- (OpenAI / Anthropic / Stripe)
    if (text.substr(i, 3) == L"sk-") {
      size_t j = i + 3;
      while (j < n && IsTokenChar(text[j])) ++j;
      if (j - (i + 3) >= 16) {
        AddSpanIfDisjoint(spans, i, j, L"secret");
        i = j - 1;
        continue;
      }
    }

    // 4. GitHub fine-grained PAT: github_pat_...
    if (text.substr(i, 11) == L"github_pat_") {
      size_t j = i + 11;
      while (j < n && (IsAsciiAlnum(text[j]) || text[j] == L'_')) ++j;
      if (j - (i + 11) >= 20) {
        AddSpanIfDisjoint(spans, i, j, L"secret");
        i = j - 1;
        continue;
      }
    }

    // 5. GitHub classic tokens: ghp_, gho_, ghu_, ghs_, ghr_
    if (i + 4 < n && text[i] == L'g' && text[i + 1] == L'h' &&
        (text[i + 2] == L'p' || text[i + 2] == L'o' || text[i + 2] == L'u' ||
         text[i + 2] == L's' || text[i + 2] == L'r') &&
        text[i + 3] == L'_') {
      size_t j = i + 4;
      while (j < n && IsAsciiAlnum(text[j])) ++j;
      if (j - (i + 4) >= 20) {
        AddSpanIfDisjoint(spans, i, j, L"secret");
        i = j - 1;
        continue;
      }
    }

    // 6. AWS access keys: AKIA / ASIA + 16 uppercase alnum
    if (i + 20 <= n && (text.substr(i, 4) == L"AKIA" || text.substr(i, 4) == L"ASIA")) {
      bool ok = true;
      for (size_t k = 4; k < 20; ++k) {
        const wchar_t c = text[i + k];
        if (!((c >= L'A' && c <= L'Z') || IsAsciiDigit(c))) {
          ok = false;
          break;
        }
      }
      if (ok && (i + 20 == n || !IsTokenChar(text[i + 20]))) {
        AddSpanIfDisjoint(spans, i, i + 20, L"secret");
        i += 19;
        continue;
      }
    }

    // 7. Google API keys: AIza...
    if (text.substr(i, 4) == L"AIza") {
      size_t j = i + 4;
      while (j < n && IsTokenChar(text[j])) ++j;
      if (j - (i + 4) >= 20) {
        AddSpanIfDisjoint(spans, i, j, L"secret");
        i = j - 1;
        continue;
      }
    }

    // 8. Slack tokens: xox[baprs]-...
    if (i + 5 < n && text.substr(i, 3) == L"xox" &&
        (text[i + 3] == L'b' || text[i + 3] == L'a' || text[i + 3] == L'p' ||
         text[i + 3] == L'r' || text[i + 3] == L's') &&
        text[i + 4] == L'-') {
      size_t j = i + 5;
      while (j < n && (IsAsciiAlnum(text[j]) || text[j] == L'-')) ++j;
      if (j - (i + 5) >= 10) {
        AddSpanIfDisjoint(spans, i, j, L"secret");
        i = j - 1;
        continue;
      }
    }
  }
}

void ScanEmails(std::wstring_view text, std::vector<TextSpan>& spans) {
  const size_t n = text.size();
  for (size_t at = 1; at + 3 < n; ++at) {
    if (text[at] != L'@') continue;
    size_t left = at;
    while (left > 0 && IsEmailLocalChar(text[left - 1])) --left;
    while (left < at && text[left] == L'.') ++left;
    size_t right = at + 1;
    while (right < n && IsEmailDomainChar(text[right])) ++right;
    while (right > at + 1 && (text[right - 1] == L'.' || text[right - 1] == L'-')) --right;

    if (left >= at || right <= at + 3) continue;
    const std::wstring_view domain = text.substr(at + 1, right - (at + 1));
    const size_t lastDot = domain.rfind(L'.');
    if (lastDot == std::wstring_view::npos || lastDot == 0) continue;
    const std::wstring_view tld = domain.substr(lastDot + 1);
    if (tld.size() < 2 || tld.size() > 24) continue;
    bool validTld = true;
    for (wchar_t c : tld) {
      if (!IsAsciiAlpha(c)) {
        validTld = false;
        break;
      }
    }
    if (!validTld || domain.find(L"..") != std::wstring_view::npos) continue;
    AddSpanIfDisjoint(spans, left, right, L"email");
  }
}

void ScanCards(std::wstring_view text, std::vector<TextSpan>& spans) {
  const size_t n = text.size();
  for (size_t i = 0; i < n; ++i) {
    if (!IsAsciiDigit(text[i])) continue;
    if (i > 0 && (IsAsciiAlnum(text[i - 1]) || text[i - 1] == L'.')) continue;
    if (text[i] < L'3' || text[i] > L'6') continue;

    std::wstring digits;
    size_t j = i;
    size_t lastDigitPos = i;
    while (j < n && digits.size() < 20) {
      if (IsAsciiDigit(text[j])) {
        digits.push_back(text[j]);
        lastDigitPos = j + 1;
        ++j;
      } else if ((text[j] == L'-' || text[j] == L' ') && j + 1 < n && IsAsciiDigit(text[j + 1])) {
        ++j;
      } else {
        break;
      }
    }
    if (digits.size() >= 13 && digits.size() <= 19 &&
        (lastDigitPos == n || !IsAsciiAlnum(text[lastDigitPos])) &&
        LuhnValid(digits)) {
      AddSpanIfDisjoint(spans, i, lastDigitPos, L"card");
      i = lastDigitPos - 1;
    }
  }
}

void ScanGovernmentIds(std::wstring_view text, std::vector<TextSpan>& spans) {
  const size_t n = text.size();
  for (size_t i = 0; i < n; ++i) {
    if (!IsAsciiDigit(text[i])) continue;
    if (i > 0 && (IsAsciiAlnum(text[i - 1]) || text[i - 1] == L'-')) continue;

    // 1. US SSN: DDD-DD-DDDD
    if (i + 11 <= n &&
        IsAsciiDigit(text[i]) && IsAsciiDigit(text[i + 1]) && IsAsciiDigit(text[i + 2]) &&
        text[i + 3] == L'-' &&
        IsAsciiDigit(text[i + 4]) && IsAsciiDigit(text[i + 5]) &&
        text[i + 6] == L'-' &&
        IsAsciiDigit(text[i + 7]) && IsAsciiDigit(text[i + 8]) &&
        IsAsciiDigit(text[i + 9]) && IsAsciiDigit(text[i + 10]) &&
        (i + 11 == n || (!IsAsciiAlnum(text[i + 11]) && text[i + 11] != L'-'))) {
      const std::wstring_view area = text.substr(i, 3);
      const std::wstring_view grp = text.substr(i + 4, 2);
      const std::wstring_view ser = text.substr(i + 7, 4);
      if (area != L"000" && area != L"666" && area[0] != L'9' && grp != L"00" && ser != L"0000") {
        AddSpanIfDisjoint(spans, i, i + 11, L"id");
        i += 10;
        continue;
      }
    }

    // 2. Chinese 18-digit Resident ID: [1-9]\d{5}(19|20)\d{2}(0[1-9]|1[0-2])(0[1-9]|[12]\d|3[01])\d{3}[\dXx]
    if (i + 18 <= n && text[i] >= L'1' && text[i] <= L'9') {
      bool ok = true;
      for (size_t k = 1; k < 17; ++k) {
        if (!IsAsciiDigit(text[i + k])) {
          ok = false;
          break;
        }
      }
      const wchar_t last = text[i + 17];
      if (ok && (IsAsciiDigit(last) || last == L'X' || last == L'x') &&
          (i + 18 == n || !IsAsciiAlnum(text[i + 18]))) {
        const int year = (text[i + 6] - L'0') * 1000 + (text[i + 7] - L'0') * 100 +
                         (text[i + 8] - L'0') * 10 + (text[i + 9] - L'0');
        const int month = (text[i + 10] - L'0') * 10 + (text[i + 11] - L'0');
        const int day = (text[i + 12] - L'0') * 10 + (text[i + 13] - L'0');
        if (year >= 1900 && year <= 2099 && month >= 1 && month <= 12 && day >= 1 && day <= 31) {
          AddSpanIfDisjoint(spans, i, i + 18, L"id");
          i += 17;
          continue;
        }
      }
    }
  }
}

void ScanIpv4(std::wstring_view text, std::vector<TextSpan>& spans) {
  const size_t n = text.size();
  for (size_t i = 0; i < n; ++i) {
    if (!IsAsciiDigit(text[i])) continue;
    if (i > 0 && (IsAsciiDigit(text[i - 1]) || text[i - 1] == L'.')) continue;
    size_t p = i;
    bool ok = true;
    for (int oct = 0; oct < 4; ++oct) {
      if (oct > 0) {
        if (p >= n || text[p] != L'.') {
          ok = false;
          break;
        }
        ++p;
      }
      const size_t dStart = p;
      int val = 0;
      while (p < n && IsAsciiDigit(text[p]) && (p - dStart) < 4) {
        val = val * 10 + (text[p] - L'0');
        ++p;
      }
      const size_t len = p - dStart;
      if (len == 0 || len > 3 || val > 255 || (len > 1 && text[dStart] == L'0')) {
        ok = false;
        break;
      }
    }
    if (ok && (p == n || (!IsAsciiDigit(text[p]) && text[p] != L'.'))) {
      AddSpanIfDisjoint(spans, i, p, L"ip");
      i = p - 1;
    }
  }
}

void ScanPhones(std::wstring_view text, std::vector<TextSpan>& spans) {
  const size_t n = text.size();
  for (size_t i = 0; i < n; ++i) {
    const wchar_t ch = text[i];
    if (ch != L'+' && ch != L'(' && !IsAsciiDigit(ch)) continue;
    if (i > 0 && (IsAsciiAlnum(text[i - 1]) || text[i - 1] == L'.')) continue;

    size_t j = i;
    size_t lastEnd = i;
    std::wstring digits;
    bool hasPlus = (ch == L'+');
    bool hasSep = false;
    bool hasParens = false;
    int openParens = 0;
    bool prevSep = false;

    while (j < n && digits.size() < 16) {
      const wchar_t c = text[j];
      if (IsAsciiDigit(c)) {
        digits.push_back(c);
        lastEnd = j + 1;
        prevSep = false;
        ++j;
      } else if (c == L'+' && j == i) {
        ++j;
      } else if (c == L'(' && openParens == 0 && (j == i || prevSep)) {
        ++openParens;
        hasParens = true;
        prevSep = true;
        ++j;
      } else if (c == L')' && openParens == 1 && !digits.empty()) {
        --openParens;
        hasSep = true;
        prevSep = false;
        ++j;
      } else if ((c == L'-' || c == L' ' || c == L'.') && !prevSep && !digits.empty() &&
                 j + 1 < n && (IsAsciiDigit(text[j + 1]) || text[j + 1] == L'(')) {
        hasSep = true;
        prevSep = true;
        ++j;
      } else {
        break;
      }
    }

    if (openParens != 0 || lastEnd <= i) continue;
    if (lastEnd < n && IsAsciiAlnum(text[lastEnd])) continue;

    const bool cnMobile =
        (digits.size() == 11 && digits[0] == L'1' && digits[1] >= L'3' && digits[1] <= L'9') ||
        (digits.size() == 13 && digits[0] == L'8' && digits[1] == L'6' &&
         digits[2] == L'1' && digits[3] >= L'3' && digits[3] <= L'9');
    const bool intlPhone = hasPlus && digits.size() >= 10 && digits.size() <= 15 &&
                           (hasSep || digits.size() >= 11);
    const bool usFormatted =
        !hasPlus && digits.size() == 10 && (hasSep || hasParens);
    const bool us11Formatted =
        !hasPlus && digits.size() == 11 && digits[0] == L'1' && (hasSep || hasParens);

    if (cnMobile || intlPhone || usFormatted || us11Formatted) {
      AddSpanIfDisjoint(spans, i, lastEnd, L"phone");
      i = lastEnd - 1;
    }
  }
}

RECT ComputeMatchBounds(const OcrLine& line, size_t start, size_t end) {
  const RECT lineRect = NormalizeRect(POINT{line.bounds.left, line.bounds.top},
                                      POINT{line.bounds.right, line.bounds.bottom});
  if (!line.words.empty()) {
    bool foundAny = false;
    RECT combined{};
    size_t cursor = 0;
    for (const auto& word : line.words) {
      if (word.text.empty()) continue;
      size_t pos = line.text.find(word.text, cursor);
      if (pos == std::wstring::npos) {
        pos = line.text.find(word.text);
      }
      if (pos == std::wstring::npos) continue;
      const size_t wStart = pos;
      const size_t wEnd = pos + word.text.size();
      cursor = wEnd;

      if (end <= wStart || start >= wEnd) continue;
      const RECT wr = NormalizeRect(POINT{word.bounds.left, word.bounds.top},
                                    POINT{word.bounds.right, word.bounds.bottom});
      const size_t ovStart = std::max(start, wStart);
      const size_t ovEnd = std::min(end, wEnd);
      RECT piece = wr;
      if (ovStart > wStart || ovEnd < wEnd) {
        const double total = static_cast<double>(wEnd - wStart);
        const double wWidth = static_cast<double>(std::max(1, RectWidth(wr)));
        piece.left = wr.left + static_cast<LONG>(std::lround(wWidth * (ovStart - wStart) / total));
        piece.right = wr.left + static_cast<LONG>(std::lround(wWidth * (ovEnd - wStart) / total));
        if (piece.right <= piece.left) piece.right = piece.left + 2;
      }
      if (!foundAny) {
        combined = piece;
        foundAny = true;
      } else {
        combined.left = std::min(combined.left, piece.left);
        combined.top = std::min(combined.top, piece.top);
        combined.right = std::max(combined.right, piece.right);
        combined.bottom = std::max(combined.bottom, piece.bottom);
      }
    }
    if (foundAny) return combined;
  }

  // Fallback: proportional horizontal slice of line.bounds.
  const size_t totalLen = std::max<size_t>(1, line.text.size());
  const double lineW = static_cast<double>(std::max(1, RectWidth(lineRect)));
  RECT slice = lineRect;
  slice.left = lineRect.left + static_cast<LONG>(std::lround(lineW * static_cast<double>(start) / totalLen));
  slice.right = lineRect.left + static_cast<LONG>(std::lround(lineW * static_cast<double>(end) / totalLen));
  if (slice.right - slice.left < 4) {
    slice.right = std::min(lineRect.right, slice.left + 4);
  }
  return slice;
}

// ---------------------------------------------------------------------------
// Vector Rendering Primitives (Image-Space Coordinates)
// ---------------------------------------------------------------------------

void DrawTaperedArrow(Gdiplus::Graphics& g, POINT from, POINT to, const AnnotationStyle& style,
                      bool doubleHeaded) {
  const float x0 = static_cast<float>(from.x);
  const float y0 = static_cast<float>(from.y);
  const float x1 = static_cast<float>(to.x);
  const float y1 = static_cast<float>(to.y);
  const float dx = x1 - x0;
  const float dy = y1 - y0;
  const float len = std::hypot(dx, dy);
  if (len < 2.0f) return;

  const float ux = dx / len;
  const float uy = dy / len;
  const float nx = -uy;
  const float ny = ux;
  const float sw = std::clamp(style.strokeWidth, 1.5f, 32.0f);

  Gdiplus::GraphicsPath path;
  if (!doubleHeaded) {
    const float headLen = std::clamp(len * 0.28f, std::max(12.0f, sw * 3.1f),
                                     std::min(len * 0.65f, std::max(26.0f, sw * 5.2f)));
    const float neckDist = headLen * 0.80f;
    const float wingHalf = headLen * 0.56f;
    const float neckHalf = std::max(1.8f, sw * 0.58f);
    const float tailHalf = std::max(0.8f, sw * 0.22f);

    const float bx = x1 - ux * headLen;
    const float by = y1 - uy * headLen;
    const float kx = x1 - ux * neckDist;
    const float ky = y1 - uy * neckDist;

    std::array<Gdiplus::PointF, 7> pts = {{
        Gdiplus::PointF(x0 + nx * tailHalf, y0 + ny * tailHalf),
        Gdiplus::PointF(kx + nx * neckHalf, ky + ny * neckHalf),
        Gdiplus::PointF(bx + nx * wingHalf, by + ny * wingHalf),
        Gdiplus::PointF(x1, y1),
        Gdiplus::PointF(bx - nx * wingHalf, by - ny * wingHalf),
        Gdiplus::PointF(kx - nx * neckHalf, ky - ny * neckHalf),
        Gdiplus::PointF(x0 - nx * tailHalf, y0 - ny * tailHalf),
    }};
    path.AddPolygon(pts.data(), static_cast<INT>(pts.size()));
  } else {
    const float headLen = std::clamp(len * 0.24f, std::max(10.0f, sw * 2.8f),
                                     std::min(len * 0.42f, std::max(24.0f, sw * 4.5f)));
    const float neckDist = headLen * 0.80f;
    const float wingHalf = headLen * 0.54f;
    const float neckHalf = std::max(1.8f, sw * 0.52f);

    const float b0x = x0 + ux * headLen;
    const float b0y = y0 + uy * headLen;
    const float k0x = x0 + ux * neckDist;
    const float k0y = y0 + uy * neckDist;
    const float b1x = x1 - ux * headLen;
    const float b1y = y1 - uy * headLen;
    const float k1x = x1 - ux * neckDist;
    const float k1y = y1 - uy * neckDist;

    std::array<Gdiplus::PointF, 10> pts = {{
        Gdiplus::PointF(x0, y0),
        Gdiplus::PointF(b0x + nx * wingHalf, b0y + ny * wingHalf),
        Gdiplus::PointF(k0x + nx * neckHalf, k0y + ny * neckHalf),
        Gdiplus::PointF(k1x + nx * neckHalf, k1y + ny * neckHalf),
        Gdiplus::PointF(b1x + nx * wingHalf, b1y + ny * wingHalf),
        Gdiplus::PointF(x1, y1),
        Gdiplus::PointF(b1x - nx * wingHalf, b1y - ny * wingHalf),
        Gdiplus::PointF(k1x - nx * neckHalf, k1y - ny * neckHalf),
        Gdiplus::PointF(k0x - nx * neckHalf, k0y - ny * neckHalf),
        Gdiplus::PointF(b0x - nx * wingHalf, b0y - ny * wingHalf),
    }};
    path.AddPolygon(pts.data(), static_cast<INT>(pts.size()));
  }

  // Soft drop shadow behind arrow for visual separation over any screenshot.
  if (style.opacity >= 96) {
    Gdiplus::Matrix shadowMat;
    shadowMat.Translate(0.0f, 2.0f);
    std::unique_ptr<Gdiplus::GraphicsPath> shadowPath(path.Clone());
    shadowPath->Transform(&shadowMat);
    Gdiplus::SolidBrush shadowBrush(
        Gdiplus::Color(static_cast<BYTE>(std::min<int>(76, style.opacity / 3)), 0, 0, 0));
    g.FillPath(&shadowBrush, shadowPath.get());
  }

  Gdiplus::SolidBrush fill(ToGdipColor(style.color, style.opacity));
  g.FillPath(&fill, &path);
}

void DrawSmoothStroke(Gdiplus::Graphics& g, const std::vector<POINT>& points,
                      const Gdiplus::Pen& pen, Gdiplus::Color dotColor, float dotWidth) {
  if (points.empty()) return;
  if (points.size() == 1) {
    const float r = std::max(1.5f, dotWidth * 0.5f);
    Gdiplus::SolidBrush b(dotColor);
    g.FillEllipse(&b, static_cast<float>(points[0].x) - r, static_cast<float>(points[0].y) - r,
                  r * 2.0f, r * 2.0f);
    return;
  }
  std::vector<Gdiplus::PointF> pts;
  pts.reserve(points.size());
  for (const POINT& pt : points) {
    pts.emplace_back(static_cast<float>(pt.x), static_cast<float>(pt.y));
  }
  if (pts.size() == 2) {
    g.DrawLine(&pen, pts[0], pts[1]);
  } else {
    g.DrawCurve(&pen, pts.data(), static_cast<INT>(pts.size()), 0.5f);
  }
}

void DrawTextOrCallout(Gdiplus::Graphics& g, const AnnotationObject& obj) {
  const RECT r = TextVisualRect(obj);
  const Gdiplus::RectF box(static_cast<float>(r.left), static_cast<float>(r.top),
                           static_cast<float>(std::max(12, RectWidth(r))),
                           static_cast<float>(std::max(12, RectHeight(r))));
  const bool isCallout =
      (obj.kind == ToolKind::Callout) || (obj.style.textBackdrop == TextBackdropStyle::CalloutBubble);
  const float fontSize = std::clamp(obj.style.fontSize, 10.0f, 120.0f);
  const Gdiplus::FontStyle fStyle = obj.style.bold ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular;
  Gdiplus::Font font(UiFontFamily(), fontSize, fStyle, Gdiplus::UnitPixel);
  Gdiplus::StringFormat fmt;
  fmt.SetAlignment(Gdiplus::StringAlignmentNear);
  fmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);
  fmt.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);

  const Gdiplus::Color primaryColor = ToGdipColor(obj.style.color, obj.style.opacity);
  Gdiplus::Color textColor = primaryColor;

  if (isCallout) {
    const Gdiplus::Color bubbleFill =
        obj.style.filled ? ToGdipColor(obj.style.fillColor, obj.style.opacity)
                         : (RelativeLuminance(primaryColor) > 0.45
                                ? Gdiplus::Color(static_cast<BYTE>(std::min<int>(236, obj.style.opacity)), 18, 22, 34)
                                : Gdiplus::Color(static_cast<BYTE>(std::min<int>(242, obj.style.opacity)), 250, 252, 255));
    const double contrast = ContrastRatio(textColor, bubbleFill);
    if (contrast < 3.5) textColor = ContrastingInk(bubbleFill, obj.style.opacity);

    // Optional callout pointer tail
    if (!obj.points.empty()) {
      const float cx = box.X + box.Width * 0.5f;
      const float cy = box.Y + box.Height * 0.5f;
      const float tx = static_cast<float>(obj.points.front().x);
      const float ty = static_cast<float>(obj.points.front().y);
      const float dx = tx - cx;
      const float dy = ty - cy;
      const float len = std::hypot(dx, dy);
      if (len > 4.0f) {
        const float nx = -dy / len;
        const float ny = dx / len;
        const float halfBase = std::clamp(std::min(box.Width, box.Height) * 0.22f, 7.0f, 16.0f);
        std::array<Gdiplus::PointF, 3> tail = {{
            Gdiplus::PointF(cx + nx * halfBase, cy + ny * halfBase),
            Gdiplus::PointF(tx, ty),
            Gdiplus::PointF(cx - nx * halfBase, cy - ny * halfBase),
        }};
        Gdiplus::SolidBrush tailFill(bubbleFill);
        g.FillPolygon(&tailFill, tail.data(), 3);
        Gdiplus::Pen tailBorder(primaryColor, std::max(1.5f, obj.style.strokeWidth * 0.55f));
        g.DrawLine(&tailBorder, tail[0], tail[1]);
        g.DrawLine(&tailBorder, tail[2], tail[1]);
      }
    }

    auto bubblePath = CreateRoundedRectPath(box, 10.0f);
    Gdiplus::SolidBrush fillBrush(bubbleFill);
    g.FillPath(&fillBrush, bubblePath.get());
    Gdiplus::Pen borderPen(primaryColor, std::max(1.5f, obj.style.strokeWidth * 0.55f));
    g.DrawPath(&borderPen, bubblePath.get());
  } else if (obj.style.textBackdrop == TextBackdropStyle::Pill) {
    const Gdiplus::Color pillFill =
        obj.style.filled ? ToGdipColor(obj.style.fillColor, obj.style.opacity)
                         : (RelativeLuminance(primaryColor) > 0.45
                                ? Gdiplus::Color(static_cast<BYTE>(std::min<int>(218, obj.style.opacity)), 14, 18, 28)
                                : Gdiplus::Color(static_cast<BYTE>(std::min<int>(228, obj.style.opacity)), 250, 252, 255));
    if (ContrastRatio(textColor, pillFill) < 3.5) {
      textColor = ContrastingInk(pillFill, obj.style.opacity);
    }
    auto pillPath = CreateRoundedRectPath(box, std::min(10.0f, box.Height * 0.45f));
    Gdiplus::SolidBrush fillBrush(pillFill);
    g.FillPath(&fillBrush, pillPath.get());
    Gdiplus::Pen borderPen(Gdiplus::Color(110, primaryColor.GetR(), primaryColor.GetG(), primaryColor.GetB()), 1.0f);
    g.DrawPath(&borderPen, pillPath.get());
  }

  const Gdiplus::RectF textRect(box.X + 8.0f, box.Y + 2.0f,
                                std::max(4.0f, box.Width - 16.0f),
                                std::max(4.0f, box.Height - 4.0f));
  if (!obj.text.empty()) {
    if (!isCallout && obj.style.textBackdrop == TextBackdropStyle::Halo) {
      const Gdiplus::Color haloColor =
          RelativeLuminance(textColor) > 0.40
              ? Gdiplus::Color(static_cast<BYTE>(std::min<int>(190, obj.style.opacity)), 10, 14, 22)
              : Gdiplus::Color(static_cast<BYTE>(std::min<int>(210, obj.style.opacity)), 255, 255, 255);
      Gdiplus::SolidBrush haloBrush(haloColor);
      constexpr float kOffsets[8][2] = {
          {-1.5f, 0.0f}, {1.5f, 0.0f}, {0.0f, -1.5f}, {0.0f, 1.5f},
          {-1.1f, -1.1f}, {1.1f, -1.1f}, {-1.1f, 1.1f}, {1.1f, 1.1f},
      };
      for (const auto& off : kOffsets) {
        Gdiplus::RectF shifted = textRect;
        shifted.X += off[0];
        shifted.Y += off[1];
        g.DrawString(obj.text.c_str(), static_cast<INT>(obj.text.size()), &font, shifted, &fmt,
                     &haloBrush);
      }
    }
    Gdiplus::SolidBrush textBrush(textColor);
    g.DrawString(obj.text.c_str(), static_cast<INT>(obj.text.size()), &font, textRect, &fmt,
                 &textBrush);
  }
}

void DrawStepBadge(Gdiplus::Graphics& g, const AnnotationObject& obj) {
  const RECT r = StepBadgeVisualRect(obj);
  const Gdiplus::RectF rect(static_cast<float>(r.left), static_cast<float>(r.top),
                            static_cast<float>(std::max(16, RectWidth(r))),
                            static_cast<float>(std::max(16, RectHeight(r))));
  const std::wstring label = FormatStepLabel(obj.stepNumber, obj.style.stepStyle);
  const bool isCircle = std::abs(rect.Width - rect.Height) < 2.0f;

  // Soft shadow
  Gdiplus::RectF shadowRect = rect;
  shadowRect.Y += 2.0f;
  Gdiplus::SolidBrush shadowBrush(
      Gdiplus::Color(static_cast<BYTE>(std::min<int>(84, obj.style.opacity / 3)), 0, 0, 0));
  if (isCircle) {
    g.FillEllipse(&shadowBrush, shadowRect);
  } else {
    auto sp = CreateRoundedRectPath(shadowRect, shadowRect.Height * 0.5f);
    g.FillPath(&shadowBrush, sp.get());
  }

  const Gdiplus::Color fillColor = ToGdipColor(obj.style.color, obj.style.opacity);
  Gdiplus::SolidBrush fillBrush(fillColor);
  Gdiplus::Pen rimPen(Gdiplus::Color(obj.style.opacity, 255, 255, 255), 2.0f);
  if (isCircle) {
    g.FillEllipse(&fillBrush, rect);
    g.DrawEllipse(&rimPen, rect);
  } else {
    auto p = CreateRoundedRectPath(rect, rect.Height * 0.5f);
    g.FillPath(&fillBrush, p.get());
    g.DrawPath(&rimPen, p.get());
  }

  const float fontPx = std::clamp(rect.Height * (label.size() > 2 ? 0.44f : 0.54f), 10.0f, 64.0f);
  Gdiplus::Font font(UiFontFamily(), fontPx, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
  Gdiplus::StringFormat fmt;
  fmt.SetAlignment(Gdiplus::StringAlignmentCenter);
  fmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);
  fmt.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
  Gdiplus::SolidBrush glyphBrush(ContrastingInk(fillColor, obj.style.opacity));
  Gdiplus::RectF textBox = rect;
  textBox.Y += 0.5f;
  g.DrawString(label.c_str(), static_cast<INT>(label.size()), &font, textBox, &fmt, &glyphBrush);
}

void DrawCropOverlay(Gdiplus::Graphics& g, const AnnotationObject& obj, int imgW, int imgH) {
  const RECT r = ClampRectToImage(obj.bounds, imgW, imgH);
  if (!IsUsefulRect(r)) return;
  const Gdiplus::RectF cropF(static_cast<float>(r.left), static_cast<float>(r.top),
                             static_cast<float>(RectWidth(r)), static_cast<float>(RectHeight(r)));
  Gdiplus::GraphicsPath dimPath(Gdiplus::FillModeAlternate);
  dimPath.AddRectangle(Gdiplus::RectF(0.0f, 0.0f, static_cast<float>(imgW), static_cast<float>(imgH)));
  dimPath.AddRectangle(cropF);
  Gdiplus::SolidBrush dimBrush(Gdiplus::Color(115, 0, 0, 0));
  g.FillPath(&dimBrush, &dimPath);

  Gdiplus::Pen borderPen(Gdiplus::Color(235, 255, 255, 255), 1.5f);
  g.DrawRectangle(&borderPen, cropF);

  const float arm = std::clamp(std::min(cropF.Width, cropF.Height) * 0.14f, 8.0f, 22.0f);
  Gdiplus::Pen cornerPen(Gdiplus::Color(255, 116, 220, 255), 3.0f);
  cornerPen.SetStartCap(Gdiplus::LineCapRound);
  cornerPen.SetEndCap(Gdiplus::LineCapRound);
  // TL
  g.DrawLine(&cornerPen, cropF.X, cropF.Y, cropF.X + arm, cropF.Y);
  g.DrawLine(&cornerPen, cropF.X, cropF.Y, cropF.X, cropF.Y + arm);
  // TR
  g.DrawLine(&cornerPen, cropF.GetRight(), cropF.Y, cropF.GetRight() - arm, cropF.Y);
  g.DrawLine(&cornerPen, cropF.GetRight(), cropF.Y, cropF.GetRight(), cropF.Y + arm);
  // BL
  g.DrawLine(&cornerPen, cropF.X, cropF.GetBottom(), cropF.X + arm, cropF.GetBottom());
  g.DrawLine(&cornerPen, cropF.X, cropF.GetBottom(), cropF.X, cropF.GetBottom() - arm);
  // BR
  g.DrawLine(&cornerPen, cropF.GetRight(), cropF.GetBottom(), cropF.GetRight() - arm, cropF.GetBottom());
  g.DrawLine(&cornerPen, cropF.GetRight(), cropF.GetBottom(), cropF.GetRight(), cropF.GetBottom() - arm);
}

void DrawSelectionHandlesOverlay(Gdiplus::Graphics& g, const AnnotationObject& obj, float invScale) {
  const RECT r = ObjectVisualBounds(obj);
  const float hs = std::clamp(4.0f * invScale, 3.0f, 10.0f);
  const float penW = std::clamp(1.25f * invScale, 1.0f, 3.0f);
  const auto& theme = CurrentTheme();

  Gdiplus::Pen framePen(theme.selectionBorder, penW);
  framePen.SetDashStyle(Gdiplus::DashStyleDash);
  const Gdiplus::RectF box(static_cast<float>(r.left), static_cast<float>(r.top),
                           static_cast<float>(std::max(1, RectWidth(r))),
                           static_cast<float>(std::max(1, RectHeight(r))));
  g.DrawRectangle(&framePen, box);

  Gdiplus::SolidBrush fill(theme.selectionHandle);
  Gdiplus::Pen border(theme.selectionBorder, penW);
  const float mx = (box.X + box.GetRight()) * 0.5f;
  const float my = (box.Y + box.GetBottom()) * 0.5f;
  const std::array<Gdiplus::PointF, 8> handles = {{
      {box.X, box.Y},
      {mx, box.Y},
      {box.GetRight(), box.Y},
      {box.GetRight(), my},
      {box.GetRight(), box.GetBottom()},
      {mx, box.GetBottom()},
      {box.X, box.GetBottom()},
      {box.X, my},
  }};
  for (const auto& h : handles) {
    Gdiplus::RectF hr(h.X - hs, h.Y - hs, hs * 2.0f, hs * 2.0f);
    g.FillRectangle(&fill, hr);
    g.DrawRectangle(&border, hr);
  }

  if (obj.kind == ToolKind::Line || obj.kind == ToolKind::Arrow || obj.kind == ToolKind::DoubleArrow) {
    const auto [a, b] = ResolveEndpoints(obj);
    const float er = hs * 1.15f;
    for (const POINT& ep : {a, b}) {
      Gdiplus::RectF hr(static_cast<float>(ep.x) - er, static_cast<float>(ep.y) - er,
                        er * 2.0f, er * 2.0f);
      g.FillEllipse(&fill, hr);
      g.DrawEllipse(&border, hr);
    }
  }
}

void DrawVectorObjects(Gdiplus::Graphics& g, const std::vector<AnnotationObject>& objects,
                       Gdiplus::Bitmap* originalBaseBitmap, int imgW, int imgH,
                       bool isFlatten) {
  g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
  g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);

  // Spotlight dim layer: dims everything outside the union of all visible Spotlight rects.
  std::vector<RECT> spotlights;
  BYTE spotlightAlpha = 156;
  for (const auto& obj : objects) {
    if (!obj.visible || obj.kind != ToolKind::Spotlight) continue;
    const RECT sr = ClampRectToImage(obj.bounds, imgW, imgH);
    if (IsUsefulRect(sr)) {
      spotlights.push_back(sr);
      spotlightAlpha = static_cast<BYTE>(
          std::clamp<int>(static_cast<int>(obj.style.opacity) * 156 / 255, 64, 224));
    }
  }
  if (!spotlights.empty()) {
    Gdiplus::GraphicsPath veilPath(Gdiplus::FillModeAlternate);
    veilPath.AddRectangle(Gdiplus::RectF(0.0f, 0.0f, static_cast<float>(imgW), static_cast<float>(imgH)));
    for (const RECT& sr : spotlights) {
      veilPath.AddRectangle(Gdiplus::RectF(static_cast<float>(sr.left), static_cast<float>(sr.top),
                                           static_cast<float>(RectWidth(sr)),
                                           static_cast<float>(RectHeight(sr))));
    }
    Gdiplus::SolidBrush veilBrush(Gdiplus::Color(spotlightAlpha, 8, 12, 22));
    g.FillPath(&veilBrush, &veilPath);
    Gdiplus::Pen rimPen(Gdiplus::Color(150, 255, 255, 255), 1.25f);
    for (const RECT& sr : spotlights) {
      // Draw crisp rim 1px outside so pixels strictly inside spotlight rect remain untouched.
      g.DrawRectangle(&rimPen, static_cast<float>(sr.left) - 0.75f, static_cast<float>(sr.top) - 0.75f,
                      static_cast<float>(RectWidth(sr)) + 1.5f, static_cast<float>(RectHeight(sr)) + 1.5f);
    }
  }

  // Vector objects in z-order.
  for (const auto& obj : objects) {
    if (!obj.visible) continue;
    switch (obj.kind) {
      case ToolKind::Select:
      case ToolKind::Mosaic:
      case ToolKind::GaussianBlur:
      case ToolKind::Spotlight:
        break;

      case ToolKind::SolidRedact: {
        const RECT r = ClampRectToImage(obj.bounds, imgW, imgH);
        if (IsUsefulRect(r)) {
          Gdiplus::SolidBrush b(ToGdipColor(obj.style.color, obj.style.opacity));
          g.FillRectangle(&b, static_cast<float>(r.left), static_cast<float>(r.top),
                          static_cast<float>(RectWidth(r)), static_cast<float>(RectHeight(r)));
        }
        break;
      }

      case ToolKind::Pen: {
        const Gdiplus::Color col = ToGdipColor(obj.style.color, obj.style.opacity);
        const float sw = std::clamp(obj.style.strokeWidth, 1.0f, 48.0f);
        Gdiplus::Pen pen(col, sw);
        pen.SetStartCap(Gdiplus::LineCapRound);
        pen.SetEndCap(Gdiplus::LineCapRound);
        pen.SetLineJoin(Gdiplus::LineJoinRound);
        DrawSmoothStroke(g, obj.points, pen, col, sw);
        break;
      }

      case ToolKind::Highlighter: {
        const BYTE alpha = (obj.style.opacity == 255) ? 108 : obj.style.opacity;
        const Gdiplus::Color col = ToGdipColor(obj.style.color, alpha);
        const float sw = std::clamp(
            obj.style.strokeWidth < 10.0f ? obj.style.strokeWidth * 3.0f : obj.style.strokeWidth,
            6.0f, 72.0f);
        Gdiplus::Pen pen(col, sw);
        pen.SetStartCap(Gdiplus::LineCapRound);
        pen.SetEndCap(Gdiplus::LineCapRound);
        pen.SetLineJoin(Gdiplus::LineJoinRound);
        DrawSmoothStroke(g, obj.points, pen, col, sw);
        break;
      }

      case ToolKind::Line: {
        const auto [a, b] = ResolveEndpoints(obj);
        const float sw = std::clamp(obj.style.strokeWidth, 1.0f, 48.0f);
        Gdiplus::Pen pen(ToGdipColor(obj.style.color, obj.style.opacity), sw);
        pen.SetStartCap(Gdiplus::LineCapRound);
        pen.SetEndCap(Gdiplus::LineCapRound);
        g.DrawLine(&pen, static_cast<float>(a.x), static_cast<float>(a.y),
                   static_cast<float>(b.x), static_cast<float>(b.y));
        break;
      }

      case ToolKind::Arrow: {
        const auto [a, b] = ResolveEndpoints(obj);
        DrawTaperedArrow(g, a, b, obj.style, false);
        break;
      }

      case ToolKind::DoubleArrow: {
        const auto [a, b] = ResolveEndpoints(obj);
        DrawTaperedArrow(g, a, b, obj.style, true);
        break;
      }

      case ToolKind::Rect: {
        const RECT r = ObjectVisualBounds(obj);
        const Gdiplus::RectF rf(static_cast<float>(r.left), static_cast<float>(r.top),
                                static_cast<float>(RectWidth(r)), static_cast<float>(RectHeight(r)));
        if (rf.Width > 0.0f && rf.Height > 0.0f) {
          if (obj.style.filled) {
            Gdiplus::SolidBrush fill(ToGdipColor(obj.style.fillColor, obj.style.opacity));
            g.FillRectangle(&fill, rf);
          }
          if (obj.style.strokeWidth > 0.0f) {
            Gdiplus::Pen pen(ToGdipColor(obj.style.color, obj.style.opacity),
                             std::clamp(obj.style.strokeWidth, 1.0f, 48.0f));
            pen.SetLineJoin(Gdiplus::LineJoinMiter);
            g.DrawRectangle(&pen, rf);
          }
        }
        break;
      }

      case ToolKind::RoundRect: {
        const RECT r = ObjectVisualBounds(obj);
        const Gdiplus::RectF rf(static_cast<float>(r.left), static_cast<float>(r.top),
                                static_cast<float>(RectWidth(r)), static_cast<float>(RectHeight(r)));
        if (rf.Width > 0.0f && rf.Height > 0.0f) {
          const float radius = std::clamp(std::min(rf.Width, rf.Height) * 0.16f, 4.0f, 20.0f);
          auto path = CreateRoundedRectPath(rf, radius);
          if (obj.style.filled) {
            Gdiplus::SolidBrush fill(ToGdipColor(obj.style.fillColor, obj.style.opacity));
            g.FillPath(&fill, path.get());
          }
          if (obj.style.strokeWidth > 0.0f) {
            Gdiplus::Pen pen(ToGdipColor(obj.style.color, obj.style.opacity),
                             std::clamp(obj.style.strokeWidth, 1.0f, 48.0f));
            g.DrawPath(&pen, path.get());
          }
        }
        break;
      }

      case ToolKind::Ellipse: {
        const RECT r = ObjectVisualBounds(obj);
        const Gdiplus::RectF rf(static_cast<float>(r.left), static_cast<float>(r.top),
                                static_cast<float>(RectWidth(r)), static_cast<float>(RectHeight(r)));
        if (rf.Width > 0.0f && rf.Height > 0.0f) {
          if (obj.style.filled) {
            Gdiplus::SolidBrush fill(ToGdipColor(obj.style.fillColor, obj.style.opacity));
            g.FillEllipse(&fill, rf);
          }
          if (obj.style.strokeWidth > 0.0f) {
            Gdiplus::Pen pen(ToGdipColor(obj.style.color, obj.style.opacity),
                             std::clamp(obj.style.strokeWidth, 1.0f, 48.0f));
            g.DrawEllipse(&pen, rf);
          }
        }
        break;
      }

      case ToolKind::Text:
      case ToolKind::Callout:
        DrawTextOrCallout(g, obj);
        break;

      case ToolKind::StepBadge:
        DrawStepBadge(g, obj);
        break;

      case ToolKind::Eraser: {
        // Non-destructively restores base screenshot pixels along the eraser stroke/bounds.
        if (originalBaseBitmap) {
          Gdiplus::TextureBrush tex(originalBaseBitmap);
          const float sw = std::clamp(obj.style.strokeWidth < 8.0f ? obj.style.strokeWidth * 3.0f
                                                                   : obj.style.strokeWidth,
                                      8.0f, 72.0f);
          if (!obj.points.empty()) {
            Gdiplus::Pen erasePen(&tex, sw);
            erasePen.SetStartCap(Gdiplus::LineCapRound);
            erasePen.SetEndCap(Gdiplus::LineCapRound);
            erasePen.SetLineJoin(Gdiplus::LineJoinRound);
            if (obj.points.size() == 1) {
              const float r = sw * 0.5f;
              g.FillEllipse(&tex, static_cast<float>(obj.points[0].x) - r,
                            static_cast<float>(obj.points[0].y) - r, sw, sw);
            } else {
              std::vector<Gdiplus::PointF> pts;
              pts.reserve(obj.points.size());
              for (const POINT& p : obj.points) {
                pts.emplace_back(static_cast<float>(p.x), static_cast<float>(p.y));
              }
              if (pts.size() == 2) {
                g.DrawLine(&erasePen, pts[0], pts[1]);
              } else {
                g.DrawCurve(&erasePen, pts.data(), static_cast<INT>(pts.size()), 0.5f);
              }
            }
          } else {
            const RECT r = ClampRectToImage(obj.bounds, imgW, imgH);
            if (IsUsefulRect(r)) {
              g.FillRectangle(&tex, static_cast<float>(r.left), static_cast<float>(r.top),
                              static_cast<float>(RectWidth(r)), static_cast<float>(RectHeight(r)));
            }
          }
        }
        break;
      }

      case ToolKind::Crop:
        if (!isFlatten) {
          DrawCropOverlay(g, obj, imgW, imgH);
        }
        break;
    }
  }
}

bool HasPixelPrivacyLayers(const std::vector<AnnotationObject>& objects) {
  for (const auto& obj : objects) {
    if (obj.visible && (obj.kind == ToolKind::Mosaic || obj.kind == ToolKind::GaussianBlur)) {
      return true;
    }
  }
  return false;
}

void ApplyPixelPrivacyLayers(Image& target, const std::vector<AnnotationObject>& objects) {
  for (const auto& obj : objects) {
    if (!obj.visible) continue;
    if (obj.kind == ToolKind::Mosaic) {
      ApplyMosaicBlur(target, obj.bounds, obj.style.privacyStrength);
    } else if (obj.kind == ToolKind::GaussianBlur) {
      ApplyFastGaussianBlur(target, obj.bounds, obj.style.privacyStrength);
    }
  }
}

}  // namespace

// ---------------------------------------------------------------------------
// Public Free Functions
// ---------------------------------------------------------------------------

std::vector<PiiMatch> DetectPiiRegions(const std::vector<OcrLine>& ocrLines) {
  std::vector<PiiMatch> results;
  for (const auto& line : ocrLines) {
    if (line.text.empty()) continue;
    std::vector<TextSpan> spans;
    ScanSecrets(line.text, spans);
    ScanEmails(line.text, spans);
    ScanCards(line.text, spans);
    ScanGovernmentIds(line.text, spans);
    ScanIpv4(line.text, spans);
    ScanPhones(line.text, spans);

    std::sort(spans.begin(), spans.end(), [](const TextSpan& a, const TextSpan& b) {
      return a.start < b.start;
    });

    for (const auto& span : spans) {
      PiiMatch match;
      match.bounds = ComputeMatchBounds(line, span.start, span.end);
      match.category = span.category;
      const size_t previewLen = std::min<size_t>(36, span.end - span.start);
      match.preview = line.text.substr(span.start, previewLen);
      results.push_back(std::move(match));
    }
  }
  return results;
}

void ApplyFastGaussianBlur(Image& image, const RECT& rect, int radius) {
  if (image.empty() || radius <= 0) return;
  const RECT r = ClampRectToImage(rect, image.width, image.height);
  const int roiW = RectWidth(r);
  const int roiH = RectHeight(r);
  if (roiW <= 1 && roiH <= 1) return;

  const int clampedRadius = std::clamp(radius, 1, 100);
  const std::array<int, 3> boxRadii = ComputeBoxRadiiForGaussian(clampedRadius);

  const size_t roiBytes = static_cast<size_t>(roiW) * static_cast<size_t>(roiH) * 4;
  std::vector<uint8_t> bufA(roiBytes);
  std::vector<uint8_t> bufB(roiBytes);

  for (int y = 0; y < roiH; ++y) {
    std::memcpy(bufA.data() + static_cast<size_t>(y) * static_cast<size_t>(roiW) * 4,
                image.row(r.top + y) + static_cast<size_t>(r.left) * 4,
                static_cast<size_t>(roiW) * 4);
  }

  for (int pass = 0; pass < 3; ++pass) {
    const int br = boxRadii[static_cast<size_t>(pass)];
    BoxBlurHorizontalRGBA(bufA.data(), bufB.data(), roiW, roiH, br);
    BoxBlurVerticalRGBA(bufB.data(), bufA.data(), roiW, roiH, br);
  }

  for (int y = 0; y < roiH; ++y) {
    std::memcpy(image.row(r.top + y) + static_cast<size_t>(r.left) * 4,
                bufA.data() + static_cast<size_t>(y) * static_cast<size_t>(roiW) * 4,
                static_cast<size_t>(roiW) * 4);
  }
}

void ApplyMosaicBlur(Image& image, const RECT& rect, int blockSize) {
  if (image.empty()) return;
  const RECT r = ClampRectToImage(rect, image.width, image.height);
  if (RectWidth(r) <= 0 || RectHeight(r) <= 0) return;

  const int bs = std::clamp(blockSize, 2, 128);
  for (int top = r.top; top < r.bottom; top += bs) {
    const int bottom = std::min<int>(r.bottom, top + bs);
    for (int left = r.left; left < r.right; left += bs) {
      const int right = std::min<int>(r.right, left + bs);
      uint64_t sumB = 0, sumG = 0, sumR = 0, sumA = 0, count = 0;
      for (int y = top; y < bottom; ++y) {
        const uint8_t* row = image.row(y);
        for (int x = left; x < right; ++x) {
          const uint8_t* px = row + static_cast<size_t>(x) * 4;
          sumB += px[0];
          sumG += px[1];
          sumR += px[2];
          sumA += px[3];
          ++count;
        }
      }
      if (count == 0) continue;
      const uint8_t avgB = static_cast<uint8_t>((sumB + count / 2) / count);
      const uint8_t avgG = static_cast<uint8_t>((sumG + count / 2) / count);
      const uint8_t avgR = static_cast<uint8_t>((sumR + count / 2) / count);
      const uint8_t avgA = static_cast<uint8_t>((sumA + count / 2) / count);
      for (int y = top; y < bottom; ++y) {
        uint8_t* row = image.row(y);
        for (int x = left; x < right; ++x) {
          uint8_t* px = row + static_cast<size_t>(x) * 4;
          px[0] = avgB;
          px[1] = avgG;
          px[2] = avgR;
          px[3] = avgA;
        }
      }
    }
  }
}

Image FlipImageHorizontal(const Image& source) {
  if (source.empty()) return {};
  Image result{source.width, source.height, {}};
  result.pixels.resize(source.pixels.size());
  for (int y = 0; y < source.height; ++y) {
    const uint8_t* srcRow = source.row(y);
    uint8_t* dstRow = result.row(y);
    for (int x = 0; x < source.width; ++x) {
      std::memcpy(dstRow + static_cast<size_t>(source.width - 1 - x) * 4,
                  srcRow + static_cast<size_t>(x) * 4, 4);
    }
  }
  return result;
}

Image FlipImageVertical(const Image& source) {
  if (source.empty()) return {};
  Image result{source.width, source.height, {}};
  result.pixels.resize(source.pixels.size());
  const size_t rowBytes = static_cast<size_t>(source.width) * 4;
  for (int y = 0; y < source.height; ++y) {
    std::memcpy(result.row(source.height - 1 - y), source.row(y), rowBytes);
  }
  return result;
}

// ---------------------------------------------------------------------------
// AnnotationDocument Pimpl Implementation
// ---------------------------------------------------------------------------

struct AnnotationDocument::Impl {
  struct Snapshot {
    std::vector<AnnotationObject> objects;
    uint64_t selectedId{0};
    int nextStepNumber{1};
  };

  std::vector<AnnotationObject> objects;
  uint64_t nextId{1};
  uint64_t selectedId{0};
  int nextStepNumber{1};
  std::vector<Snapshot> undoStack;
  std::vector<Snapshot> redoStack;
  int transactionDepth{0};
  bool transactionDirty{false};
  Snapshot transactionStart{};

  Snapshot CaptureSnapshot() const {
    return Snapshot{objects, selectedId, nextStepNumber};
  }

  void RestoreSnapshot(const Snapshot& snap) {
    objects = snap.objects;
    selectedId = snap.selectedId;
    nextStepNumber = snap.nextStepNumber;
  }

  void RecordMutation() {
    if (transactionDepth > 0) {
      transactionDirty = true;
      return;
    }
    undoStack.push_back(CaptureSnapshot());
    redoStack.clear();
  }

  AnnotationObject* FindMutable(uint64_t id) {
    for (auto& obj : objects) {
      if (obj.id == id) return &obj;
    }
    return nullptr;
  }

  const AnnotationObject* FindConst(uint64_t id) const {
    for (const auto& obj : objects) {
      if (obj.id == id) return &obj;
    }
    return nullptr;
  }
};

AnnotationDocument::AnnotationDocument() : impl_(std::make_unique<Impl>()) {}
AnnotationDocument::~AnnotationDocument() = default;

AnnotationDocument::AnnotationDocument(const AnnotationDocument& other)
    : impl_(std::make_unique<Impl>(*other.impl_)) {}

AnnotationDocument& AnnotationDocument::operator=(const AnnotationDocument& other) {
  if (this != &other) {
    *impl_ = *other.impl_;
  }
  return *this;
}

AnnotationDocument::AnnotationDocument(AnnotationDocument&& other) noexcept = default;
AnnotationDocument& AnnotationDocument::operator=(AnnotationDocument&& other) noexcept = default;

uint64_t AnnotationDocument::Add(AnnotationObject object) {
  impl_->RecordMutation();
  object.id = impl_->nextId++;

  if (object.kind == ToolKind::StepBadge) {
    if (object.stepNumber <= 1) {
      object.stepNumber = impl_->nextStepNumber++;
    } else {
      impl_->nextStepNumber = std::max(impl_->nextStepNumber, object.stepNumber + 1);
    }
  } else if (object.kind != ToolKind::Line && object.kind != ToolKind::Arrow &&
             object.kind != ToolKind::DoubleArrow) {
    if (object.bounds.left > object.bounds.right || object.bounds.top > object.bounds.bottom) {
      object.bounds = NormalizeRect(POINT{object.bounds.left, object.bounds.top},
                                    POINT{object.bounds.right, object.bounds.bottom});
    }
  }

  const uint64_t assignedId = object.id;
  impl_->objects.push_back(std::move(object));
  return assignedId;
}

bool AnnotationDocument::Update(uint64_t id, const AnnotationObject& updated) {
  AnnotationObject* existing = impl_->FindMutable(id);
  if (!existing) return false;
  impl_->RecordMutation();
  *existing = updated;
  existing->id = id;
  return true;
}

bool AnnotationDocument::Remove(uint64_t id) {
  const auto it = std::find_if(impl_->objects.begin(), impl_->objects.end(),
                               [id](const AnnotationObject& o) { return o.id == id; });
  if (it == impl_->objects.end()) return false;
  impl_->RecordMutation();
  impl_->objects.erase(it);
  if (impl_->selectedId == id) impl_->selectedId = 0;
  return true;
}

void AnnotationDocument::Clear() {
  if (impl_->objects.empty() && impl_->selectedId == 0) return;
  impl_->RecordMutation();
  impl_->objects.clear();
  impl_->selectedId = 0;
}

size_t AnnotationDocument::Count() const { return impl_->objects.size(); }
bool AnnotationDocument::Empty() const { return impl_->objects.empty(); }
const std::vector<AnnotationObject>& AnnotationDocument::Objects() const { return impl_->objects; }
const AnnotationObject* AnnotationDocument::Find(uint64_t id) const { return impl_->FindConst(id); }

uint64_t AnnotationDocument::SelectedId() const { return impl_->selectedId; }

void AnnotationDocument::Select(uint64_t id) {
  impl_->selectedId = impl_->FindConst(id) ? id : 0;
}

void AnnotationDocument::ClearSelection() { impl_->selectedId = 0; }

uint64_t AnnotationDocument::HitTest(POINT imagePoint, int tolerancePx) const {
  for (auto it = impl_->objects.rbegin(); it != impl_->objects.rend(); ++it) {
    if (HitTestObject(*it, imagePoint, tolerancePx)) {
      return it->id;
    }
  }
  return 0;
}

int AnnotationDocument::HitTestHandle(uint64_t id, POINT imagePoint, int tolerancePx) const {
  const AnnotationObject* obj = impl_->FindConst(id);
  if (!obj || !obj->visible) return -1;
  const int tol = std::max(2, tolerancePx);

  if ((obj->kind == ToolKind::Line || obj->kind == ToolKind::Arrow ||
       obj->kind == ToolKind::DoubleArrow) &&
      obj->points.size() >= 2) {
    const POINT a = obj->points.front();
    const POINT b = obj->points.back();
    if (std::abs(imagePoint.x - a.x) <= tol && std::abs(imagePoint.y - a.y) <= tol) return 8;
    if (std::abs(imagePoint.x - b.x) <= tol && std::abs(imagePoint.y - b.y) <= tol) return 9;
  }

  const RECT r = ObjectVisualBounds(*obj);
  const LONG mx = (r.left + r.right) / 2;
  const LONG my = (r.top + r.bottom) / 2;
  const std::array<POINT, 8> handles = {{
      {r.left, r.top},
      {mx, r.top},
      {r.right, r.top},
      {r.right, my},
      {r.right, r.bottom},
      {mx, r.bottom},
      {r.left, r.bottom},
      {r.left, my},
  }};
  for (int i = 0; i < 8; ++i) {
    const POINT& h = handles[static_cast<size_t>(i)];
    if (std::abs(imagePoint.x - h.x) <= tol && std::abs(imagePoint.y - h.y) <= tol) {
      return i;
    }
  }
  return -1;
}

bool AnnotationDocument::Move(uint64_t id, int dx, int dy) {
  AnnotationObject* obj = impl_->FindMutable(id);
  if (!obj) return false;
  if (dx == 0 && dy == 0) return true;
  impl_->RecordMutation();
  if (obj->bounds.left != 0 || obj->bounds.top != 0 ||
      obj->bounds.right != 0 || obj->bounds.bottom != 0) {
    obj->bounds.left += dx;
    obj->bounds.right += dx;
    obj->bounds.top += dy;
    obj->bounds.bottom += dy;
  }
  for (POINT& pt : obj->points) {
    pt.x += dx;
    pt.y += dy;
  }
  return true;
}

bool AnnotationDocument::Resize(uint64_t id, const RECT& newBounds) {
  AnnotationObject* obj = impl_->FindMutable(id);
  if (!obj) return false;
  impl_->RecordMutation();

  const RECT normNew = NormalizeRect(POINT{newBounds.left, newBounds.top},
                                     POINT{newBounds.right, newBounds.bottom});
  if (!obj->points.empty() &&
      (obj->kind == ToolKind::Pen || obj->kind == ToolKind::Highlighter ||
       obj->kind == ToolKind::Eraser || obj->kind == ToolKind::Line ||
       obj->kind == ToolKind::Arrow || obj->kind == ToolKind::DoubleArrow)) {
    const RECT oldBox = ObjectVisualBounds(*obj);
    const double oldW = static_cast<double>(std::max(1, RectWidth(oldBox)));
    const double oldH = static_cast<double>(std::max(1, RectHeight(oldBox)));
    const double newW = static_cast<double>(RectWidth(normNew));
    const double newH = static_cast<double>(RectHeight(normNew));
    for (POINT& pt : obj->points) {
      const double tx = static_cast<double>(pt.x - oldBox.left) / oldW;
      const double ty = static_cast<double>(pt.y - oldBox.top) / oldH;
      pt.x = normNew.left + static_cast<LONG>(std::lround(tx * newW));
      pt.y = normNew.top + static_cast<LONG>(std::lround(ty * newH));
    }
  }
  obj->bounds = normNew;
  return true;
}

bool AnnotationDocument::SetStyle(uint64_t id, const AnnotationStyle& style) {
  AnnotationObject* obj = impl_->FindMutable(id);
  if (!obj) return false;
  impl_->RecordMutation();
  obj->style = style;
  return true;
}

bool AnnotationDocument::SetText(uint64_t id, std::wstring_view text) {
  AnnotationObject* obj = impl_->FindMutable(id);
  if (!obj) return false;
  impl_->RecordMutation();
  obj->text.assign(text);
  return true;
}

void AnnotationDocument::BeginTransaction() {
  if (impl_->transactionDepth == 0) {
    impl_->transactionStart = impl_->CaptureSnapshot();
    impl_->transactionDirty = false;
  }
  ++impl_->transactionDepth;
}

void AnnotationDocument::CommitTransaction() {
  if (impl_->transactionDepth <= 0) return;
  --impl_->transactionDepth;
  if (impl_->transactionDepth == 0 && impl_->transactionDirty) {
    impl_->undoStack.push_back(std::move(impl_->transactionStart));
    impl_->redoStack.clear();
    impl_->transactionDirty = false;
  }
}

bool AnnotationDocument::CanUndo() const { return !impl_->undoStack.empty(); }
bool AnnotationDocument::CanRedo() const { return !impl_->redoStack.empty(); }

bool AnnotationDocument::Undo() {
  if (impl_->undoStack.empty()) return false;
  impl_->redoStack.push_back(impl_->CaptureSnapshot());
  impl_->RestoreSnapshot(impl_->undoStack.back());
  impl_->undoStack.pop_back();
  return true;
}

bool AnnotationDocument::Redo() {
  if (impl_->redoStack.empty()) return false;
  impl_->undoStack.push_back(impl_->CaptureSnapshot());
  impl_->RestoreSnapshot(impl_->redoStack.back());
  impl_->redoStack.pop_back();
  return true;
}

int AnnotationDocument::NextStepNumber() const { return impl_->nextStepNumber; }

void AnnotationDocument::ResetStepCounter(int startAt) {
  impl_->nextStepNumber = std::max(1, startAt);
}

size_t AnnotationDocument::AutoRedactPii(const std::vector<OcrLine>& ocrLines,
                                         ToolKind privacyTool, int strength) {
  const std::vector<PiiMatch> matches = DetectPiiRegions(ocrLines);
  if (matches.empty()) return 0;

  const ToolKind tool =
      (privacyTool == ToolKind::Mosaic || privacyTool == ToolKind::GaussianBlur ||
       privacyTool == ToolKind::SolidRedact)
          ? privacyTool
          : ToolKind::Mosaic;
  const int clampedStrength = std::clamp(strength, 2, 64);

  BeginTransaction();
  for (const auto& match : matches) {
    AnnotationObject obj;
    obj.kind = tool;
    obj.bounds = match.bounds;
    obj.style.privacyStrength = clampedStrength;
    obj.style.color = RGB(16, 20, 28);
    obj.style.opacity = 255;
    Add(std::move(obj));
  }
  CommitTransaction();
  return matches.size();
}

void AnnotationDocument::Render(Gdiplus::Graphics& graphics, const Image& base,
                                const Gdiplus::RectF& destRect, bool drawSelectionHandles) const {
  if (base.empty() || destRect.Width <= 0.0f || destRect.Height <= 0.0f) return;

  Image privacyCopy;
  const Image* drawImage = &base;
  if (HasPixelPrivacyLayers(impl_->objects)) {
    privacyCopy = base;
    ApplyPixelPrivacyLayers(privacyCopy, impl_->objects);
    drawImage = &privacyCopy;
  }

  Gdiplus::Bitmap drawBmp(drawImage->width, drawImage->height, drawImage->stride(),
                          PixelFormat32bppARGB, const_cast<uint8_t*>(drawImage->pixels.data()));
  Gdiplus::Bitmap origBmp(base.width, base.height, base.stride(),
                          PixelFormat32bppARGB, const_cast<uint8_t*>(base.pixels.data()));

  const Gdiplus::GraphicsState saved = graphics.Save();
  graphics.SetClip(destRect, Gdiplus::CombineModeIntersect);

  const float scaleX = destRect.Width / static_cast<float>(base.width);
  const float scaleY = destRect.Height / static_cast<float>(base.height);
  const bool isOneToOne =
      std::abs(scaleX - 1.0f) < 1e-3f && std::abs(scaleY - 1.0f) < 1e-3f;
  graphics.SetInterpolationMode(isOneToOne ? Gdiplus::InterpolationModeNearestNeighbor
                                           : Gdiplus::InterpolationModeHighQualityBicubic);
  graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
  graphics.DrawImage(&drawBmp, destRect);

  graphics.TranslateTransform(destRect.X, destRect.Y);
  graphics.ScaleTransform(scaleX, scaleY);
  DrawVectorObjects(graphics, impl_->objects, &origBmp, base.width, base.height, false);

  if (drawSelectionHandles && impl_->selectedId != 0) {
    if (const AnnotationObject* selected = impl_->FindConst(impl_->selectedId)) {
      if (selected->visible) {
        const float avgScale = std::max(0.05f, (scaleX + scaleY) * 0.5f);
        DrawSelectionHandlesOverlay(graphics, *selected, 1.0f / avgScale);
      }
    }
  }
  graphics.Restore(saved);
}

Image AnnotationDocument::Flatten(const Image& base) const {
  if (base.empty()) return {};
  Image result = base;

  // Apply pixel-level privacy transforms first.
  ApplyPixelPrivacyLayers(result, impl_->objects);

  // Composite all vector, spotlight, redaction, and eraser layers into result.
  {
    Gdiplus::Bitmap origBmp(base.width, base.height, base.stride(),
                            PixelFormat32bppARGB, const_cast<uint8_t*>(base.pixels.data()));
    Gdiplus::Bitmap targetBmp(result.width, result.height, result.stride(),
                              PixelFormat32bppARGB, result.pixels.data());
    Gdiplus::Graphics graphics(&targetBmp);
    DrawVectorObjects(graphics, impl_->objects, &origBmp, result.width, result.height, true);
  }

  // Apply last visible Crop object non-destructively at flatten time.
  for (auto it = impl_->objects.rbegin(); it != impl_->objects.rend(); ++it) {
    if (it->visible && it->kind == ToolKind::Crop) {
      const RECT crop = ClampRectToImage(it->bounds, result.width, result.height);
      if (IsUsefulRect(crop)) {
        return CropImage(result, crop);
      }
      break;
    }
  }

  return result;
}

}  // namespace feather
