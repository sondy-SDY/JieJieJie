#pragma once
#include "common.h"

namespace feather {

class LocalApiServer final {
 public:
  LocalApiServer() = default;
  ~LocalApiServer();
  LocalApiServer(const LocalApiServer&) = delete;
  LocalApiServer& operator=(const LocalApiServer&) = delete;

  bool Start(HWND target, int port, const std::wstring& token);
  void Stop();
  bool running() const { return running_; }
  std::wstring lastError() const;

 private:
  void Run();
  void Handle(uintptr_t client);
  HWND target_{};
  int port_{};
  std::string token_;
  std::atomic<bool> running_{false};
  std::atomic<bool> wsaStarted_{false};
  std::atomic<uintptr_t> listener_{static_cast<uintptr_t>(~0ull)};
  std::thread thread_;
  mutable std::mutex mutex_;
  std::wstring error_;
};

}  // namespace feather
