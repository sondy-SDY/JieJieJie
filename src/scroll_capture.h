#pragma once
#include "config.h"
#include "image.h"

namespace feather {

struct OverlapMatch {
  int rows{};
  double error{255.0};
  bool reliable{false};
};

struct StickyChrome {
  int topRows{};
  int bottomRows{};
};

struct ScrollAppendMatch {
  int previousTrim{};
  int nextStart{};
  int matchedRows{};
  double error{255.0};
  bool reliable{false};
  int stickyTop{};
  int stickyBottom{};
};

enum class ScrollFeedStatus : uint8_t {
  FirstFrame,
  Accepted,
  Duplicate,
  NoOverlap,
  HeightLimitReached,
  Invalid
};

struct ScrollCaptureOptions {
  HINSTANCE instance{};
  HWND owner{};
  bool startManualAssist{false};
  bool showHud{true};
  bool includeCursor{false};
  std::function<void(int frameCount, int maxFrames, int totalHeight, bool manualAssist)> progress;
  std::function<bool()> shouldCancel;
};

// Detects sticky top header and sticky bottom footer rows shared between consecutive frames.
StickyChrome DetectStickyChrome(const Image& previous, const Image& next);

OverlapMatch FindVerticalOverlap(const Image& previous, const Image& next);
Image StitchVertical(const std::vector<Image>& frames,
                     const std::vector<int>& overlaps);
ScrollAppendMatch FindScrollAppend(const Image& result, const Image& next,
                                   int stickyTopHint = -1, int stickyBottomHint = -1);
Image AppendScrollFrame(const Image& result, const Image& next,
                        const ScrollAppendMatch& match);
bool AreScrollFramesEquivalent(const Image& previous, const Image& next);
std::optional<RECT> FindScrollableRegionAt(POINT screenPoint);

// Stateful incremental stitcher shared by Auto-Scroll, Manual Scroll Assist, and headless tests.
class ScrollStitcher final {
 public:
  explicit ScrollStitcher(int maxHeight = 60000);
  void Reset(int maxHeight = 60000);

  ScrollFeedStatus FeedFrame(const Image& frame);

  const Image& Result() const { return result_; }
  const Image& LastFrame() const { return lastFrame_; }
  int FrameCount() const { return frameCount_; }
  int DuplicatesSkipped() const { return duplicatesSkipped_; }
  int DetectedStickyTop() const { return stickyTop_; }
  int DetectedStickyBottom() const { return stickyBottom_; }
  bool Empty() const { return result_.empty(); }

 private:
  int maxHeight_{60000};
  Image result_;
  Image lastFrame_;
  int frameCount_{0};
  int duplicatesSkipped_{0};
  int stickyTop_{0};
  int stickyBottom_{0};
};

// Scroll Capture v2 with docked WDA_EXCLUDEFROMCAPTURE live preview strip + Manual Assist toggle.
Image CaptureScrollingV2(const RECT& screenRect, const Config& config,
                         const ScrollCaptureOptions& options = {});

// Backward-compatible wrapper calling CaptureScrollingV2.
Image CaptureScrolling(const RECT& screenRect, const Config& config,
                       const std::function<void(int, int)>& progress = {},
                       const std::function<bool()>& shouldCancel = {});

}  // namespace feather
