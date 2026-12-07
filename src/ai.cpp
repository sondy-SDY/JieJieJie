#include "ai.h"
#include "i18n.h"
#include <ws2tcpip.h>
#include <wincrypt.h>
#include <array>
#include <chrono>
#include <cstdio>
#include <cwctype>
#include <fstream>

#define FEATHER_WIDEN2(x) L##x
#define FEATHER_WIDEN(x) FEATHER_WIDEN2(x)

namespace feather {
namespace {

enum class AiDialect : uint8_t {
  OpenAiChat,
  OpenAiResponses,
  AnthropicMessages
};

std::mutex& OcrProviderMutex() {
  static std::mutex mutex;
  return mutex;
}

AiOcrProvider& OcrProviderStorage() {
  static AiOcrProvider provider;
  return provider;
}

std::wstring ToLowerWide(std::wstring_view text) {
  std::wstring out(text);
  for (wchar_t& ch : out) ch = static_cast<wchar_t>(std::towlower(ch));
  return out;
}

std::string ToLowerAscii(std::string_view text) {
  std::string out(text);
  for (char& ch : out) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
  return out;
}

std::wstring TrimWide(std::wstring_view value) {
  const size_t start = value.find_first_not_of(L" \t\r\n");
  if (start == std::wstring_view::npos) return {};
  const size_t end = value.find_last_not_of(L" \t\r\n");
  return std::wstring(value.substr(start, end - start + 1));
}

bool EndsWithInsensitive(std::wstring_view value, std::wstring_view suffix) {
  if (value.size() < suffix.size()) return false;
  const std::wstring tail = ToLowerWide(value.substr(value.size() - suffix.size()));
  return tail == ToLowerWide(suffix);
}

bool EqualsInsensitive(std::wstring_view a, std::wstring_view b) {
  return a.size() == b.size() && ToLowerWide(a) == ToLowerWide(b);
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

std::optional<std::string> ParseJsonStringUtf8(std::string_view json, size_t quote,
                                               size_t* endQuote = nullptr) {
  if (quote >= json.size() || json[quote] != '\"') return std::nullopt;
  std::string result;
  for (size_t i = quote + 1; i < json.size(); ++i) {
    const char ch = json[i];
    if (ch == '\"') {
      if (endQuote) *endQuote = i;
      return result;
    }
    if (ch != '\\') {
      result.push_back(ch);
      continue;
    }
    if (++i >= json.size()) return std::nullopt;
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
      default:
        result.push_back(json[i]);
        break;
    }
  }
  return std::nullopt;
}

std::optional<std::wstring> ParseStringAt(std::string_view json, size_t quote,
                                          size_t* endQuote = nullptr) {
  auto utf8 = ParseJsonStringUtf8(json, quote, endQuote);
  if (!utf8) return std::nullopt;
  return Utf8ToWide(*utf8);
}

size_t SkipJsonWhitespace(std::string_view json, size_t at) {
  while (at < json.size() &&
         (json[at] == ' ' || json[at] == '\r' || json[at] == '\n' || json[at] == '\t')) {
    ++at;
  }
  return at;
}

// Lightweight stack-bounded recursive-descent JSON DOM for accurate nested
// parsing across OpenAI Chat/Responses, Anthropic Messages, and error payloads.
struct JsonNode {
  enum class Kind : uint8_t { Null, Bool, Number, String, Array, Object };
  Kind kind{Kind::Null};
  bool boolValue{false};
  std::string stringValue;
  std::vector<JsonNode> arrayValue;
  std::vector<std::pair<std::string, JsonNode>> objectValue;

  const JsonNode* find(std::string_view key) const {
    if (kind != Kind::Object) return nullptr;
    for (const auto& [k, v] : objectValue) {
      if (k == key) return &v;
    }
    return nullptr;
  }

  std::optional<std::string_view> asString() const {
    if (kind != Kind::String) return std::nullopt;
    return std::string_view(stringValue);
  }
};

class JsonParser final {
 public:
  explicit JsonParser(std::string_view input) : input_(input) {}

  std::optional<JsonNode> Parse() {
    pos_ = SkipJsonWhitespace(input_, 0);
    auto node = ParseValue(0);
    if (!node) return std::nullopt;
    pos_ = SkipJsonWhitespace(input_, pos_);
    return node;
  }

 private:
  static constexpr int kMaxDepth = 64;

  std::optional<JsonNode> ParseValue(int depth) {
    if (depth > kMaxDepth) return std::nullopt;
    pos_ = SkipJsonWhitespace(input_, pos_);
    if (pos_ >= input_.size()) return std::nullopt;
    const char ch = input_[pos_];
    if (ch == '{') return ParseObject(depth + 1);
    if (ch == '[') return ParseArray(depth + 1);
    if (ch == '\"') return ParseString();
    if (ch == 't' && input_.substr(pos_, 4) == "true") {
      pos_ += 4;
      JsonNode n;
      n.kind = JsonNode::Kind::Bool;
      n.boolValue = true;
      return n;
    }
    if (ch == 'f' && input_.substr(pos_, 5) == "false") {
      pos_ += 5;
      JsonNode n;
      n.kind = JsonNode::Kind::Bool;
      n.boolValue = false;
      return n;
    }
    if (ch == 'n' && input_.substr(pos_, 4) == "null") {
      pos_ += 4;
      return JsonNode{};
    }
    if (ch == '-' || (ch >= '0' && ch <= '9')) return ParseNumber();
    return std::nullopt;
  }

  std::optional<JsonNode> ParseString() {
    size_t endQuote = pos_;
    auto str = ParseJsonStringUtf8(input_, pos_, &endQuote);
    if (!str) return std::nullopt;
    pos_ = endQuote + 1;
    JsonNode node;
    node.kind = JsonNode::Kind::String;
    node.stringValue = std::move(*str);
    return node;
  }

  std::optional<JsonNode> ParseNumber() {
    const size_t start = pos_;
    if (pos_ < input_.size() && input_[pos_] == '-') ++pos_;
    if (pos_ >= input_.size() || input_[pos_] < '0' || input_[pos_] > '9') return std::nullopt;
    while (pos_ < input_.size() && input_[pos_] >= '0' && input_[pos_] <= '9') ++pos_;
    if (pos_ < input_.size() && input_[pos_] == '.') {
      ++pos_;
      if (pos_ >= input_.size() || input_[pos_] < '0' || input_[pos_] > '9') return std::nullopt;
      while (pos_ < input_.size() && input_[pos_] >= '0' && input_[pos_] <= '9') ++pos_;
    }
    if (pos_ < input_.size() && (input_[pos_] == 'e' || input_[pos_] == 'E')) {
      ++pos_;
      if (pos_ < input_.size() && (input_[pos_] == '+' || input_[pos_] == '-')) ++pos_;
      if (pos_ >= input_.size() || input_[pos_] < '0' || input_[pos_] > '9') return std::nullopt;
      while (pos_ < input_.size() && input_[pos_] >= '0' && input_[pos_] <= '9') ++pos_;
    }
    JsonNode node;
    node.kind = JsonNode::Kind::Number;
    node.stringValue = std::string(input_.substr(start, pos_ - start));
    return node;
  }

  std::optional<JsonNode> ParseArray(int depth) {
    ++pos_;  // '['
    JsonNode node;
    node.kind = JsonNode::Kind::Array;
    pos_ = SkipJsonWhitespace(input_, pos_);
    if (pos_ < input_.size() && input_[pos_] == ']') {
      ++pos_;
      return node;
    }
    while (pos_ < input_.size()) {
      auto element = ParseValue(depth);
      if (!element) return std::nullopt;
      node.arrayValue.push_back(std::move(*element));
      pos_ = SkipJsonWhitespace(input_, pos_);
      if (pos_ >= input_.size()) return std::nullopt;
      if (input_[pos_] == ']') {
        ++pos_;
        return node;
      }
      if (input_[pos_] != ',') return std::nullopt;
      ++pos_;
    }
    return std::nullopt;
  }

