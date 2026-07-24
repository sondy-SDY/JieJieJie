#include "scroll_capture.h"
#include <cassert>
#include <iostream>

using namespace feather;

Image Pattern(int width, int height) {
  Image image{width, height, {}};
  image.pixels.resize(static_cast<size_t>(width) * height * 4);
  for (int y = 0; y < height; ++y) for (int x = 0; x < width; ++x) {
    uint8_t* pixel = image.row(y) + x * 4;
    const uint32_t noise = (static_cast<uint32_t>(x + 17) * 2654435761u) ^
                           (static_cast<uint32_t>(y + 29) * 2246822519u);
    pixel[0] = static_cast<uint8_t>(noise);
    pixel[1] = static_cast<uint8_t>(noise >> 8);
    pixel[2] = static_cast<uint8_t>(noise >> 16);
    pixel[3] = 255;
  }
  return image;
}

bool Same(const Image& a, const Image& b) {
  return a.width == b.width && a.height == b.height && a.pixels == b.pixels;
}

Image ScrollingFrame(const Image& content, int contentY) {
  Image frame{content.width, 200, {}};
  frame.pixels.resize(static_cast<size_t>(frame.width) * frame.height * 4);
  for (int y = 0; y < frame.height; ++y) {
    if (y >= 20 && y < 180) {
      std::memcpy(frame.row(y), content.row(contentY + y - 20), frame.stride());
    } else {
      for (int x = 0; x < frame.width; ++x) {
        uint8_t* pixel = frame.row(y) + x * 4;
        pixel[0] = y < 20 ? 32 : 51;
        pixel[1] = y < 20 ? 48 : 39;
        pixel[2] = y < 20 ? 67 : 28;
        pixel[3] = 255;
      }
    }
  }
  return frame;
}

int main() {
  const Image source = Pattern(128, 420);
  const Image first = CropImage(source, RECT{0, 0, 128, 200});
  const Image second = CropImage(source, RECT{0, 130, 128, 330});
  const Image third = CropImage(source, RECT{0, 220, 128, 420});

  const OverlapMatch a = FindVerticalOverlap(first, second);
  const OverlapMatch b = FindVerticalOverlap(second, third);
  assert(a.reliable && a.rows == 70);
  assert(b.reliable && b.rows == 110);
  assert(FindVerticalOverlap(first, first).rows == first.height);

  const Image stitched = StitchVertical({first, second, third}, {a.rows, b.rows});
  assert(Same(source, stitched));

  // Fixed headers and footers should be kept once while the content between
  // them grows, matching modern browser and chat application behavior.
  const Image longContent = Pattern(128, 500);
  const Image chromeA = ScrollingFrame(longContent, 0);
  const Image chromeB = ScrollingFrame(longContent, 100);
  const Image chromeC = ScrollingFrame(longContent, 200);
  const ScrollAppendMatch joinB = FindScrollAppend(chromeA, chromeB);
  assert(joinB.reliable && joinB.previousTrim == 20 && joinB.nextStart == 80);
  const Image combinedB = AppendScrollFrame(chromeA, chromeB, joinB);
  assert(combinedB.height == 300);
  const ScrollAppendMatch joinC = FindScrollAppend(combinedB, chromeC);
  assert(joinC.reliable && joinC.previousTrim == 20 && joinC.nextStart == 80);
  const Image combinedC = AppendScrollFrame(combinedB, chromeC, joinC);
  assert(combinedC.height == 400);
  std::cout << "scroll stitch tests passed\n";
  return 0;
}
