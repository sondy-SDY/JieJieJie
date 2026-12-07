#include "beautifier.h"
#include "i18n.h"
#include "theme.h"

#include <array>
#include <cmath>
#include <unordered_map>

namespace feather {
namespace {

constexpr double kPi = 3.14159265358979323846;

std::wstring ToLowerCopy(std::wstring_view value) {
  std::wstring out;
  out.reserve(value.size());
  for (wchar_t c : value) {
    out.push_back(static_cast<wchar_t>(std::towlower(c)));
  }
  return out;
}

int ChromeHeaderHeight(BeautifyChromeStyle style) {
  switch (style) {
    case BeautifyChromeStyle::MacOs: return 36;
    case BeautifyChromeStyle::Win11: return 34;
    case BeautifyChromeStyle::Glass: return 32;
    case BeautifyChromeStyle::None:
    default: return 0;
  }
}

int ChromeBezelWidth(BeautifyChromeStyle style) {
  return style == BeautifyChromeStyle::Glass ? 8 : 0;
}

double TargetAspectValue(BeautifyAspectRatio ratio) {
  switch (ratio) {
    case BeautifyAspectRatio::Ratio16x9: return 16.0 / 9.0;
    case BeautifyAspectRatio::Ratio4x3:  return 4.0 / 3.0;
    case BeautifyAspectRatio::Ratio1x1:  return 1.0;
    case BeautifyAspectRatio::Ratio3x2:  return 3.0 / 2.0;
    case BeautifyAspectRatio::Ratio9x16: return 9.0 / 16.0;
    case BeautifyAspectRatio::Auto:
    default: return 0.0;
  }
}

std::unique_ptr<Gdiplus::GraphicsPath> CreateRoundedPath(const Gdiplus::RectF& rect, float radius) {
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

// Fast 3-pass separable box blur over a 1-channel alpha buffer (for silky studio shadows).
void BoxBlurAlpha1DHorizontal(const uint8_t* src, uint8_t* dst, int w, int h, int r) {
  const int span = r * 2 + 1;
  const int half = span / 2;
  for (int y = 0; y < h; ++y) {
    const uint8_t* rowIn = src + static_cast<size_t>(y) * static_cast<size_t>(w);
    uint8_t* rowOut = dst + static_cast<size_t>(y) * static_cast<size_t>(w);
    int sum = 0;
    for (int k = -r; k <= r; ++k) {
      sum += rowIn[std::clamp(k, 0, w - 1)];
    }
    for (int x = 0; x < w; ++x) {
      rowOut[x] = static_cast<uint8_t>((sum + half) / span);
      const int remX = std::clamp(x - r, 0, w - 1);
      const int addX = std::clamp(x + r + 1, 0, w - 1);
      sum += static_cast<int>(rowIn[addX]) - static_cast<int>(rowIn[remX]);
    }
  }
}

void BoxBlurAlpha1DVertical(const uint8_t* src, uint8_t* dst, int w, int h, int r) {
  const int span = r * 2 + 1;
  const int half = span / 2;
  for (int x = 0; x < w; ++x) {
    int sum = 0;
    for (int k = -r; k <= r; ++k) {
      sum += src[static_cast<size_t>(std::clamp(k, 0, h - 1)) * static_cast<size_t>(w) +
                 static_cast<size_t>(x)];
    }
    for (int y = 0; y < h; ++y) {
      dst[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)] =
          static_cast<uint8_t>((sum + half) / span);
      const int remY = std::clamp(y - r, 0, h - 1);
      const int addY = std::clamp(y + r + 1, 0, h - 1);
      sum += static_cast<int>(src[static_cast<size_t>(addY) * static_cast<size_t>(w) +
                                  static_cast<size_t>(x)]) -
             static_cast<int>(src[static_cast<size_t>(remY) * static_cast<size_t>(w) +
                                  static_cast<size_t>(x)]);
    }
  }
}

void BlurAlphaMask3Pass(std::vector<uint8_t>& mask, std::vector<uint8_t>& temp,
                        int w, int h, int radius) {
  if (radius <= 0 || w <= 1 || h <= 1) return;
  const int r1 = std::max(1, static_cast<int>(std::lround(radius * 0.55)));
  const int r2 = std::max(1, static_cast<int>(std::lround(radius * 0.65)));
  const int r3 = std::max(1, static_cast<int>(std::lround(radius * 0.72)));
  const std::array<int, 3> passes = {r1, r2, r3};
  for (int r : passes) {
    BoxBlurAlpha1DHorizontal(mask.data(), temp.data(), w, h, r);
    BoxBlurAlpha1DVertical(temp.data(), mask.data(), w, h, r);
  }
}

// Analytical rounded-rectangle signed-distance coverage in [0, 1] at pixel center (px + 0.5, py + 0.5).
float RoundedRectCoverage(float px, float py, float w, float h, float radius) {
  const float cx = w * 0.5f;
  const float cy = h * 0.5f;
  const float rx = std::max(0.0f, cx - radius);
  const float ry = std::max(0.0f, cy - radius);
  const float dx = std::abs(px - cx) - rx;
  const float dy = std::abs(py - cy) - ry;
  const float ox = std::max(dx, 0.0f);
  const float oy = std::max(dy, 0.0f);
  const float dist = std::hypot(ox, oy) + std::min(std::max(dx, dy), 0.0f) - radius;
  // Smooth 1px anti-aliased edge transition across [-0.5, +0.5]
  return std::clamp(0.5f - dist, 0.0f, 1.0f);
}

void FillShadowSilhouette(std::vector<uint8_t>& mask, int canvasW, int canvasH,
                          int cardX, int cardY, int cardW, int cardH,
                          int offsetX, int offsetY, float radius) {
  std::fill(mask.begin(), mask.end(), uint8_t{0});
  const int x0 = std::max(0, cardX + offsetX);
  const int y0 = std::max(0, cardY + offsetY);
  const int x1 = std::min(canvasW, cardX + offsetX + cardW);
  const int y1 = std::min(canvasH, cardY + offsetY + cardH);
  if (x0 >= x1 || y0 >= y1) return;

  const float fw = static_cast<float>(cardW);
  const float fh = static_cast<float>(cardH);
  const float r = std::clamp(radius, 0.0f, std::min(fw, fh) * 0.5f);
  const int ri = static_cast<int>(std::ceil(r)) + 1;

  for (int y = y0; y < y1; ++y) {
    const int ly = y - (cardY + offsetY);
    const bool inVerticalCorner = (ly < ri) || (ly >= cardH - ri);
    uint8_t* row = mask.data() + static_cast<size_t>(y) * static_cast<size_t>(canvasW);
    if (!inVerticalCorner || r < 0.5f) {
      std::memset(row + x0, 255, static_cast<size_t>(x1 - x0));
      continue;
    }
    for (int x = x0; x < x1; ++x) {
      const int lx = x - (cardX + offsetX);
      if (lx >= ri && lx < cardW - ri) {
        row[x] = 255;
      } else {
        const float cov = RoundedRectCoverage(static_cast<float>(lx) + 0.5f,
                                              static_cast<float>(ly) + 0.5f, fw, fh, r);
        row[x] = static_cast<uint8_t>(std::lround(cov * 255.0f));
      }
    }
  }
}

void CompositeBlackShadowOverPargb(std::vector<uint8_t>& pargb, const std::vector<uint8_t>& mask,
                                   int canvasW, int canvasH, float opacity) {
  const size_t total = static_cast<size_t>(canvasW) * static_cast<size_t>(canvasH);
  for (size_t i = 0; i < total; ++i) {
    const uint8_t m = mask[i];
    if (m == 0) continue;
    const unsigned sa = static_cast<unsigned>(std::lround(static_cast<float>(m) * opacity));
    if (sa == 0) continue;
    const unsigned inv = 255u - sa;
    uint8_t* dst = pargb.data() + i * 4;
    dst[0] = static_cast<uint8_t>((dst[0] * inv + 127u) / 255u);
    dst[1] = static_cast<uint8_t>((dst[1] * inv + 127u) / 255u);
    dst[2] = static_cast<uint8_t>((dst[2] * inv + 127u) / 255u);
    dst[3] = static_cast<uint8_t>(std::min<unsigned>(255u, sa + (dst[3] * inv + 127u) / 255u));
  }
}

void ApplyRoundedCornerMaskToPargb(std::vector<uint8_t>& pargb, int w, int h, float radius) {
  const float r = std::clamp(radius, 0.0f, std::min(static_cast<float>(w), static_cast<float>(h)) * 0.5f);
  if (r < 0.5f) return;
  const int ri = std::min(std::min(w, h) / 2, static_cast<int>(std::ceil(r)) + 2);
  const float fw = static_cast<float>(w);
  const float fh = static_cast<float>(h);

  auto processCorner = [&](int startX, int endX, int startY, int endY) {
    for (int y = startY; y < endY; ++y) {
      uint8_t* row = pargb.data() + static_cast<size_t>(y) * static_cast<size_t>(w) * 4;
      for (int x = startX; x < endX; ++x) {
        const float cov = RoundedRectCoverage(static_cast<float>(x) + 0.5f,
                                              static_cast<float>(y) + 0.5f, fw, fh, r);
        if (cov >= 0.999f) continue;
        uint8_t* px = row + static_cast<size_t>(x) * 4;
        if (cov <= 0.001f) {
          px[0] = px[1] = px[2] = px[3] = 0;
        } else {
          px[0] = static_cast<uint8_t>(std::lround(px[0] * cov));
          px[1] = static_cast<uint8_t>(std::lround(px[1] * cov));
          px[2] = static_cast<uint8_t>(std::lround(px[2] * cov));
          px[3] = static_cast<uint8_t>(std::lround(px[3] * cov));
        }
      }
    }
  };

  processCorner(0, ri, 0, ri);
  processCorner(w - ri, w, 0, ri);
  processCorner(0, ri, h - ri, h);
  processCorner(w - ri, w, h - ri, h);
}

void CompositePargbOverPargb(std::vector<uint8_t>& dst, int dstW, int dstH,
                             const std::vector<uint8_t>& src, int srcW, int srcH,
                             int dstX, int dstY) {
  const int x0 = std::max(0, dstX);
  const int y0 = std::max(0, dstY);
  const int x1 = std::min(dstW, dstX + srcW);
  const int y1 = std::min(dstH, dstY + srcH);
  if (x0 >= x1 || y0 >= y1) return;

  for (int y = y0; y < y1; ++y) {
    const uint8_t* srcRow =
        src.data() + static_cast<size_t>(y - dstY) * static_cast<size_t>(srcW) * 4;
    uint8_t* dstRow = dst.data() + static_cast<size_t>(y) * static_cast<size_t>(dstW) * 4;
    for (int x = x0; x < x1; ++x) {
      const uint8_t* s = srcRow + static_cast<size_t>(x - dstX) * 4;
      const unsigned sa = s[3];
      if (sa == 0) continue;
      uint8_t* d = dstRow + static_cast<size_t>(x) * 4;
      if (sa == 255) {
        std::memcpy(d, s, 4);
      } else {
        const unsigned inv = 255u - sa;
        d[0] = static_cast<uint8_t>(std::min<unsigned>(255u, s[0] + (d[0] * inv + 127u) / 255u));
        d[1] = static_cast<uint8_t>(std::min<unsigned>(255u, s[1] + (d[1] * inv + 127u) / 255u));
        d[2] = static_cast<uint8_t>(std::min<unsigned>(255u, s[2] + (d[2] * inv + 127u) / 255u));
        d[3] = static_cast<uint8_t>(std::min<unsigned>(255u, sa + (d[3] * inv + 127u) / 255u));
      }
    }
  }
}

void BlitStraightImageOntoPargb(std::vector<uint8_t>& dstPargb, int dstW, int dstH,
                                const Image& src, int dstX, int dstY) {
  const int x0 = std::max(0, dstX);
  const int y0 = std::max(0, dstY);
  const int x1 = std::min(dstW, dstX + src.width);
  const int y1 = std::min(dstH, dstY + src.height);
  if (x0 >= x1 || y0 >= y1) return;

  for (int y = y0; y < y1; ++y) {
    const uint8_t* srcRow = src.row(y - dstY);
    uint8_t* dstRow = dstPargb.data() + static_cast<size_t>(y) * static_cast<size_t>(dstW) * 4;
    for (int x = x0; x < x1; ++x) {
      const uint8_t* s = srcRow + static_cast<size_t>(x - dstX) * 4;
      uint8_t* d = dstRow + static_cast<size_t>(x) * 4;
      const unsigned sa = s[3];
      if (sa == 255) {
        std::memcpy(d, s, 4);
      } else if (sa > 0) {
        const unsigned pb = (s[0] * sa + 127u) / 255u;
        const unsigned pg = (s[1] * sa + 127u) / 255u;
        const unsigned pr = (s[2] * sa + 127u) / 255u;
        const unsigned inv = 255u - sa;
        d[0] = static_cast<uint8_t>(std::min<unsigned>(255u, pb + (d[0] * inv + 127u) / 255u));
        d[1] = static_cast<uint8_t>(std::min<unsigned>(255u, pg + (d[1] * inv + 127u) / 255u));
        d[2] = static_cast<uint8_t>(std::min<unsigned>(255u, pr + (d[2] * inv + 127u) / 255u));
        d[3] = static_cast<uint8_t>(std::min<unsigned>(255u, sa + (d[3] * inv + 127u) / 255u));
      }
    }
  }
}

void DrawRadialGlowOrb(Gdiplus::Graphics& g, float cx, float cy, float rx, float ry,
                       Gdiplus::Color centerColor) {
  if (rx <= 1.0f || ry <= 1.0f) return;
  Gdiplus::GraphicsPath orbPath;
  orbPath.AddEllipse(cx - rx, cy - ry, rx * 2.0f, ry * 2.0f);
  Gdiplus::PathGradientBrush pgb(&orbPath);
  pgb.SetCenterPoint(Gdiplus::PointF(cx, cy));
  pgb.SetCenterColor(centerColor);
  Gdiplus::Color edgeColor(0, centerColor.GetR(), centerColor.GetG(), centerColor.GetB());
  INT count = 1;
  pgb.SetSurroundColors(&edgeColor, &count);
  pgb.SetFocusScales(0.08f, 0.08f);
  g.FillPath(&pgb, &orbPath);
}

void PaintBackdrop(Gdiplus::Graphics& g, int w, int h, const BeautifyPreset& preset,
                   const BeautifySettings& settings) {
  if (preset.kind == BeautifyBackdropKind::Transparent) return;

  g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
  g.SetSmoothingMode(Gdiplus::SmoothingModeNone);
  const Gdiplus::RectF full(0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h));
  const Gdiplus::RectF bleed(-1.0f, -1.0f, static_cast<float>(w) + 2.0f, static_cast<float>(h) + 2.0f);
  if (preset.kind == BeautifyBackdropKind::Solid) {
    const Gdiplus::Color c =
        (preset.id == L"custom_solid") ? settings.customSolidColor : preset.colorA;
    Gdiplus::SolidBrush b(Gdiplus::Color(255, c.GetR(), c.GetG(), c.GetB()));
    g.FillRectangle(&b, bleed);
    return;
  }