  std::optional<JsonNode> ParseObject(int depth) {
    ++pos_;  // '{'
    JsonNode node;
    node.kind = JsonNode::Kind::Object;
    pos_ = SkipJsonWhitespace(input_, pos_);
    if (pos_ < input_.size() && input_[pos_] == '}') {
      ++pos_;
      return node;
    }
    while (pos_ < input_.size()) {
      pos_ = SkipJsonWhitespace(input_, pos_);
      if (pos_ >= input_.size() || input_[pos_] != '\"') return std::nullopt;
      size_t endQuote = pos_;
      auto key = ParseJsonStringUtf8(input_, pos_, &endQuote);
      if (!key) return std::nullopt;
      pos_ = SkipJsonWhitespace(input_, endQuote + 1);
      if (pos_ >= input_.size() || input_[pos_] != ':') return std::nullopt;
      ++pos_;
      auto value = ParseValue(depth);
      if (!value) return std::nullopt;
      node.objectValue.emplace_back(std::move(*key), std::move(*value));
      pos_ = SkipJsonWhitespace(input_, pos_);
      if (pos_ >= input_.size()) return std::nullopt;
      if (input_[pos_] == '}') {
        ++pos_;
        return node;
      }
      if (input_[pos_] != ',') return std::nullopt;
      ++pos_;
    }
    return std::nullopt;
  }

