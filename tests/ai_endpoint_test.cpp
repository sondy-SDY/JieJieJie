#include "ai.h"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <atomic>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>

using namespace feather;

namespace {

bool Expect(bool condition, std::wstring_view scenario) {
  if (condition) return true;
  std::wcerr << L"FAIL " << scenario << L'\n';
  return false;
}

bool ExpectEq(std::wstring_view actual, std::wstring_view expected,
              std::wstring_view scenario) {
  if (actual == expected) return true;
  std::wcerr << L"FAIL " << scenario << L"\n  expected: " << expected
             << L"\n  actual:   " << actual << L'\n';
  return false;
}

struct ScopedOcrReset {
  ~ScopedOcrReset() { SetAiOcrProvider(nullptr); }
};

struct CapturedRequest {
  std::string method;
  std::string path;
  std::string rawHeaders;
  std::string body;
};

class LoopbackMockHttpServer final {
 public:
  LoopbackMockHttpServer() {
    WSADATA data{};
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0) return;
    wsa_ = true;
    listener_ = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listener_ == INVALID_SOCKET) return;
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    if (bind(listener_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR ||
        listen(listener_, 8) == SOCKET_ERROR) {
      closesocket(listener_);
      listener_ = INVALID_SOCKET;
      return;
    }
    int len = sizeof(addr);
    if (getsockname(listener_, reinterpret_cast<sockaddr*>(&addr), &len) == 0) {
      port_ = ntohs(addr.sin_port);
    }
    running_.store(true);
    worker_ = std::thread([this] { Serve(); });
  }

  ~LoopbackMockHttpServer() {
    running_.store(false);
    if (listener_ != INVALID_SOCKET) {
      shutdown(listener_, SD_BOTH);
      closesocket(listener_);
      listener_ = INVALID_SOCKET;
    }
    if (worker_.joinable()) worker_.join();
    if (wsa_) WSACleanup();
  }

  int port() const { return port_; }

  void SetNextResponse(int statusCode, std::string statusText, std::string jsonBody) {
    std::scoped_lock lock(mutex_);
    nextStatus_ = statusCode;
    nextStatusText_ = std::move(statusText);
    nextBody_ = std::move(jsonBody);
  }

  CapturedRequest LastRequest() const {
    std::scoped_lock lock(mutex_);
    return last_;
  }

 private:
  void Serve() {
    while (running_.load()) {
      SOCKET client = accept(listener_, nullptr, nullptr);
      if (client == INVALID_SOCKET) break;
      DWORD timeout = 2000;
      setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));
      std::string data;
      char buf[4096];
      size_t headerEnd = std::string::npos;
      while (data.size() < 2 * 1024 * 1024) {
        headerEnd = data.find("\r\n\r\n");
        if (headerEnd != std::string::npos) break;
        const int n = recv(client, buf, sizeof(buf), 0);
        if (n <= 0) break;
        data.append(buf, n);
      }
      if (headerEnd != std::string::npos) {
        size_t contentLength = 0;
        std::string headersLower = data.substr(0, headerEnd);
        for (char& c : headersLower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (const size_t clPos = headersLower.find("content-length:"); clPos != std::string::npos) {
          const size_t lineEnd = headersLower.find("\r\n", clPos);
          std::string val = headersLower.substr(clPos + 15,
              lineEnd == std::string::npos ? headersLower.size() - (clPos + 15) : lineEnd - (clPos + 15));
          try { contentLength = static_cast<size_t>(std::stoul(val)); } catch (...) {}
        }
        const size_t bodyStart = headerEnd + 4;
        while (data.size() - bodyStart < contentLength) {
          const int n = recv(client, buf, sizeof(buf), 0);
          if (n <= 0) break;
          data.append(buf, n);
        }

        CapturedRequest req;
        const size_t firstEnd = data.find("\r\n");
        const std::string firstLine = data.substr(0, firstEnd);
        const size_t sp1 = firstLine.find(' ');
        const size_t sp2 = sp1 == std::string::npos ? std::string::npos : firstLine.find(' ', sp1 + 1);
        if (sp1 != std::string::npos && sp2 != std::string::npos) {
          req.method = firstLine.substr(0, sp1);
          req.path = firstLine.substr(sp1 + 1, sp2 - sp1 - 1);
        }
        req.rawHeaders = data.substr(0, headerEnd);
        req.body = data.substr(bodyStart, std::min(contentLength, data.size() - bodyStart));

        int statusCode = 200;
        std::string statusText = "OK";
        std::string respBody = "{}";
        {
          std::scoped_lock lock(mutex_);
          last_ = std::move(req);
          statusCode = nextStatus_;
          statusText = nextStatusText_;
          respBody = nextBody_;
        }

        const std::string reply = "HTTP/1.1 " + std::to_string(statusCode) + " " + statusText +
            "\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: " +
            std::to_string(respBody.size()) + "\r\n\r\n" + respBody;
        send(client, reply.data(), static_cast<int>(reply.size()), 0);
      }
      shutdown(client, SD_SEND);
      closesocket(client);
    }
  }

  bool wsa_{false};
  SOCKET listener_{INVALID_SOCKET};
  int port_{0};
  std::atomic<bool> running_{false};
  std::thread worker_;
  mutable std::mutex mutex_;
  int nextStatus_{200};
  std::string nextStatusText_{"OK"};
  std::string nextBody_{"{}"};
  CapturedRequest last_;
};

