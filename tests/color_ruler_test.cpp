#include "color_ruler.h"

#include <cmath>
#include <cstdlib>
#include <iostream>

using namespace feather;

#define CHECK(cond)                                                               \
  do {                                                                            \
    if (!(cond)) {                                                                \
      std::cerr << "CHECK failed at " << __FILE__ << ":" << __LINE__              \
                << " -> " << #cond << "\n";                                       \
      std::exit(1);                                                               \
    }                                                                             \
  } while (false)

namespace {

Image MakeSolid(int w, int h, uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {
  Image img{w, h, {}};
  img.pixels.resize(static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
  for (int y = 0; y < h; ++y) {
    uint8_t* row = img.row(y);
    for (int x = 0; x < w; ++x) {
      row[x * 4 + 0] = b;
      row[x * 4 + 1] = g;
      row[x * 4 + 2] = r;
      row[x * 4 + 3] = a;
    }
  }
  return img;
}

void FillRect(Image& img, int x0, int y0, int x1, int y1, uint8_t r, uint8_t g, uint8_t b) {
  for (int y = std::max(0, y0); y < std::min(img.height, y1); ++y) {
    uint8_t* row = img.row(y);
    for (int x = std::max(0, x0); x < std::min(img.width, x1); ++x) {
      row[x * 4 + 0] = b;
      row[x * 4 + 1] = g;
      row[x * 4 + 2] = r;
      row[x * 4 + 3] = 255;
    }
  }
}

void TestColorConversions() {
  CHECK(RgbToHex(255, 0, 128) == L"#FF0080");
  CHECK(RgbToHex(0, 15, 255) == L"#000FFF");
  CHECK(RgbToRgbCss(26, 43, 60) == L"rgb(26, 43, 60)");

  CHECK((RgbToHsl(255, 0, 0) == HslColor{0, 100, 50}));
  CHECK((RgbToHsl(0, 255, 0) == HslColor{120, 100, 50}));
  CHECK((RgbToHsl(0, 0, 255) == HslColor{240, 100, 50}));
  CHECK((RgbToHsl(128, 128, 128) == HslColor{0, 0, 50}));

  CHECK((RgbToHsv(255, 0, 0) == HsvColor{0, 100, 100}));
  CHECK((RgbToHsv(0, 255, 255) == HsvColor{180, 100, 100}));
  CHECK((RgbToHsv(0, 0, 0) == HsvColor{0, 0, 0}));
  CHECK((RgbToHsv(255, 128, 0) == HsvColor{30, 100, 100}));

  CHECK(FormatColor(255, 128, 0, ColorFormat::Hex) == L"#FF8000");
  CHECK(FormatColor(255, 128, 0, ColorFormat::Rgb) == L"255, 128, 0");
  CHECK(FormatColor(255, 128, 0, ColorFormat::Hsl) == L"hsl(30, 100%, 50%)");
  CHECK(FormatColor(255, 128, 0, ColorFormat::Hsv) == L"hsv(30, 100%, 100%)");
  CHECK(FormatColor(255, 128, 0, ColorFormat::Css) == L"rgb(255, 128, 0)");

  ColorFormat fmt = ColorFormat::Hex;
  fmt = NextColorFormat(fmt); CHECK(fmt == ColorFormat::Rgb);
  fmt = NextColorFormat(fmt); CHECK(fmt == ColorFormat::Hsl);
  fmt = NextColorFormat(fmt); CHECK(fmt == ColorFormat::Hsv);
  fmt = NextColorFormat(fmt); CHECK(fmt == ColorFormat::Css);
  fmt = NextColorFormat(fmt); CHECK(fmt == ColorFormat::Hex);

  const double bwRatio = ColorContrastRatio(RgbColor{255, 255, 255}, RgbColor{0, 0, 0});
  CHECK(std::abs(bwRatio - 21.0) < 0.05);
  CHECK(MeetsWcagAA(RgbColor{255, 255, 255}, RgbColor{0, 0, 0}));
  CHECK(MeetsWcagAAA(RgbColor{255, 255, 255}, RgbColor{0, 0, 0}));
  CHECK(!MeetsWcagAA(RgbColor{140, 140, 140}, RgbColor{150, 150, 150}));
  CHECK((IdealTextColorOn(RgbColor{15, 20, 30}) == RgbColor{255, 255, 255}));
  CHECK((IdealTextColorOn(RgbColor{245, 245, 245}) == RgbColor{11, 18, 24}));
}

void TestColorHistoryRing() {
  ColorHistoryRing ring;
  CHECK(ring.Empty());
  for (int i = 0; i < 20; ++i) {
    ring.Add(static_cast<uint8_t>(i * 10), 100, 200);
  }
  CHECK(ring.Size() == ColorHistoryRing::kCapacity);
  CHECK(ring.Colors().front() == RGB(190, 100, 200));
  CHECK(ring.Colors().back() == RGB(40, 100, 200));

  ring.Add(RGB(100, 100, 200));
  CHECK(ring.Size() == ColorHistoryRing::kCapacity);
  CHECK(ring.Colors().front() == RGB(100, 100, 200));
}

void TestPixelRulerAndTwoPoints() {
  Image ui = MakeSolid(240, 180, 20, 24, 36);
  FillRect(ui, 40, 30, 160, 110, 240, 244, 250);
  FillRect(ui, 70, 55, 130, 85, 59, 130, 246);

  const PixelEdgeMeasurement btn = MeasurePixelEdges(ui, 100, 70, 24);
  CHECK(btn.valid);
  CHECK(btn.hitLeft && btn.hitRight && btn.hitTop && btn.hitBottom);
  CHECK(btn.leftX == 70 && btn.rightX == 130);
  CHECK(btn.topY == 55 && btn.bottomY == 85);
  CHECK(btn.width == 60 && btn.height == 30);
  CHECK(btn.left == 30 && btn.right == 29);
  CHECK(btn.top == 15 && btn.bottom == 14);
  CHECK(btn.left + btn.right + 1 == btn.width);
  CHECK(btn.top + btn.bottom + 1 == btn.height);

  const PixelEdgeMeasurement gap = MeasurePixelEdges(ui, 55, 70, 24);
  CHECK(gap.valid);
  CHECK(gap.leftX == 40 && gap.rightX == 70 && gap.width == 30);
  CHECK(gap.topY == 30 && gap.bottomY == 110 && gap.height == 80);

  CHECK(!MeasurePixelEdges(ui, -1, 10, 24).valid);
  CHECK(!MeasurePixelEdges(ui, 240, 10, 24).valid);

  const TwoPointMeasurement m1 = MeasureTwoPoints(POINT{10, 20}, POINT{13, 24});
  CHECK(m1.dx == 3 && m1.dy == 4);
  CHECK(std::abs(m1.diag - 5.0) < 1e-6);
  CHECK(std::abs(m1.angleDeg - 53.130102) < 1e-3);

  const TwoPointMeasurement m2 = MeasureTwoPoints(POINT{100, 100}, POINT{100, 50});
  CHECK(m2.dx == 0 && m2.dy == -50);
  CHECK(std::abs(m2.diag - 50.0) < 1e-6);
  CHECK(std::abs(m2.angleDeg - (-90.0)) < 1e-6);
}

void TestEllipseAndPolygonMasks() {
  const Image src = MakeSolid(100, 80, 120, 180, 240, 255);

  const Image ell = ApplyEllipseMask(src);
  CHECK(ell.width == 100 && ell.height == 80);
  CHECK(ell.row(0)[3] == 0);
  CHECK(ell.row(0)[99 * 4 + 3] == 0);
  CHECK(ell.row(79)[0 * 4 + 3] == 0);
  CHECK(ell.row(79)[99 * 4 + 3] == 0);
  CHECK(ell.row(40)[50 * 4 + 3] == 255);
  CHECK(ell.row(40)[50 * 4 + 2] == 120);

  int ellAaPixels = 0;
  for (int y = 0; y < ell.height; ++y) {
    const uint8_t* row = ell.row(y);
    for (int x = 0; x < ell.width; ++x) {
      const uint8_t a = row[x * 4 + 3];
      if (a > 0 && a < 255) ++ellAaPixels;
    }
  }
  CHECK(ellAaPixels > 20);

  const std::vector<POINT> diamond = {
    {50, 5}, {95, 40}, {50, 75}, {5, 40}
  };
  const RECT bbox = PolygonBoundingBox(diamond);
  CHECK(bbox.left == 5 && bbox.top == 5 && bbox.right == 96 && bbox.bottom == 76);

  const Image poly = ApplyPolygonMask(src, diamond);
  CHECK(poly.width == 100 && poly.height == 80);
  CHECK(poly.row(40)[50 * 4 + 3] == 255);
  CHECK(poly.row(0)[0 * 4 + 3] == 0);
  CHECK(poly.row(0)[99 * 4 + 3] == 0);
  CHECK(poly.row(79)[99 * 4 + 3] == 0);

  int polyAaPixels = 0;
  for (int y = 0; y < poly.height; ++y) {
    const uint8_t* row = poly.row(y);
    for (int x = 0; x < poly.width; ++x) {
      const uint8_t a = row[x * 4 + 3];
      if (a > 0 && a < 255) ++polyAaPixels;
    }
  }
  CHECK(polyAaPixels > 20);
}

}  // namespace

int main() {
  TestColorConversions();
  TestColorHistoryRing();
  TestPixelRulerAndTwoPoints();
  TestEllipseAndPolygonMasks();
  std::cout << "color ruler tests passed\n";
  return 0;
}
