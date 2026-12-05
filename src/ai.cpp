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
  if (value <= 0x7f) {
    output.push_back(static_cast<char>(value));
  } else if (value <= 0x7ff) {
    output.push_back(static_cast<char>(0xc0 | (value >> 6)));
    output.push_back(static_cast<char>(0x80 | (value & 0x3f)));
  } else if (value <= 0xffff) {
    output.push_back(static_cast<char>(0xe0 | (value >> 12)));
    output.push_back(static_cast<char>(0x80 | ((value >> 6) & 0x3f)));
    output.push_back(static_cast<char>(0x80 | (value & 0x3f)));
  } else if (value <= 0x10ffff) {
    output.push_back(static_cast<char>(0xf0 | (value >> 18)));
    output.push_back(static_cast<char>(0x80 | ((value >> 12) & 0x3f)));
    output.push_back(static_cast<char>(0x80 | ((value >> 6) & 0x3f)));
    output.push_back(static_cast<char>(0x80 | (value & 0x3f)));
  }
}

bool ParseHex4(std::string_view json, size_t at, uint32_t& out) {
  if (at + 4 > json.size()) return false;
  uint32_t value = 0;
  for (size_t n = 0; n < 4; ++n) {
    const char h = json[at + n];
    if (h >= '0' && h <= '9') value = (value << 4) | static_cast<uint32_t>(h - '0');
    else if (h >= 'a' && h <= 'f') value = (value << 4) | static_cast<uint32_t>(h - 'a' + 10);
    else if (h >= 'A' && h <= 'F') value = (value << 4) | static_cast<uint32_t>(h - 'A' + 10);
    else return false;
  }
  out = value;
  return true;
}

std::optional<std::wstring> ParseStringAt(std::string_view json, size_t quote, size_t* endQuote = nullptr) {
  if (quote >= json.size() || json[quote] != '\"') return std::nullopt;
  std::string result;
  for (size_t i = quote + 1; i < json.size(); ++i) {
    char ch = json[i];
    if (ch == '\"') {
      if (endQuote) *endQuote = i;
      return Utf8ToWide(result);
    }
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
        uint32_t value = 0;
        if (!ParseHex4(json, i + 1, value)) return std::nullopt;
        i += 4;
        if (value >= 0xd800 && value <= 0xdbff && i + 6 < json.size() &&
            json[i + 1] == '\\' && json[i + 2] == 'u') {
          uint32_t low = 0;
          if (ParseHex4(json, i + 3, low) && low >= 0xdc00 && low <= 0xdfff) {
            value = 0x10000 + (((value - 0xd800) << 10) | (low - 0xdc00));
            i += 6;
          }
        }
        AppendUtf8(result, value);
        break;
      }
      default: result.push_back(json[i]);
    }
  }
  return std::nullopt;
}

size_t SkipJsonWhitespace(std::string_view json, size_t at) {
  while (at < json.size() && (json[at] == ' ' || json[at] == '\r' ||
         json[at] == '\n' || json[at] == '\t')) ++at;
  return at;
}

// String-aware key scanner so keys embedded inside string values cannot match.
size_t FindJsonKey(std::string_view json, std::string_view key, size_t start = 0) {
  for (size_t i = start; i < json.size(); ++i) {
    if (json[i] != '\"') continue;
    size_t endQuote = i;
    auto token = ParseStringAt(json, i, &endQuote);
    if (!token) return std::string_view::npos;
    size_t after = SkipJsonWhitespace(json, endQuote + 1);
    if (after < json.size() && json[after] == ':' && WideToUtf8(*token) == key) {
      return after + 1;
    }
    i = endQuote;
  }
  return std::string_view::npos;
}