  std::string_view input_;
  size_t pos_{0};
};

// String-aware key scanner fallback for partial/fragment JSON.
size_t FindJsonKey(std::string_view json, std::string_view key, size_t start = 0) {
  for (size_t i = start; i < json.size(); ++i) {
    if (json[i] != '\"') continue;
    size_t endQuote = i;
    auto token = ParseJsonStringUtf8(json, i, &endQuote);
    if (!token) return std::string_view::npos;
    const size_t after = SkipJsonWhitespace(json, endQuote + 1);
    if (after < json.size() && json[after] == ':' && *token == key) {
      return after + 1;
    }
    i = endQuote;
  }
  return std::string_view::npos;
}

std::optional<std::wstring> ScanJsonStringValue(std::string_view json, std::string_view key,
                                                size_t start = 0) {
  size_t pos = start;
  while ((pos = FindJsonKey(json, key, pos)) != std::string_view::npos) {
    const size_t at = SkipJsonWhitespace(json, pos);
    if (at < json.size() && json[at] == '\"') return ParseStringAt(json, at);
  }
  return std::nullopt;
}

std::string CollectTextFromContentArray(const JsonNode& arr) {
  if (arr.kind != JsonNode::Kind::Array) return {};
  std::string combined;
  for (const auto& part : arr.arrayValue) {
    if (part.kind == JsonNode::Kind::String) {
      if (!combined.empty() && !part.stringValue.empty()) combined.push_back('\n');
      combined += part.stringValue;
      continue;
    }
    if (part.kind != JsonNode::Kind::Object) continue;
    const auto* typeNode = part.find("type");
    const std::string_view type = typeNode && typeNode->asString() ? *typeNode->asString() : "";
    if (type == "thinking" || type == "redacted_thinking" || type == "tool_use" ||
        type == "reasoning") {
      continue;
    }
    if (const auto* textNode = part.find("text");
        textNode && textNode->kind == JsonNode::Kind::String && !textNode->stringValue.empty()) {
      if (!combined.empty()) combined.push_back('\n');
      combined += textNode->stringValue;
    } else if (const auto* outNode = part.find("output_text");
               outNode && outNode->kind == JsonNode::Kind::String && !outNode->stringValue.empty()) {
      if (!combined.empty()) combined.push_back('\n');
      combined += outNode->stringValue;
    }
  }
  return combined;
}

std::wstring ExtractErrorFromResponse(std::string_view body) {
  JsonParser parser(body);
  if (auto root = parser.Parse(); root && root->kind == JsonNode::Kind::Object) {
    if (const auto* err = root->find("error")) {
      if (err->kind == JsonNode::Kind::String && !err->stringValue.empty()) {
        return TrimWide(Utf8ToWide(err->stringValue));
      }
      if (err->kind == JsonNode::Kind::Object) {
        if (const auto* msg = err->find("message");
            msg && msg->kind == JsonNode::Kind::String && !msg->stringValue.empty()) {
          return TrimWide(Utf8ToWide(msg->stringValue));
        }
        if (const auto* detail = err->find("detail");
            detail && detail->kind == JsonNode::Kind::String && !detail->stringValue.empty()) {
          return TrimWide(Utf8ToWide(detail->stringValue));
        }
      }
    }
    if (const auto* msg = root->find("message");
        msg && msg->kind == JsonNode::Kind::String && !msg->stringValue.empty()) {
      return TrimWide(Utf8ToWide(msg->stringValue));
    }
    if (const auto* detail = root->find("detail");
        detail && detail->kind == JsonNode::Kind::String && !detail->stringValue.empty()) {
      return TrimWide(Utf8ToWide(detail->stringValue));
    }
  }
  if (auto scanned = ScanJsonStringValue(body, "message"); scanned && !scanned->empty()) {
    return TrimWide(*scanned);
  }
  std::wstring raw = TrimWide(Utf8ToWide(body));
  if (raw.size() > 240) raw.resize(240);
  return raw;
}

std::vector<std::wstring> TryParseStringArrayFrom(std::string_view json, size_t openBracket) {
  std::vector<std::wstring> result;
  if (openBracket >= json.size() || json[openBracket] != '[') return result;
  size_t at = openBracket + 1;
  while (at < json.size()) {
    at = SkipJsonWhitespace(json, at);
    if (at < json.size() && json[at] == ',') {
      ++at;
      at = SkipJsonWhitespace(json, at);
    }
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

std::string TextArrayJson(const std::vector<TranslationBlock>& blocks) {
  std::string result = "[";
  for (size_t i = 0; i < blocks.size(); ++i) {
    if (i) result += ',';
    result += "\"" + JsonEscape(blocks[i].sourceText) + "\"";
  }
  return result + "]";
}

std::wstring DecodeBase64Text(std::string_view encoded) {
  if (encoded.empty()) return {};
  DWORD size = 0;
  if (!CryptStringToBinaryA(encoded.data(), static_cast<DWORD>(encoded.size()),
                            CRYPT_STRING_BASE64, nullptr, &size, nullptr, nullptr) || !size) {
    return {};
  }
  std::vector<uint8_t> bytes(size);
  if (!CryptStringToBinaryA(encoded.data(), static_cast<DWORD>(encoded.size()),
                            CRYPT_STRING_BASE64, bytes.data(), &size, nullptr, nullptr)) {
    return {};
  }
  return Utf8ToWide(std::string_view(reinterpret_cast<const char*>(bytes.data()), size));
}

std::vector<TranslationBlock> ParseOcrLines(std::string_view output) {
  std::vector<TranslationBlock> blocks;
  size_t start = 0;
  while (start < output.size()) {
    const size_t end = output.find('\n', start);
    std::string_view line = output.substr(
        start, end == std::string_view::npos ? output.size() - start : end - start);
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
        if (IsUsefulRect(block.bounds) && !block.sourceText.empty()) {
          blocks.push_back(std::move(block));
        }
      } catch (...) {
      }
    }
    if (end == std::string_view::npos) break;
    start = end + 1;
  }
  return blocks;
}

bool CrackEndpoint(std::wstring_view endpoint, URL_COMPONENTSW& parts,
                   std::wstring& hostOut, std::wstring& pathOut, std::wstring& extraOut) {
  if (endpoint.empty() || endpoint.find_first_of(L" \t\r\n#") != std::wstring_view::npos) {
    return false;
  }
  std::wstring url(endpoint);
  wchar_t host[512]{}, path[4096]{}, extra[4096]{};
  parts = URL_COMPONENTSW{sizeof(parts)};
  parts.lpszHostName = host;
  parts.dwHostNameLength = _countof(host);
  parts.lpszUrlPath = path;
  parts.dwUrlPathLength = _countof(path);
  parts.lpszExtraInfo = extra;
  parts.dwExtraInfoLength = _countof(extra);
  parts.dwUserNameLength = 1;
  parts.dwPasswordLength = 1;
  if (!WinHttpCrackUrl(url.c_str(), 0, 0, &parts) || !parts.dwHostNameLength ||
      parts.dwUserNameLength || parts.dwPasswordLength) {
    return false;
  }
  if (parts.nScheme != INTERNET_SCHEME_HTTP && parts.nScheme != INTERNET_SCHEME_HTTPS) {
    return false;
  }
  hostOut.assign(parts.lpszHostName, parts.dwHostNameLength);
  pathOut.assign(parts.lpszUrlPath, parts.dwUrlPathLength);
  extraOut.assign(parts.lpszExtraInfo, parts.dwExtraInfoLength);
  return true;
}

AiDialect DetectDialect(const Config& config, std::wstring_view normalizedEndpoint) {
  const auto* preset = FindAiProviderPreset(config.aiProvider);
  std::wstring host, path, extra;
  URL_COMPONENTSW parts{};
  const bool cracked = CrackEndpoint(normalizedEndpoint, parts, host, path, extra);
  const std::wstring lowerPath = ToLowerWide(cracked ? path : std::wstring(normalizedEndpoint));
  const std::wstring lowerHost = ToLowerWide(host);

  if (EndsWithInsensitive(lowerPath, L"/messages") ||
      (preset && preset->isAnthropic && lowerPath.find(L"chat/completions") == std::wstring::npos &&
       lowerPath.find(L"/responses") == std::wstring::npos) ||
      (lowerHost.find(L"anthropic.com") != std::wstring::npos &&
       lowerPath.find(L"chat/completions") == std::wstring::npos)) {
    return AiDialect::AnthropicMessages;
  }
  if (EndsWithInsensitive(lowerPath, L"/responses") ||
      lowerPath.find(L"/responses") != std::wstring::npos) {
    return AiDialect::OpenAiResponses;
  }
  return AiDialect::OpenAiChat;
}

bool IsTextOnlyEndpointOrModel(const Config& config, std::wstring_view normalizedEndpoint) {
  const auto* preset = FindAiProviderPreset(config.aiProvider);
  if (preset && !preset->supportsVision) return true;
  std::wstring host, path, extra;
  URL_COMPONENTSW parts{};
  if (CrackEndpoint(normalizedEndpoint, parts, host, path, extra)) {
    const std::wstring lowerHost = ToLowerWide(host);
    if (lowerHost == L"api.deepseek.com" || EndsWithInsensitive(lowerHost, L".deepseek.com")) {
      return true;
    }
  }
  const std::wstring lowerModel = ToLowerWide(TrimWide(config.aiModel));
  if (lowerModel == L"deepseek-chat" || lowerModel == L"deepseek-reasoner" ||
      lowerModel == L"deepseek-coder" || lowerModel == L"deepseek-flash" ||
      lowerModel == L"deepseek-r1" || lowerModel == L"deepseek-v3") {
    return true;
  }
  return false;
}

bool RequiresApiKey(const Config& config, std::wstring_view normalizedEndpoint) {
  if (IsLoopbackEndpoint(normalizedEndpoint)) return false;
  const auto* preset = FindAiProviderPreset(config.aiProvider);
  if (preset && !preset->requiresApiKey) return false;
  return true;
}

std::wstring ResolveApiKey(const Config& config, std::wstring_view normalizedEndpoint,
                           std::wstring_view overrideApiKey = {}) {
  if (!overrideApiKey.empty()) return std::wstring(overrideApiKey);
  const auto* preset = FindAiProviderPreset(config.aiProvider);
  if (preset && !preset->requiresApiKey) return {};
  if (IsLoopbackEndpoint(normalizedEndpoint) && !EqualsInsensitive(config.aiProvider, L"custom")) {
    return {};
  }
  return config.LoadApiKey();
}

struct HttpTimeouts {
  int resolveMs{10000};
  int connectMs{10000};
  int sendMs{30000};
  int receiveMs{90000};
};

struct HttpResult {
  DWORD status{0};
  DWORD winError{0};
  std::string body;
  std::wstring error;
};

std::wstring FormatWinHttpError(DWORD err) {
  switch (err) {
    case ERROR_WINHTTP_NAME_NOT_RESOLVED:
      return std::wstring(TrDual(
          L"Cannot resolve host name. Check endpoint URL and network connection.",
          L"无法解析服务器域名，请检查接口地址和网络连接。"));
    case ERROR_WINHTTP_CANNOT_CONNECT:
      return std::wstring(TrDual(
          L"Cannot connect to host. Ensure the service is running and reachable.",
          L"无法连接到目标服务器，请确认服务已启动且地址可达。"));
    case ERROR_WINHTTP_TIMEOUT:
      return std::wstring(TrDual(
          L"Request timed out waiting for AI service response.",
          L"等待 AI 服务响应超时，请稍后重试。"));
    case ERROR_WINHTTP_SECURE_FAILURE:
      return std::wstring(TrDual(
          L"TLS/HTTPS certificate verification failed.",
          L"HTTPS/TLS 安全证书校验失败，请检查系统时间或代理配置。"));
    default:
      return std::wstring(TrDual(L"AI request failed: ", L"AI 请求失败：")) +
             GetLastErrorText(err);
  }
}

HttpResult SendJsonHttp(std::wstring_view method,
                        std::wstring_view url,
                        std::wstring_view key,
                        AiDialect dialect,
                        const std::string& body,
                        HttpTimeouts timeouts = {}) {
  HttpResult result;
  URL_COMPONENTSW parts{};
  std::wstring host, path, extra;
  if (!CrackEndpoint(url, parts, host, path, extra) ||
      key.find_first_of(L"\r\n") != std::wstring_view::npos) {
    result.error = std::wstring(TrDual(
        L"Invalid AI endpoint URL or API key format.",
        L"AI Endpoint 地址或 API Key 格式无效。"));
    return result;
  }

  const bool loopback = IsLoopbackEndpoint(url);
  const DWORD accessType = loopback ? WINHTTP_ACCESS_TYPE_NO_PROXY
                                    : WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY;
  HINTERNET session = WinHttpOpen(L"JJJ/" FEATHER_WIDEN(JJJ_VERSION), accessType,
                                  WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  if (!session) {
    result.winError = GetLastError();
    result.error = FormatWinHttpError(result.winError);
    return result;
  }
  WinHttpSetTimeouts(session, timeouts.resolveMs, timeouts.connectMs,
                     timeouts.sendMs, timeouts.receiveMs);

  HINTERNET connection = WinHttpConnect(session, host.c_str(), parts.nPort, 0);
  const std::wstring requestPath = path + extra;
  const std::wstring verb(method);
  HINTERNET request = connection
      ? WinHttpOpenRequest(connection, verb.c_str(),
                           requestPath.empty() ? L"/" : requestPath.c_str(),
                           nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                           parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0)
      : nullptr;

  // Never forward credentials automatically across HTTP redirects.
  const DWORD redirect = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
  if (request) {
    WinHttpSetOption(request, WINHTTP_OPTION_REDIRECT_POLICY,
                     const_cast<DWORD*>(&redirect), sizeof(redirect));
  }

  std::wstring headers = L"Accept: application/json\r\n";
  if (verb == L"POST") headers += L"Content-Type: application/json\r\n";
  if (dialect == AiDialect::AnthropicMessages) {
    headers += L"anthropic-version: 2023-06-01\r\n";
    if (!key.empty()) headers += L"x-api-key: " + std::wstring(key) + L"\r\n";
  } else {
    if (!key.empty()) headers += L"Authorization: Bearer " + std::wstring(key) + L"\r\n";
    const std::wstring lowerHost = ToLowerWide(host);
    if (lowerHost == L"openrouter.ai" || EndsWithInsensitive(lowerHost, L".openrouter.ai")) {
      headers += L"HTTP-Referer: https://github.com/sondy-sdy/jiejiejie\r\nX-Title: JJJ\r\n";
    }
  }

  const LPVOID payloadPtr = body.empty() ? WINHTTP_NO_REQUEST_DATA
                                         : const_cast<char*>(body.data());
  const DWORD payloadSize = static_cast<DWORD>(body.size());
  const BOOL sent = request &&
      WinHttpSendRequest(request, headers.c_str(), static_cast<DWORD>(-1),
                         payloadPtr, payloadSize, payloadSize, 0) &&
      WinHttpReceiveResponse(request, nullptr);
  if (!sent) {
    result.winError = GetLastError();
    result.error = FormatWinHttpError(result.winError);
  } else {
    DWORD size = sizeof(result.status);
    WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        nullptr, &result.status, &size, nullptr);
    for (;;) {
      DWORD available = 0;
      if (!WinHttpQueryDataAvailable(request, &available)) {
        result.winError = GetLastError();
        result.error = std::wstring(TrDual(L"Failed reading AI response: ",
                                           L"读取 AI 响应失败：")) +
                       GetLastErrorText(result.winError);
        break;
      }
      if (available == 0) break;
      if (result.body.size() + available > 16 * 1024 * 1024) {
        result.error = std::wstring(TrDual(
            L"AI response exceeded 16 MB limit.",
            L"AI 响应超过 16 MB 限制，请缩小区域后重试。"));
        break;
      }
      const size_t old = result.body.size();
      result.body.resize(old + available);
      DWORD read = 0;
      if (!WinHttpReadData(request, result.body.data() + old, available, &read)) {
        result.winError = GetLastError();
        result.error = std::wstring(TrDual(L"Interrupted while reading AI response: ",
                                           L"读取 AI 响应中断：")) +
                       GetLastErrorText(result.winError);
        break;
      }
      if (!read) {
        result.body.resize(old);
        break;
      }
      result.body.resize(old + read);
    }
  }

  if (request) WinHttpCloseHandle(request);
  if (connection) WinHttpCloseHandle(connection);
  WinHttpCloseHandle(session);
  return result;
}

std::string BuildTextOrVisionPayload(AiDialect dialect,
                                     std::wstring_view model,
                                     std::wstring_view promptText,
                                     const std::string& rawPngBase64,
                                     int maxTokens) {
  const bool withImage = !rawPngBase64.empty();
  if (dialect == AiDialect::AnthropicMessages) {
    std::string payload = "{\"model\":\"" + JsonEscape(model) +
        "\",\"max_tokens\":" + std::to_string(maxTokens) +
        ",\"messages\":[{\"role\":\"user\",\"content\":[";
    if (withImage) {
      payload += "{\"type\":\"image\",\"source\":{\"type\":\"base64\","
                 "\"media_type\":\"image/png\",\"data\":\"" + rawPngBase64 + "\"}},";
    }
    payload += "{\"type\":\"text\",\"text\":\"" + JsonEscape(promptText) + "\"}]}]}";
    return payload;
  }

  if (dialect == AiDialect::OpenAiResponses) {
    std::string payload = "{\"model\":\"" + JsonEscape(model) + "\"";
    if (maxTokens > 0) payload += ",\"max_output_tokens\":" + std::to_string(maxTokens);
    payload += ",\"input\":[{\"role\":\"user\",\"content\":[{\"type\":\"input_text\",\"text\":\"" +
        JsonEscape(promptText) + "\"}";
    if (withImage) {
      payload += ",{\"type\":\"input_image\",\"image_url\":\"data:image/png;base64," +
                 rawPngBase64 + "\",\"detail\":\"high\"}";
    }
    return payload + "]}]}";
  }

  // OpenAI Chat Completions (also DeepSeek, SiliconFlow, OpenRouter, Ollama, LM Studio)
  std::string payload = "{\"model\":\"" + JsonEscape(model) + "\",\"stream\":false";
  if (maxTokens > 0) payload += ",\"max_tokens\":" + std::to_string(maxTokens);
  payload += ",\"messages\":[{\"role\":\"user\",\"content\":";
  if (!withImage) {
    payload += "\"" + JsonEscape(promptText) + "\"";
  } else {
    payload += "[{\"type\":\"text\",\"text\":\"" + JsonEscape(promptText) +
               "\"},{\"type\":\"image_url\",\"image_url\":{\"url\":\"data:image/png;base64," +
               rawPngBase64 + "\"}}]";
  }
  return payload + "}]}";
}

std::wstring FormatHttpStatusError(DWORD status, const std::wstring& detail, AiDialect dialect) {
  std::wstring msg;
  if (status == 401 || status == 403) {
    msg = std::wstring(TrDual(
        L"Authentication failed (HTTP ", L"身份认证失败（HTTP ")) +
        std::to_wstring(status) +
        std::wstring(TrDual(L"). Check your API key and model permissions.",
                            L"），请检查 API Key 及模型权限。"));
  } else if (status == 404) {
    if (dialect == AiDialect::AnthropicMessages) {
      msg = std::wstring(TrDual(
          L"Endpoint or model not found (HTTP 404). Verify /v1/messages and model name.",
          L"接口或模型不存在（HTTP 404），请检查 /v1/messages 地址与模型名称。"));
    } else {
      msg = std::wstring(TrDual(
          L"Endpoint or model not found (HTTP 404). OpenAI-compatible services usually use /v1/chat/completions.",
          L"接口或模型不存在（HTTP 404），OpenAI 兼容服务通常使用 /v1/chat/completions。"));
    }
  } else if (status == 429) {
    msg = std::wstring(TrDual(
        L"Rate limited or quota exceeded (HTTP 429).",
        L"请求频率超限或额度不足（HTTP 429）。"));
  } else {
    msg = std::wstring(TrDual(L"AI returned HTTP ", L"AI 返回 HTTP ")) + std::to_wstring(status);
  }
  if (!detail.empty()) {
    msg += std::wstring(TrDual(L" — ", L"：")) + detail;
  }
  return msg;
}

std::wstring ResolveVisionPrompt(std::wstring_view rawPrompt, const Config& config) {
  const std::wstring trimmed = TrimWide(rawPrompt);

  auto applyTargetLanguage = [&](std::wstring text) -> std::wstring {
    const std::wstring token = L"{target_language}";
    const std::wstring lang = config.targetLanguage.empty() ? L"简体中文" : config.targetLanguage;
    size_t pos = 0;
    while ((pos = text.find(token, pos)) != std::wstring::npos) {
      text.replace(pos, token.size(), lang);
      pos += lang.size();
    }
    return text;
  };

  if (trimmed.empty() || EqualsInsensitive(trimmed, L"custom")) {
    if (!TrimWide(config.aiVisionPromptCustom).empty()) {
      return applyTargetLanguage(TrimWide(config.aiVisionPromptCustom));
    }
    const auto* def = FindAiVisionPreset(L"explain");
    return def ? (IsChinese() ? def->promptZh : def->promptEn)
               : L"Explain the contents of this screenshot clearly.";
  }

  if (const auto* preset = FindAiVisionPreset(trimmed)) {
    return applyTargetLanguage(IsChinese() ? preset->promptZh : preset->promptEn);
  }

  // Check user custom serialized presets ("id|name|prompt" separated by newlines or ';').
  if (!config.aiVisionPresetsSerialized.empty()) {
    size_t start = 0;
    const std::wstring_view src = config.aiVisionPresetsSerialized;
    while (start < src.size()) {
      size_t end = src.find_first_of(L"\r\n;", start);
      if (end == std::wstring_view::npos) end = src.size();
      const std::wstring_view entry = src.substr(start, end - start);
      const size_t p1 = entry.find(L'|');
      if (p1 != std::wstring_view::npos) {
        const size_t p2 = entry.find(L'|', p1 + 1);
        const std::wstring id = TrimWide(entry.substr(0, p1));
        if (p2 != std::wstring_view::npos) {
          const std::wstring name = TrimWide(entry.substr(p1 + 1, p2 - p1 - 1));
          const std::wstring body = TrimWide(entry.substr(p2 + 1));
          if (!body.empty() &&
              (EqualsInsensitive(trimmed, id) || EqualsInsensitive(trimmed, name))) {
            return applyTargetLanguage(body);
          }
        } else {
          const std::wstring body = TrimWide(entry.substr(p1 + 1));
          if (!body.empty() && EqualsInsensitive(trimmed, id)) {
            return applyTargetLanguage(body);
          }
        }
      }
      start = end + 1;
    }
  }

  return applyTargetLanguage(trimmed);
}

bool LooksLikeUnsupportedImageError(DWORD status, std::string_view responseBody) {
  if (status != 400 && status != 422) return false;
  const std::string lower = ToLowerAscii(responseBody);
  return lower.find("image_url") != std::string::npos ||
         lower.find("input_image") != std::string::npos ||
         lower.find("vision") != std::string::npos ||
         lower.find("multimodal") != std::string::npos ||
         lower.find("does not support image") != std::string::npos ||
         lower.find("unknown variant `image") != std::string::npos;
}

std::wstring BuildModelsProbeUrl(std::wstring_view normalizedEndpoint) {
  URL_COMPONENTSW parts{};
  std::wstring host, path, extra;
  if (!CrackEndpoint(normalizedEndpoint, parts, host, path, extra)) return {};
  const std::wstring scheme = parts.nScheme == INTERNET_SCHEME_HTTPS ? L"https://" : L"http://";
  const bool defaultPort = (parts.nScheme == INTERNET_SCHEME_HTTPS && parts.nPort == 443) ||
                           (parts.nScheme == INTERNET_SCHEME_HTTP && parts.nPort == 80);
  std::wstring base = scheme + host + (defaultPort ? L"" : L":" + std::to_wstring(parts.nPort));
  const std::wstring lowerPath = ToLowerWide(path);
  const size_t v1 = lowerPath.find(L"/v1");
  if (v1 != std::wstring::npos) {
    return base + path.substr(0, v1 + 3) + L"/models";
  }
  return base + L"/v1/models";
}

uint32_t ElapsedMs(std::chrono::steady_clock::time_point start) {
  const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::steady_clock::now() - start).count();
  return static_cast<uint32_t>(std::max<long long>(0, elapsed));
}

}  // namespace