  // Smooth 3-stop angled linear gradient spanning exact bounding projection.
  const double rad = static_cast<double>(preset.angleDegrees) * kPi / 180.0;
  const float ux = static_cast<float>(std::cos(rad));
  const float uy = static_cast<float>(std::sin(rad));
  const float cx = full.Width * 0.5f;
  const float cy = full.Height * 0.5f;
  const float halfSpan = (std::abs(ux) * full.Width + std::abs(uy) * full.Height) * 0.52f + 2.0f;

  Gdiplus::LinearGradientBrush grad(
      Gdiplus::PointF(cx - ux * halfSpan, cy - uy * halfSpan),
      Gdiplus::PointF(cx + ux * halfSpan, cy + uy * halfSpan),
      preset.colorA, preset.colorC);
  Gdiplus::Color colors[3] = {preset.colorA, preset.colorB, preset.colorC};
  Gdiplus::REAL positions[3] = {0.0f, 0.5f, 1.0f};
  grad.SetInterpolationColors(colors, positions, 3);
  grad.SetWrapMode(Gdiplus::WrapModeTileFlipXY);
  g.FillRectangle(&grad, bleed);

  g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
  if (preset.kind == BeautifyBackdropKind::Mesh) {
    const float fw = full.Width;
    const float fh = full.Height;
    DrawRadialGlowOrb(g, fw * 0.16f, fh * 0.18f, fw * 0.56f, fh * 0.58f,
                      Gdiplus::Color(168, preset.colorA.GetR(), preset.colorA.GetG(), preset.colorA.GetB()));
    DrawRadialGlowOrb(g, fw * 0.86f, fh * 0.24f, fw * 0.52f, fh * 0.56f,
                      Gdiplus::Color(156, preset.colorC.GetR(), preset.colorC.GetG(), preset.colorC.GetB()));
    DrawRadialGlowOrb(g, fw * 0.48f, fh * 0.90f, fw * 0.60f, fh * 0.50f,
                      Gdiplus::Color(142, preset.colorB.GetR(), preset.colorB.GetG(), preset.colorB.GetB()));
    // Delicate specular upper sheen
    Gdiplus::LinearGradientBrush sheen(
        Gdiplus::PointF(0.0f, 0.0f), Gdiplus::PointF(0.0f, fh * 0.38f),
        Gdiplus::Color(30, 255, 255, 255), Gdiplus::Color(0, 255, 255, 255));
    g.FillRectangle(&sheen, Gdiplus::RectF(0.0f, 0.0f, fw, fh * 0.38f));
  }
}

void PaintWindowChromeHeader(Gdiplus::Graphics& g, BeautifyChromeStyle style, int cardW,
                             int headerH, int bezel, bool darkCard,
                             std::wstring_view title, bool lightBackdrop) {
  if (style == BeautifyChromeStyle::None || headerH <= 0) return;

  g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
  g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);