std::vector<std::wstring> TryParseStringArrayFrom(std::string_view json, size_t openBracket) {
  std::vector<std::wstring> result;
  if (openBracket >= json.size() || json[openBracket] != '[') return result;
  size_t at = openBracket + 1;
  while (at < json.size()) {
    at = SkipJsonWhitespace(json, at);
    if (at < json.size() && json[at] == ',') { ++at; at = SkipJsonWhitespace(json, at); }
    if (at >= json.size()) return {};
    if (json[at] == ']') return result;
    if (json[at] != '\"') return {};
    size_t endQuote = at;
    auto value = ParseStringAt(json, at, &endQuote);
    if (!value) return {};
    result.push_back(std::move(*value));
    at = endQuote + 1;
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
  size_t pos = start;
  while ((pos = FindJsonKey(json, key, pos)) != std::string_view::npos) {
    const size_t at = SkipJsonWhitespace(json, pos);
    if (at < json.size() && json[at] == '\"') return ParseStringAt(json, at);
  }
  return std::nullopt;
}

std::wstring TrimWide(std::wstring value) {
  const size_t start = value.find_first_not_of(L" \t\r\n");
  if (start == std::wstring::npos) return {};
  return value.substr(start, value.find_last_not_of(L" \t\r\n") - start + 1);
}

struct HttpResult { DWORD status{}; std::string body; std::wstring error; };

HttpResult PostJson(std::wstring_view url, std::wstring_view key, const std::string& body) {
  HttpResult result;
  URL_COMPONENTSW parts{sizeof(parts)};
  wchar_t host[512]{}, path[4096]{};
  wchar_t extra[4096]{};
  parts.lpszHostName = host; parts.dwHostNameLength = _countof(host);
  parts.lpszUrlPath = path; parts.dwUrlPathLength = _countof(path);
  parts.lpszExtraInfo = extra; parts.dwExtraInfoLength = _countof(extra);
  std::wstring copy(url);
  if (!IsValidAiEndpoint(copy) || !WinHttpCrackUrl(copy.c_str(), 0, 0, &parts) ||
      key.find_first_of(L"\r\n") != std::wstring_view::npos) {
    result.error = L"AI endpoint URL 无效"; return result;
  }
  HINTERNET session = WinHttpOpen(L"JieJieJie/" FEATHER_WIDEN(JIEJIEJIE_VERSION),
      WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
      WINHTTP_NO_PROXY_BYPASS, 0);
  if (!session) { result.error = GetLastErrorText(); return result; }
  WinHttpSetTimeouts(session, 10000, 10000, 30000, 60000);
  HINTERNET connection = WinHttpConnect(session,
      std::wstring(parts.lpszHostName, parts.dwHostNameLength).c_str(), parts.nPort, 0);
  const std::wstring requestPath = std::wstring(parts.lpszUrlPath, parts.dwUrlPathLength) +
      std::wstring(parts.lpszExtraInfo, parts.dwExtraInfoLength);
  HINTERNET request = connection ? WinHttpOpenRequest(connection, L"POST", requestPath.c_str(),
      nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
      parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0) : nullptr;
  // Do not forward a bearer key through automatic redirects.
  const DWORD redirect = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
  if (request) WinHttpSetOption(request, WINHTTP_OPTION_REDIRECT_POLICY,
      const_cast<DWORD*>(&redirect), sizeof(redirect));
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
      if (!WinHttpQueryDataAvailable(request, &available)) {
        result.error = L"读取 AI 响应失败：" + GetLastErrorText(); break;
      }
      if (available == 0) break;
      if (result.body.size() + available > 16 * 1024 * 1024) {
        result.error = L"AI 响应超过 16 MB，请缩小翻译区域"; break;
      }
      const size_t old = result.body.size();
      result.body.resize(old + available);
      DWORD read = 0;
      if (!WinHttpReadData(request, result.body.data() + old, available, &read)) {
        result.error = L"读取 AI 响应中断：" + GetLastErrorText(); break;
      }
      if (!read) { result.body.resize(old); break; }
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
      ? L"你是嵌入截图工具的翻译引擎。输入是包含 " + std::to_wstring(blocks.size()) +
        L" 个字符串的 JSON 数组。请将每个字符串逐条翻译为" + config.targetLanguage +
        L"，输出长度严格为 " + std::to_wstring(blocks.size()) +
        L" 且顺序一一对应的 JSON 字符串数组。不要合并或拆分条目；译文要简洁自然、长度尽量接近原文；数字、URL、代码、品牌名保持原样。只输出纯 JSON 数组，不要 Markdown 代码块或任何解释。"
      : L"你是精确的截图翻译器。识别图片中的全部可读文字并翻译为" + config.targetLanguage +
        L"。保持原有段落、列表结构、数字、代码和专有名词；只输出译文，不解释。";
  const bool chat = config.aiEndpoint.find(L"chat/completions") != std::wstring::npos;
  const std::string recognized = TextArrayJson(blocks);
  std::string dataUrl;
  if (!hasText) {
    const auto png = EncodePng(image);
    dataUrl = "data:image/png;base64," + WideToUtf8(Base64Encode(png));
  }
  if (chat) {
    std::string payload = "{\"model\":\"" + JsonEscape(config.aiModel) +
        "\",\"stream\":false,\"messages\":[{\"role\":\"user\",\"content\":";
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

const std::vector<AiProviderPreset>& GetAiProviderPresets() {
  static const std::vector<AiProviderPreset> presets{
    {L"custom", L"自定义 / 兼容接口", L"", L"", L"保留并手动配置服务地址与模型"},
    {L"deepseek", L"DeepSeek", L"https://api.deepseek.com/v1/chat/completions",
     L"deepseek-flash", L"DeepSeek 官方接口；支持本地 OCR 原位替换与多模态识图直译"},
    {L"openai", L"OpenAI", L"https://api.openai.com/v1/responses",
     L"gpt-5.6-terra", L"Responses 接口；请填写账号可用模型"},
    {L"siliconflow", L"硅基流动", L"https://api.siliconflow.cn/v1/chat/completions",
     L"tencent/Hunyuan-MT-7B", L"兼容 Chat Completions；请确认模型在账号中可用"}
  };
  return presets;
}

const AiProviderPreset* FindAiProviderPreset(std::wstring_view id) {
  const auto& presets = GetAiProviderPresets();
  const auto found = std::find_if(presets.begin(), presets.end(),
      [id](const AiProviderPreset& preset) { return preset.id == id; });
  return found == presets.end() ? nullptr : &*found;
}

bool IsValidAiEndpoint(std::wstring_view endpoint) {
  if (endpoint.empty() || endpoint.find_first_of(L" \t\r\n#") != std::wstring_view::npos) return false;
  std::wstring url(endpoint);
  URL_COMPONENTSW parts{sizeof(parts)};
  parts.dwHostNameLength = parts.dwUserNameLength = parts.dwPasswordLength = 1;
  if (!WinHttpCrackUrl(url.c_str(), 0, 0, &parts) || !parts.dwHostNameLength ||
      parts.dwUserNameLength || parts.dwPasswordLength) return false;
  return parts.nScheme == INTERNET_SCHEME_HTTP || parts.nScheme == INTERNET_SCHEME_HTTPS;
}

std::wstring NormalizeAiEndpoint(std::wstring_view endpoint) {
  const size_t first = endpoint.find_first_not_of(L" \t\r\n");
  if (first == std::wstring_view::npos) return {};
  const size_t last = endpoint.find_last_not_of(L" \t\r\n");
  std::wstring normalized(endpoint.substr(first, last - first + 1));
  const size_t suffixAt = normalized.find_first_of(L"?#");
  const std::wstring suffix = suffixAt == std::wstring::npos ? L"" : normalized.substr(suffixAt);
  if (suffixAt != std::wstring::npos) normalized.resize(suffixAt);
  while (normalized.size() > 8 && normalized.back() == L'/') normalized.pop_back();
  const size_t scheme = normalized.find(L"://");
  if ((scheme != std::wstring::npos && normalized.find(L'/', scheme + 3) == std::wstring::npos) ||
      (normalized.size() >= 3 && normalized.compare(normalized.size() - 3, 3, L"/v1") == 0)) {
    normalized += L"/chat/completions";
  }
  return normalized + suffix;
}

std::wstring ExtractAiResponseText(std::string_view json) {
  const size_t outputType = json.find("\"output_text\"");
  if (outputType != std::string_view::npos) {
    if (auto text = JsonValue(json, "text", outputType); text && !text->empty()) return *text;
  }
  const size_t message = FindJsonKey(json, "message");
  if (message != std::string_view::npos) {
    if (auto content = JsonValue(json, "content", message); content && !content->empty()) return *content;
  }
  if (auto content = JsonValue(json, "content"); content && !content->empty()) return *content;
  if (auto text = JsonValue(json, "output_text"); text && !text->empty()) return *text;
  return {};
}

std::vector<std::wstring> ParseTranslationArray(std::string_view text) {
  size_t pos = 0;
  while ((pos = text.find('[', pos)) != std::string_view::npos) {
    auto candidate = TryParseStringArrayFrom(text, pos);
    if (!candidate.empty()) return candidate;
    ++pos;
  }
  return {};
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
  const std::wstring ocrLang = NormalizeOcrLanguageTag(config.ocrLanguage);
  std::wstring command = L"powershell.exe -NoLogo -NoProfile -NonInteractive -ExecutionPolicy Bypass -File " +
      QuoteArg(script.wstring()) + L" -ImagePath " + QuoteArg(temp.wstring());
  if (!ocrLang.empty()) command += L" -Language " + QuoteArg(ocrLang);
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
  return ParseOcrLines(output);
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
  if (!ocrError.empty()) {
    result.error = std::move(ocrError);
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
  if (!IsValidAiEndpoint(requestConfig.aiEndpoint)) {
    result.error = L"AI Endpoint 无效，请填写完整的 HTTP(S) 接口地址";
    return result;
  }
  const std::string payload = BuildPayload(image, requestConfig, result.blocks);
  HttpResult response = PostJson(requestConfig.aiEndpoint, key, payload);
  if (!response.error.empty()) { result.error = response.error; return result; }
  if (response.status < 200 || response.status >= 300) {
    auto message = JsonValue(response.body, "message");
    if (!message || message->empty()) {
      std::wstring raw = TrimWide(Utf8ToWide(response.body));
      if (raw.size() > 220) raw.resize(220);
      if (!raw.empty()) message = raw;
    }
    if (!result.usedLocalOcr) {
      result.error = L"本地 OCR 未识别到文字，尝试直接识图也失败（HTTP " +
                     std::to_wstring(response.status) +
                     (message ? L"：" + *message : L"") + L"）";
      return result;
    }
    result.error = L"AI 返回 HTTP " + std::to_wstring(response.status) +
                   (message ? L"：" + *message : L"");
    if (response.status == 404) {
      result.error += L"。请检查 Endpoint；OpenAI 兼容服务通常使用 /v1/chat/completions";
    }
    return result;
  }
  const std::wstring responseText = ExtractAiResponseText(response.body);
  if (responseText.empty()) { result.error = L"AI 返回成功，但没有找到译文字段"; return result; }
  if (!result.blocks.empty()) {
    auto translated = ParseTranslationArray(WideToUtf8(responseText));
    if (translated.empty() && result.blocks.size() == 1) {
      const std::wstring single = TrimWide(responseText);
      if (!single.empty()) translated.push_back(single);
    }
    if (translated.size() != result.blocks.size()) {
      result.error = L"AI 返回的逐行译文数量（" + std::to_wstring(translated.size()) +
                     L"）与 OCR 结果（" + std::to_wstring(result.blocks.size()) + L"）不一致，请重试";
      return result;
    }
    for (size_t i = 0; i < result.blocks.size(); ++i) {
      result.blocks[i].translatedText = std::move(translated[i]);
      if (!result.text.empty()) result.text += L'\n';
      result.text += result.blocks[i].translatedText;
    }
  } else {
    result.text = TrimWide(responseText);
  }
  result.ok = true;
  return result;
}

}  // namespace feather