const std::vector<AiProviderPreset>& GetAiProviderPresets() {
  static const std::vector<AiProviderPreset> presets{
    {L"custom", L"Custom / 自定义兼容", L"", L"",
     L"OpenAI / Anthropic compatible endpoint (API key optional on loopback)",
     true, true, false},
    {L"openai", L"OpenAI", L"https://api.openai.com/v1/responses",
     L"gpt-4o-mini",
     L"OpenAI Responses / Chat Completions API (vision-capable)",
     true, true, false},
    {L"deepseek", L"DeepSeek", L"https://api.deepseek.com/v1/chat/completions",
     L"deepseek-chat",
     L"DeepSeek Chat Completions API (uses local OCR context for Vision & Translation)",
     true, false, false},
    {L"siliconflow", L"SiliconFlow / 硅基流动",
     L"https://api.siliconflow.cn/v1/chat/completions",
     L"Qwen/Qwen2.5-VL-72B-Instruct",
     L"SiliconFlow OpenAI-compatible API (vision-capable)",
     true, true, false},
    {L"openrouter", L"OpenRouter",
     L"https://openrouter.ai/api/v1/chat/completions",
     L"openai/gpt-4o-mini",
     L"OpenRouter unified API gateway (vision-capable)",
     true, true, false},
    {L"anthropic", L"Anthropic Claude",
     L"https://api.anthropic.com/v1/messages",
     L"claude-sonnet-4-20250514",
     L"Anthropic native Messages API (x-api-key + vision)",
     true, true, true},
    {L"ollama", L"Ollama (Local)",
     L"http://127.0.0.1:11434/v1/chat/completions",
     L"llama3.2-vision",
     L"Local Ollama server on 127.0.0.1:11434 (no API key required)",
     false, true, false},
    {L"lmstudio", L"LM Studio (Local)",
     L"http://127.0.0.1:1234/v1/chat/completions",
     L"local-model",
     L"Local LM Studio server on 127.0.0.1:1234 (no API key required)",
     false, true, false}
  };
  return presets;
}

