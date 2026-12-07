#include "local_api.h"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iostream>
#include <string>
#include <vector>

using namespace feather;

namespace {

bool Expect(bool condition, const char* scenario) {
  if (condition) return true;
  std::cerr << "FAIL " << scenario << '\n';
  return false;
}

struct HttpResponse {
  int status{0};
  std::string headers;
  std::string body;
};

HttpResponse SendLocalHttp(int port, std::string_view method, std::string_view path,
                           std::string_view authHeader = {},
                           std::string_view body = {}) {
  HttpResponse res;
  SOCKET sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (sock == INVALID_SOCKET) return res;

  DWORD timeout = 3000;
  setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));
  setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));

  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  addr.sin_port = htons(static_cast<u_short>(port));
  if (connect(sock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR) {
    closesocket(sock);
    return res;
  }

  std::string req = std::string(method) + " " + std::string(path) +
      " HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n";
  if (!authHeader.empty()) {
    req += "Authorization: " + std::string(authHeader) + "\r\n";
  }
  if (!body.empty()) {
    req += "Content-Type: application/json\r\nContent-Length: " +
           std::to_string(body.size()) + "\r\n";
  }
  req += "\r\n";
  req += body;

  send(sock, req.data(), static_cast<int>(req.size()), 0);

  std::string raw;
  char buf[4096];
  for (;;) {
    const int n = recv(sock, buf, sizeof(buf), 0);
    if (n <= 0) break;
    raw.append(buf, n);
  }
  closesocket(sock);

  const size_t split = raw.find("\r\n\r\n");
  if (split == std::string::npos) return res;
  res.headers = raw.substr(0, split);
  res.body = raw.substr(split + 4);

  const size_t sp1 = res.headers.find(' ');
  if (sp1 != std::string::npos) {
    try {
      res.status = std::stoi(res.headers.substr(sp1 + 1, 3));
    } catch (...) {
      res.status = 0;
    }
  }
  return res;
}

}  // namespace