  if (style == BeautifyChromeStyle::MacOs) {
    const Gdiplus::Color topCol =
        darkCard ? Gdiplus::Color(255, 44, 48, 58) : Gdiplus::Color(255, 246, 247, 249);
    const Gdiplus::Color botCol =
        darkCard ? Gdiplus::Color(255, 34, 38, 46) : Gdiplus::Color(255, 234, 236, 240);
    Gdiplus::LinearGradientBrush bar(Gdiplus::PointF(0.0f, 0.0f),
                                     Gdiplus::PointF(0.0f, static_cast<float>(headerH)),
                                     topCol, botCol);
    g.FillRectangle(&bar, 0.0f, 0.0f, static_cast<float>(cardW), static_cast<float>(headerH));

    Gdiplus::Pen divider(darkCard ? Gdiplus::Color(110, 0, 0, 0) : Gdiplus::Color(36, 0, 0, 0), 1.0f);
    g.DrawLine(&divider, 0.0f, static_cast<float>(headerH) - 0.5f,
               static_cast<float>(cardW), static_cast<float>(headerH) - 0.5f);

    const std::array<Gdiplus::Color, 3> fills = {{
        Gdiplus::Color(255, 255, 95, 87),
        Gdiplus::Color(255, 254, 188, 46),
        Gdiplus::Color(255, 40, 200, 64),
    }};
    const std::array<Gdiplus::Color, 3> strokes = {{
        Gdiplus::Color(255, 224, 68, 62),
        Gdiplus::Color(255, 222, 161, 35),
        Gdiplus::Color(255, 26, 171, 41),
    }};
    const float cy = static_cast<float>(headerH) * 0.5f;
    for (int i = 0; i < 3; ++i) {
      const float cx = 20.0f + static_cast<float>(i) * 20.0f;
      Gdiplus::SolidBrush dotBrush(fills[static_cast<size_t>(i)]);
      Gdiplus::Pen dotPen(strokes[static_cast<size_t>(i)], 0.75f);
      g.FillEllipse(&dotBrush, cx - 6.0f, cy - 6.0f, 12.0f, 12.0f);
      g.DrawEllipse(&dotPen, cx - 6.0f, cy - 6.0f, 12.0f, 12.0f);
    }

    if (!title.empty() && cardW > 140) {
      Gdiplus::Font font(UiFontFamily(), 12.5f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
      Gdiplus::StringFormat fmt;
      fmt.SetAlignment(Gdiplus::StringAlignmentCenter);
      fmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);
      fmt.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
      fmt.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
      Gdiplus::SolidBrush tb(darkCard ? Gdiplus::Color(225, 226, 232, 244)
                                      : Gdiplus::Color(220, 48, 56, 70));
      std::wstring copy(title);
      g.DrawString(copy.c_str(), static_cast<INT>(copy.size()), &font,
                   Gdiplus::RectF(76.0f, 0.0f, static_cast<float>(cardW - 152),
                                  static_cast<float>(headerH)),
                   &fmt, &tb);
    }
    return;
  }