const AiProviderPreset* FindAiProviderPreset(std::wstring_view id) {
  const auto& presets = GetAiProviderPresets();
  const auto found = std::find_if(presets.begin(), presets.end(),
      [id](const AiProviderPreset& preset) { return EqualsInsensitive(preset.id, id); });
  return found == presets.end() ? nullptr : &*found;
}

bool IsValidAiEndpoint(std::wstring_view endpoint) {
  URL_COMPONENTSW parts{};
  std::wstring host, path, extra;
  return CrackEndpoint(endpoint, parts, host, path, extra);
}

bool IsLoopbackEndpoint(std::wstring_view endpoint) {
  URL_COMPONENTSW parts{};
  std::wstring host, path, extra;
  if (!CrackEndpoint(endpoint, parts, host, path, extra)) return false;

  std::wstring lower = ToLowerWide(host);
  if (lower.size() >= 2 && lower.front() == L'[' && lower.back() == L']') {
    lower = lower.substr(1, lower.size() - 2);
  }
  if (lower == L"localhost" || EndsWithInsensitive(lower, L".localhost")) return true;

  IN_ADDR addr4{};
  if (InetPtonW(AF_INET, lower.c_str(), &addr4) == 1) {
    return (ntohl(addr4.S_un.S_addr) & 0xFF000000u) == 0x7F000000u;
  }
  IN6_ADDR addr6{};
  if (InetPtonW(AF_INET6, lower.c_str(), &addr6) == 1) {
    return IN6_IS_ADDR_LOOPBACK(&addr6) != 0;
  }
  return false;
}

const std::vector<AiVisionPreset>& GetAiVisionPresets() {
  static const std::vector<AiVisionPreset> presets{
    {L"explain", L"Explain", L"解释说明",
     L"Explain what is shown in this screenshot clearly and concisely. Highlight key concepts, errors, or UI states.",
     L"请清晰简洁地解释这张截图中的内容，重点说明核心概念、报错原因或界面状态。",
     false},
    {L"summarize", L"Summarize", L"总结要点",
     L"Summarize the key points from this screenshot into concise bullet points.",
     L"请将这张截图中的核心信息提炼为简洁的要点列表。",
     false},
    {L"extract_code", L"Extract Code", L"提取代码",
     L"Extract all source code, commands, or config snippets from this screenshot accurately inside fenced code blocks without commentary.",
     L"请准确提取截图中的全部源代码、命令或配置片段，仅输出 Markdown 代码块，不要添加多余解释。",
     true},
    {L"markdown_table", L"Markdown Table", L"Markdown 表格",
     L"Convert the tabular or structured data in this screenshot into a clean GitHub-Flavored Markdown table.",
     L"请将截图中的表格或结构化数据准确转换为规范的 Markdown 表格，仅输出表格内容。",
     true},
    {L"extract_latex", L"Extract LaTeX", L"提取 LaTeX 公式",
     L"Transcribe all mathematical formulas and equations in this screenshot into clean LaTeX syntax.",
     L"请将截图中的数学公式与推导过程准确转写为规范的 LaTeX 语法。",
     true},
    {L"translate", L"Translate", L"精准翻译",
     L"Translate all readable text in this screenshot into {target_language} while preserving structure, numbers, code, and proper nouns.",
     L"请将截图中的所有可读文字精准翻译为{target_language}，保留原有结构、数字、代码和专有名词。",
     false},
    {L"describe_ui", L"Describe UI / Bug Report", L"描述界面 / 缺陷报告",
     L"Analyze this UI screenshot and produce a concise bug report or UX observation covering visible state, probable issue, and suggested fix.",
     L"请分析这张界面截图并生成简洁的缺陷报告/体验评估，包含当前状态、可能的问题与修复建议。",
     false}
  };
  return presets;
}