int main() {
  bool ok = true;

  const std::wstring tokenWide = L"jjj-secret-token-a1b2c3d4";
  const std::string tokenUtf8 = WideToUtf8(tokenWide);
  const std::string validAuth = "Bearer " + tokenUtf8;

  LocalApiCaptureParams lastCapture{};
  int captureCalls = 0;
  int repeatCalls = 0;
  LocalApiHistoryQuery lastHistoryQuery{};
  int pinClipboardCalls = 0;
  std::vector<std::wstring> pinActions;
  std::wstring lastOcrSource;
  bool leakTokenInExtra = false;

  LocalApiHandlers handlers;
  handlers.capture = [&](const LocalApiCaptureParams& params) {
    lastCapture = params;
    ++captureCalls;
    return true;
  };
  handlers.repeatCapture = [&]() {
    ++repeatCalls;
    return true;
  };
  handlers.getHistoryJson = [&](const LocalApiHistoryQuery& q) -> std::string {
    lastHistoryQuery = q;
    return "{\"ok\":true,\"count\":1,\"items\":[{\"id\":\"cap-1\",\"mode\":\"region\"}]}";
  };
  handlers.pinClipboard = [&]() {
    ++pinClipboardCalls;
    return true;
  };
  handlers.pinsAction = [&](std::wstring_view action) {
    pinActions.emplace_back(action);
    return true;
  };
  handlers.runOcrJson = [&](std::wstring_view source) -> std::string {
    lastOcrSource = std::wstring(source);
    return "{\"ok\":true,\"text\":\"Hello OCR\",\"lines\":1}";
  };
  handlers.getStatusExtra = [&]() -> std::string {
    if (leakTokenInExtra) {
      return "{\"token\":\"" + tokenUtf8 + "\"}";
    }
    return "{\"pin_count\":3,\"history_count\":12}";
  };

  LocalApiServer server;
  ok &= Expect(server.Start(nullptr, 0, tokenWide, std::move(handlers)),
               "LocalApiServer starts on ephemeral 127.0.0.1 port");
  const int port = server.boundPort();
  ok &= Expect(server.running() && port > 0, "boundPort is valid and server running");

  if (port > 0) {
    // 1. Public GET /v1/status (no auth required, never leaks token)
    {
      const auto r = SendLocalHttp(port, "GET", "/v1/status");
      ok &= Expect(r.status == 200, "GET /v1/status -> 200");
      ok &= Expect(r.body.find("\"app\":\"JJJ\"") != std::string::npos,
                   "/v1/status reports app=JJJ");
      ok &= Expect(r.body.find("\"legacy_app\":\"JieJieJie\"") != std::string::npos,
                   "/v1/status reports legacy_app=JieJieJie");
      ok &= Expect(r.body.find("\"version\":\"1.0.0\"") != std::string::npos,
                   "/v1/status reports version=1.0.0");
      ok &= Expect(r.body.find("\"api_versions\":[1,2]") != std::string::npos,
                   "/v1/status reports api_versions=[1,2]");
      ok &= Expect(r.body.find(tokenUtf8) == std::string::npos,
                   "/v1/status never leaks token");
    }

    // 2. Public GET /v2/status (no auth required, includes safe extra, scrubs secret leak)
    {
      const auto r = SendLocalHttp(port, "GET", "/v2/status");
      ok &= Expect(r.status == 200, "GET /v2/status -> 200");
      ok &= Expect(r.body.find("\"api_version\":2") != std::string::npos,
                   "/v2/status reports api_version=2");
      ok &= Expect(r.body.find("\"pin_count\":3") != std::string::npos,
                   "/v2/status includes safe extra payload");
      ok &= Expect(r.body.find(tokenUtf8) == std::string::npos,
                   "/v2/status never leaks token");

      leakTokenInExtra = true;
      const auto rLeak = SendLocalHttp(port, "GET", "/v2/status");
      ok &= Expect(rLeak.status == 200 && rLeak.body.find(tokenUtf8) == std::string::npos,
                   "/v2/status actively blocks accidental token leak from extra callback");
      leakTokenInExtra = false;
    }

    // 3. 401 on missing / wrong Bearer token (and reject query token without Bearer header)
    {
      ok &= Expect(SendLocalHttp(port, "POST", "/v1/capture").status == 401,
                   "POST /v1/capture without token -> 401");
      ok &= Expect(SendLocalHttp(port, "POST", "/v2/capture", "Bearer wrong-token").status == 401,
                   "POST /v2/capture wrong Bearer -> 401");
      ok &= Expect(SendLocalHttp(port, "POST", "/v1/capture?token=" + tokenUtf8).status == 401,
                   "POST /v1/capture query token without Bearer -> 401");
      ok &= Expect(SendLocalHttp(port, "GET", "/v2/history").status == 401,
                   "GET /v2/history without token -> 401");
      ok &= Expect(captureCalls == 0, "unauthenticated requests never invoke handlers");
    }

    // 4. Authenticated POST /v1/capture (backward compatibility)
    {
      const auto r = SendLocalHttp(port, "POST", "/v1/capture?mode=scroll&temporary=1", validAuth);
      ok &= Expect(r.status == 200, "POST /v1/capture -> 200");
      ok &= Expect(captureCalls == 1 && lastCapture.mode == CaptureMode::Scroll &&
                   lastCapture.temporary && lastCapture.delaySeconds == 0 && !lastCapture.editStage,
                   "/v1/capture passes mode=scroll temporary=1");
    }

    // 5. Authenticated POST /v2/capture (query params + JSON body + validation)
    {
      const auto r = SendLocalHttp(
          port, "POST", "/v2/capture?mode=ocr&temporary=0&delay=3&edit=1", validAuth);
      ok &= Expect(r.status == 200, "POST /v2/capture query -> 200");
      ok &= Expect(captureCalls == 2 && lastCapture.mode == CaptureMode::Ocr &&
                   !lastCapture.temporary && lastCapture.delaySeconds == 3 && lastCapture.editStage,
                   "/v2/capture parses mode=ocr delay=3 edit=1");

      const auto rJson = SendLocalHttp(
          port, "POST", "/v2/capture", validAuth,
          "{\"mode\":\"record\",\"temporary\":true,\"delay\":5,\"edit\":false}");
      ok &= Expect(rJson.status == 200, "POST /v2/capture JSON body -> 200");
      ok &= Expect(captureCalls == 3 && lastCapture.mode == CaptureMode::Record &&
                   lastCapture.temporary && lastCapture.delaySeconds == 5 && !lastCapture.editStage,
                   "/v2/capture parses JSON body params");

      ok &= Expect(SendLocalHttp(port, "POST", "/v2/capture?mode=bogus", validAuth).status == 400,
                   "POST /v2/capture invalid mode -> 400");
      ok &= Expect(SendLocalHttp(port, "POST", "/v2/capture?delay=99", validAuth).status == 400,
                   "POST /v2/capture delay out of range -> 400");
    }

    // 6. Authenticated POST /v2/capture/repeat
    {
      const auto r = SendLocalHttp(port, "POST", "/v2/capture/repeat", validAuth);
      ok &= Expect(r.status == 200 && repeatCalls == 1, "POST /v2/capture/repeat -> 200");
    }

    // 7. Authenticated GET /v2/history
    {
      const auto r = SendLocalHttp(
          port, "GET", "/v2/history?q=error+log&mode=region&limit=15", validAuth);
      ok &= Expect(r.status == 200, "GET /v2/history -> 200");
      ok &= Expect(lastHistoryQuery.query == L"error log" &&
                   lastHistoryQuery.mode == L"region" &&
                   lastHistoryQuery.limit == 15,
                   "/v2/history decodes query, mode, limit");
      ok &= Expect(r.body.find("\"cap-1\"") != std::string::npos,
                   "/v2/history returns handler JSON");
      ok &= Expect(SendLocalHttp(port, "GET", "/v2/history?limit=0", validAuth).status == 400,
                   "GET /v2/history limit=0 -> 400");
    }

    // 8. Authenticated POST /v2/pin/clipboard & /v2/pins/*
    {
      ok &= Expect(SendLocalHttp(port, "POST", "/v2/pin/clipboard", validAuth).status == 200 &&
                   pinClipboardCalls == 1, "POST /v2/pin/clipboard -> 200");
      ok &= Expect(SendLocalHttp(port, "POST", "/v2/pins/toggle", validAuth).status == 200,
                   "POST /v2/pins/toggle -> 200");
      ok &= Expect(SendLocalHttp(port, "POST", "/v2/pins/arrange", validAuth).status == 200,
                   "POST /v2/pins/arrange -> 200");
      ok &= Expect(SendLocalHttp(port, "POST", "/v2/pins/unghost", validAuth).status == 200,
                   "POST /v2/pins/unghost -> 200");
      ok &= Expect(SendLocalHttp(port, "POST", "/v2/pins/close", validAuth).status == 200,
                   "POST /v2/pins/close -> 200");
      ok &= Expect(pinActions.size() == 4 &&
                   pinActions[0] == L"toggle" &&
                   pinActions[1] == L"arrange" &&
                   pinActions[2] == L"unghost" &&
                   pinActions[3] == L"close",
                   "all 4 /v2/pins/* actions dispatched accurately");
    }

    // 9. Authenticated POST /v2/ocr
    {
      const auto r = SendLocalHttp(port, "POST", "/v2/ocr?source=clipboard", validAuth);
      ok &= Expect(r.status == 200 && lastOcrSource == L"clipboard" &&
                   r.body.find("\"Hello OCR\"") != std::string::npos,
                   "POST /v2/ocr -> 200 with OCR JSON");
    }

    // 10. 405 Method Not Allowed & 404 Not Found
    {
      const auto rStatusPost = SendLocalHttp(port, "POST", "/v1/status");
      ok &= Expect(rStatusPost.status == 405 &&
                   rStatusPost.headers.find("Allow: GET") != std::string::npos,
                   "POST /v1/status -> 405");
      ok &= Expect(SendLocalHttp(port, "DELETE", "/v2/status").status == 405,
                   "DELETE /v2/status -> 405");
      ok &= Expect(SendLocalHttp(port, "GET", "/v2/capture", validAuth).status == 405,
                   "GET /v2/capture -> 405");
      ok &= Expect(SendLocalHttp(port, "POST", "/v2/history", validAuth).status == 405,
                   "POST /v2/history -> 405");
      ok &= Expect(SendLocalHttp(port, "GET", "/v2/pins/arrange", validAuth).status == 405,
                   "GET /v2/pins/arrange -> 405");
      ok &= Expect(SendLocalHttp(port, "GET", "/v2/ocr", validAuth).status == 405,
                   "GET /v2/ocr -> 405");
      ok &= Expect(SendLocalHttp(port, "GET", "/v2/unknown-route", validAuth).status == 404,
                   "GET /v2/unknown-route -> 404");
      ok &= Expect(SendLocalHttp(port, "POST", "/v1/capture_suffix", validAuth).status == 404,
                   "POST /v1/capture_suffix -> 404 (exact route match)");
    }
  }

  server.Stop();
  ok &= Expect(!server.running() && server.boundPort() == 0, "server stops cleanly");
  return ok ? 0 : 1;
}
