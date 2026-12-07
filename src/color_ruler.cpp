#include "color_ruler.h"

#include <cmath>
#include <cstdio>

namespace feather {
namespace {

constexpr double kPi = 3.14159265358979323846;

double LinearizeSrgb(uint8_t channel) {
  const double c = static_cast<double>(channel) / 255.0;
  return (c <= 0.04045) ? (c / 12.92) : std::pow((c + 0.055) / 1.055, 2.4);
}

int MaxChannelDiff(const uint8_t* bgraA, const uint8_t* bgraB) {
  const int db = std::abs(static_cast<int>(bgraA[0]) - static_cast<int>(bgraB[0]));
  const int dg = std::abs(static_cast<int>(bgraA[1]) - static_cast<int>(bgraB[1]));
  const int dr = std::abs(static_cast<int>(bgraA[2]) - static_cast<int>(bgraB[2]));
  return std::max({dr, dg, db});
}

bool PointInPolygon(double px, double py, const std::vector<POINT>& poly) {
  bool inside = false;
  const size_t n = poly.size();
  for (size_t i = 0, j = n - 1; i < n; j = i++) {
    const double xi = static_cast<double>(poly[i].x);
    const double yi = static_cast<double>(poly[i].y);
    const double xj = static_cast<double>(poly[j].x);
    const double yj = static_cast<double>(poly[j].y);
    const bool intersects = ((yi > py) != (yj > py)) &&
                            (px < (xj - xi) * (py - yi) / (yj - yi) + xi);
    if (intersects) inside = !inside;
  }
  return inside;
}

double DistanceSqPointToSegment(double px, double py,
                                double ax, double ay,
                                double bx, double by) {
  const double abx = bx - ax;
  const double aby = by - ay;
  const double lenSq = abx * abx + aby * aby;
  if (lenSq <= 1e-12) {
    const double dx = px - ax;
    const double dy = py - ay;
    return dx * dx + dy * dy;
  }
  const double t = std::clamp(((px - ax) * abx + (py - ay) * aby) / lenSq, 0.0, 1.0);
  const double cx = ax + t * abx;
  const double cy = ay + t * aby;
  const double dx = px - cx;
  const double dy = py - cy;
  return dx * dx + dy * dy;
}

bool NearPolygonEdge(double px, double py, const std::vector<POINT>& poly, double maxDistSq) {
  const size_t n = poly.size();
  for (size_t i = 0, j = n - 1; i < n; j = i++) {
    if (DistanceSqPointToSegment(px, py,
                                 static_cast<double>(poly[j].x), static_cast<double>(poly[j].y),
                                 static_cast<double>(poly[i].x), static_cast<double>(poly[i].y)) <= maxDistSq) {
      return true;
    }
  }
  return false;
}

}  // namespace

ColorFormat NextColorFormat(ColorFormat format) {
  switch (format) {
    case ColorFormat::Hex: return ColorFormat::Rgb;
    case ColorFormat::Rgb: return ColorFormat::Hsl;
    case ColorFormat::Hsl: return ColorFormat::Hsv;
    case ColorFormat::Hsv: return ColorFormat::Css;
    case ColorFormat::Css:
    default: return ColorFormat::Hex;
  }
}

std::wstring ColorFormatLabel(ColorFormat format) {
  switch (format) {
    case ColorFormat::Hex: return L"HEX";
    case ColorFormat::Rgb: return L"RGB";
    case ColorFormat::Hsl: return L"HSL";
    case ColorFormat::Hsv: return L"HSV";
    case ColorFormat::Css: return L"CSS";
  }
  return L"HEX";
}

std::wstring RgbToHex(uint8_t r, uint8_t g, uint8_t b) {
  wchar_t buf[16]{};
  swprintf_s(buf, L"#%02X%02X%02X",
             static_cast<unsigned>(r), static_cast<unsigned>(g), static_cast<unsigned>(b));
  return buf;
}

std::wstring RgbToRgbCss(uint8_t r, uint8_t g, uint8_t b) {
  wchar_t buf[32]{};
  swprintf_s(buf, L"rgb(%u, %u, %u)",
             static_cast<unsigned>(r), static_cast<unsigned>(g), static_cast<unsigned>(b));
  return buf;
}

HslColor RgbToHsl(uint8_t r, uint8_t g, uint8_t b) {
  const double rf = static_cast<double>(r) / 255.0;
  const double gf = static_cast<double>(g) / 255.0;
  const double bf = static_cast<double>(b) / 255.0;
  const double maxC = std::max({rf, gf, bf});
  const double minC = std::min({rf, gf, bf});
  const double delta = maxC - minC;

  double h = 0.0;
  const double l = (maxC + minC) * 0.5;
  double s = 0.0;

  if (delta > 1e-9) {
    s = delta / (1.0 - std::abs(2.0 * l - 1.0));
    if (maxC == rf) {
      h = 60.0 * std::fmod(((gf - bf) / delta) + 6.0, 6.0);
    } else if (maxC == gf) {
      h = 60.0 * (((bf - rf) / delta) + 2.0);
    } else {
      h = 60.0 * (((rf - gf) / delta) + 4.0);
    }
  }

  int hInt = static_cast<int>(std::lround(h)) % 360;
  if (hInt < 0) hInt += 360;
  return HslColor{
      hInt,
      std::clamp(static_cast<int>(std::lround(s * 100.0)), 0, 100),
      std::clamp(static_cast<int>(std::lround(l * 100.0)), 0, 100),
  };
}

HsvColor RgbToHsv(uint8_t r, uint8_t g, uint8_t b) {
  const double rf = static_cast<double>(r) / 255.0;
  const double gf = static_cast<double>(g) / 255.0;
  const double bf = static_cast<double>(b) / 255.0;
  const double maxC = std::max({rf, gf, bf});
  const double minC = std::min({rf, gf, bf});
  const double delta = maxC - minC;

  double h = 0.0;
  const double v = maxC;
  const double s = (maxC > 1e-9) ? (delta / maxC) : 0.0;

  if (delta > 1e-9) {
    if (maxC == rf) {
      h = 60.0 * std::fmod(((gf - bf) / delta) + 6.0, 6.0);
    } else if (maxC == gf) {
      h = 60.0 * (((bf - rf) / delta) + 2.0);
    } else {
      h = 60.0 * (((rf - gf) / delta) + 4.0);
    }
  }

  int hInt = static_cast<int>(std::lround(h)) % 360;
  if (hInt < 0) hInt += 360;
  return HsvColor{
      hInt,
      std::clamp(static_cast<int>(std::lround(s * 100.0)), 0, 100),
      std::clamp(static_cast<int>(std::lround(v * 100.0)), 0, 100),
  };
}

std::wstring FormatHsl(HslColor hsl) {
  wchar_t buf[40]{};
  swprintf_s(buf, L"hsl(%d, %d%%, %d%%)", hsl.h, hsl.s, hsl.l);
  return buf;
}

std::wstring FormatHsv(HsvColor hsv) {
  wchar_t buf[40]{};
  swprintf_s(buf, L"hsv(%d, %d%%, %d%%)", hsv.h, hsv.s, hsv.v);
  return buf;
}

std::wstring FormatColor(uint8_t r, uint8_t g, uint8_t b, ColorFormat format) {
  switch (format) {
    case ColorFormat::Hex:
      return RgbToHex(r, g, b);
    case ColorFormat::Rgb: {
      wchar_t buf[24]{};
      swprintf_s(buf, L"%u, %u, %u",
                 static_cast<unsigned>(r), static_cast<unsigned>(g), static_cast<unsigned>(b));
      return buf;
    }
    case ColorFormat::Hsl:
      return FormatHsl(RgbToHsl(r, g, b));
    case ColorFormat::Hsv:
      return FormatHsv(RgbToHsv(r, g, b));
    case ColorFormat::Css:
      return RgbToRgbCss(r, g, b);
  }
  return RgbToHex(r, g, b);
}

double ColorLuminance(uint8_t r, uint8_t g, uint8_t b) {
  return 0.2126 * LinearizeSrgb(r) +
         0.7152 * LinearizeSrgb(g) +
         0.0722 * LinearizeSrgb(b);
}

double ColorContrastRatio(RgbColor a, RgbColor b) {
  const double la = ColorLuminance(a.r, a.g, a.b);
  const double lb = ColorLuminance(b.r, b.g, b.b);
  const double hi = std::max(la, lb);
  const double lo = std::min(la, lb);
  return (hi + 0.05) / (lo + 0.05);
}

bool MeetsWcagAA(RgbColor fg, RgbColor bg, bool largeText) {
  return ColorContrastRatio(fg, bg) >= (largeText ? 3.0 : 4.5);
}

bool MeetsWcagAAA(RgbColor fg, RgbColor bg, bool largeText) {
  return ColorContrastRatio(fg, bg) >= (largeText ? 4.5 : 7.0);
}

RgbColor IdealTextColorOn(RgbColor bg) {
  constexpr RgbColor kWhite{255, 255, 255};
  constexpr RgbColor kDark{11, 18, 24};
  return ColorContrastRatio(kWhite, bg) >= ColorContrastRatio(kDark, bg) ? kWhite : kDark;
}

bool SamplePixel(const Image& image, int x, int y, RgbColor* out) {
  if (!out || image.empty() || x < 0 || y < 0 || x >= image.width || y >= image.height) {
    return false;
  }
  const uint8_t* p = image.row(y) + static_cast<size_t>(x) * 4;
  out->b = p[0];
  out->g = p[1];
  out->r = p[2];
  return true;
}

void ColorHistoryRing::Add(COLORREF color) {
  const COLORREF masked = color & 0x00FFFFFFu;
  colors_.erase(std::remove(colors_.begin(), colors_.end(), masked), colors_.end());
  colors_.insert(colors_.begin(), masked);
  if (colors_.size() > kCapacity) {
    colors_.resize(kCapacity);
  }
}

void ColorHistoryRing::Add(uint8_t r, uint8_t g, uint8_t b) {
  Add(RGB(r, g, b));
}

void ColorHistoryRing::LoadFrom(const std::vector<COLORREF>& colors) {
  colors_.clear();
  for (COLORREF c : colors) {
    const COLORREF masked = c & 0x00FFFFFFu;
    if (std::find(colors_.begin(), colors_.end(), masked) == colors_.end()) {
      colors_.push_back(masked);
      if (colors_.size() >= kCapacity) break;
    }
  }
}

void ColorHistoryRing::Clear() {
  colors_.clear();
}

PixelEdgeMeasurement MeasurePixelEdges(const Image& image, int x, int y, int threshold) {
  PixelEdgeMeasurement m;
  if (image.empty() || x < 0 || y < 0 || x >= image.width || y >= image.height) {
    return m;
  }
  const int thr = std::clamp(threshold, 1, 255);
  m.originX = x;
  m.originY = y;
  m.valid = true;

  const uint8_t* origin = image.row(y) + static_cast<size_t>(x) * 4;

  // Raycast Left
  m.leftX = 0;
  const uint8_t* prev = origin;
  for (int cx = x - 1; cx >= 0; --cx) {
    const uint8_t* cur = image.row(y) + static_cast<size_t>(cx) * 4;
    if (MaxChannelDiff(cur, prev) >= thr || MaxChannelDiff(cur, origin) >= thr) {
      m.leftX = cx + 1;
      m.hitLeft = true;
      break;
    }
    prev = cur;
  }

  // Raycast Right
  m.rightX = image.width;
  prev = origin;
  for (int cx = x + 1; cx < image.width; ++cx) {
    const uint8_t* cur = image.row(y) + static_cast<size_t>(cx) * 4;
    if (MaxChannelDiff(cur, prev) >= thr || MaxChannelDiff(cur, origin) >= thr) {
      m.rightX = cx;
      m.hitRight = true;
      break;
    }
    prev = cur;
  }

  // Raycast Up
  m.topY = 0;
  prev = origin;
  for (int cy = y - 1; cy >= 0; --cy) {
    const uint8_t* cur = image.row(cy) + static_cast<size_t>(x) * 4;
    if (MaxChannelDiff(cur, prev) >= thr || MaxChannelDiff(cur, origin) >= thr) {
      m.topY = cy + 1;
      m.hitTop = true;
      break;
    }
    prev = cur;
  }

  // Raycast Down
  m.bottomY = image.height;
  prev = origin;
  for (int cy = y + 1; cy < image.height; ++cy) {
    const uint8_t* cur = image.row(cy) + static_cast<size_t>(x) * 4;
    if (MaxChannelDiff(cur, prev) >= thr || MaxChannelDiff(cur, origin) >= thr) {
      m.bottomY = cy;
      m.hitBottom = true;
      break;
    }
    prev = cur;
  }

  m.left = x - m.leftX;
  m.right = (m.rightX - 1) - x;
  m.top = y - m.topY;
  m.bottom = (m.bottomY - 1) - y;
  m.width = m.rightX - m.leftX;
  m.height = m.bottomY - m.topY;
  return m;
}

TwoPointMeasurement MeasureTwoPoints(POINT a, POINT b) {
  TwoPointMeasurement m;
  m.dx = b.x - a.x;
  m.dy = b.y - a.y;
  m.diag = std::hypot(static_cast<double>(m.dx), static_cast<double>(m.dy));
  if (m.dx != 0 || m.dy != 0) {
    m.angleDeg = std::atan2(static_cast<double>(m.dy), static_cast<double>(m.dx)) * 180.0 / kPi;
  }
  return m;
}

Image ApplyEllipseMask(const Image& source) {
  if (source.empty()) return {};
  Image out = source;

  const double cx = static_cast<double>(source.width) * 0.5;
  const double cy = static_cast<double>(source.height) * 0.5;
  const double rx = std::max(0.5, cx);
  const double ry = std::max(0.5, cy);
  const double invRx = 1.0 / rx;
  const double invRy = 1.0 / ry;
  const double edgeBand = 1.5 * std::max(invRx, invRy);

  constexpr int kSub = 4;
  constexpr double kStep = 1.0 / static_cast<double>(kSub);
  constexpr double kHalfStep = kStep * 0.5;

  for (int y = 0; y < source.height; ++y) {
    uint8_t* row = out.row(y);
    const double py = static_cast<double>(y) + 0.5;
    const double dyCenter = (py - cy) * invRy;
    const double dyCenterSq = dyCenter * dyCenter;
    for (int x = 0; x < source.width; ++x) {
      uint8_t* p = row + static_cast<size_t>(x) * 4;
      const double px = static_cast<double>(x) + 0.5;
      const double dxCenter = (px - cx) * invRx;
      const double dist = std::sqrt(dxCenter * dxCenter + dyCenterSq);

      if (dist <= 1.0 - edgeBand) {
        continue;  // Fully inside
      }
      if (dist >= 1.0 + edgeBand) {
        p[0] = p[1] = p[2] = p[3] = 0;
        continue;  // Fully outside
      }

      // 4x4 supersampled anti-aliasing along ellipse boundary
      int insideCount = 0;
      for (int sy = 0; sy < kSub; ++sy) {
        const double ny = (static_cast<double>(y) + kHalfStep + sy * kStep - cy) * invRy;
        const double nySq = ny * ny;
        for (int sx = 0; sx < kSub; ++sx) {
          const double nx = (static_cast<double>(x) + kHalfStep + sx * kStep - cx) * invRx;
          if (nx * nx + nySq <= 1.0) ++insideCount;
        }
      }
      if (insideCount == 0) {
        p[0] = p[1] = p[2] = p[3] = 0;
      } else if (insideCount < kSub * kSub) {
        const uint32_t scaled = (static_cast<uint32_t>(p[3]) * static_cast<uint32_t>(insideCount) + 8u) / 16u;
        p[3] = static_cast<uint8_t>(std::min<uint32_t>(255u, scaled));
      }
    }
  }
  return out;
}

Image ApplyPolygonMask(const Image& source, const std::vector<POINT>& polygon) {
  if (source.empty() || polygon.size() < 3) return {};
  Image out = source;

  const RECT bbox = PolygonBoundingBox(polygon);
  constexpr int kSub = 4;
  constexpr double kStep = 1.0 / static_cast<double>(kSub);
  constexpr double kHalfStep = kStep * 0.5;
  constexpr double kEdgeRadiusSq = 1.25 * 1.25;

  for (int y = 0; y < source.height; ++y) {
    uint8_t* row = out.row(y);
    if (y < bbox.top - 1 || y > bbox.bottom + 1) {
      std::memset(row, 0, static_cast<size_t>(source.stride()));
      continue;
    }
    const double py = static_cast<double>(y) + 0.5;
    for (int x = 0; x < source.width; ++x) {
      uint8_t* p = row + static_cast<size_t>(x) * 4;
      if (x < bbox.left - 1 || x > bbox.right + 1) {
        p[0] = p[1] = p[2] = p[3] = 0;
        continue;
      }
      const double px = static_cast<double>(x) + 0.5;
      if (!NearPolygonEdge(px, py, polygon, kEdgeRadiusSq)) {
        if (!PointInPolygon(px, py, polygon)) {
          p[0] = p[1] = p[2] = p[3] = 0;
        }
        continue;
      }

      int insideCount = 0;
      for (int sy = 0; sy < kSub; ++sy) {
        const double subY = static_cast<double>(y) + kHalfStep + sy * kStep;
        for (int sx = 0; sx < kSub; ++sx) {
          const double subX = static_cast<double>(x) + kHalfStep + sx * kStep;
          if (PointInPolygon(subX, subY, polygon)) ++insideCount;
        }
      }
      if (insideCount == 0) {
        p[0] = p[1] = p[2] = p[3] = 0;
      } else if (insideCount < kSub * kSub) {
        const uint32_t scaled = (static_cast<uint32_t>(p[3]) * static_cast<uint32_t>(insideCount) + 8u) / 16u;
        p[3] = static_cast<uint8_t>(std::min<uint32_t>(255u, scaled));
      }
    }
  }
  return out;
}

RECT PolygonBoundingBox(const std::vector<POINT>& points) {
  if (points.empty()) return RECT{};
  LONG minX = points.front().x;
  LONG maxX = points.front().x;
  LONG minY = points.front().y;
  LONG maxY = points.front().y;
  for (const POINT& pt : points) {
    minX = std::min(minX, pt.x);
    maxX = std::max(maxX, pt.x);
    minY = std::min(minY, pt.y);
    maxY = std::max(maxY, pt.y);
  }
  return RECT{minX, minY, maxX + 1, maxY + 1};
}

}  // namespace feather
