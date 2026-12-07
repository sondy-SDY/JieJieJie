#pragma once
#include "common.h"

namespace feather {

struct LocalApiCaptureParams {
  CaptureMode mode{CaptureMode::Region};
  bool temporary{false};
  int delaySeconds{0};
  bool editStage{false};
};

struct LocalApiHistoryQuery {
  std::wstring query;
  std::wstring mode;
  int limit{50};
};

struct LocalApiHandlers {
  // POST /v1/capture and POST /v2/capture
  std::function<bool(const LocalApiCaptureParams&)> capture;
  // POST /v2/capture/repeat
  std::function<bool()> repeatCapture;
  // GET /v2/history?q=&mode=&limit= -> JSON object or array string
  std::function<std::string(const LocalApiHistoryQuery&)> getHistoryJson;
  // POST /v2/pin/clipboard
  std::function<bool()> pinClipboard;
  // POST /v2/pins/toggle | arrange | unghost | close
  std::function<bool(std::wstring_view action)> pinsAction;
  // POST /v2/ocr (?source=clipboard|region|last) -> JSON object string
  std::function<std::string(std::wstring_view source)> runOcrJson;
  // Optional extra JSON object string for GET /v2/status (never contains secrets/token)
  std::function<std::string()> getStatusExtra;
};

class LocalApiServer final {
 public:
  LocalApiServer() = default;
  ~LocalApiServer();
  LocalApiServer(const LocalApiServer&) = delete;
  LocalApiServer& operator=(const LocalApiServer&) = delete;

  // Binds strictly to 127.0.0.1. Passing port == 0 binds an ephemeral loopback
  // port retrievable via boundPort(). Preserves legacy 3-argument signature.
  bool Start(HWND target, int port, const std::wstring& token);
  bool Start(HWND target, int port, const std::wstring& token, LocalApiHandlers handlers);
  void SetHandlers(LocalApiHandlers handlers);
  void Stop();

  bool running() const { return running_.load(); }
  int boundPort() const { return boundPort_.load(); }
  std::wstring lastError() const;

 private:
  void Run();
  void Handle(uintptr_t client);
  HWND target_{};
  int port_{};
  std::atomic<int> boundPort_{0};
  std::string token_;
  LocalApiHandlers handlers_;
  std::atomic<bool> running_{false};
  std::atomic<bool> wsaStarted_{false};
  std::atomic<uintptr_t> listener_{static_cast<uintptr_t>(~0ull)};
  std::thread thread_;
  mutable std::mutex mutex_;
  std::wstring error_;
};

}  // namespace feather