  if (style == BeautifyChromeStyle::Win11) {
    const Gdiplus::Color barCol =
        darkCard ? Gdiplus::Color(255, 32, 36, 46) : Gdiplus::Color(255, 243, 245, 249);
    Gdiplus::SolidBrush bar(barCol);
    g.FillRectangle(&bar, 0.0f, 0.0f, static_cast<float>(cardW), static_cast<float>(headerH));

    Gdiplus::Pen divider(darkCard ? Gdiplus::Color(38, 255, 255, 255) : Gdiplus::Color(26, 0, 0, 0), 1.0f);
    g.DrawLine(&divider, 0.0f, static_cast<float>(headerH) - 0.5f,
               static_cast<float>(cardW), static_cast<float>(headerH) - 0.5f);

    const Gdiplus::Color ink =
        darkCard ? Gdiplus::Color(220, 226, 232, 244) : Gdiplus::Color(220, 32, 38, 48);
    if (!title.empty() && cardW > 130) {
      Gdiplus::Font font(UiFontFamily(), 12.0f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
      Gdiplus::StringFormat fmt;
      fmt.SetAlignment(Gdiplus::StringAlignmentNear);
      fmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);
      fmt.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
      fmt.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
      Gdiplus::SolidBrush tb(ink);
      std::wstring copy(title);
      g.DrawString(copy.c_str(), static_cast<INT>(copy.size()), &font,
                   Gdiplus::RectF(14.0f, 0.0f, static_cast<float>(cardW - 134),
                                  static_cast<float>(headerH)),
                   &fmt, &tb);
    }

    // Win11 Fluent caption glyphs: Minimize, Maximize, Close
    const float cy = static_cast<float>(headerH) * 0.5f;
    Gdiplus::Pen glyphPen(ink, 1.2f);
    glyphPen.SetStartCap(Gdiplus::LineCapRound);
    glyphPen.SetEndCap(Gdiplus::LineCapRound);

    const float closeX = static_cast<float>(cardW) - 22.0f;
    const float maxX = closeX - 34.0f;
    const float minX = maxX - 34.0f;

    // Minimize
    g.DrawLine(&glyphPen, minX - 5.0f, cy + 0.5f, minX + 5.0f, cy + 0.5f);
    // Maximize
    auto maxBox = CreateRoundedPath(Gdiplus::RectF(maxX - 4.5f, cy - 4.5f, 9.0f, 9.0f), 1.5f);
    g.DrawPath(&glyphPen, maxBox.get());
    // Close
    g.DrawLine(&glyphPen, closeX - 4.5f, cy - 4.5f, closeX + 4.5f, cy + 4.5f);
    g.DrawLine(&glyphPen, closeX + 4.5f, cy - 4.5f, closeX - 4.5f, cy + 4.5f);
    return;
  }

