#pragma once
#include "config.h"
#include "image.h"

namespace feather {

struct OverlapMatch {
  int rows{};
  double error{255.0};
  bool reliable{false};
};

struct ScrollAppendMatch {
  int previousTrim{};
  int nextStart{};
  int matchedRows{};
  double error{255.0};
  bool reliable{false};
};

OverlapMatch FindVerticalOverlap(const Image& previous, const Image& next);
Image StitchVertical(const std::vector<Image>& frames,
                     const std::vector<int>& overlaps);
ScrollAppendMatch FindScrollAppend(const Image& result, const Image& next);
Image AppendScrollFrame(const Image& result, const Image& next,
                        const ScrollAppendMatch& match);
bool AreScrollFramesEquivalent(const Image& previous, const Image& next);
std::optional<RECT> FindScrollableRegionAt(POINT screenPoint);
Image CaptureScrolling(const RECT& screenRect, const Config& config,
                       const std::function<void(int, int)>& progress = {},
                       const std::function<bool()>& shouldCancel = {});

}  // namespace feather
