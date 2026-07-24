#include "local_api.h"
#include <winsock2.h>
#include <ws2tcpip.h>

namespace feather {
namespace {

std::string HeaderValue(std::string_view request, std::string_view name) {
  size_t at = request.find("\r\n") + 2;
  while (at < request.size()) {
    const size_t end = request.find("\r\n", at);
    if (end == at || end == std::string_view::npos) break;
    const size_t colon = request.find(':', at);
    if (colon < end) {
      std::string key(request.substr(at, colon - at));
      std::transform(key.begin(), key.end(), key.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
      std::string expected(name);
      std::transform(expected.begin(), expected.end(), expected.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
      if (key == expected) {
        size_t value = colon + 1;
        while (value < end && request[value] == ' ') ++value;
        return std::string(request.substr(value, end - value));
      }
    }
    at = end + 2;
  }
  return {};
}

void Reply(SOCKET socket, int code, std::string_view status, std::string_view json) {
  const std::string response = "HTTP/1.1 " + std::to_string(code) + " " + std::string(status) +
      "\r\nContent-Type: application/json; charset=utf-8\r\nCache-Control: no-store\r\nConnection: close\r\nContent-Length: " +
      std::to_string(json.size()) + "\r\n\r\n" + std::string(json);
  send(socket, response.data(), static_cast<int>(response.size()), 0);
}

CaptureMode ParseMode(std::wstring_view path) {
  auto mode = QueryValue(path, L"mode").value_or(L"region");
  if (mode == L"scroll") return CaptureMode::Scroll;
  if (mode == L"translate") return CaptureMode::Translate;
  if (mode == L"pin") return CaptureMode::Pin;
  if (mode == L"fullscreen") return CaptureMode::Fullscreen;
  if (mode == L"window") return CaptureMode::Window;
  return CaptureMode::Region;
}

}  // namespace

LocalApiServer::~LocalApiServer() { Stop(); }

bool LocalApiServer::Start(HWND target, int port, const std::wstring& token) {
  Stop();
  WSADATA data{};
  if (WSAStartup(MAKEWORD(2, 2), &data) != 0) return false;
  wsaStarted_ = true;
  target_ = target;
  port_ = port;
  token_ = WideToUtf8(token);
  running_ = true;
  thread_ = std::thread([this] { Run(); });
  return true;
}

void LocalApiServer::Stop() {
  running_ = false;
  const SOCKET listener = static_cast<SOCKET>(listener_.exchange(static_cast<uintptr_t>(INVALID_SOCKET)));
  if (listener != INVALID_SOCKET) {
    shutdown(listener, SD_BOTH);
    closesocket(listener);
  }
  if (thread_.joinable()) thread_.join();
  if (wsaStarted_.exchange(false)) WSACleanup();
}

std::wstring LocalApiServer::lastError() const {
  std::scoped_lock lock(mutex_);
  return error_;
}

void LocalApiServer::Run() {
  SOCKET listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  listener_.store(static_cast<uintptr_t>(listener));
  if (listener == INVALID_SOCKET) { running_ = false; return; }
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  address.sin_port = htons(static_cast<u_short>(port_));
  BOOL exclusive = TRUE;
  setsockopt(listener, SOL_SOCKET, SO_EXCLUSIVEADDRUSE,
             reinterpret_cast<const char*>(&exclusive), sizeof(exclusive));
  if (bind(listener, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == SOCKET_ERROR ||
      listen(listener, 8) == SOCKET_ERROR) {
    std::scoped_lock lock(mutex_);
    error_ = L"本地 API 端口监听失败：" + std::to_wstring(WSAGetLastError());
    closesocket(listener);
    listener_.store(static_cast<uintptr_t>(INVALID_SOCKET));
    running_ = false;
    return;
  }
  while (running_) {
    SOCKET client = accept(listener, nullptr, nullptr);
    if (client == INVALID_SOCKET) break;
    Handle(static_cast<uintptr_t>(client));
    closesocket(client);
  }
  const uintptr_t expected = listener_.exchange(static_cast<uintptr_t>(INVALID_SOCKET));
  if (expected == static_cast<uintptr_t>(listener)) closesocket(listener);
  running_ = false;
}

void LocalApiServer::Handle(uintptr_t rawClient) {
  SOCKET client = static_cast<SOCKET>(rawClient);
  DWORD timeout = 2000;
  setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));
  std::string request;
  char buffer[4096];
  while (request.size() < 16384 && request.find("\r\n\r\n") == std::string::npos) {
    int got = recv(client, buffer, sizeof(buffer), 0);
    if (got <= 0) break;
    request.append(buffer, got);
  }
  const size_t firstEnd = request.find("\r\n");
  const std::string_view first = firstEnd == std::string::npos ? std::string_view{} : std::string_view(request).substr(0, firstEnd);
  const size_t space1 = first.find(' '), space2 = first.find(' ', space1 + 1);
  if (space1 == std::string_view::npos || space2 == std::string_view::npos) {
    Reply(client, 400, "Bad Request", "{\"error\":\"bad_request\"}"); return;
  }
  const std::string method(first.substr(0, space1));
  const std::string path(first.substr(space1 + 1, space2 - space1 - 1));
  if (method == "GET" && path == "/v1/status") {
    Reply(client, 200, "OK", "{\"ok\":true,\"app\":\"JieJieJie\",\"display_name\":\"捷截桀\",\"version\":\"" JIEJIEJIE_VERSION "\"}");
    return;
  }
  const std::string authorization = HeaderValue(request, "authorization");
  const std::wstring widePath = Utf8ToWide(path);
  const std::wstring queryToken = QueryValue(widePath, L"token").value_or(L"");
  if (authorization != "Bearer " + token_ && WideToUtf8(queryToken) != token_) {
    Reply(client, 401, "Unauthorized", "{\"error\":\"unauthorized\"}"); return;
  }
  if (method == "POST" && path.rfind("/v1/capture", 0) == 0) {
    const CaptureMode mode = ParseMode(widePath);
    const bool temporary = QueryValue(widePath, L"temporary").value_or(L"0") == L"1";
    const WPARAM packed = static_cast<WPARAM>(mode) | (temporary ? 0x100 : 0);
    PostMessageW(target_, kApiCaptureMessage, packed, 0);
    Reply(client, 202, "Accepted", "{\"ok\":true,\"status\":\"capture_started\"}");
    return;
  }
  Reply(client, 404, "Not Found", "{\"error\":\"not_found\"}");
}

}  // namespace feather