const AiVisionPreset* FindAiVisionPreset(std::wstring_view id) {
  const auto& presets = GetAiVisionPresets();
  const auto found = std::find_if(presets.begin(), presets.end(),
      [id](const AiVisionPreset& preset) { return EqualsInsensitive(preset.id, id); });
  return found == presets.end() ? nullptr : &*found;
}

std::wstring NormalizeAiEndpoint(std::wstring_view endpoint) {
  std::wstring normalized = TrimWide(endpoint);
  if (normalized.empty()) return {};

  const size_t suffixAt = normalized.find_first_of(L"?#");
  const std::wstring suffix = suffixAt == std::wstring::npos ? L"" : normalized.substr(suffixAt);
  if (suffixAt != std::wstring::npos) normalized.resize(suffixAt);
  while (normalized.size() > 8 && normalized.back() == L'/') normalized.pop_back();

  // Preserve already-complete API endpoints verbatim.
  if (EndsWithInsensitive(normalized, L"/v1/messages") ||
      EndsWithInsensitive(normalized, L"/messages") ||
      EndsWithInsensitive(normalized, L"/v1/responses") ||
      EndsWithInsensitive(normalized, L"/responses") ||
      EndsWithInsensitive(normalized, L"/chat/completions") ||
      EndsWithInsensitive(normalized, L"/api/chat") ||
      EndsWithInsensitive(normalized, L"/api/generate")) {
    return normalized + suffix;
  }

  const size_t scheme = normalized.find(L"://");
  const bool bareHost = scheme != std::wstring::npos &&
                        normalized.find(L'/', scheme + 3) == std::wstring::npos;
  const bool endsWithV1 = EndsWithInsensitive(normalized, L"/v1");
  if (bareHost || endsWithV1) {
    normalized += L"/chat/completions";
  }
  return normalized + suffix;
}

std::wstring ExtractAiResponseText(std::string_view json) {
  JsonParser parser(json);
  if (auto root = parser.Parse(); root && root->kind == JsonNode::Kind::Object) {
    // 1. OpenAI Responses API: output[].content[].text / output_text
    if (const auto* output = root->find("output");
        output && output->kind == JsonNode::Kind::Array) {
      std::string collected;
      for (const auto& item : output->arrayValue) {
        if (item.kind != JsonNode::Kind::Object) continue;
        if (const auto* content = item.find("content")) {
          if (content->kind == JsonNode::Kind::Array) {
            const std::string piece = CollectTextFromContentArray(*content);
            if (!piece.empty()) {
              if (!collected.empty()) collected.push_back('\n');
              collected += piece;
            }
          } else if (content->kind == JsonNode::Kind::String && !content->stringValue.empty()) {
            if (!collected.empty()) collected.push_back('\n');
            collected += content->stringValue;
          }
        }
      }
      if (!collected.empty()) return Utf8ToWide(collected);
    }
    if (const auto* outputText = root->find("output_text");
        outputText && outputText->kind == JsonNode::Kind::String &&
        !outputText->stringValue.empty()) {
      return Utf8ToWide(outputText->stringValue);
    }

    // 2. OpenAI / DeepSeek / SiliconFlow / OpenRouter / Ollama / LM Studio Chat Completions
    if (const auto* choices = root->find("choices");
        choices && choices->kind == JsonNode::Kind::Array && !choices->arrayValue.empty()) {
      for (const auto& choice : choices->arrayValue) {
        if (choice.kind != JsonNode::Kind::Object) continue;
        if (const auto* message = choice.find("message");
            message && message->kind == JsonNode::Kind::Object) {
          if (const auto* content = message->find("content")) {
            if (content->kind == JsonNode::Kind::String && !content->stringValue.empty()) {
              return Utf8ToWide(content->stringValue);
            }
            if (content->kind == JsonNode::Kind::Array) {
              const std::string piece = CollectTextFromContentArray(*content);
              if (!piece.empty()) return Utf8ToWide(piece);
            }
          }
        }
        if (const auto* text = choice.find("text");
            text && text->kind == JsonNode::Kind::String && !text->stringValue.empty()) {
          return Utf8ToWide(text->stringValue);
        }
      }
    }

    // 3. Anthropic Messages API: content[].text (skipping thinking blocks)
    if (const auto* content = root->find("content")) {
      if (content->kind == JsonNode::Kind::Array) {
        const std::string piece = CollectTextFromContentArray(*content);
        if (!piece.empty()) return Utf8ToWide(piece);
      } else if (content->kind == JsonNode::Kind::String && !content->stringValue.empty()) {
        return Utf8ToWide(content->stringValue);
      }
    }

    // 4. Ollama native /api/chat or /api/generate
    if (const auto* message = root->find("message");
        message && message->kind == JsonNode::Kind::Object) {
      if (const auto* content = message->find("content");
          content && content->kind == JsonNode::Kind::String && !content->stringValue.empty()) {
        return Utf8ToWide(content->stringValue);
      }
    }
    if (const auto* response = root->find("response");
        response && response->kind == JsonNode::Kind::String && !response->stringValue.empty()) {
      return Utf8ToWide(response->stringValue);
    }
  }

  // Fallback scanner for partial/truncated JSON snippets.
  const size_t outputType = json.find("\"output_text\"");
  if (outputType != std::string_view::npos) {
    if (auto text = ScanJsonStringValue(json, "text", outputType); text && !text->empty()) {
      return *text;
    }
  }
  const size_t message = FindJsonKey(json, "message");
  if (message != std::string_view::npos) {
    if (auto content = ScanJsonStringValue(json, "content", message); content && !content->empty()) {
      return *content;
    }
  }
  if (auto content = ScanJsonStringValue(json, "content"); content && !content->empty()) {
    return *content;
  }
  if (auto text = ScanJsonStringValue(json, "output_text"); text && !text->empty()) {
    return *text;
  }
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

void SetAiOcrProvider(AiOcrProvider provider) {
  std::scoped_lock lock(OcrProviderMutex());
  OcrProviderStorage() = std::move(provider);
}

std::vector<TranslationBlock> RunWindowsOcr(const Image& image, const Config& config,
                                            std::wstring& error) {
  error.clear();
  if (image.empty()) return {};

  AiOcrProvider registered;
  {
    std::scoped_lock lock(OcrProviderMutex());
    registered = OcrProviderStorage();
  }
  if (registered) {
    return registered(image, config, error);
  }

  // Fallback: PowerShell Windows.Media.Ocr helper script when no in-process provider is wired.
  const fs::path temp = Config::DataDirectory() /
      (L"ocr-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
       std::to_wstring(GetTickCount64()) + L".png");
  if (!SavePng(image, temp)) {
    error = std::wstring(TrDual(L"Failed to write temporary OCR image.",
                                L"无法写入 OCR 临时图片。"));
    return {};
  }
  const fs::path exeDir = ExecutableDirectoryPath();
  fs::path script = exeDir / L"scripts" / L"windows-ocr.ps1";
  if (!fs::exists(script)) {
    script = exeDir.parent_path().parent_path().parent_path() / L"scripts" / L"windows-ocr.ps1";
  }
  if (!fs::exists(script)) {
    std::error_code ignored;
    fs::remove(temp, ignored);
    error = std::wstring(TrDual(L"Cannot find scripts/windows-ocr.ps1.",
                                L"找不到 scripts/windows-ocr.ps1。"));
    return {};
  }

  SECURITY_ATTRIBUTES security{sizeof(security), nullptr, TRUE};
  HANDLE readPipe{}, writePipe{};
  if (!CreatePipe(&readPipe, &writePipe, &security, 0)) {
    std::error_code ignored;
    fs::remove(temp, ignored);
    error = GetLastErrorText();
    return {};
  }
  SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);

  const std::wstring ocrLang = NormalizeOcrLanguageTag(config.ocrLanguage);
  std::wstring command =
      L"powershell.exe -NoLogo -NoProfile -NonInteractive -ExecutionPolicy Bypass -File " +
      QuoteArg(script.wstring()) + L" -ImagePath " + QuoteArg(temp.wstring());
  if (!ocrLang.empty()) command += L" -Language " + QuoteArg(ocrLang);

  STARTUPINFOW startup{sizeof(startup)};
  startup.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
  startup.wShowWindow = SW_HIDE;
  startup.hStdOutput = writePipe;
  startup.hStdError = writePipe;
  startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);

  PROCESS_INFORMATION process{};
  const BOOL created = CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE,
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
        if (ReadFile(readPipe, buffer, std::min<DWORD>(sizeof(buffer), available), &read, nullptr) &&
            read) {
          output.append(buffer, read);
        }
      }
      if (WaitForSingleObject(process.hProcess, 20) == WAIT_OBJECT_0) {
        while (PeekNamedPipe(readPipe, nullptr, 0, nullptr, &available, nullptr) && available) {
          DWORD read = 0;
          if (!ReadFile(readPipe, buffer, std::min<DWORD>(sizeof(buffer), available), &read,
                        nullptr) || !read) {
            break;
          }
          output.append(buffer, read);
        }
        break;
      }
      if (GetTickCount64() >= deadline) {
        TerminateProcess(process.hProcess, 1);
        error = std::wstring(TrDual(L"Local OCR timed out.", L"本地 OCR 超时。"));
        break;
      }
    }
    DWORD exitCode = 1;
    GetExitCodeProcess(process.hProcess, &exitCode);
    if (exitCode != 0 && error.empty()) error = TrimWide(Utf8ToWide(output));
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
  } else {
    error = std::wstring(TrDual(L"Failed to launch Windows OCR: ", L"无法启动 Windows OCR：")) +
            GetLastErrorText();
  }
  CloseHandle(readPipe);
  std::error_code ignored;
  fs::remove(temp, ignored);
  if (!error.empty()) return {};
  return ParseOcrLines(output);
}

