#pragma once
#include "ai.h"
#include "hotkey.h"
#include "local_api.h"
#include "overlay.h"

namespace feather {

class App final {
 public:
  explicit App(HINSTANCE instance);
  ~App();
  bool Initialize();
  int Run();
  void HandleExternalUrl(std::wstring_view url);

 private:
  void AddTrayIcon();
  void RemoveTrayIcon();
  void ShowTrayMenu(POINT point);
  void HandleTrayCommand(UINT command);
  void ApplyTheme(std::wstring_view id);
  void RefreshGlobalShortcuts();
  CaptureRequest RequestForHotkey(int id) const;
  fs::path CaptureDirectory() const;
  void Notify(std::wstring_view title, std::wstring_view text, DWORD flags = NIIF_INFO);
  void RequestCapture(CaptureRequest request);
  void HandleOverlay(OverlayResult result);
  void CommitImage(const Image& image, bool temporary, bool forceSave = false);
  void StartTranslation(Image image, RECT screenRect, bool temporary);
  void StartScrolling(RECT screenRect, bool temporary);
  void RestartLocalApi();
  void OpenSettings();
  static LRESULT CALLBACK WindowProc(HWND, UINT, WPARAM, LPARAM);
  LRESULT Handle(UINT, WPARAM, LPARAM);
  static LRESULT CALLBACK KeyboardProc(int, WPARAM, LPARAM);

  HINSTANCE instance_{};
  HWND window_{};
  HHOOK keyboardHook_{};
  HICON appIcon_{};
  bool fallbackHotkeys_{false};
  bool capturing_{false};
  UINT heldCaptureKey_{};
  Config config_;
  LocalApiServer api_;
  NOTIFYICONDATAW tray_{};
  UINT taskbarCreated_{};
  std::optional<CaptureRequest> delayedCapture_;
  std::vector<Shortcut> shortcuts_;
  std::shared_ptr<std::atomic_bool> scrollCancel_;
  static App* current_;
};

}  // namespace feather
