#pragma once
#include "ai.h"
#include <array>

namespace feather {

struct GroupedTranslationBlock {
  RECT bounds{};
  std::wstring sourceText;
  std::wstring translatedText;
  int lineCount{1};
  float averageLineHeight{0.0f};
};

// Groups vertically/horizontally coherent adjacent OCR lines with similar
// typography and background into natural paragraphs while keeping standalone
// labels, buttons, columns, and separated sections distinct.
std::vector<GroupedTranslationBlock> GroupTranslationBlocks(
    const Image& source,
    const std::vector<TranslationBlock>& blocks);

// Samples a clean border-ring background color (BGR) around bounds, rejecting
// outlier glyph strokes or edge artifacts.
std::array<uint8_t, 3> SampleBlockBackgroundBgr(const Image& source, const RECT& bounds);

// Selects a legible foreground color (BGR) meeting >= 4.5:1 WCAG contrast
// against the sampled background while preserving original ink hue when clear.
std::array<uint8_t, 3> SelectHighContrastForegroundBgr(
    const Image& source,
    const RECT& bounds,
    const std::array<uint8_t, 3>& backgroundBgr);

Image RenderTranslationOverlay(const Image& source,
                               const std::vector<TranslationBlock>& blocks);

Image RenderVisionTranslationOverlay(const Image& source,
                                     std::wstring_view translatedText);

}  // namespace feather