AiResult TestAiConnection(const Config& config, std::wstring_view overrideApiKey) {
  AiResult result;
  const auto startedAt = std::chrono::steady_clock::now();

  const std::wstring endpoint = NormalizeAiEndpoint(config.aiEndpoint);
  if (!IsValidAiEndpoint(endpoint)) {
    result.error = std::wstring(TrDual(
        L"Invalid AI endpoint URL. Enter a complete HTTP(S) URL.",
        L"AI Endpoint 无效，请填写完整的 HTTP(S) 接口地址。"));
    result.latencyMs = ElapsedMs(startedAt);
    return result;
  }

  const std::wstring key = ResolveApiKey(config, endpoint, overrideApiKey);
  if (key.empty() && RequiresApiKey(config, endpoint)) {
    result.error = std::wstring(TrDual(
        L"API key is not configured. Remote providers require an API key (saved encrypted via DPAPI).",
        L"尚未配置 AI API Key。远程接口需要填写 API Key（使用 Windows DPAPI 加密保存）。"));
    result.latencyMs = ElapsedMs(startedAt);
    return result;
  }

  const AiDialect dialect = DetectDialect(config, endpoint);
  const HttpTimeouts probeTimeouts{5000, 5000, 10000, 15000};
  const std::wstring model = TrimWide(config.aiModel);

  HttpResult http;
  if (model.empty()) {
    const std::wstring modelsUrl = BuildModelsProbeUrl(endpoint);
    if (!IsValidAiEndpoint(modelsUrl)) {
      result.error = std::wstring(TrDual(
          L"Please enter a model name before testing the connection.",
          L"请先填写模型名称后再测试连接。"));
      result.latencyMs = ElapsedMs(startedAt);
      return result;
    }
    http = SendJsonHttp(L"GET", modelsUrl, key, dialect, {}, probeTimeouts);
  } else {
    const std::string payload = BuildTextOrVisionPayload(
        dialect, model, L"Reply with OK.", {}, 16);
    http = SendJsonHttp(L"POST", endpoint, key, dialect, payload, probeTimeouts);
  }

  result.latencyMs = ElapsedMs(startedAt);
  result.httpStatus = http.status;
  if (!http.error.empty()) {
    result.error = std::move(http.error);
    return result;
  }
  if (http.status < 200 || http.status >= 300) {
    result.error = FormatHttpStatusError(http.status, ExtractErrorFromResponse(http.body), dialect);
    return result;
  }

  result.ok = true;
  const std::wstring snippet = TrimWide(ExtractAiResponseText(http.body));
  const std::wstring latencyStr = std::to_wstring(result.latencyMs) + L" ms";
  if (!snippet.empty()) {
    std::wstring shortSnippet = snippet;
    if (shortSnippet.size() > 80) {
      shortSnippet.resize(80);
      shortSnippet += L"...";
    }
    result.text = std::wstring(TrDual(L"Connected (HTTP ", L"连接成功（HTTP ")) +
                  std::to_wstring(http.status) + L", " + latencyStr +
                  std::wstring(TrDual(L"): ", L"）：")) + shortSnippet;
  } else {
    result.text = std::wstring(TrDual(L"Connected (HTTP ", L"连接成功（HTTP ")) +
                  std::to_wstring(http.status) + L", " + latencyStr +
                  std::wstring(TrDual(L")", L"）"));
  }
  return result;
}

