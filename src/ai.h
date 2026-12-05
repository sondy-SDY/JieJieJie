#pragma once
#include "config.h"
#include "image.h"

namespace feather {

struct AiProviderPreset {
  std::wstring id, name, endpoint, model, description;
  bool requiresApiKey{true};
  bool supportsVision{true};
  bool isAnthropic{false};
};

struct AiVisionPreset {
  std::wstring id;
  std::wstring nameEn;
  std::wstring nameZh;
  std::wstring promptEn;
  std::wstring promptZh;
  bool preferCodeOutput{false};
};

struct AiResult {
  bool ok{false};
  std::wstring text;
  std::wstring error;
  DWORD httpStatus{0};
  uint32_t latencyMs{0};
};

// 8 curated presets in v1.0: custom, deepseek, openai, siliconflow, openrouter, anthropic, ollama, lmstudio.
const std::vector<AiProviderPreset>& GetAiProviderPresets();
const AiProviderPreset* FindAiProviderPreset(std::wstring_view id);
bool IsValidAiEndpoint(std::wstring_view endpoint);
bool IsLoopbackEndpoint(std::wstring_view endpoint);

const std::vector<AiVisionPreset>& GetAiVisionPresets();
const AiVisionPreset* FindAiVisionPreset(std::wstring_view id);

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
// complete Responses / Chat Completions / Anthropic Messages URL.
std::wstring NormalizeAiEndpoint(std::wstring_view endpoint);
std::wstring ExtractAiResponseText(std::string_view json);
std::vector<std::wstring> ParseTranslationArray(std::string_view text);
TranslationResult TranslateImage(const Image& image, const Config& config);
std::vector<TranslationBlock> RunWindowsOcr(const Image& image, const Config& config,
                                            std::wstring& error);

using AiOcrProvider = std::function<std::vector<TranslationBlock>(
    const Image&, const Config&, std::wstring&)>;
void SetAiOcrProvider(AiOcrProvider provider);

// v1.0 AI connection check & multimodal AI Vision Studio prompts.
AiResult TestAiConnection(const Config& config, std::wstring_view overrideApiKey = {});
AiResult RunAiVisionPrompt(const Image& image,
                           std::wstring_view prompt,
                           const Config& config,
                           std::wstring_view ocrContext = {});

}  // namespace feather
