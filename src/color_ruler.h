#pragma once
#include "image.h"

namespace feather {

enum class ColorFormat : uint8_t {
  Hex,
  Rgb,
  Hsl,
  Hsv,
  Css
};

struct RgbColor {
  uint8_t r{};
  uint8_t g{};
  uint8_t b{};

  bool operator==(const RgbColor& other) const = default;
};

struct HslColor {
  int h{};  // 0..359 degrees
  int s{};  // 0..100 percent
  int l{};  // 0..100 percent

  bool operator==(const HslColor& other) const = default;
};

struct HsvColor {
  int h{};  // 0..359 degrees
  int s{};  // 0..100 percent
  int v{};  // 0..100 percent

  bool operator==(const HsvColor& other) const = default;
};

// Color conversion & formatting helpers
ColorFormat NextColorFormat(ColorFormat format);
std::wstring ColorFormatLabel(ColorFormat format);

std::wstring RgbToHex(uint8_t r, uint8_t g, uint8_t b);
std::wstring RgbToRgbCss(uint8_t r, uint8_t g, uint8_t b);
HslColor RgbToHsl(uint8_t r, uint8_t g, uint8_t b);
HsvColor RgbToHsv(uint8_t r, uint8_t g, uint8_t b);
std::wstring FormatHsl(HslColor hsl);
std::wstring FormatHsv(HsvColor hsv);
std::wstring FormatColor(uint8_t r, uint8_t g, uint8_t b, ColorFormat format);

// WCAG 2.1 contrast & pixel sampling helpers
double ColorLuminance(uint8_t r, uint8_t g, uint8_t b);
double ColorContrastRatio(RgbColor a, RgbColor b);
bool MeetsWcagAA(RgbColor fg, RgbColor bg, bool largeText = false);
bool MeetsWcagAAA(RgbColor fg, RgbColor bg, bool largeText = false);
RgbColor IdealTextColorOn(RgbColor bg);
bool SamplePixel(const Image& image, int x, int y, RgbColor* out);

// Most-recently-used 16-color palette ring buffer
class ColorHistoryRing final {
 public:
  static constexpr size_t kCapacity = 16;

  void Add(COLORREF color);
  void Add(uint8_t r, uint8_t g, uint8_t b);
  void LoadFrom(const std::vector<COLORREF>& colors);
  void Clear();

  size_t Size() const { return colors_.size(); }
  bool Empty() const { return colors_.empty(); }
  const std::vector<COLORREF>& Colors() const { return colors_; }

 private:
  std::vector<COLORREF> colors_;
};

// Shottr-style 4-way edge raycast measurement from (originX, originY).
// Interior span is [leftX, rightX) horizontally and [topY, bottomY) vertically.
// width  = rightX - leftX  = left + right + 1
// height = bottomY - topY  = top + bottom + 1
struct PixelEdgeMeasurement {
  int originX{};
  int originY{};
  int left{};
  int right{};
  int top{};
  int bottom{};
  int leftX{};
  int rightX{};
  int topY{};
  int bottomY{};
  int width{};
  int height{};
  bool hitLeft{false};
  bool hitRight{false};
  bool hitTop{false};
  bool hitBottom{false};
  bool valid{false};
};

// 2-point distance & angle measurement.
// dx = b.x - a.x, dy = b.y - a.y, diag = hypot(dx, dy), angleDeg = atan2(dy, dx) in degrees.
struct TwoPointMeasurement {
  int dx{};
  int dy{};
  double diag{};
  double angleDeg{};
};

PixelEdgeMeasurement MeasurePixelEdges(const Image& image, int x, int y, int threshold = 24);
TwoPointMeasurement MeasureTwoPoints(POINT a, POINT b);

// Alpha-preserving anti-aliased shape masks (straight BGRA output).
Image ApplyEllipseMask(const Image& source);
Image ApplyPolygonMask(const Image& source, const std::vector<POINT>& polygon);
RECT PolygonBoundingBox(const std::vector<POINT>& points);

}  // namespace feather
