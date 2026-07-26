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
  return ok ? 0 : 1;
}