  if (style == BeautifyChromeStyle::Glass) {
    // Subtle translucent header dots + title inside frosted glass bezel
    const float cy = static_cast<float>(bezel) + static_cast<float>(headerH) * 0.5f;
    const Gdiplus::Color dotFill =
        lightBackdrop ? Gdiplus::Color(110, 30, 41, 59) : Gdiplus::Color(150, 255, 255, 255);
    Gdiplus::SolidBrush dotBrush(dotFill);
    for (int i = 0; i < 3; ++i) {
      const float cx = static_cast<float>(bezel) + 14.0f + static_cast<float>(i) * 15.0f;
      g.FillEllipse(&dotBrush, cx - 4.0f, cy - 4.0f, 8.0f, 8.0f);
    }
    if (!title.empty() && cardW > 140) {
      Gdiplus::Font font(UiFontFamily(), 12.0f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
      Gdiplus::StringFormat fmt;
      fmt.SetAlignment(Gdiplus::StringAlignmentCenter);
      fmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);
      fmt.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
      fmt.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
      Gdiplus::SolidBrush tb(lightBackdrop ? Gdiplus::Color(220, 24, 30, 44)
                                           : Gdiplus::Color(235, 248, 251, 255));
      std::wstring copy(title);
      g.DrawString(copy.c_str(), static_cast<INT>(copy.size()), &font,
                   Gdiplus::RectF(64.0f, static_cast<float>(bezel),
                                  static_cast<float>(cardW - 128), static_cast<float>(headerH)),
                   &fmt, &tb);
    }
  }
}

void PaintWatermark(Gdiplus::Graphics& g, int canvasW, int canvasH,
                    const BeautifySettings& settings, bool lightBackdrop) {
  if (!settings.watermarkEnabled || settings.watermarkText.empty()) return;

  const int opacityPct = std::clamp(settings.watermarkOpacity, 5, 100);
  const BYTE alpha = static_cast<BYTE>(std::clamp(opacityPct * 255 / 100, 12, 255));
  const float fontSize = std::clamp(static_cast<float>(std::min(canvasW, canvasH)) * 0.022f, 12.0f, 22.0f);
  Gdiplus::Font font(UiFontFamily(), fontSize, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);

  Gdiplus::StringFormat measureFmt(Gdiplus::StringFormat::GenericTypographic());
  measureFmt.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
  Gdiplus::RectF measured;
  g.MeasureString(settings.watermarkText.c_str(), static_cast<INT>(settings.watermarkText.size()),
                  &font, Gdiplus::PointF(0.0f, 0.0f), &measureFmt, &measured);

  const float margin = 16.0f;
  const float tw = std::max(16.0f, measured.Width + 6.0f);
  const float th = std::max(14.0f, measured.Height + 4.0f);
  float x = margin;
  float y = margin;
  switch (settings.watermarkCorner) {
    case WatermarkCorner::TopLeft:
      x = margin;
      y = margin;
      break;
    case WatermarkCorner::TopRight:
      x = std::max(margin, static_cast<float>(canvasW) - tw - margin);
      y = margin;
      break;
    case WatermarkCorner::BottomLeft:
      x = margin;
      y = std::max(margin, static_cast<float>(canvasH) - th - margin);
      break;
    case WatermarkCorner::BottomRight:
    default:
      x = std::max(margin, static_cast<float>(canvasW) - tw - margin);
      y = std::max(margin, static_cast<float>(canvasH) - th - margin);
      break;
  }

  g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
  const Gdiplus::RectF drawBox(x, y, tw, th);
  const Gdiplus::Color shadowCol =
      lightBackdrop ? Gdiplus::Color(static_cast<BYTE>(alpha / 2), 255, 255, 255)
                    : Gdiplus::Color(static_cast<BYTE>(alpha * 2 / 3), 0, 0, 0);
  const Gdiplus::Color inkCol =
      lightBackdrop ? Gdiplus::Color(alpha, 20, 26, 38)
                    : Gdiplus::Color(alpha, 255, 255, 255);

  Gdiplus::SolidBrush shadowBrush(shadowCol);
  Gdiplus::RectF shadowBox = drawBox;
  shadowBox.X += 1.0f;
  shadowBox.Y += 1.0f;
  g.DrawString(settings.watermarkText.c_str(), static_cast<INT>(settings.watermarkText.size()),
               &font, shadowBox, &measureFmt, &shadowBrush);

  Gdiplus::SolidBrush inkBrush(inkCol);
  g.DrawString(settings.watermarkText.c_str(), static_cast<INT>(settings.watermarkText.size()),
               &font, drawBox, &measureFmt, &inkBrush);
}

Image UnpremultiplyPargbToImage(const std::vector<uint8_t>& pargb, int w, int h) {
  Image out;
  out.width = w;
  out.height = h;
  out.pixels.resize(pargb.size());
  const size_t count = static_cast<size_t>(w) * static_cast<size_t>(h);
  for (size_t i = 0; i < count; ++i) {
    const uint8_t* s = pargb.data() + i * 4;
    uint8_t* d = out.pixels.data() + i * 4;
    const unsigned a = s[3];
    if (a == 0) {
      d[0] = d[1] = d[2] = d[3] = 0;
    } else if (a == 255) {
      std::memcpy(d, s, 4);
    } else {
      d[0] = static_cast<uint8_t>(std::min<unsigned>(255u, (s[0] * 255u + a / 2u) / a));
      d[1] = static_cast<uint8_t>(std::min<unsigned>(255u, (s[1] * 255u + a / 2u) / a));
      d[2] = static_cast<uint8_t>(std::min<unsigned>(255u, (s[2] * 255u + a / 2u) / a));
      d[3] = static_cast<uint8_t>(a);
    }
  }
  return out;
}

}  // namespace

