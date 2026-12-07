#include "local_api.h"
#include <winsock2.h>
#include <ws2tcpip.h>

namespace feather {
namespace {

std::string ToLowerAscii(std::string_view value) {
  std::string out(value);
  for (char& ch : out) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
  return out;
}

std::wstring ToLowerWide(std::wstring_view value) {
  std::wstring out(value);
  for (wchar_t& ch : out) ch = static_cast<wchar_t>(std::towlower(ch));
  return out;
}

std::string_view TrimAscii(std::string_view value) {
  const size_t start = value.find_first_not_of(" \t\r\n");
  if (start == std::string_view::npos) return {};
  const size_t end = value.find_last_not_of(" \t\r\n");
  return value.substr(start, end - start + 1);
}

std::string HeaderValue(std::string_view headersBlock, std::string_view name) {
  const size_t firstBreak = headersBlock.find("\r\n");
  if (firstBreak == std::string_view::npos) return {};
  size_t at = firstBreak + 2;
  const std::string expected = ToLowerAscii(name);
  while (at < headersBlock.size()) {
    const size_t end = headersBlock.find("\r\n", at);
    if (end == at || end == std::string_view::npos) break;
    const size_t colon = headersBlock.find(':', at);
    if (colon != std::string_view::npos && colon < end) {
      if (ToLowerAscii(headersBlock.substr(at, colon - at)) == expected) {
        return std::string(TrimAscii(headersBlock.substr(colon + 1, end - colon - 1)));
      }
    }
    at = end + 2;
  }
  return {};
}

bool ConstantTimeEquals(std::string_view a, std::string_view b) {
  if (a.size() != b.size()) return false;
  unsigned char diff = 0;
  for (size_t i = 0; i < a.size(); ++i) {
    diff |= static_cast<unsigned char>(a[i] ^ b[i]);
  }
  return diff == 0;
}

bool VerifyBearerAuth(std::string_view authorizationHeader, std::string_view expectedToken) {
  if (expectedToken.empty()) return false;
  const std::string_view trimmed = TrimAscii(authorizationHeader);
  if (trimmed.size() < 7) return false;
  if (ToLowerAscii(trimmed.substr(0, 7)) != "bearer ") return false;
  const std::string_view provided = TrimAscii(trimmed.substr(7));
  return ConstantTimeEquals(provided, expectedToken);
}

void SendAll(SOCKET socket, std::string_view data) {
  size_t sentTotal = 0;
  while (sentTotal < data.size()) {
    const int chunk = static_cast<int>(std::min<size_t>(data.size() - sentTotal, 65536));
    const int n = send(socket, data.data() + sentTotal, chunk, 0);
    if (n <= 0) break;
    sentTotal += static_cast<size_t>(n);
  }
}

void Reply(SOCKET socket, int code, std::string_view status, std::string_view json,
           std::string_view extraHeaders = {}) {
  std::string response = "HTTP/1.1 " + std::to_string(code) + " " + std::string(status) +
      "\r\nContent-Type: application/json; charset=utf-8"
      "\r\nCache-Control: no-store"
      "\r\nX-Content-Type-Options: nosniff"
      "\r\nConnection: close";
  if (!extraHeaders.empty()) {
    response += "\r\n";
    response += extraHeaders;
  }
  response += "\r\nContent-Length: " + std::to_string(json.size()) + "\r\n\r\n";
  response += json;
  SendAll(socket, response);
}

std::optional<CaptureMode> ParseModeStrict(std::wstring_view raw) {
  const std::wstring mode = ToLowerWide(raw);
  if (mode == L"region") return CaptureMode::Region;
  if (mode == L"window") return CaptureMode::Window;
  if (mode == L"fullscreen") return CaptureMode::Fullscreen;
  if (mode == L"scroll") return CaptureMode::Scroll;
  if (mode == L"pin") return CaptureMode::Pin;
  if (mode == L"translate") return CaptureMode::Translate;
  if (mode == L"ocr") return CaptureMode::Ocr;
  if (mode == L"record") return CaptureMode::Record;
  if (mode == L"freehand") return CaptureMode::Freehand;
  if (mode == L"ellipse") return CaptureMode::Ellipse;
  return std::nullopt;
}

const char* ModeName(CaptureMode mode) {
  switch (mode) {
    case CaptureMode::Region: return "region";
    case CaptureMode::Window: return "window";
    case CaptureMode::Fullscreen: return "fullscreen";
    case CaptureMode::Scroll: return "scroll";
    case CaptureMode::Pin: return "pin";
    case CaptureMode::Translate: return "translate";
    case CaptureMode::Ocr: return "ocr";
    case CaptureMode::Record: return "record";
    case CaptureMode::Freehand: return "freehand";
    case CaptureMode::Ellipse: return "ellipse";
  }
  return "region";
}

std::optional<bool> ParseBoolStrict(std::wstring_view raw) {
  const std::wstring v = ToLowerWide(raw);
  if (v == L"1" || v == L"true" || v == L"yes") return true;
  if (v == L"0" || v == L"false" || v == L"no") return false;
  return std::nullopt;
}

std::optional<int> ParseIntStrict(std::wstring_view raw, int minVal, int maxVal) {
  if (raw.empty() || raw.size() > 10) return std::nullopt;
  int value = 0;
  for (wchar_t ch : raw) {
    if (ch < L'0' || ch > L'9') return std::nullopt;
    value = value * 10 + (ch - L'0');
    if (value > maxVal) return std::nullopt;
  }
  if (value < minVal || value > maxVal) return std::nullopt;
  return value;
}

// Lightweight flat JSON field lookup for optional POST JSON request bodies.
std::optional<std::string> ExtractFlatJsonField(std::string_view body, std::string_view key) {
  const std::string needle = "\"" + std::string(key) + "\"";
  size_t pos = body.find(needle);
  while (pos != std::string_view::npos) {
    size_t at = pos + needle.size();
    while (at < body.size() && (body[at] == ' ' || body[at] == '\t' || body[at] == '\r' || body[at] == '\n')) ++at;
    if (at < body.size() && body[at] == ':') {
      ++at;
      while (at < body.size() && (body[at] == ' ' || body[at] == '\t' || body[at] == '\r' || body[at] == '\n')) ++at;
      if (at >= body.size()) return std::nullopt;
      if (body[at] == '\"') {
        ++at;
        std::string out;
        while (at < body.size() && body[at] != '\"') {
          if (body[at] == '\\' && at + 1 < body.size()) ++at;
          out.push_back(body[at++]);
        }
        return out;
      }
      const size_t start = at;
      while (at < body.size() && body[at] != ',' && body[at] != '}' &&
             body[at] != ' ' && body[at] != '\t' && body[at] != '\r' && body[at] != '\n') {
        ++at;
      }
      if (at > start) return std::string(body.substr(start, at - start));
      return std::nullopt;
    }
    pos = body.find(needle, pos + 1);
  }
  return std::nullopt;
}

std::optional<std::wstring> ParamFromQueryOrBody(std::wstring_view widePath,
                                                 std::string_view body,
                                                 std::wstring_view queryKey,
                                                 std::string_view jsonKey) {
  if (auto q = QueryValue(widePath, queryKey)) return q;
  if (!body.empty()) {
    if (auto j = ExtractFlatJsonField(body, jsonKey)) return Utf8ToWide(*j);
  }
  return std::nullopt;
}

bool LooksLikeJsonContainer(std::string_view text) {
  const std::string_view trimmed = TrimAscii(text);
  if (trimmed.size() < 2) return false;
  return (trimmed.front() == '{' && trimmed.back() == '}') ||
         (trimmed.front() == '[' && trimmed.back() == ']');
}

}  // namespace

LocalApiServer::~LocalApiServer() { Stop(); }

bool LocalApiServer::Start(HWND target, int port, const std::wstring& token) {
  return Start(target, port, token, {});
}

bool LocalApiServer::Start(HWND target, int port, const std::wstring& token,
                           LocalApiHandlers handlers) {
  Stop();
  if (port < 0 || port > 65535) {
    std::scoped_lock lock(mutex_);
    error_ = L"Invalid local API port";
    return false;
  }

  WSADATA data{};
  if (WSAStartup(MAKEWORD(2, 2), &data) != 0) {
    std::scoped_lock lock(mutex_);
    error_ = L"WSAStartup failed: " + std::to_wstring(WSAGetLastError());
    return false;
  }
  wsaStarted_.store(true);

  SOCKET listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (listener == INVALID_SOCKET) {
    {
      std::scoped_lock lock(mutex_);
      error_ = L"Socket creation failed: " + std::to_wstring(WSAGetLastError());
    }
    if (wsaStarted_.exchange(false)) WSACleanup();
    return false;
  }

  BOOL exclusive = TRUE;
  setsockopt(listener, SOL_SOCKET, SO_EXCLUSIVEADDRUSE,
             reinterpret_cast<const char*>(&exclusive), sizeof(exclusive));

  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  address.sin_port = htons(static_cast<u_short>(port));

  if (bind(listener, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == SOCKET_ERROR ||
      listen(listener, 16) == SOCKET_ERROR) {
    const int err = WSAGetLastError();
    {
      std::scoped_lock lock(mutex_);
      error_ = L"本地 API 端口监听失败：" + std::to_wstring(err);
    }
    closesocket(listener);
    if (wsaStarted_.exchange(false)) WSACleanup();
    return false;
  }

  sockaddr_in boundAddr{};
  int boundLen = sizeof(boundAddr);
  if (getsockname(listener, reinterpret_cast<sockaddr*>(&boundAddr), &boundLen) == 0) {
    boundPort_.store(ntohs(boundAddr.sin_port));
  } else {
    boundPort_.store(port);
  }

  {
    std::scoped_lock lock(mutex_);
    target_ = target;
    port_ = port;
    token_ = WideToUtf8(token);
    handlers_ = std::move(handlers);
    error_.clear();
  }

  listener_.store(static_cast<uintptr_t>(listener));
  running_.store(true);
  thread_ = std::thread([this] { Run(); });
  return true;
}

void LocalApiServer::SetHandlers(LocalApiHandlers handlers) {
  std::scoped_lock lock(mutex_);
  handlers_ = std::move(handlers);
}

void LocalApiServer::Stop() {
  running_.store(false);
  const SOCKET listener =
      static_cast<SOCKET>(listener_.exchange(static_cast<uintptr_t>(INVALID_SOCKET)));
  if (listener != INVALID_SOCKET) {
    shutdown(listener, SD_BOTH);
    closesocket(listener);
  }
  if (thread_.joinable()) thread_.join();
  boundPort_.store(0);
  if (wsaStarted_.exchange(false)) WSACleanup();
}

std::wstring LocalApiServer::lastError() const {
  std::scoped_lock lock(mutex_);
  return error_;
}

void LocalApiServer::Run() {
  const SOCKET listener = static_cast<SOCKET>(listener_.load());
  if (listener == INVALID_SOCKET) {
    running_.store(false);
    return;
  }

  while (running_.load()) {
    SOCKET client = accept(listener, nullptr, nullptr);
    if (client == INVALID_SOCKET) break;
    Handle(static_cast<uintptr_t>(client));
    shutdown(client, SD_SEND);
    closesocket(client);
  }

  const uintptr_t expected = listener_.exchange(static_cast<uintptr_t>(INVALID_SOCKET));
  if (expected == static_cast<uintptr_t>(listener)) {
    closesocket(listener);
  }
  running_.store(false);
}

void LocalApiServer::Handle(uintptr_t rawClient) {
  SOCKET client = static_cast<SOCKET>(rawClient);
  DWORD timeout = 2000;
  setsockopt(client, SOL_SOCKET, SO_RCVTIMEO,
             reinterpret_cast<const char*>(&timeout), sizeof(timeout));
  setsockopt(client, SOL_SOCKET, SO_SNDTIMEO,
             reinterpret_cast<const char*>(&timeout), sizeof(timeout));

  std::string request;
  char buffer[4096];
  size_t headerEnd = std::string::npos;
  while (request.size() < 16384) {
    headerEnd = request.find("\r\n\r\n");
    if (headerEnd != std::string::npos) break;
    const int got = recv(client, buffer, sizeof(buffer), 0);
    if (got <= 0) break;
    request.append(buffer, got);
  }
  if (headerEnd == std::string::npos) {
    Reply(client, 400, "Bad Request", "{\"ok\":false,\"error\":\"bad_request\"}");
    return;
  }

  const std::string_view headersView(request.data(), headerEnd + 2);
  const std::string contentLengthStr = HeaderValue(headersView, "content-length");
  size_t contentLength = 0;
  if (!contentLengthStr.empty()) {
    auto parsedLen = ParseIntStrict(Utf8ToWide(contentLengthStr), 0, 65536);
    if (!parsedLen) {
      Reply(client, 400, "Bad Request", "{\"ok\":false,\"error\":\"invalid_content_length\"}");
      return;
    }
    contentLength = static_cast<size_t>(*parsedLen);
  }

  const size_t bodyStart = headerEnd + 4;
  while (request.size() - bodyStart < contentLength) {
    const size_t remaining = contentLength - (request.size() - bodyStart);
    const int toRead = static_cast<int>(std::min<size_t>(sizeof(buffer), remaining));
    const int got = recv(client, buffer, toRead, 0);
    if (got <= 0) break;
    request.append(buffer, got);
  }
  const std::string_view body(request.data() + bodyStart,
                              std::min(contentLength, request.size() - bodyStart));

  const size_t firstEnd = request.find("\r\n");
  const std::string_view firstLine = firstEnd == std::string::npos
      ? std::string_view{} : std::string_view(request.data(), firstEnd);
  const size_t space1 = firstLine.find(' ');
  const size_t space2 = space1 == std::string_view::npos
      ? std::string_view::npos : firstLine.find(' ', space1 + 1);
  if (space1 == std::string_view::npos || space2 == std::string_view::npos || space1 == 0) {
    Reply(client, 400, "Bad Request", "{\"ok\":false,\"error\":\"bad_request\"}");
    return;
  }

  const std::string method(firstLine.substr(0, space1));
  const std::string fullPath(firstLine.substr(space1 + 1, space2 - space1 - 1));
  const size_t queryPos = fullPath.find('?');
  const std::string route = queryPos == std::string::npos ? fullPath : fullPath.substr(0, queryPos);

  std::string tokenCopy;
  LocalApiHandlers handlers;
  HWND targetCopy{};
  {
    std::scoped_lock lock(mutex_);
    tokenCopy = token_;
    handlers = handlers_;
    targetCopy = target_;
  }

  // Public status endpoints (never expose API token).
  if (route == "/v1/status") {
    if (method != "GET") {
      Reply(client, 405, "Method Not Allowed",
            "{\"ok\":false,\"error\":\"method_not_allowed\"}", "Allow: GET");
      return;
    }
    Reply(client, 200, "OK",
          "{\"ok\":true,\"app\":\"JJJ\",\"legacy_app\":\"JieJieJie\","
          "\"display_name\":\"JJJ · 捷截桀\",\"version\":\"" JJJ_VERSION "\","
          "\"api_versions\":[1,2]}");
    return;
  }

  if (route == "/v2/status") {
    if (method != "GET") {
      Reply(client, 405, "Method Not Allowed",
            "{\"ok\":false,\"error\":\"method_not_allowed\"}", "Allow: GET");
      return;
    }
    std::string payload =
        "{\"ok\":true,\"app\":\"JJJ\",\"legacy_app\":\"JieJieJie\","
        "\"display_name\":\"JJJ · 捷截桀\",\"version\":\"" JJJ_VERSION "\","
        "\"api_version\":2,\"api_versions\":[1,2],"
        "\"endpoints\":[\"/v1/status\",\"/v1/capture\",\"/v2/status\",\"/v2/capture\","
        "\"/v2/capture/repeat\",\"/v2/history\",\"/v2/pin/clipboard\","
        "\"/v2/pins/toggle\",\"/v2/pins/arrange\",\"/v2/pins/unghost\","
        "\"/v2/pins/close\",\"/v2/ocr\"]";
    if (handlers.getStatusExtra) {
      const std::string extra = handlers.getStatusExtra();
      const std::string_view trimmedExtra = TrimAscii(extra);
      const bool containsSecret = !tokenCopy.empty() && trimmedExtra.find(tokenCopy) != std::string_view::npos;
      if (!containsSecret && LooksLikeJsonContainer(trimmedExtra)) {
        payload += ",\"extra\":";
        payload += trimmedExtra;
      }
    }
    payload += "}";
    Reply(client, 200, "OK", payload);
    return;
  }

  // Strict Bearer token authentication on all non-status endpoints.
  const std::string authorization = HeaderValue(headersView, "authorization");
  if (!VerifyBearerAuth(authorization, tokenCopy)) {
    Reply(client, 401, "Unauthorized",
          "{\"ok\":false,\"error\":\"unauthorized\"}",
          "WWW-Authenticate: Bearer realm=\"JJJ\"");
    return;
  }

  const std::wstring widePath = Utf8ToWide(fullPath);

  // POST /v1/capture and POST /v2/capture
  if (route == "/v1/capture" || route == "/v2/capture") {
    if (method != "POST") {
      Reply(client, 405, "Method Not Allowed",
            "{\"ok\":false,\"error\":\"method_not_allowed\"}", "Allow: POST");
      return;
    }

    LocalApiCaptureParams params;
    if (auto modeStr = ParamFromQueryOrBody(widePath, body, L"mode", "mode")) {
      auto parsed = ParseModeStrict(*modeStr);
      if (!parsed) {
        Reply(client, 400, "Bad Request", "{\"ok\":false,\"error\":\"invalid_mode\"}");
        return;
      }
      params.mode = *parsed;
    }
    if (auto tempStr = ParamFromQueryOrBody(widePath, body, L"temporary", "temporary")) {
      auto parsed = ParseBoolStrict(*tempStr);
      if (!parsed) {
        Reply(client, 400, "Bad Request", "{\"ok\":false,\"error\":\"invalid_temporary\"}");
        return;
      }
      params.temporary = *parsed;
    }
    if (auto delayStr = ParamFromQueryOrBody(widePath, body, L"delay", "delay")) {
      auto parsed = ParseIntStrict(*delayStr, 0, 30);
      if (!parsed) {
        Reply(client, 400, "Bad Request", "{\"ok\":false,\"error\":\"invalid_delay\"}");
        return;
      }
      params.delaySeconds = *parsed;
    }
    if (auto editStr = ParamFromQueryOrBody(widePath, body, L"edit", "edit")) {
      auto parsed = ParseBoolStrict(*editStr);
      if (!parsed) {
        Reply(client, 400, "Bad Request", "{\"ok\":false,\"error\":\"invalid_edit\"}");
        return;
      }
      params.editStage = *parsed;
    }

    bool accepted = false;
    if (handlers.capture) {
      accepted = handlers.capture(params);
    } else if (targetCopy) {
      const WPARAM packed = static_cast<WPARAM>(params.mode) |
                            (params.temporary ? 0x100 : 0) |
                            (params.editStage ? 0x200 : 0);
      accepted = PostMessageW(targetCopy, kApiCaptureMessage, packed,
                              static_cast<LPARAM>(params.delaySeconds)) != FALSE;
    }
    if (!accepted) {
      Reply(client, 400, "Bad Request", "{\"ok\":false,\"error\":\"capture_rejected\"}");
      return;
    }
    const std::string json =
        std::string("{\"ok\":true,\"status\":\"capture_started\",\"mode\":\"") +
        ModeName(params.mode) + "\",\"temporary\":" + (params.temporary ? "true" : "false") +
        ",\"delay\":" + std::to_string(params.delaySeconds) +
        ",\"edit\":" + (params.editStage ? "true" : "false") + "}";
    Reply(client, 200, "OK", json);
    return;
  }

  // POST /v2/capture/repeat
  if (route == "/v2/capture/repeat") {
    if (method != "POST") {
      Reply(client, 405, "Method Not Allowed",
            "{\"ok\":false,\"error\":\"method_not_allowed\"}", "Allow: POST");
      return;
    }
    if (!handlers.repeatCapture || !handlers.repeatCapture()) {
      Reply(client, 400, "Bad Request", "{\"ok\":false,\"error\":\"repeat_unavailable\"}");
      return;
    }
    Reply(client, 200, "OK", "{\"ok\":true,\"status\":\"repeat_capture_started\"}");
    return;
  }

  // GET /v2/history?q=&mode=&limit=
  if (route == "/v2/history") {
    if (method != "GET") {
      Reply(client, 405, "Method Not Allowed",
            "{\"ok\":false,\"error\":\"method_not_allowed\"}", "Allow: GET");
      return;
    }
    LocalApiHistoryQuery query;
    if (auto q = QueryValue(widePath, L"q")) query.query = *q;
    if (auto m = QueryValue(widePath, L"mode")) query.mode = *m;
    if (auto limitStr = QueryValue(widePath, L"limit")) {
      auto parsed = ParseIntStrict(*limitStr, 1, 500);
      if (!parsed) {
        Reply(client, 400, "Bad Request", "{\"ok\":false,\"error\":\"invalid_limit\"}");
        return;
      }
      query.limit = *parsed;
    }
    if (!handlers.getHistoryJson) {
      Reply(client, 200, "OK", "{\"ok\":true,\"items\":[]}");
      return;
    }
    const std::string raw = handlers.getHistoryJson(query);
    const std::string_view trimmed = TrimAscii(raw);
    if (trimmed.empty()) {
      Reply(client, 200, "OK", "{\"ok\":true,\"items\":[]}");
    } else if (trimmed.front() == '{' && trimmed.back() == '}') {
      Reply(client, 200, "OK", trimmed);
    } else if (trimmed.front() == '[' && trimmed.back() == ']') {
      Reply(client, 200, "OK", "{\"ok\":true,\"items\":" + std::string(trimmed) + "}");
    } else {
      Reply(client, 200, "OK", "{\"ok\":true,\"items\":[]}");
    }
    return;
  }

  // POST /v2/pin/clipboard
  if (route == "/v2/pin/clipboard") {
    if (method != "POST") {
      Reply(client, 405, "Method Not Allowed",
            "{\"ok\":false,\"error\":\"method_not_allowed\"}", "Allow: POST");
      return;
    }
    if (!handlers.pinClipboard || !handlers.pinClipboard()) {
      Reply(client, 400, "Bad Request", "{\"ok\":false,\"error\":\"clipboard_unavailable\"}");
      return;
    }
    Reply(client, 200, "OK", "{\"ok\":true,\"status\":\"pinned\"}");
    return;
  }

  // POST /v2/pins/toggle | arrange | unghost | close
  if (route == "/v2/pins/toggle" || route == "/v2/pins/arrange" ||
      route == "/v2/pins/unghost" || route == "/v2/pins/close") {
    if (method != "POST") {
      Reply(client, 405, "Method Not Allowed",
            "{\"ok\":false,\"error\":\"method_not_allowed\"}", "Allow: POST");
      return;
    }
    const std::string action = route.substr(std::strlen("/v2/pins/"));
    if (!handlers.pinsAction || !handlers.pinsAction(Utf8ToWide(action))) {
      Reply(client, 400, "Bad Request", "{\"ok\":false,\"error\":\"pins_action_failed\"}");
      return;
    }
    Reply(client, 200, "OK", "{\"ok\":true,\"action\":\"" + action + "\"}");
    return;
  }

  // POST /v2/ocr
  if (route == "/v2/ocr") {
    if (method != "POST") {
      Reply(client, 405, "Method Not Allowed",
            "{\"ok\":false,\"error\":\"method_not_allowed\"}", "Allow: POST");
      return;
    }
    const std::wstring source = ParamFromQueryOrBody(widePath, body, L"source", "source")
                                    .value_or(L"");
    if (!handlers.runOcrJson) {
      Reply(client, 400, "Bad Request", "{\"ok\":false,\"error\":\"ocr_unavailable\"}");
      return;
    }
    const std::string raw = handlers.runOcrJson(source);
    const std::string_view trimmed = TrimAscii(raw);
    if (trimmed.empty()) {
      Reply(client, 200, "OK", "{\"ok\":true,\"status\":\"ocr_started\"}");
    } else if (trimmed.front() == '{' && trimmed.back() == '}') {
      Reply(client, 200, "OK", trimmed);
    } else {
      Reply(client, 200, "OK",
            "{\"ok\":true,\"text\":\"" + JsonEscapeUtf8(trimmed) + "\"}");
    }
    return;
  }

  Reply(client, 404, "Not Found", "{\"ok\":false,\"error\":\"not_found\"}");
}

}  // namespace feather
