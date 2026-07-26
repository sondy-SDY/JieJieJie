#include "image_edit.h"
#include <cassert>
#include <iostream>

using namespace feather;

Image Solid(int width, int height, uint8_t value) {
  Image image{width, height, {}};
  image.pixels.resize(static_cast<size_t>(width) * height * 4, value);
  for (size_t i = 3; i < image.pixels.size(); i += 4) image.pixels[i] = 255;
  return image;
}

int main() {
  Image image = Solid(20, 10, 10);
  DrawImageLine(image, POINT{1, 1}, POINT{18, 8}, RGB(240, 20, 30), 3, 255);
  const uint8_t* center = image.row(5) + 10 * 4;
  if (!(center[2] > 200 && center[1] < 40)) return 1;

  DrawImageRectangle(image, RECT{2, 2, 8, 7}, RGB(20, 230, 40), 2, 255);
  assert(image.row(2)[4 * 4 + 1] > 200);

  Image blocks = Solid(12, 12, 0);
  for (int y = 0; y < 12; ++y) for (int x = 0; x < 12; ++x) {
    blocks.row(y)[x * 4] = static_cast<uint8_t>(x * 10 + y);
  }
  PixelateImageRect(blocks, RECT{0, 0, 12, 12}, 6);
  assert(blocks.row(0)[0] == blocks.row(5)[5 * 4]);
  assert(blocks.row(0)[0] != blocks.row(0)[6 * 4]);

  Image rotated = RotateImageClockwise(image);
  assert(rotated.width == image.height && rotated.height == image.width);
  assert(std::memcmp(rotated.row(0) + (rotated.width - 1) * 4, image.row(0), 4) == 0);
  std::cout << "image edit tests passed\n";
  return 0;
}
