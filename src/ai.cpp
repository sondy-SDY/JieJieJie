#include "ai.h"
#include <array>
#include <fstream>
#include <cwctype>
#include <wincrypt.h>

#define FEATHER_WIDEN2(x) L##x
#define FEATHER_WIDEN(x) FEATHER_WIDEN2(x)

namespace feather {
namespace {

std::wstring ExecutableDirectory() {
  std::vector<wchar_t> buffer(32768);
  DWORD size = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
  return fs::path(std::wstring(buffer.data(), size)).parent_path().wstring();
}

std::string JsonEscape(std::wstring_view source) {
  const std::string utf8 = WideToUtf8(source);
  std::string result;
  result.reserve(utf8.size() + 32);
  for (unsigned char ch : utf8) {
    switch (ch) {
      case '\"': result += "\\\""; break;
      case '\\': result += "\\\\"; break;
      case '\b': result += "\\b"; break;
      case '\f': result += "\\f"; break;
      case '\n': result += "\\n"; break;
      case '\r': result += "\\r"; break;
      case '\t': result += "\\t"; break;
      default:
        if (ch < 0x20) {
          char escaped[8]{};
          sprintf_s(escaped, "\\u%04x", ch);
          result += escaped;
        } else result.push_back(static_cast<char>(ch));
    }
  }
  return result;
}

std::string TextArrayJson(const std::vector<TranslationBlock>& blocks) {
  std::string result = "[";
  for (size_t i = 0; i < blocks.size(); ++i) {
    if (i) result += ',';
    result += "\"" + JsonEscape(blocks[i].sourceText) + "\"";
  }
  return result + "]";
}

void AppendUtf8(std::string& output, uint32_t value) {
  if (value <= 0x7f) output.push_back(static_cast<char>(value));
  else if (value <= 0x7ff) {
    output.push_back(static_cast<char>(0xc0 | (value >> 6)));
    output.push_back(static_cast<char>(0x80 | (value & 0x3f)));
  } else {
    output.push_back(static_cast<char>(0xe0 | (value >> 12)));
    output.push_back(static_cast<char>(0x80 | ((value >> 6) & 0x3f)));
    output.push_back(static_cast<char>(0x80 | (value & 0x3f)));
  }
}

std::optional<std::wstring> ParseStringAt(std::string_view json, size_t quote) {
  if (quote >= json.size() || json[quote] != '\"') return std::nullopt;
  std::string result;
  for (size_t i = quote + 1; i < json.size(); ++i) {
    char ch = json[i];
    if (ch == '\"') return Utf8ToWide(result);
    if (ch != '\\') { result.push_back(ch); continue; }
    if (++i >= json.size()) break;
    switch (json[i]) {
      case '\"': result.push_back('\"'); break;
      case '\\': result.push_back('\\'); break;
      case '/': result.push_back('/'); break;
      case 'b': result.push_back('\b'); break;
      case 'f': result.push_back('\f'); break;
      case 'n': result.push_back('\n'); break;
      case 'r': result.push_back('\r'); break;
      case 't': result.push_back('\t'); break;
      case 'u': {
        if (i + 4 >= json.size()) return std::nullopt;
        uint32_t value = 0;
        for (int n = 0; n < 4; ++n) {
          const char h = json[++i];
          value = (value << 4) | (h >= '0' && h <= '9' ? h - '0' :
              h >= 'a' && h <= 'f' ? h - 'a' + 10 : h >= 'A' && h <= 'F' ? h - 'A' + 10 : 0);
        }
        AppendUtf8(result, value);
        break;
      }
      default: result.push_back(json[i]);
    }
  }
  return std::nullopt;
}

std::vector<std::wstring> ParseStringArray(std::string_view json) {
  std::vector<std::wstring> result;
  size_t at = json.find('[');
  if (at == std::string_view::npos) return result;
  ++at;
  while (at < json.size()) {
    while (at < json.size() && (json[at] == ' ' || json[at] == '\r' ||
           json[at] == '\n' || json[at] == '\t' || json[at] == ',')) ++at;
    if (at >= json.size() || json[at] == ']') return result;
    if (json[at] != '"') return {};
    const size_t quote = at;
    auto value = ParseStringAt(json, quote);
    if (!value) return {};
    result.push_back(std::move(*value));
    ++at;
    bool escaped = false;
    while (at < json.size()) {
      if (!escaped && json[at] == '"') { ++at; break; }
      if (!escaped && json[at] == '\\') escaped = true;
      else escaped = false;
      ++at;
    }
  }
  return {};
}

std::wstring DecodeBase64Text(std::string_view encoded) {
  if (encoded.empty()) return {};
  DWORD size = 0;
  if (!CryptStringToBinaryA(encoded.data(), static_cast<DWORD>(encoded.size()),
      CRYPT_STRING_BASE64, nullptr, &size, nullptr, nullptr) || !size) return {};
  std::vector<uint8_t> bytes(size);
  if (!CryptStringToBinaryA(encoded.data(), static_cast<DWORD>(encoded.size()),
      CRYPT_STRING_BASE64, bytes.data(), &size, nullptr, nullptr)) return {};
  return Utf8ToWide(std::string_view(reinterpret_cast<const char*>(bytes.data()), size));
}

std::vector<TranslationBlock> ParseOcrLines(std::string_view output) {
  std::vector<TranslationBlock> blocks;
  size_t start = 0;
  while (start < output.size()) {
    const size_t end = output.find('\n', start);
    std::string_view line = output.substr(start,
        end == std::string_view::npos ? output.size() - start : end - start);
    if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
    std::array<std::string_view, 5> fields{};
    size_t fieldStart = 0;
    bool valid = true;
    for (size_t i = 0; i < 4; ++i) {
      const size_t tab = line.find('\t', fieldStart);
      if (tab == std::string_view::npos) { valid = false; break; }
      fields[i] = line.substr(fieldStart, tab - fieldStart);
      fieldStart = tab + 1;
    }
    if (valid) {
      fields[4] = line.substr(fieldStart);
      try {
        TranslationBlock block;
        block.bounds.left = std::stoi(std::string(fields[0]));
        block.bounds.top = std::stoi(std::string(fields[1]));
        block.bounds.right = block.bounds.left + std::stoi(std::string(fields[2]));
        block.bounds.bottom = block.bounds.top + std::stoi(std::string(fields[3]));
        block.sourceText = DecodeBase64Text(fields[4]);
        if (IsUsefulRect(block.bounds) && !block.sourceText.empty()) blocks.push_back(std::move(block));
      } catch (...) {
      }
    }
    if (end == std::string_view::npos) break;
    start = end + 1;
  }
  return blocks;
}

std::optional<std::wstring> JsonValue(std::string_view json, std::string_view key,
                                      size_t start = 0) {
  const std::string needle = "\"" + std::string(key) + "\"";
  size_t at = json.find(needle, start);
  while (at != std::string_view::npos) {
    at = json.find(':', at + needle.size());
    if (at == std::string_view::npos) return std::nullopt;
    ++at;
    while (at < json.size() && (json[at] == ' ' || json[at] == '\r' || json[at] == '\n' || json[at] == '\t')) ++at;
    if (at < json.size() && json[at] == '\"') return ParseStringAt(json, at);
    at = json.find(needle, at);
  }
  return std::nullopt;
}

std::wstring ExtractResponseText(const std::string& json) {
  size_t outputType = json.find("output_text");
  if (outputType != std::string::npos) {
    if (auto text = JsonValue(json, "text", outputType); text) return *text;
  }
  size_t message = json.find("\"message\"");
  if (message != std::string::npos) {
    if (auto content = JsonValue(json, "content", message); content) return *content;
  }
  if (auto text = JsonValue(json, "output_text"); text) return *text;
  return {};
}

struct HttpResult { DWORD status{}; std::string body; std::wstring error; };

HttpResult PostJson(std::wstring_view url, std::wstring_view key, const std::string& body) {
  HttpResult result;
  URL_COMPONENTSW parts{sizeof(parts)};
  wchar_t host[512]{}, path[4096]{};
  parts.lpszHostName = host; parts.dwHostNameLength = _countof(host);
  parts.lpszUrlPath = path; parts.dwUrlPathLength = _countof(path);
  std::wstring copy(url);
  if (!WinHttpCrackUrl(copy.c_str(), 0, 0, &parts)) {
    result.error = L"AI endpoint URL 无效"; return result;
  }
  HINTERNET session = WinHttpOpen(L"JieJieJie/" FEATHER_WIDEN(JIEJIEJIE_VERSION),
      WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
      WINHTTP_NO_PROXY_BYPASS, 0);
  if (!session) { result.error = GetLastErrorText(); return result; }
  WinHttpSetTimeouts(session, 10000, 10000, 30000, 60000);
  HINTERNET connection = WinHttpConnect(session,
      std::wstring(parts.lpszHostName, parts.dwHostNameLength).c_str(), parts.nPort, 0);
  const std::wstring requestPath(parts.lpszUrlPath, parts.dwUrlPathLength);
  HINTERNET request = connection ? WinHttpOpenRequest(connection, L"POST", requestPath.c_str(),
      nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
      parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0) : nullptr;
  std::wstring headers = L"Content-Type: application/json\r\nAuthorization: Bearer " +
                         std::wstring(key) + L"\r\n";
  BOOL sent = request && WinHttpSendRequest(request, headers.c_str(), static_cast<DWORD>(-1),
      const_cast<char*>(body.data()), static_cast<DWORD>(body.size()),
      static_cast<DWORD>(body.size()), 0) && WinHttpReceiveResponse(request, nullptr);
  if (!sent) {
    result.error = L"AI 请求失败：" + GetLastErrorText();
  } else {
    DWORD size = sizeof(result.status);
    WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        nullptr, &result.status, &size, nullptr);
    for (;;) {
      DWORD available = 0;
      if (!WinHttpQueryDataAvailable(request, &available) || available == 0) break;
      const size_t old = result.body.size();
      result.body.resize(old + available);
      DWORD read = 0;
      if (!WinHttpReadData(request, result.body.data() + old, available, &read)) break;
      result.body.resize(old + read);
    }
  }
  if (request) WinHttpCloseHandle(request);
  if (connection) WinHttpCloseHandle(connection);
  WinHttpCloseHandle(session);
  return result;
}

std::string BuildPayload(const Image& image, const Config& config,
                         const std::vector<TranslationBlock>& blocks) {
  const bool hasText = !blocks.empty();
  const std::wstring instruction = hasText
      ? L"你是嵌入截图工具的翻译引擎。把输入 JSON 数组的每个字符串翻译为" +
        config.targetLanguage +
        L"，输出等长且顺序一一对应的 JSON 字符串数组。译文要简洁、长度尽量接近原文；数字、URL、代码、品牌名保持原样。只输出 JSON 数组，不要 Markdown 或解释。"
      : L"你是精确的截图翻译器。识别并翻译为" + config.targetLanguage +
        L"。保持段落、列表、数字、代码和专有名词；只输出译文，不解释。";
  const bool chat = config.aiEndpoint.find(L"chat/completions") != std::wstring::npos;
  const std::string recognized = TextArrayJson(blocks);
  std::string dataUrl;
  if (!hasText) {
    const auto png = EncodePng(image);
    dataUrl = "data:image/png;base64," + WideToUtf8(Base64Encode(png));
  }
  if (chat) {
    std::string payload = "{\"model\":\"" + JsonEscape(config.aiModel) + "\",\"messages\":[{\"role\":\"user\",\"content\":";
    if (hasText) {
      payload += "\"" + JsonEscape(instruction) + "\\n\\n" + JsonEscape(Utf8ToWide(recognized)) + "\"";
    } else {
      payload += "[{\"type\":\"text\",\"text\":\"" + JsonEscape(instruction) +
                 "\"},{\"type\":\"image_url\",\"image_url\":{\"url\":\"" + dataUrl + "\"}}]";
    }
    return payload + "}]}";
  }
  std::string payload = "{\"model\":\"" + JsonEscape(config.aiModel) +
      "\",\"input\":[{\"role\":\"user\",\"content\":[{\"type\":\"input_text\",\"text\":\"" +
      JsonEscape(instruction) + (hasText ? "\\n\\n" + JsonEscape(Utf8ToWide(recognized)) : "") + "\"}";
  if (!hasText) payload += ",{\"type\":\"input_image\",\"image_url\":\"" + dataUrl + "\",\"detail\":\"high\"}";
  return payload + "]}]}";
}

}  // namespace

