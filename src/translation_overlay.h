#pragma once
#include "ai.h"

namespace feather {

Image RenderTranslationOverlay(const Image& source,
                               const std::vector<TranslationBlock>& blocks);

Image RenderVisionTranslationOverlay(const Image& source,
                                     std::wstring_view translatedText);

}  // namespace feather