const std::vector<BeautifyPreset>& GetBeautifyBackgrounds() {
  static const std::vector<BeautifyPreset> kPresets = {
      {L"aurora_mesh", L"Aurora Mesh", L"极光网格", BeautifyBackdropKind::Mesh,
       Gdiplus::Color(255, 56, 189, 248), Gdiplus::Color(255, 129, 140, 248),
       Gdiplus::Color(255, 236, 72, 153), 135.0f},
      {L"sunset_glow", L"Sunset Glow", L"落日余晖", BeautifyBackdropKind::Mesh,
       Gdiplus::Color(255, 251, 113, 133), Gdiplus::Color(255, 245, 158, 11),
       Gdiplus::Color(255, 124, 58, 237), 130.0f},
      {L"ocean_breeze", L"Ocean Breeze", L"碧海微风", BeautifyBackdropKind::Mesh,
       Gdiplus::Color(255, 45, 212, 191), Gdiplus::Color(255, 14, 165, 233),
       Gdiplus::Color(255, 29, 78, 216), 145.0f},
      {L"midnight_velvet", L"Midnight Velvet", L"午夜丝绒", BeautifyBackdropKind::Mesh,
       Gdiplus::Color(255, 30, 41, 59), Gdiplus::Color(255, 67, 56, 202),
       Gdiplus::Color(255, 168, 85, 247), 125.0f},
      {L"peach_sorbet", L"Peach Sorbet", L"蜜桃冰沙", BeautifyBackdropKind::Gradient,
       Gdiplus::Color(255, 253, 230, 138), Gdiplus::Color(255, 253, 164, 175),
       Gdiplus::Color(255, 196, 181, 253), 135.0f},
      {L"emerald_mist", L"Emerald Mist", L"翡翠薄雾", BeautifyBackdropKind::Gradient,
       Gdiplus::Color(255, 110, 231, 183), Gdiplus::Color(255, 16, 185, 129),
       Gdiplus::Color(255, 15, 118, 110), 140.0f},
      {L"cyber_neon", L"Cyber Neon", L"赛博霓虹", BeautifyBackdropKind::Mesh,
       Gdiplus::Color(255, 15, 23, 42), Gdiplus::Color(255, 6, 182, 212),
       Gdiplus::Color(255, 244, 63, 94), 135.0f},
      {L"nordic_frost", L"Nordic Frost", L"北欧霜雪", BeautifyBackdropKind::Gradient,
       Gdiplus::Color(255, 248, 250, 252), Gdiplus::Color(255, 219, 234, 254),
       Gdiplus::Color(255, 199, 210, 254), 135.0f},
      {L"obsidian_solid", L"Obsidian", L"黑曜纯色", BeautifyBackdropKind::Solid,
       Gdiplus::Color(255, 20, 24, 36), Gdiplus::Color(255, 20, 24, 36),
       Gdiplus::Color(255, 20, 24, 36), 0.0f},
      {L"paper_white", L"Studio White", L"纯净画布", BeautifyBackdropKind::Solid,
       Gdiplus::Color(255, 244, 246, 250), Gdiplus::Color(255, 244, 246, 250),
       Gdiplus::Color(255, 244, 246, 250), 0.0f},
      {L"custom_solid", L"Custom Solid", L"自定义纯色", BeautifyBackdropKind::Solid,
       Gdiplus::Color(255, 24, 28, 44), Gdiplus::Color(255, 24, 28, 44),
       Gdiplus::Color(255, 24, 28, 44), 0.0f},
      {L"transparent", L"Transparent", L"透明背景", BeautifyBackdropKind::Transparent,
       Gdiplus::Color(0, 0, 0, 0), Gdiplus::Color(0, 0, 0, 0),
       Gdiplus::Color(0, 0, 0, 0), 0.0f},
  };
  return kPresets;
}

const BeautifyPreset* FindBeautifyBackground(std::wstring_view id) {
  const std::wstring lower = ToLowerCopy(id);
  for (const auto& preset : GetBeautifyBackgrounds()) {
    if (ToLowerCopy(preset.id) == lower) return &preset;
  }
  return nullptr;
}

Gdiplus::Color SampleAutoInsetColor(const Image& source) {
  if (source.empty()) return Gdiplus::Color(255, 255, 255, 255);

  struct Bucket {
    uint64_t count{0};
    uint64_t sumR{0};
    uint64_t sumG{0};
    uint64_t sumB{0};
  };
  std::unordered_map<uint32_t, Bucket> buckets;
  const int perimeter = (source.width + source.height) * 2;
  const int step = std::max(1, perimeter / 2048);

  auto record = [&](int x, int y) {
    const uint8_t* px = source.row(y) + static_cast<size_t>(x) * 4;
    if (px[3] < 16) return;
    const uint32_t key = (static_cast<uint32_t>(px[2] >> 3) << 10) |
                         (static_cast<uint32_t>(px[1] >> 3) << 5) |
                         static_cast<uint32_t>(px[0] >> 3);
    Bucket& b = buckets[key];
    ++b.count;
    b.sumR += px[2];
    b.sumG += px[1];
    b.sumB += px[0];
  };

  for (int x = 0; x < source.width; x += step) {
    record(x, 0);
    if (source.height > 1) record(x, source.height - 1);
  }
  for (int y = step; y < source.height - 1; y += step) {
    record(0, y);
    if (source.width > 1) record(source.width - 1, y);
  }

  if (buckets.empty()) return Gdiplus::Color(255, 255, 255, 255);

  const Bucket* best = nullptr;
  for (const auto& [key, bucket] : buckets) {
    (void)key;
    if (!best || bucket.count > best->count) best = &bucket;
  }
  const BYTE r = static_cast<BYTE>((best->sumR + best->count / 2) / best->count);
  const BYTE g = static_cast<BYTE>((best->sumG + best->count / 2) / best->count);
  const BYTE b = static_cast<BYTE>((best->sumB + best->count / 2) / best->count);
  return Gdiplus::Color(255, r, g, b);
}