std::wstring NormalizeAiEndpoint(std::wstring_view endpoint) {
  const size_t first = endpoint.find_first_not_of(L" \t\r\n");
  if (first == std::wstring_view::npos) return {};
  const size_t last = endpoint.find_last_not_of(L" \t\r\n");
  std::wstring normalized(endpoint.substr(first, last - first + 1));
  while (normalized.size() > 8 && normalized.back() == L'/') normalized.pop_back();
  if (normalized.size() >= 3 && normalized.compare(normalized.size() - 3, 3, L"/v1") == 0) {
    normalized += L"/chat/completions";
  }
  return normalized;
}

std::vector<TranslationBlock> RunWindowsOcr(const Image& image, const Config& config,
                                            std::wstring& error) {
  const fs::path temp = Config::DataDirectory() /
      (L"ocr-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()) + L".png");
  if (!SavePng(image, temp)) { error = L"无法写入 OCR 临时图片"; return {}; }
  fs::path script = fs::path(ExecutableDirectory()) / L"scripts" / L"windows-ocr.ps1";
  if (!fs::exists(script)) script = fs::path(ExecutableDirectory()).parent_path().parent_path().parent_path() / L"scripts" / L"windows-ocr.ps1";
  if (!fs::exists(script)) {
    std::error_code ignored; fs::remove(temp, ignored);
    error = L"找不到 scripts/windows-ocr.ps1"; return {};
  }
  SECURITY_ATTRIBUTES security{sizeof(security), nullptr, TRUE};
  HANDLE readPipe{}, writePipe{};
  if (!CreatePipe(&readPipe, &writePipe, &security, 0)) { error = GetLastErrorText(); return {}; }
  SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);
  std::wstring command = L"powershell.exe -NoLogo -NoProfile -NonInteractive -ExecutionPolicy Bypass -File " +
      QuoteArg(script.wstring()) + L" -ImagePath " + QuoteArg(temp.wstring());
  if (!config.ocrLanguage.empty()) command += L" -Language " + QuoteArg(config.ocrLanguage);
  STARTUPINFOW startup{sizeof(startup)};
  startup.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
  startup.wShowWindow = SW_HIDE;
  startup.hStdOutput = writePipe;
  startup.hStdError = writePipe;
  startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
  PROCESS_INFORMATION process{};
  BOOL created = CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE,
      CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process);
  CloseHandle(writePipe);
  std::string output;
  if (created) {
    char buffer[4096];
    const ULONGLONG deadline = GetTickCount64() + 15000;
    for (;;) {
      DWORD available = 0;
      if (PeekNamedPipe(readPipe, nullptr, 0, nullptr, &available, nullptr) && available) {
        DWORD read = 0;
        if (ReadFile(readPipe, buffer, std::min<DWORD>(sizeof(buffer), available), &read, nullptr) && read)
          output.append(buffer, read);
      }
      if (WaitForSingleObject(process.hProcess, 20) == WAIT_OBJECT_0) {
        while (PeekNamedPipe(readPipe, nullptr, 0, nullptr, &available, nullptr) && available) {
          DWORD read = 0;
          if (!ReadFile(readPipe, buffer, std::min<DWORD>(sizeof(buffer), available), &read, nullptr) || !read) break;
          output.append(buffer, read);
        }
        break;
      }
      if (GetTickCount64() >= deadline) {
        TerminateProcess(process.hProcess, 1); error = L"本地 OCR 超时"; break;
      }
    }
    DWORD exitCode = 1; GetExitCodeProcess(process.hProcess, &exitCode);
    if (exitCode != 0 && error.empty()) error = Utf8ToWide(output);
    CloseHandle(process.hThread); CloseHandle(process.hProcess);
  } else error = L"无法启动 Windows OCR：" + GetLastErrorText();
  CloseHandle(readPipe);
  std::error_code ignored; fs::remove(temp, ignored);
  if (!error.empty()) return {};
  auto blocks = ParseOcrLines(output);
  if (blocks.empty()) error = L"Windows OCR 没有识别到可替换的文字";
  return blocks;
}

