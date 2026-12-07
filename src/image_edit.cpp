#include "image_edit.h"

namespace feather {
namespace {

void BlendPixel(Image& image, int x, int y, COLORREF color, BYTE alpha) {
  if (x < 0 || y < 0 || x >= image.width || y >= image.height) return;
  uint8_t* pixel = image.row(y) + static_cast<size_t>(x) * 4;
  const int inverse = 255 - alpha;
  pixel[0] = static_cast<uint8_t>((GetBValue(color) * alpha + pixel[0] * inverse) / 255);
  pixel[1] = static_cast<uint8_t>((GetGValue(color) * alpha + pixel[1] * inverse) / 255);
  pixel[2] = static_cast<uint8_t>((GetRValue(color) * alpha + pixel[2] * inverse) / 255);
  pixel[3] = 255;
}

void Stamp(Image& image, int x, int y, COLORREF color, int radius, BYTE alpha) {
  const int radiusSquared = radius * radius;
  for (int dy = -radius; dy <= radius; ++dy) {
    for (int dx = -radius; dx <= radius; ++dx) {
      if (dx * dx + dy * dy <= radiusSquared) BlendPixel(image, x + dx, y + dy, color, alpha);
    }
  }
}

}  // namespace

void DrawImageLine(Image& image, POINT from, POINT to, COLORREF color,
                   int thickness, BYTE alpha) {
  if (image.empty()) return;
  const int radius = std::max(1, thickness) / 2;
  int x = from.x;
  int y = from.y;
  const int dx = std::abs(to.x - from.x);
  const int sx = from.x < to.x ? 1 : -1;
  const int dy = -std::abs(to.y - from.y);
  const int sy = from.y < to.y ? 1 : -1;
  int error = dx + dy;
  for (;;) {
    Stamp(image, x, y, color, radius, alpha);
    if (x == to.x && y == to.y) break;
    const int twice = error * 2;
    if (twice >= dy) {
      error += dy;
      x += sx;
    }
    if (twice <= dx) {
      error += dx;
      y += sy;
    }
  }
}

void DrawImageRectangle(Image& image, RECT rect, COLORREF color,
                        int thickness, BYTE alpha) {
  rect = NormalizeRect(POINT{rect.left, rect.top}, POINT{rect.right, rect.bottom});
  DrawImageLine(image, POINT{rect.left, rect.top}, POINT{rect.right, rect.top}, color, thickness, alpha);
  DrawImageLine(image, POINT{rect.right, rect.top}, POINT{rect.right, rect.bottom}, color, thickness, alpha);
  DrawImageLine(image, POINT{rect.right, rect.bottom}, POINT{rect.left, rect.bottom}, color, thickness, alpha);
  DrawImageLine(image, POINT{rect.left, rect.bottom}, POINT{rect.left, rect.top}, color, thickness, alpha);
}

void DrawImageArrow(Image& image, POINT from, POINT to, COLORREF color,
                    int thickness, BYTE alpha) {
  DrawImageLine(image, from, to, color, thickness, alpha);
  const double dx = static_cast<double>(to.x - from.x);
  const double dy = static_cast<double>(to.y - from.y);
  const double length = std::hypot(dx, dy);
  if (length < 2.0) return;
  const double head = std::clamp(length * 0.22, 10.0, 34.0);
  const double angle = std::atan2(dy, dx);
  constexpr double wing = 0.62;
  const POINT left{to.x - static_cast<LONG>(std::lround(head * std::cos(angle - wing))),
                   to.y - static_cast<LONG>(std::lround(head * std::sin(angle - wing)))};
  const POINT right{to.x - static_cast<LONG>(std::lround(head * std::cos(angle + wing))),
                    to.y - static_cast<LONG>(std::lround(head * std::sin(angle + wing)))};
  DrawImageLine(image, to, left, color, thickness, alpha);
  DrawImageLine(image, to, right, color, thickness, alpha);
}

void PixelateImageRect(Image& image, RECT rect, int blockSize) {
  ApplyMosaicBlur(image, rect, std::clamp(blockSize, 3, 64));
}

void BlurImageRect(Image& image, RECT rect, int radius) {
  ApplyFastGaussianBlur(image, rect, radius);
}

Image RotateImageClockwise(const Image& source) {
  if (source.empty()) return {};
  Image result{source.height, source.width, {}};
  result.pixels.resize(static_cast<size_t>(result.width) * static_cast<size_t>(result.height) * 4);
  for (int y = 0; y < source.height; ++y) {
    for (int x = 0; x < source.width; ++x) {
      std::memcpy(result.row(x) + static_cast<size_t>(result.width - 1 - y) * 4,
                  source.row(y) + static_cast<size_t>(x) * 4, 4);
    }
  }
  return result;
}

Image RotateImageCounterClockwise(const Image& source) {
  if (source.empty()) return {};
  Image result{source.height, source.width, {}};
  result.pixels.resize(static_cast<size_t>(result.width) * static_cast<size_t>(result.height) * 4);
  for (int y = 0; y < source.height; ++y) {
    for (int x = 0; x < source.width; ++x) {
      std::memcpy(result.row(result.height - 1 - x) + static_cast<size_t>(y) * 4,
                  source.row(y) + static_cast<size_t>(x) * 4, 4);
    }
  }
  return result;
}

Image RotateImage180(const Image& source) {
  if (source.empty()) return {};
  Image result{source.width, source.height, {}};
  result.pixels.resize(source.pixels.size());
  for (int y = 0; y < source.height; ++y) {
    const uint8_t* srcRow = source.row(y);
    uint8_t* dstRow = result.row(source.height - 1 - y);
    for (int x = 0; x < source.width; ++x) {
      std::memcpy(dstRow + static_cast<size_t>(source.width - 1 - x) * 4,
                  srcRow + static_cast<size_t>(x) * 4, 4);
    }
  }
  return result;
}

}  // namespace feather
