#include "image_edit.h"
#include <iostream>

using namespace feather;

namespace {

bool Check(bool cond, const char* msg) {
  if (!cond) {
    std::cerr << "FAIL [image_edit]: " << msg << '\n';
    return false;
  }
  return true;
}

Image Solid(int width, int height, uint8_t value) {
  Image image{width, height, {}};
  image.pixels.resize(static_cast<size_t>(width) * static_cast<size_t>(height) * 4, value);
  for (size_t i = 3; i < image.pixels.size(); i += 4) image.pixels[i] = 255;
  return image;
}

}  // namespace

int main() {
  bool ok = true;

  Image image = Solid(20, 10, 10);
  DrawImageLine(image, POINT{1, 1}, POINT{18, 8}, RGB(240, 20, 30), 3, 255);
  const uint8_t* center = image.row(5) + 10 * 4;
  ok &= Check(center[2] > 200 && center[1] < 40, "DrawImageLine red center pixel");

  DrawImageRectangle(image, RECT{2, 2, 8, 7}, RGB(20, 230, 40), 2, 255);
  ok &= Check(image.row(2)[4 * 4 + 1] > 200, "DrawImageRectangle green top border");

  DrawImageArrow(image, POINT{1, 9}, POINT{18, 2}, RGB(30, 80, 250), 2, 255);
  ok &= Check(image.row(2)[18 * 4 + 0] > 180, "DrawImageArrow blue tip");

  Image blocks = Solid(12, 12, 0);
  for (int y = 0; y < 12; ++y) {
    for (int x = 0; x < 12; ++x) {
      blocks.row(y)[x * 4] = static_cast<uint8_t>(x * 10 + y);
    }
  }
  PixelateImageRect(blocks, RECT{0, 0, 12, 12}, 6);
  ok &= Check(blocks.row(0)[0] == blocks.row(5)[5 * 4], "PixelateImageRect uniform 6x6 block");
  ok &= Check(blocks.row(0)[0] != blocks.row(0)[6 * 4], "PixelateImageRect distinct neighbor block");

  // Bridge to fast Gaussian blur
  Image stripe = Solid(32, 16, 0);
  for (int y = 0; y < 16; ++y) {
    for (int x = 16; x < 32; ++x) {
      uint8_t* px = stripe.row(y) + static_cast<size_t>(x) * 4;
      px[0] = px[1] = px[2] = 240;
    }
  }
  BlurImageRect(stripe, RECT{4, 2, 28, 14}, 6);
  ok &= Check(stripe.row(8)[15 * 4] > 20 && stripe.row(8)[16 * 4] < 220,
              "BlurImageRect softens sharp step edge");
  ok &= Check(stripe.row(0)[0] == 0 && stripe.row(0)[31 * 4] == 240,
              "BlurImageRect leaves outside rect untouched");

  // Rotations & flips
  Image rotated = RotateImageClockwise(image);
  ok &= Check(rotated.width == image.height && rotated.height == image.width,
              "RotateImageClockwise dimensions");
  ok &= Check(std::memcmp(rotated.row(0) + static_cast<size_t>(rotated.width - 1) * 4,
                          image.row(0), 4) == 0,
              "RotateImageClockwise corner mapping");

  Image back = RotateImageCounterClockwise(rotated);
  ok &= Check(back.width == image.width && back.height == image.height &&
                  back.pixels == image.pixels,
              "RotateImageCounterClockwise inverse of CW");

  Image rot180 = RotateImage180(image);
  Image twiceCw = RotateImageClockwise(rotated);
  ok &= Check(rot180.pixels == twiceCw.pixels, "RotateImage180 equals 2x CW");

  Image flippedH = FlipImageHorizontal(image);
  Image flippedV = FlipImageVertical(flippedH);
  ok &= Check(flippedV.pixels == rot180.pixels, "FlipH + FlipV equals Rotate180");

  if (!ok) return 1;
  std::cout << "image edit tests passed\n";
  return 0;
}