AiResult RunAiVisionPrompt(const Image& image,
                           std::wstring_view prompt,
                           const Config& config,
                           std::wstring_view ocrContext) {
  AiResult result;
  const auto startedAt = std::chrono::steady_clock::now();

  if (image.empty() && ocrContext.empty()) {
    result.error = std::wstring(TrDual(
        L"No image or text provided for AI analysis.",
        L"没有可供 AI 分析的截图或文本。"));
    result.latencyMs = ElapsedMs(startedAt);
    return result;
  }

  const std::wstring endpoint = NormalizeAiEndpoint(config.aiEndpoint);
  if (!IsValidAiEndpoint(endpoint)) {
    result.error = std::wstring(TrDual(
        L"Invalid AI endpoint URL. Enter a complete HTTP(S) URL.",
        L"AI Endpoint 无效，请填写完整的 HTTP(S) 接口地址。"));
    result.latencyMs = ElapsedMs(startedAt);
    return result;
  }

  const std::wstring key = ResolveApiKey(config, endpoint);
  if (key.empty() && RequiresApiKey(config, endpoint)) {
    result.error = std::wstring(TrDual(
        L"API key is not configured. Open Settings to add a key (encrypted with Windows DPAPI).",
        L"尚未配置 AI API Key。请打开设置填写（将使用 Windows DPAPI 加密保存）。"));
    result.latencyMs = ElapsedMs(startedAt);
    return result;
  }

  const std::wstring resolvedPrompt = ResolveVisionPrompt(prompt, config);
  const AiDialect dialect = DetectDialect(config, endpoint);
  const bool textOnly = IsTextOnlyEndpointOrModel(config, endpoint) || image.empty();

  auto resolveOcrText = [&]() -> std::wstring {
    if (!TrimWide(ocrContext).empty()) return TrimWide(ocrContext);
    if (image.empty()) return {};
    std::wstring ocrError;
    const auto blocks = RunWindowsOcr(image, config, ocrError);
    std::wstring joined;
    for (const auto& block : blocks) {
      if (!joined.empty()) joined += L'\n';
      joined += block.sourceText;
    }
    return TrimWide(joined);
  };

  auto buildTextFallbackPrompt = [&](const std::wstring& ocrText) -> std::wstring {
    return resolvedPrompt + L"\n\n[Screenshot OCR Text]\n" + ocrText;
  };

  HttpResult http;
  if (textOnly) {
    const std::wstring ocrText = resolveOcrText();
    if (ocrText.empty()) {
      result.error = std::wstring(TrDual(
          L"Current text-only AI model requires readable text, but local OCR found none. Switch to a vision-capable model (OpenAI, Anthropic, SiliconFlow, OpenRouter, or Ollama Vision).",
          L"当前为纯文本模型且本地 OCR 未识别到文字，无法分析纯图像。请切换支持多模态识图的模型（如 OpenAI、Anthropic、硅基流动、OpenRouter 或 Ollama Vision）。"));
      result.latencyMs = ElapsedMs(startedAt);
      return result;
    }
    const std::string payload = BuildTextOrVisionPayload(
        dialect, config.aiModel, buildTextFallbackPrompt(ocrText), {}, 2048);
    http = SendJsonHttp(L"POST", endpoint, key, dialect, payload);
  } else {
    const auto pngBytes = EncodePng(image);
    if (pngBytes.empty()) {
      result.error = std::wstring(TrDual(L"Failed to encode screenshot as PNG.",
                                         L"无法将截图编码为 PNG。"));
      result.latencyMs = ElapsedMs(startedAt);
      return result;
    }
    const std::string rawBase64 = WideToUtf8(Base64Encode(pngBytes));
    std::wstring visionPrompt = resolvedPrompt;
    const std::wstring trimmedOcr = TrimWide(ocrContext);
    if (!trimmedOcr.empty()) {
      visionPrompt += L"\n\n[Supplemental OCR Text]\n" + trimmedOcr;
    }
    const std::string payload = BuildTextOrVisionPayload(
        dialect, config.aiModel, visionPrompt, rawBase64, 2048);
    http = SendJsonHttp(L"POST", endpoint, key, dialect, payload);

    // Graceful automatic fallback to structured OCR text if a custom model rejects image input.
    if (http.error.empty() && LooksLikeUnsupportedImageError(http.status, http.body)) {
      const std::wstring ocrText = resolveOcrText();
      if (!ocrText.empty()) {
        const std::string fallbackPayload = BuildTextOrVisionPayload(
            dialect, config.aiModel, buildTextFallbackPrompt(ocrText), {}, 2048);
        http = SendJsonHttp(L"POST", endpoint, key, dialect, fallbackPayload);
      }
    }
  }

  result.latencyMs = ElapsedMs(startedAt);
  result.httpStatus = http.status;
  if (!http.error.empty()) {
    result.error = std::move(http.error);
    return result;
  }
  if (http.status < 200 || http.status >= 300) {
    result.error = FormatHttpStatusError(http.status, ExtractErrorFromResponse(http.body), dialect);
    return result;
  }

  const std::wstring extracted = TrimWide(ExtractAiResponseText(http.body));
  if (extracted.empty()) {
    result.error = std::wstring(TrDual(
        L"AI returned success but no text content was found in the response.",
        L"AI 返回成功，但响应中未找到有效文本内容。"));
    return result;
  }
  result.ok = true;
  result.text = extracted;
  return result;
}

TranslationResult TranslateImage(const Image& image, const Config& config) {
  TranslationResult result;
  if (image.empty()) {
    result.error = std::wstring(TrDual(L"No screenshot available to translate.",
                                       L"没有可翻译的截图。"));
    return result;
  }

  const std::wstring endpoint = NormalizeAiEndpoint(config.aiEndpoint);
  if (!IsValidAiEndpoint(endpoint)) {
    result.error = std::wstring(TrDual(
        L"Invalid AI endpoint URL. Enter a complete HTTP(S) URL.",
        L"AI Endpoint 无效，请填写完整的 HTTP(S) 接口地址。"));
    return result;
  }

  const std::wstring key = ResolveApiKey(config, endpoint);
  if (key.empty() && RequiresApiKey(config, endpoint)) {
    result.error = std::wstring(TrDual(
        L"API key is not configured. Open Settings; keys are encrypted via Windows DPAPI.",
        L"尚未配置 AI API Key。请打开设置；Key 会用 Windows DPAPI 加密保存。"));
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

  const AiDialect dialect = DetectDialect(config, endpoint);
  const std::wstring targetLang = config.targetLanguage.empty() ? L"简体中文" : config.targetLanguage;

  if (!result.usedLocalOcr && IsTextOnlyEndpointOrModel(config, endpoint)) {
    result.error = std::wstring(TrDual(
        L"Local OCR found no text and the configured model does not support direct image vision.",
        L"本地 OCR 未识别到文字，且当前配置的纯文本模型不支持直接识图翻译。"));
    return result;
  }

  std::wstring promptText;
  std::string rawPngBase64;
  if (result.usedLocalOcr) {
    const std::wstring instruction =
        L"你是嵌入截图工具的翻译引擎。输入是包含 " + std::to_wstring(result.blocks.size()) +
        L" 个字符串的 JSON 数组。请将每个字符串逐条翻译为" + targetLang +
        L"，输出长度严格为 " + std::to_wstring(result.blocks.size()) +
        L" 且顺序一一对应的 JSON 字符串数组。不要合并或拆分条目；译文要简洁自然、长度尽量接近原文；数字、URL、代码、品牌名保持原样。只输出纯 JSON 数组，不要 Markdown 代码块或任何解释。";
    promptText = instruction + L"\n\n" + Utf8ToWide(TextArrayJson(result.blocks));
  } else {
    promptText = L"你是精确的截图翻译器。识别图片中的全部可读文字并翻译为" + targetLang +
                 L"。保持原有段落、列表结构、数字、代码和专有名词；只输出译文，不解释。";
    const auto png = EncodePng(image);
    rawPngBase64 = WideToUtf8(Base64Encode(png));
  }

  const std::string payload = BuildTextOrVisionPayload(
      dialect, config.aiModel, promptText, rawPngBase64, 4096);
  const HttpResult response = SendJsonHttp(L"POST", endpoint, key, dialect, payload);
  if (!response.error.empty()) {
    result.error = response.error;
    return result;
  }
  if (response.status < 200 || response.status >= 300) {
    const std::wstring detail = ExtractErrorFromResponse(response.body);
    if (!result.usedLocalOcr) {
      result.error = std::wstring(TrDual(
                         L"Local OCR found no text and direct vision translation failed (HTTP ",
                         L"本地 OCR 未识别到文字，尝试直接识图也失败（HTTP ")) +
                     std::to_wstring(response.status) +
                     (detail.empty() ? L"" : L"：" + detail) +
                     std::wstring(TrDual(L")", L"）"));
      return result;
    }
    result.error = FormatHttpStatusError(response.status, detail, dialect);
    return result;
  }

  const std::wstring responseText = ExtractAiResponseText(response.body);
  if (responseText.empty()) {
    result.error = std::wstring(TrDual(
        L"AI returned success, but no translated text field was found.",
        L"AI 返回成功，但没有找到译文字段。"));
    return result;
  }

  if (!result.blocks.empty()) {
    auto translated = ParseTranslationArray(WideToUtf8(responseText));
    if (translated.empty() && result.blocks.size() == 1) {
      const std::wstring single = TrimWide(responseText);
      if (!single.empty()) translated.push_back(single);
    }
    if (translated.size() != result.blocks.size()) {
      result.error = std::wstring(TrDual(
                         L"Translation array count (", L"AI 返回的逐行译文数量（")) +
                     std::to_wstring(translated.size()) +
                     std::wstring(TrDual(L") did not match OCR blocks (", L"）与 OCR 结果（")) +
                     std::to_wstring(result.blocks.size()) +
                     std::wstring(TrDual(L"). Please retry.", L"）不一致，请重试。"));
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
