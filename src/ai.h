#pragma once
#include "config.h"
#include "image.h"

namespace feather {

struct TranslationBlock {
  RECT bounds{};
  std::wstring sourceText;
  std::wstring translatedText;
};

struct TranslationResult {
  bool ok{false};
  std::wstring text;
  std::wstring error;
  bool usedLocalOcr{false};
  std::wstring recognizedText;
  std::vector<TranslationBlock> blocks;
};

TranslationResult TranslateImage(const Image& image, const Config& config);
std::vector<TranslationBlock> RunWindowsOcr(const Image& image, const Config& config,
                                            std::wstring& error);

}  // namespace feather