Image MakeTinyTestImage() {
  Image img;
  img.width = 16;
  img.height = 16;
  img.pixels.assign(static_cast<size_t>(img.width) * img.height * 4, 240);
  for (int y = 4; y < 12; ++y) {
    uint8_t* row = img.row(y);
    for (int x = 4; x < 12; ++x) {
      row[x * 4 + 0] = 30;
      row[x * 4 + 1] = 60;
      row[x * 4 + 2] = 180;
      row[x * 4 + 3] = 255;
    }
  }
  return img;
}

std::string ToLowerCopy(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

}  // namespace

int wmain() {
  Gdiplus::GdiplusStartupInput gdipInput;
  ULONG_PTR gdipToken{};
  if (Gdiplus::GdiplusStartup(&gdipToken, &gdipInput, nullptr) != Gdiplus::Ok) {
    std::wcerr << L"FAIL GDI+ startup\n";
    return 1;
  }

  bool ok = true;

  // 1. All 8 built-in AI provider presets
  const auto& providers = GetAiProviderPresets();
  ok &= Expect(providers.size() == 8, L"8 built-in AI provider presets");

  const wchar_t* expectedIds[] = {
      L"custom", L"openai", L"deepseek", L"siliconflow",
      L"openrouter", L"anthropic", L"ollama", L"lmstudio"
  };
  for (const wchar_t* id : expectedIds) {
    const auto* preset = FindAiProviderPreset(id);
    ok &= Expect(preset != nullptr, std::wstring(L"preset exists: ") + id);
    if (preset && preset->id != L"custom") {
      ok &= Expect(IsValidAiEndpoint(preset->endpoint), std::wstring(L"valid preset endpoint: ") + id);
      ok &= Expect(!preset->model.empty(), std::wstring(L"non-empty preset model: ") + id);
    }
  }
  ok &= Expect(FindAiProviderPreset(L"unknown") == nullptr, L"unknown preset returns nullptr");
  ok &= Expect(FindAiProviderPreset(L"Anthropic") != nullptr, L"case-insensitive preset lookup");

  const auto* anthropic = FindAiProviderPreset(L"anthropic");
  ok &= Expect(anthropic && anthropic->isAnthropic && anthropic->supportsVision && anthropic->requiresApiKey &&
               anthropic->endpoint == L"https://api.anthropic.com/v1/messages",
               L"anthropic preset properties");
  const auto* ollama = FindAiProviderPreset(L"ollama");
  ok &= Expect(ollama && !ollama->requiresApiKey && IsLoopbackEndpoint(ollama->endpoint),
               L"ollama loopback no-key preset");
  const auto* lmstudio = FindAiProviderPreset(L"lmstudio");
  ok &= Expect(lmstudio && !lmstudio->requiresApiKey && IsLoopbackEndpoint(lmstudio->endpoint),
               L"lmstudio loopback no-key preset");
  const auto* deepseek = FindAiProviderPreset(L"deepseek");
  ok &= Expect(deepseek && !deepseek->supportsVision &&
               deepseek->endpoint == L"https://api.deepseek.com/v1/chat/completions",
               L"deepseek text-only preset");
  const auto* openrouter = FindAiProviderPreset(L"openrouter");
  ok &= Expect(openrouter && openrouter->supportsVision &&
               openrouter->endpoint == L"https://openrouter.ai/api/v1/chat/completions",
               L"openrouter preset");

  // 2. Endpoint validation & loopback detection
  ok &= Expect(IsValidAiEndpoint(L"http://127.0.0.1:8080/v1/chat/completions"), L"valid localhost IPv4");
  ok &= Expect(IsValidAiEndpoint(L"https://example.com/v1/chat/completions?api-version=2026"), L"valid with query");
  ok &= Expect(!IsValidAiEndpoint(L"file:///C:/test"), L"reject file scheme");
  ok &= Expect(!IsValidAiEndpoint(L"https://user:pass@example.com/v1"), L"reject embedded userinfo");
  ok &= Expect(!IsValidAiEndpoint(L"https://example.com/\r\nInjected: value"), L"reject CRLF injection");
  ok &= Expect(!IsValidAiEndpoint(L"https://example.com/v1#fragment"), L"reject fragment");
  ok &= Expect(!IsValidAiEndpoint(L"not a URL"), L"reject invalid URL");

  ok &= Expect(IsLoopbackEndpoint(L"http://localhost:11434/v1/chat/completions"), L"loopback localhost");
  ok &= Expect(IsLoopbackEndpoint(L"http://127.0.0.1:1234/v1/chat/completions"), L"loopback 127.0.0.1");
  ok &= Expect(IsLoopbackEndpoint(L"http://127.0.0.2:8080/v1"), L"loopback 127.0.0.2");
  ok &= Expect(IsLoopbackEndpoint(L"http://[::1]:11434/v1/chat/completions"), L"loopback IPv6 ::1");
  ok &= Expect(IsLoopbackEndpoint(L"https://sub.localhost:8443/v1/messages"), L"loopback .localhost");
  ok &= Expect(!IsLoopbackEndpoint(L"https://api.openai.com/v1/responses"), L"remote OpenAI not loopback");
  ok &= Expect(!IsLoopbackEndpoint(L"http://127.0.0.1.evil.com/v1/chat/completions"), L"reject 127.0.0.1 spoof");
  ok &= Expect(!IsLoopbackEndpoint(L"http://localhost.evil.com/v1/chat/completions"), L"reject localhost spoof");
  ok &= Expect(!IsLoopbackEndpoint(L"http://192.168.1.10:11434/v1/chat/completions"), L"LAN IP not loopback");

  // 3. Smart endpoint normalization
  ok &= ExpectEq(NormalizeAiEndpoint(L"https://api.deepseek.com"),
                 L"https://api.deepseek.com/chat/completions", L"bare root URL");
  ok &= ExpectEq(NormalizeAiEndpoint(L"https://api.deepseek.com/v1/"),
                 L"https://api.deepseek.com/v1/chat/completions", L"v1 base with trailing slash");
  ok &= ExpectEq(NormalizeAiEndpoint(L"https://openrouter.ai/api/v1"),
                 L"https://openrouter.ai/api/v1/chat/completions", L"openrouter api/v1 base");
  ok &= ExpectEq(NormalizeAiEndpoint(L"https://example.com/v1/?api-version=2026"),
                 L"https://example.com/v1/chat/completions?api-version=2026", L"preserve query params");
  ok &= ExpectEq(NormalizeAiEndpoint(L"   \r\n"), L"", L"blank endpoint");
  ok &= ExpectEq(NormalizeAiEndpoint(L"https://api.siliconflow.cn/v1"),
                 L"https://api.siliconflow.cn/v1/chat/completions", L"SiliconFlow v1 base");
  ok &= ExpectEq(NormalizeAiEndpoint(L" https://api.siliconflow.cn/v1/  "),
                 L"https://api.siliconflow.cn/v1/chat/completions", L"trim whitespace");
  ok &= ExpectEq(NormalizeAiEndpoint(L"https://api.siliconflow.cn/v1/chat/completions"),
                 L"https://api.siliconflow.cn/v1/chat/completions", L"preserve chat/completions");
  ok &= ExpectEq(NormalizeAiEndpoint(L"https://api.openai.com/v1/responses"),
                 L"https://api.openai.com/v1/responses", L"preserve responses");
  ok &= ExpectEq(NormalizeAiEndpoint(L"https://api.anthropic.com/v1/messages"),
                 L"https://api.anthropic.com/v1/messages", L"preserve anthropic messages");

  // 4. OCR language tag sanitization
  ok &= ExpectEq(NormalizeOcrLanguageTag(L"中文必要时用英文"), L"", L"reject invalid OCR text");
  ok &= ExpectEq(NormalizeOcrLanguageTag(L"auto"), L"", L"auto tag");
  ok &= ExpectEq(NormalizeOcrLanguageTag(L"中文"), L"zh-Hans", L"alias Chinese");
  ok &= ExpectEq(NormalizeOcrLanguageTag(L"英文"), L"en-US", L"alias English");
  ok &= ExpectEq(NormalizeOcrLanguageTag(L"zh-Hans-CN"), L"zh-Hans-CN", L"valid BCP-47 tag");
  ok &= ExpectEq(NormalizeOcrLanguageTag(L"en_US"), L"en-US", L"underscore normalized");

  // 5. Response parsing across OpenAI Chat, Responses, Anthropic Messages, Unicode & surrogate pairs
  const std::string chatJson =
      "{\"choices\":[{\"message\":{\"role\":\"assistant\","
      "\"reasoning_content\":\"Ignore \\\"content\\\":\\\"wrong\\\" inside reasoning\","
      "\"content\":\"```json\\n[\\\"启用超额\\\", \\\"剩余额度 \\\\uD83D\\\\uDE00\\\"]\\n```\"}}]}";
  const std::wstring extractedChat = ExtractAiResponseText(chatJson);
  auto parsed = ParseTranslationArray(WideToUtf8(extractedChat));
  ok &= Expect(parsed.size() == 2, L"Chat Completions array count");
  if (parsed.size() == 2) {
    ok &= ExpectEq(parsed[0], L"启用超额", L"first array item");
    ok &= ExpectEq(parsed[1], L"剩余额度 😀", L"surrogate pair item");
  }

  const std::string responsesJson =
      "{\"id\":\"resp_1\",\"output\":[{\"type\":\"message\",\"role\":\"assistant\","
      "\"content\":[{\"type\":\"output_text\",\"text\":\"Hello \\u4E16\\u754C\"}]}]}";
  ok &= ExpectEq(ExtractAiResponseText(responsesJson), L"Hello 世界",
                 L"OpenAI Responses API output[].content[].text + \\uXXXX");

  const std::string responsesTopLevelJson =
      "{\"id\":\"resp_2\",\"output_text\":\"Direct output text\"}";
  ok &= ExpectEq(ExtractAiResponseText(responsesTopLevelJson), L"Direct output text",
                 L"OpenAI Responses API top-level output_text");

  const std::string anthropicJson =
      "{\"id\":\"msg_1\",\"type\":\"message\",\"role\":\"assistant\",\"content\":["
      "{\"type\":\"thinking\",\"thinking\":\"internal chain of thought\"},"
      "{\"type\":\"text\",\"text\":\"Line 1 \\uD83D\\uDE80\"},"
      "{\"type\":\"text\",\"text\":\"Line 2\"}]}";
  ok &= ExpectEq(ExtractAiResponseText(anthropicJson), L"Line 1 🚀\nLine 2",
                 L"Anthropic Messages API content[].text skips thinking");

  auto noisy = ParseTranslationArray("note [1] prefix\n[\"第一行\",\"第二行\"]");
  ok &= Expect(noisy.size() == 2 && noisy[0] == L"第一行" && noisy[1] == L"第二行",
               L"ParseTranslationArray ignores non-string arrays");

  // 6. Curated AI Vision presets
  const auto& visionPresets = GetAiVisionPresets();
  ok &= Expect(visionPresets.size() == 7, L"7 curated AI Vision presets");
  const wchar_t* visionIds[] = {
      L"explain", L"summarize", L"extract_code", L"markdown_table",
      L"extract_latex", L"translate", L"describe_ui"
  };
  for (const wchar_t* id : visionIds) {
    const auto* vp = FindAiVisionPreset(id);
    ok &= Expect(vp != nullptr && !vp->nameEn.empty() && !vp->nameZh.empty() &&
                 !vp->promptEn.empty() && !vp->promptZh.empty(),
                 std::wstring(L"vision preset valid: ") + id);
  }
  ok &= Expect(FindAiVisionPreset(L"extract_code")->preferCodeOutput, L"extract_code prefers code");

  // 7. SetAiOcrProvider hook dispatch
  {
    ScopedOcrReset reset;
    int invoked = 0;
    SetAiOcrProvider([&invoked](const Image& img, const Config&, std::wstring& err) {
      ++invoked;
      err.clear();
      TranslationBlock b;
      b.bounds = RECT{0, 0, img.width, img.height};
      b.sourceText = L"Hooked OCR line";
      return std::vector<TranslationBlock>{b};
    });
    Config cfg;
    std::wstring ocrErr;
    const auto blocks = RunWindowsOcr(MakeTinyTestImage(), cfg, ocrErr);
    ok &= Expect(invoked == 1 && ocrErr.empty() && blocks.size() == 1 &&
                 blocks[0].sourceText == L"Hooked OCR line",
                 L"SetAiOcrProvider dispatches custom OCR provider");
  }

  // 8. End-to-end payload builder, header, and response/error parsing via loopback mock HTTP server
  LoopbackMockHttpServer mock;
  ok &= Expect(mock.port() > 0, L"mock loopback HTTP server started");
  if (mock.port() > 0) {
    const Image img = MakeTinyTestImage();
    const std::wstring baseUrl = L"http://127.0.0.1:" + std::to_wstring(mock.port());

    // 8a. Anthropic /v1/messages TestAiConnection + headers + payload
    {
      mock.SetNextResponse(200, "OK",
          "{\"id\":\"msg_test\",\"type\":\"message\",\"content\":[{\"type\":\"text\",\"text\":\"OK\"}]}");
      Config cfg;
      cfg.aiProvider = L"anthropic";
      cfg.aiEndpoint = baseUrl + L"/v1/messages";
      cfg.aiModel = L"claude-sonnet-4-20250514";
      const AiResult probe = TestAiConnection(cfg, L"sk-ant-test-key");
      const CapturedRequest req = mock.LastRequest();
      const std::string lowerHdr = ToLowerCopy(req.rawHeaders);
      ok &= Expect(probe.ok && probe.httpStatus == 200, L"Anthropic TestAiConnection succeeds");
      ok &= Expect(req.method == "POST" && req.path == "/v1/messages", L"Anthropic POST /v1/messages");
      ok &= Expect(lowerHdr.find("x-api-key: sk-ant-test-key") != std::string::npos,
                   L"Anthropic sends x-api-key");
      ok &= Expect(lowerHdr.find("anthropic-version: 2023-06-01") != std::string::npos,
                   L"Anthropic sends anthropic-version");
      ok &= Expect(lowerHdr.find("authorization:") == std::string::npos,
                   L"Anthropic omits Bearer header");
    }

    // 8b. Anthropic Vision payload with base64 PNG image block (no API key required on loopback)
    {
      mock.SetNextResponse(200, "OK",
          "{\"type\":\"message\",\"content\":[{\"type\":\"thinking\",\"thinking\":\"hmm\"},"
          "{\"type\":\"text\",\"text\":\"Blue square detected\"}]}");
      Config cfg;
      cfg.aiProvider = L"anthropic";
      cfg.aiEndpoint = baseUrl + L"/v1/messages";
      cfg.aiModel = L"claude-sonnet-4-20250514";
      const AiResult res = RunAiVisionPrompt(img, L"explain", cfg, L"Hint text");
      const CapturedRequest req = mock.LastRequest();
      ok &= Expect(res.ok && res.text == L"Blue square detected", L"Anthropic vision response parsed");
      ok &= Expect(req.body.find("\"type\":\"image\"") != std::string::npos &&
                   req.body.find("\"media_type\":\"image/png\"") != std::string::npos &&
                   req.body.find("\"type\":\"base64\"") != std::string::npos &&
                   req.body.find("Hint text") != std::string::npos,
                   L"Anthropic vision payload contains base64 PNG image + OCR hint");
    }

    // 8c. OpenAI Chat Completions vision payload (Ollama/loopback style, zero key)
    {
      mock.SetNextResponse(200, "OK",
          "{\"choices\":[{\"message\":{\"role\":\"assistant\",\"content\":\"```cpp\\nint x = 1;\\n```\"}}]}");
      Config cfg;
      cfg.aiProvider = L"ollama";
      cfg.aiEndpoint = baseUrl + L"/v1";  // also tests /v1 normalization!
      cfg.aiModel = L"llama3.2-vision";
      const AiResult res = RunAiVisionPrompt(img, L"extract_code", cfg);
      const CapturedRequest req = mock.LastRequest();
      const std::string lowerHdr = ToLowerCopy(req.rawHeaders);
      ok &= Expect(res.ok && res.text.find(L"int x = 1;") != std::wstring::npos,
                   L"OpenAI Chat vision response parsed");
      ok &= Expect(req.path == "/v1/chat/completions", L"Ollama /v1 normalized to /v1/chat/completions");
      ok &= Expect(req.body.find("\"image_url\":{\"url\":\"data:image/png;base64,") != std::string::npos,
                   L"Chat Completions payload uses data URI image_url");
      ok &= Expect(lowerHdr.find("authorization:") == std::string::npos,
                   L"Loopback without key omits Authorization header");
    }

    // 8d. OpenAI Responses API vision payload
    {
      mock.SetNextResponse(200, "OK",
          "{\"output\":[{\"type\":\"message\",\"content\":[{\"type\":\"output_text\",\"text\":\"Table ready\"}]}]}");
      Config cfg;
      cfg.aiProvider = L"openai";
      cfg.aiEndpoint = baseUrl + L"/v1/responses";
      cfg.aiModel = L"gpt-4o-mini";
      const AiResult res = RunAiVisionPrompt(img, L"markdown_table", cfg);
      const CapturedRequest req = mock.LastRequest();
      ok &= Expect(res.ok && res.text == L"Table ready", L"Responses API vision response parsed");
      ok &= Expect(req.body.find("\"type\":\"input_image\"") != std::string::npos &&
                   req.body.find("\"type\":\"input_text\"") != std::string::npos,
                   L"Responses API payload uses input_image + input_text");
    }

    // 8e. DeepSeek text-only graceful fallback to structured OCR text
    {
      ScopedOcrReset reset;
      SetAiOcrProvider([](const Image&, const Config&, std::wstring& err) {
        err.clear();
        TranslationBlock b;
        b.bounds = RECT{0, 0, 16, 16};
        b.sourceText = L"NullReferenceException at line 42";
        return std::vector<TranslationBlock>{b};
      });
      mock.SetNextResponse(200, "OK",
          "{\"choices\":[{\"message\":{\"content\":\"Check null pointer on line 42.\"}}]}");
      Config cfg;
      cfg.aiProvider = L"deepseek";
      cfg.aiEndpoint = baseUrl + L"/v1/chat/completions";
      cfg.aiModel = L"deepseek-chat";
      const AiResult res = RunAiVisionPrompt(img, L"explain", cfg);
      const CapturedRequest req = mock.LastRequest();
      ok &= Expect(res.ok && res.text == L"Check null pointer on line 42.",
                   L"DeepSeek text-only fallback succeeds");
      ok &= Expect(req.body.find("image_url") == std::string::npos &&
                   req.body.find("NullReferenceException at line 42") != std::string::npos,
                   L"DeepSeek text-only omits image_url and sends OCR text");
    }

    // 8f. Error extraction & zero API-key leakage
    {
      mock.SetNextResponse(401, "Unauthorized",
          "{\"type\":\"error\",\"error\":{\"type\":\"authentication_error\",\"message\":\"Invalid API key provided\"}}");
      Config cfg;
      cfg.aiProvider = L"openai";
      cfg.aiEndpoint = baseUrl + L"/v1/chat/completions";
      cfg.aiModel = L"gpt-4o-mini";
      const std::wstring secretKey = L"sk-super-secret-never-leak-98765";
      const AiResult res = TestAiConnection(cfg, secretKey);
      ok &= Expect(!res.ok && res.httpStatus == 401, L"401 error detected");
      ok &= Expect(res.error.find(L"Invalid API key provided") != std::wstring::npos,
                   L"Structured JSON error message extracted");
      ok &= Expect(res.error.find(secretKey) == std::wstring::npos,
                   L"API key is never leaked in error diagnostics");
    }

    // 8g. TranslateImage end-to-end with mock OCR + loopback AI
    {
      ScopedOcrReset reset;
      SetAiOcrProvider([](const Image&, const Config&, std::wstring& err) {
        err.clear();
        TranslationBlock b1{RECT{2, 2, 14, 7}, L"Hello", L""};
        TranslationBlock b2{RECT{2, 8, 14, 14}, L"World", L""};
        return std::vector<TranslationBlock>{b1, b2};
      });
      mock.SetNextResponse(200, "OK",
          "{\"choices\":[{\"message\":{\"content\":\"[\\\"你好\\\", \\\"世界\\\"]\"}}]}");
      Config cfg;
      cfg.aiProvider = L"ollama";
      cfg.aiEndpoint = baseUrl + L"/v1/chat/completions";
      cfg.aiModel = L"llama3.2-vision";
      cfg.targetLanguage = L"简体中文";
      const TranslationResult tr = TranslateImage(img, cfg);
      ok &= Expect(tr.ok && tr.usedLocalOcr && tr.blocks.size() == 2 &&
                   tr.blocks[0].translatedText == L"你好" &&
                   tr.blocks[1].translatedText == L"世界",
                   L"TranslateImage maps per-block translations cleanly");
    }
  }

  Gdiplus::GdiplusShutdown(gdipToken);
  return ok ? 0 : 1;
}
