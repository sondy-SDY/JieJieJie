#pragma once
#include "config.h"
#include "image.h"

namespace feather {

struct AiProviderPreset {
  std::wstring id, name, endpoint, model, description;
};

const std::vector<AiProviderPreset>& GetAiProviderPresets();
const AiProviderPreset* FindAiProviderPreset(std::wstring_view id);
bool IsValidAiEndpoint(std::wstring_view endpoint);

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

// Accept either an OpenAI-compatible base URL (for example .../v1) or a
// complete Responses / Chat Completions URL. Base URLs resolve to Chat
// Completions because that is the broadly supported compatible API.
std::wstring NormalizeAiEndpoint(std::wstring_view endpoint);
std::wstring ExtractAiResponseText(std::string_view json);
std::vector<std::wstring> ParseTranslationArray(std::string_view text);
TranslationResult TranslateImage(const Image& image, const Config& config);
std::vector<TranslationBlock> RunWindowsOcr(const Image& image, const Config& config,
                                            std::wstring& error);

}  // namespace feather
