#include "scroll_capture.h"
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

Image Pattern(int width, int height, uint32_t seed = 0) {
  Image image{width, height, {}};
  image.pixels.resize(static_cast<size_t>(width) * height * 4);
  for (int y = 0; y < height; ++y) for (int x = 0; x < width; ++x) {
    uint8_t* pixel = image.row(y) + x * 4;
    const uint32_t noise = (static_cast<uint32_t>(x + 17 + seed) * 2654435761u) ^
                           (static_cast<uint32_t>(y + 29 + seed * 13u) * 2246822519u);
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

Image TexturedStickyFrame(const Image& topHeader, const Image& content,
                          const Image& bottomFooter, int viewportHeight, int contentY) {
  Image frame{content.width, viewportHeight, {}};
  frame.pixels.resize(static_cast<size_t>(frame.width) * frame.height * 4);
  const int topH = topHeader.height;
  const int botH = bottomFooter.height;
  const int bodyH = viewportHeight - topH - botH;
  for (int y = 0; y < topH; ++y) {
    std::memcpy(frame.row(y), topHeader.row(y), frame.stride());
  }
  for (int y = 0; y < bodyH; ++y) {
    std::memcpy(frame.row(topH + y), content.row(contentY + y), frame.stride());
  }
  for (int y = 0; y < botH; ++y) {
    std::memcpy(frame.row(topH + bodyH + y), bottomFooter.row(y), frame.stride());
  }
  return frame;
}

Image Shifted(const Image& source, int shift) {
  Image result = source;
  for (int y = 0; y < source.height; ++y) {
    for (int x = 0; x < source.width; ++x) {
      const int from = std::clamp(x - shift, 0, source.width - 1);
      std::memcpy(result.row(y) + x * 4, source.row(y) + from * 4, 4);
    }
  }
  return result;
}

Image SparseDocumentFrame(int pageY) {
  Image frame{1024, 720, {}};
  frame.pixels.resize(static_cast<size_t>(frame.width) * frame.height * 4);
  for (int y = 0; y < frame.height; ++y) for (int x = 0; x < frame.width; ++x) {
    const int documentY = pageY + y;
    const int line = documentY / 48;
    const bool ink = documentY % 48 == 0 && x >= 300 &&
                      x < 380 + (line * 7) % 20;
    uint8_t* pixel = frame.row(y) + x * 4;
    pixel[0] = pixel[1] = pixel[2] = ink ? 32 : 250;
    pixel[3] = 255;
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
  CHECK(a.reliable && a.rows == 70);
  CHECK(b.reliable && b.rows == 110);
  CHECK(FindVerticalOverlap(first, first).rows == first.height);

  const Image sparseA = SparseDocumentFrame(0);
  const Image sparseB = SparseDocumentFrame(173);
  CHECK(AreScrollFramesEquivalent(sparseA, sparseA));
  CHECK(!AreScrollFramesEquivalent(sparseA, sparseB));
  Image localizedAnimation = sparseA;
  for (int y = 16; y < 32; ++y) for (int x = 500; x < 516; ++x) {
    uint8_t* pixel = localizedAnimation.row(y) + x * 4;
    pixel[0] = pixel[1] = pixel[2] = 80;
  }
  CHECK(AreScrollFramesEquivalent(sparseA, localizedAnimation));
  const ScrollAppendMatch sparseMatch = FindScrollAppend(sparseA, sparseB);
  CHECK(sparseMatch.reliable);
  CHECK(std::abs(sparseMatch.nextStart - (sparseA.height - 173)) <= 16);

  const Image stitched = StitchVertical({first, second, third}, {a.rows, b.rows});
  CHECK(Same(source, stitched));

  const Image longContent = Pattern(128, 500);
  const Image chromeA = ScrollingFrame(longContent, 0);
  const Image chromeB = ScrollingFrame(longContent, 100);
  const Image chromeC = ScrollingFrame(longContent, 200);
  const ScrollAppendMatch joinB = FindScrollAppend(chromeA, chromeB);
  CHECK(joinB.reliable && joinB.previousTrim == 20 && joinB.nextStart == 80);
  const Image combinedB = AppendScrollFrame(chromeA, chromeB, joinB);
  CHECK(combinedB.height == 300);
  const ScrollAppendMatch joinC = FindScrollAppend(combinedB, chromeC);
  CHECK(joinC.reliable && joinC.previousTrim == 20 && joinC.nextStart == 80);
  const Image combinedC = AppendScrollFrame(combinedB, chromeC, joinC);
  CHECK(combinedC.height == 400);

  const Image shiftedB = Shifted(chromeB, 1);
  const ScrollAppendMatch jittered = FindScrollAppend(chromeA, shiftedB);
  CHECK(jittered.reliable && jittered.nextStart == 80);

  Image dynamicFooter = chromeB;
  for (int y = 180; y < 200; ++y) for (int x = 0; x < dynamicFooter.width; ++x) {
    uint8_t* pixel = dynamicFooter.row(y) + x * 4;
    pixel[0] = static_cast<uint8_t>(x + y);
    pixel[1] = static_cast<uint8_t>(x * 3);
  }
  const ScrollAppendMatch dynamic = FindScrollAppend(chromeA, dynamicFooter);
  CHECK(dynamic.reliable && dynamic.nextStart == 80);

  // --- Scroll Capture v2 Tests ---
  const Image navbar = Pattern(160, 64, 101);
  const Image footer = Pattern(160, 40, 202);
  const Image docBody = Pattern(160, 600, 303);

  const Image f0 = TexturedStickyFrame(navbar, docBody, footer, 260, 0);
  const Image f1 = TexturedStickyFrame(navbar, docBody, footer, 260, 110);
  const Image f2 = TexturedStickyFrame(navbar, docBody, footer, 260, 220);
  const Image f3 = TexturedStickyFrame(navbar, docBody, footer, 260, 330);

  const StickyChrome chrome = DetectStickyChrome(f0, f1);
  CHECK(chrome.topRows == 64 && chrome.bottomRows == 40);

  ScrollStitcher stitcher;
  CHECK(stitcher.FeedFrame(f0) == ScrollFeedStatus::FirstFrame);
  CHECK(stitcher.FeedFrame(f0) == ScrollFeedStatus::Duplicate);
  CHECK(stitcher.FeedFrame(f0) == ScrollFeedStatus::Duplicate);
  CHECK(stitcher.DuplicatesSkipped() == 2);
  CHECK(stitcher.FrameCount() == 1);

  CHECK(stitcher.FeedFrame(f1) == ScrollFeedStatus::Accepted);
  CHECK(stitcher.DetectedStickyTop() == 64);
  CHECK(stitcher.DetectedStickyBottom() == 40);
  CHECK(stitcher.FeedFrame(f1) == ScrollFeedStatus::Duplicate);
  CHECK(stitcher.FeedFrame(f2) == ScrollFeedStatus::Accepted);
  CHECK(stitcher.FeedFrame(f3) == ScrollFeedStatus::Accepted);
  CHECK(stitcher.FrameCount() == 4);
  CHECK(stitcher.DuplicatesSkipped() == 3);

  const Image& finalImg = stitcher.Result();
  CHECK(finalImg.width == 160 && finalImg.height == 590);
  CHECK(Same(CropImage(finalImg, RECT{0, 0, 160, 64}), navbar));
  CHECK(Same(CropImage(finalImg, RECT{0, 64, 160, 550}),
             CropImage(docBody, RECT{0, 0, 160, 486})));
  CHECK(Same(CropImage(finalImg, RECT{0, 550, 160, 590}), footer));

  std::cout << "scroll stitch tests passed\n";
  return 0;
}