SIZE ComputeBeautifiedSize(int srcWidth, int srcHeight, const BeautifySettings& settings) {
  if (srcWidth <= 0 || srcHeight <= 0) return SIZE{0, 0};

  const int pad = std::clamp(settings.padding, 0, 160);
  const int inset = std::clamp(settings.autoInset, 0, 24);
  const int chromeH = ChromeHeaderHeight(settings.chrome);
  const int bezel = ChromeBezelWidth(settings.chrome);

  const int cardW = srcWidth + inset * 2 + bezel * 2;
  const int cardH = srcHeight + inset * 2 + chromeH + bezel * 2;
  const int minW = cardW + pad * 2;
  const int minH = cardH + pad * 2;

  const double targetRatio = TargetAspectValue(settings.aspectRatio);
  if (targetRatio <= 0.0) {
    return SIZE{minW, minH};
  }

  const double currentRatio = static_cast<double>(minW) / static_cast<double>(minH);
  int outW = minW;
  int outH = minH;
  if (currentRatio < targetRatio) {
    outW = std::max(minW, static_cast<int>(std::lround(static_cast<double>(minH) * targetRatio)));
  } else {
    outH = std::max(minH, static_cast<int>(std::lround(static_cast<double>(minW) / targetRatio)));
  }
  return SIZE{outW, outH};
}

Image RenderBeautified(const Image& source, const BeautifySettings& settings) {
  if (source.empty()) return {};

  const SIZE canvasSz = ComputeBeautifiedSize(source.width, source.height, settings);
  if (canvasSz.cx <= 0 || canvasSz.cy <= 0) return {};

  const int canvasW = canvasSz.cx;
  const int canvasH = canvasSz.cy;
  const int inset = std::clamp(settings.autoInset, 0, 24);
  const int chromeH = ChromeHeaderHeight(settings.chrome);
  const int bezel = ChromeBezelWidth(settings.chrome);
  const int cardW = source.width + inset * 2 + bezel * 2;
  const int cardH = source.height + inset * 2 + chromeH + bezel * 2;
  const int cardX = (canvasW - cardW) / 2;
  const int cardY = (canvasH - cardH) / 2;
  const float radius = static_cast<float>(
      std::clamp(settings.cornerRadius, 0, std::min(32, std::min(cardW, cardH) / 2)));

  const BeautifyPreset* presetPtr = FindBeautifyBackground(settings.backgroundId);
  const BeautifyPreset& preset =
      presetPtr ? *presetPtr : GetBeautifyBackgrounds().front();

  const Gdiplus::Color backdropRefColor =
      (preset.id == L"custom_solid") ? settings.customSolidColor : preset.colorB;
  const bool lightBackdrop = (preset.kind != BeautifyBackdropKind::Transparent) &&
                             (RelativeLuminance(backdropRefColor) > 0.55);

  std::vector<uint8_t> canvasPargb(static_cast<size_t>(canvasW) * static_cast<size_t>(canvasH) * 4, 0);

  // 1. Paint backdrop onto PARGB canvas
  {
    Gdiplus::Bitmap canvasBmp(canvasW, canvasH, canvasW * 4, PixelFormat32bppPARGB,
                              canvasPargb.data());
    Gdiplus::Graphics g(&canvasBmp);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    PaintBackdrop(g, canvasW, canvasH, preset, settings);
  }

  // 2. Render realistic 2-layer Gaussian-blurred soft drop shadow (ambient + contact)
  const int shadowPct = std::clamp(settings.shadowIntensity, 0, 100);
  if (shadowPct > 0) {
    const float t = static_cast<float>(shadowPct) / 100.0f;
    const size_t maskPixels = static_cast<size_t>(canvasW) * static_cast<size_t>(canvasH);
    std::vector<uint8_t> shadowMask(maskPixels, 0);
    std::vector<uint8_t> shadowTemp(maskPixels, 0);

    // Broad ambient shadow
    const int offsetY1 = std::max(2, static_cast<int>(std::lround(12.0f * t)));
    const int blurR1 = std::clamp(static_cast<int>(std::lround(10.0f + 22.0f * t)), 4, 40);
    FillShadowSilhouette(shadowMask, canvasW, canvasH, cardX, cardY, cardW, cardH,
                         0, offsetY1, radius);
    BlurAlphaMask3Pass(shadowMask, shadowTemp, canvasW, canvasH, blurR1);
    CompositeBlackShadowOverPargb(canvasPargb, shadowMask, canvasW, canvasH, 0.42f * t);

    // Tight contact shadow
    const int offsetY2 = std::max(1, static_cast<int>(std::lround(3.0f * t)));
    const int blurR2 = std::clamp(static_cast<int>(std::lround(3.0f + 7.0f * t)), 2, 14);
    FillShadowSilhouette(shadowMask, canvasW, canvasH, cardX, cardY, cardW, cardH,
                         0, offsetY2, radius);
    BlurAlphaMask3Pass(shadowMask, shadowTemp, canvasW, canvasH, blurR2);
    CompositeBlackShadowOverPargb(canvasPargb, shadowMask, canvasW, canvasH, 0.34f * t);
  }

  // 3. Compose framed screenshot card in offscreen PARGB buffer with analytical anti-aliased corners
  const Gdiplus::Color insetColor = settings.useAutoInsetColor
                                        ? SampleAutoInsetColor(source)
                                        : Gdiplus::Color(255, settings.customInsetColor.GetR(),
                                                         settings.customInsetColor.GetG(),
                                                         settings.customInsetColor.GetB());
  const bool darkCard = RelativeLuminance(insetColor) < 0.42;

  std::vector<uint8_t> cardPargb(static_cast<size_t>(cardW) * static_cast<size_t>(cardH) * 4, 0);
  {
    Gdiplus::Bitmap cardBmp(cardW, cardH, cardW * 4, PixelFormat32bppPARGB, cardPargb.data());
    Gdiplus::Graphics cg(&cardBmp);
    cg.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    cg.SetSmoothingMode(Gdiplus::SmoothingModeNone);

    if (settings.chrome == BeautifyChromeStyle::Glass) {
      // Frosted translucent glass bezel + top title bar
      const Gdiplus::Color topGlass =
          lightBackdrop ? Gdiplus::Color(186, 255, 255, 255) : Gdiplus::Color(102, 255, 255, 255);
      const Gdiplus::Color botGlass =
          lightBackdrop ? Gdiplus::Color(140, 238, 244, 255) : Gdiplus::Color(56, 210, 224, 255);
      Gdiplus::LinearGradientBrush glassBrush(
          Gdiplus::PointF(0.0f, 0.0f), Gdiplus::PointF(0.0f, static_cast<float>(cardH)),
          topGlass, botGlass);
      cg.FillRectangle(&glassBrush, 0.0f, 0.0f, static_cast<float>(cardW), static_cast<float>(cardH));
      cg.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
      PaintWindowChromeHeader(cg, settings.chrome, cardW, chromeH, bezel, darkCard,
                              settings.windowTitle, lightBackdrop);
    } else {
      Gdiplus::SolidBrush bgBrush(insetColor);
      cg.FillRectangle(&bgBrush, 0.0f, 0.0f, static_cast<float>(cardW), static_cast<float>(cardH));
      cg.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
      PaintWindowChromeHeader(cg, settings.chrome, cardW, chromeH, 0, darkCard,
                              settings.windowTitle, lightBackdrop);
    }
  }

  // Blit screenshot (with optional inner auto-inset padding) into card buffer
  if (settings.chrome == BeautifyChromeStyle::Glass) {
    const int innerW = source.width + inset * 2;
    const int innerH = source.height + inset * 2;
    std::vector<uint8_t> innerPargb(static_cast<size_t>(innerW) * static_cast<size_t>(innerH) * 4, 0);
    {
      Gdiplus::Bitmap innerBmp(innerW, innerH, innerW * 4, PixelFormat32bppPARGB, innerPargb.data());
      Gdiplus::Graphics ig(&innerBmp);
      Gdiplus::SolidBrush fill(insetColor);
      ig.FillRectangle(&fill, 0, 0, innerW, innerH);
    }
    BlitStraightImageOntoPargb(innerPargb, innerW, innerH, source, inset, inset);
    const float innerRadius = std::max(0.0f, radius - 4.0f);
    ApplyRoundedCornerMaskToPargb(innerPargb, innerW, innerH, innerRadius);
    CompositePargbOverPargb(cardPargb, cardW, cardH, innerPargb, innerW, innerH,
                            bezel, bezel + chromeH);
  } else {
    BlitStraightImageOntoPargb(cardPargb, cardW, cardH, source, inset, chromeH + inset);
  }

  ApplyRoundedCornerMaskToPargb(cardPargb, cardW, cardH, radius);
  CompositePargbOverPargb(canvasPargb, canvasW, canvasH, cardPargb, cardW, cardH, cardX, cardY);

  // 4. Crisp 1px anti-aliased specular rim + optional watermark
  {
    Gdiplus::Bitmap canvasBmp(canvasW, canvasH, canvasW * 4, PixelFormat32bppPARGB,
                              canvasPargb.data());
    Gdiplus::Graphics g(&canvasBmp);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);

    const Gdiplus::RectF cardRf(static_cast<float>(cardX) + 0.5f, static_cast<float>(cardY) + 0.5f,
                                static_cast<float>(cardW) - 1.0f, static_cast<float>(cardH) - 1.0f);
    auto rimPath = CreateRoundedPath(cardRf, std::max(0.0f, radius - 0.5f));
    const Gdiplus::Color rimColor =
        (settings.chrome == BeautifyChromeStyle::Glass)
            ? (lightBackdrop ? Gdiplus::Color(150, 255, 255, 255) : Gdiplus::Color(135, 255, 255, 255))
            : (darkCard ? Gdiplus::Color(62, 255, 255, 255) : Gdiplus::Color(32, 0, 0, 0));
    Gdiplus::Pen rimPen(rimColor, 1.0f);
    g.DrawPath(&rimPen, rimPath.get());

    PaintWatermark(g, canvasW, canvasH, settings, lightBackdrop);
  }

  return UnpremultiplyPargbToImage(canvasPargb, canvasW, canvasH);
}

