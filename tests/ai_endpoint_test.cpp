#include "ai.h"
#include <iostream>

using namespace feather;

namespace {

bool Expect(std::wstring_view actual, std::wstring_view expected,
            std::wstring_view scenario) {
  if (actual == expected) return true;
  std::wcerr << L"FAIL " << scenario << L"\n  expected: " << expected
             << L"\n  actual:   " << actual << L'\n';
  return false;
}

}  // namespace

int wmain() {
  bool ok = true;
  ok &= Expect(NormalizeAiEndpoint(L"https://api.deepseek.com"),
               L"https://api.deepseek.com/chat/completions", L"DeepSeek root URL");
  ok &= Expect(NormalizeAiEndpoint(L"https://api.deepseek.com/v1/"),
               L"https://api.deepseek.com/v1/chat/completions", L"DeepSeek v1 base");
  ok &= Expect(NormalizeAiEndpoint(L"https://example.com/v1/?api-version=2026"),
               L"https://example.com/v1/chat/completions?api-version=2026", L"preserve query parameters");
  ok &= Expect(NormalizeAiEndpoint(L"   \r\n"), L"", L"blank endpoint");
  const auto* deepseek = FindAiProviderPreset(L"deepseek");
  ok &= deepseek && deepseek->model == L"deepseek-flash" &&
        IsValidAiEndpoint(deepseek->endpoint);
  ok &= !FindAiProviderPreset(L"unknown");
  ok &= GetAiProviderPresets().size() == 4;
  ok &= IsValidAiEndpoint(L"http://127.0.0.1:8080/v1/chat/completions");
  ok &= IsValidAiEndpoint(L"https://example.com/v1/chat/completions?api-version=2026");
  ok &= !IsValidAiEndpoint(L"file:///C:/test");
  ok &= !IsValidAiEndpoint(L"https://user:pass@example.com/v1");
  ok &= !IsValidAiEndpoint(L"https://example.com/\r\nInjected: value");
  ok &= !IsValidAiEndpoint(L"https://example.com/v1#fragment");
  ok &= !IsValidAiEndpoint(L"not a URL");
  ok &= Expect(NormalizeAiEndpoint(L"https://api.siliconflow.cn/v1"),
               L"https://api.siliconflow.cn/v1/chat/completions",
               L"SiliconFlow base URL");
  ok &= Expect(NormalizeAiEndpoint(L" https://api.siliconflow.cn/v1/  "),
               L"https://api.siliconflow.cn/v1/chat/completions",
               L"whitespace and trailing slash");
  ok &= Expect(NormalizeAiEndpoint(L"https://api.siliconflow.cn/v1/chat/completions"),
               L"https://api.siliconflow.cn/v1/chat/completions",
               L"complete Chat Completions URL");
  ok &= Expect(NormalizeAiEndpoint(L"https://api.openai.com/v1/responses"),
               L"https://api.openai.com/v1/responses",
               L"complete Responses URL");

  // OCR language tag sanitization (guards against invalid natural-language prompts)
  ok &= Expect(NormalizeOcrLanguageTag(L"中文必要时用英文"), L"", L"reject invalid OCR text");
  ok &= Expect(NormalizeOcrLanguageTag(L"auto"), L"", L"auto tag");
  ok &= Expect(NormalizeOcrLanguageTag(L"中文"), L"zh-Hans", L"alias Chinese");
  ok &= Expect(NormalizeOcrLanguageTag(L"英文"), L"en-US", L"alias English");
  ok &= Expect(NormalizeOcrLanguageTag(L"zh-Hans-CN"), L"zh-Hans-CN", L"valid BCP-47 tag");
  ok &= Expect(NormalizeOcrLanguageTag(L"en_US"), L"en-US", L"underscore normalized");

  // JSON response & array parsing resilience
  const std::string chatJson =
      "{\"choices\":[{\"message\":{\"role\":\"assistant\","
      "\"reasoning_content\":\"Ignore \\\"content\\\":\\\"wrong\\\" inside reasoning\","
      "\"content\":\"```json\\n[\\\"启用超额\\\", \\\"剩余额度 \\\\uD83D\\\\uDE00\\\"]\\n```\"}}]}";
  const std::wstring extracted = ExtractAiResponseText(chatJson);
  auto parsed = ParseTranslationArray(WideToUtf8(extracted));
  ok &= parsed.size() == 2;
  if (parsed.size() == 2) {
    ok &= Expect(parsed[0], L"启用超额", L"first array item");
    ok &= Expect(parsed[1], L"剩余额度 😀", L"surrogate pair item");
  }
  auto noisy = ParseTranslationArray("note [1] prefix\n[\"第一行\",\"第二行\"]");
  ok &= noisy.size() == 2 && noisy[0] == L"第一行" && noisy[1] == L"第二行";
  return ok ? 0 : 1;
}
