#pragma once
#include "ai.h"
#include "beautifier_window.h"
#include "history.h"
#include "history_window.h"
#include "hotkey.h"
#include "i18n.h"
#include "local_api.h"
#include "ocr_ai_sheet.h"
#include "overlay.h"
#include "recorder.h"

#include <array>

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
  void UpdateTrayVisuals();
  void ShowTrayMenu(POINT point);
  void HandleTrayCommand(UINT command);
  void ApplyTheme(std::wstring_view id, bool notifyUser = true);
  void ApplyLanguage(Lang lang, bool save = true);
  void RefreshAllThemes();
  void RefreshGlobalShortcuts();
  void HandleHotkey(int id, HWND activationSource);
  fs::path CaptureDirectory() const;
  void Notify(std::wstring_view title, std::wstring_view text, DWORD flags = NIIF_INFO);

  OverlayHooks MakeOverlayHooks();
  void RequestCapture(CaptureRequest request);
  void RepeatLastCapture(HWND activationSource = nullptr);
  void StartColorPicker(HWND activationSource = nullptr);
  void HandleOverlay(OverlayResult result);
  void CommitImage(const Image& image, bool temporary, bool forceSave = false,
                   CaptureMode mode = CaptureMode::Region, bool annotated = false,
                   bool showPreview = true);
  fs::path SaveAsAndRecord(const Image& image, CaptureMode mode, bool annotated);

  void StartTranslation(Image image, RECT screenRect, bool temporary);
  void StartScrolling(RECT screenRect, bool temporary);
  void StartRecording(RECT screenRect, RecordFormat format, int fps);

  void OpenBeautifier(const Image& image, const RECT& screenRect);
  void OpenOcrAiSheet(const Image& image, OcrAiTab initialTab = OcrAiTab::OcrText,
                      std::optional<OcrResult> precomputedOcr = std::nullopt,
                      std::optional<QrDecodeResult> precomputedQr = std::nullopt);
  void OpenQrGenerator(std::wstring initialText = {});
  void OpenHistory();
  void OpenPinForImage(const Image& image, std::optional<RECT> preferredRect = std::nullopt);
  void PinClipboardNow();
  void ToggleGhostPinsNow();
  void OpenSafeHttpUrl(std::wstring_view url);

  void SyncApiStateCache();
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
  bool startWithLoupe_{false};
  UINT heldCaptureKey_{};
  Config config_;
  HistoryStore history_;
  LocalApiServer api_;
  RegionRecorder recorder_;
  NOTIFYICONDATAW tray_{};
  UINT taskbarCreated_{};
  std::optional<RECT> lastCaptureRect_;
  std::array<std::optional<Shortcut>, 12> shortcuts_{};
  std::shared_ptr<std::atomic_bool> scrollCancel_;
  std::wstring pendingCaptureApp_;
  std::wstring pendingCaptureTitle_;
  std::wstring syncedPinGroups_;

  // Thread-safe snapshots read by LocalApiServer worker thread.
  mutable std::mutex apiStateMutex_;
  std::wstring apiOcrLanguage_;
  std::wstring apiThemeId_;
  std::wstring apiLanguageCode_;
  std::atomic<bool> hasLastRect_{false};
  std::atomic<size_t> ghostPinCount_{0};

  static App* current_;
};

}  // namespace feather
