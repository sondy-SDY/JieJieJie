#pragma once
#include "ai.h"

namespace feather {

Image RenderTranslationOverlay(const Image& source,
                               const std::vector<TranslationBlock>& blocks);

}  // namespace feather