BeautifyChromeStyle ParseBeautifyChrome(std::wstring_view value) {
  const std::wstring lower = ToLowerCopy(value);
  if (lower == L"none" || lower == L"off") return BeautifyChromeStyle::None;
  if (lower == L"win11" || lower == L"windows" || lower == L"win") return BeautifyChromeStyle::Win11;
  if (lower == L"glass" || lower == L"frosted") return BeautifyChromeStyle::Glass;
  if (lower == L"macos" || lower == L"mac" || lower == L"mac_os") return BeautifyChromeStyle::MacOs;
  return BeautifyChromeStyle::MacOs;
}

std::wstring FormatBeautifyChrome(BeautifyChromeStyle style) {
  switch (style) {
    case BeautifyChromeStyle::None:  return L"none";
    case BeautifyChromeStyle::Win11: return L"win11";
    case BeautifyChromeStyle::Glass: return L"glass";
    case BeautifyChromeStyle::MacOs:
    default: return L"macos";
  }
}

BeautifyAspectRatio ParseBeautifyAspectRatio(std::wstring_view value) {
  const std::wstring lower = ToLowerCopy(value);
  if (lower == L"16:9" || lower == L"16x9") return BeautifyAspectRatio::Ratio16x9;
  if (lower == L"4:3" || lower == L"4x3") return BeautifyAspectRatio::Ratio4x3;
  if (lower == L"1:1" || lower == L"1x1") return BeautifyAspectRatio::Ratio1x1;
  if (lower == L"3:2" || lower == L"3x2") return BeautifyAspectRatio::Ratio3x2;
  if (lower == L"9:16" || lower == L"9x16") return BeautifyAspectRatio::Ratio9x16;
  return BeautifyAspectRatio::Auto;
}

std::wstring FormatBeautifyAspectRatio(BeautifyAspectRatio ratio) {
  switch (ratio) {
    case BeautifyAspectRatio::Ratio16x9: return L"16:9";
    case BeautifyAspectRatio::Ratio4x3:  return L"4:3";
    case BeautifyAspectRatio::Ratio1x1:  return L"1:1";
    case BeautifyAspectRatio::Ratio3x2:  return L"3:2";
    case BeautifyAspectRatio::Ratio9x16: return L"9:16";
    case BeautifyAspectRatio::Auto:
    default: return L"auto";
  }
}

}  // namespace feather