TranslationResult TranslateImage(const Image& image, const Config& config) {
  TranslationResult result;
  if (image.empty()) { result.error = L"没有可翻译的截图"; return result; }
  std::wstring key = config.LoadApiKey();
  if (key.empty()) {
    result.error = L"尚未配置 AI API Key。请打开设置；Key 会用 Windows DPAPI 加密保存。";
    return result;
  }
  std::wstring ocrError;
  result.blocks = RunWindowsOcr(image, config, ocrError);
  result.usedLocalOcr = !result.blocks.empty();
  if (!result.usedLocalOcr) {
    result.error = ocrError.empty() ? L"没有识别到可替换的文字" : std::move(ocrError);
    return result;
  }
  if (result.usedLocalOcr) {
    for (const auto& block : result.blocks) {
      if (!result.recognizedText.empty()) result.recognizedText += L'\n';
      result.recognizedText += block.sourceText;
    }
  }
  Config requestConfig = config;
  requestConfig.aiEndpoint = NormalizeAiEndpoint(config.aiEndpoint);
  if (requestConfig.aiEndpoint.empty()) {
    result.error = L"AI Endpoint 不能为空";
    return result;
  }
  const std::string payload = BuildPayload(image, requestConfig, result.blocks);
  HttpResult response = PostJson(requestConfig.aiEndpoint, key, payload);
  if (!response.error.empty()) { result.error = response.error; return result; }
  if (response.status < 200 || response.status >= 300) {
    auto message = JsonValue(response.body, "message");
    result.error = L"AI 返回 HTTP " + std::to_wstring(response.status) +
                   (message ? L"：" + *message : L"");
    if (response.status == 404) {
      result.error += L"。请检查 Endpoint；OpenAI 兼容服务通常使用 /v1/chat/completions";
    }
    return result;
  }
  const std::wstring responseText = ExtractResponseText(response.body);
  if (responseText.empty()) { result.error = L"AI 返回成功，但没有找到译文字段"; return result; }
  if (!result.blocks.empty()) {
    auto translated = ParseStringArray(WideToUtf8(responseText));
    if (translated.size() != result.blocks.size()) {
      result.error = L"AI 返回的逐行译文数量与 OCR 结果不一致，请重试";
      return result;
    }
    for (size_t i = 0; i < result.blocks.size(); ++i) {
      result.blocks[i].translatedText = std::move(translated[i]);
      if (!result.text.empty()) result.text += L'\n';
      result.text += result.blocks[i].translatedText;
    }
  } else {
    result.text = responseText;
  }
  result.ok = true;
  return result;
}

}  // namespace feather
