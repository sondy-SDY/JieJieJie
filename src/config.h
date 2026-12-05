#pragma once
#include "common.h"
#include "theme.h"

namespace feather {

enum class ConfigSaveResult { Saved, ConfigWriteFailed, ApiKeyWriteFailed, RollbackFailed };

struct Config {
  // General & Appearance
  bool launchAtLogin{true};
  std::wstring language{L"auto"};
  std::wstring theme{L"aurora_purple"};
  bool themeFollowSystem{false};
  bool reducedMotion{false};

  // Capture & Export
  bool saveByDefault{true};
  bool playSound{false};
  bool showCursor{false};
  bool defaultEditStage{false};
  std::wstring captureDirectory;
  std::wstring exportFormat{L"png"};
  int jpegQuality{92};
  std::wstring filenameTemplate{L"JJJ_{yyyy}-{MM}-{dd}_{HH}-{mm}-{ss}"};
  int delaySeconds{3};

  // Scroll Capture
  int scrollPages{50};
  int scrollDelayMs{220};
  int scrollWheelClicks{6};

  // Recording (GIF / MP4)
  std::wstring recordFormat{L"gif"};
  int recordFps{15};
  bool recordIncludeCursor{true};
  int recordMaxSeconds{60};

  // Local HTTP API
  int apiPort{37219};
  bool localApiEnabled{true};
  std::wstring apiToken;

  // AI & OCR
  std::wstring aiProvider{L"custom"};
  std::wstring aiEndpoint{L"https://api.openai.com/v1/responses"};
  std::wstring aiModel{L"gpt-5.6-terra"};
  std::wstring targetLanguage{L"简体中文"};
  std::wstring sourceLanguage{L"auto"};
  bool preferLocalOcr{true};
  std::wstring ocrLanguage;
  std::wstring aiVisionPromptCustom;
  std::wstring aiVisionPresetsSerialized;

  // History
  bool historyEnabled{true};
  bool historyIncognito{false};
  int historyMaxItems{200};
  int historyRetentionDays{30};

  // Pinboard
  std::wstring pinGroups;
  bool pinRestoreSession{false};
  bool pinShowHoverBar{true};
  bool pinDefaultShadow{true};

  // Beautifier Defaults
  std::wstring beautifyBackgroundId{L"aurora_mesh"};
  int beautifyPadding{48};
  int beautifyCornerRadius{14};
  int beautifyShadowIntensity{65};
  int beautifyInset{0};
  std::wstring beautifyChrome{L"macos"};
  std::wstring beautifyAspectRatio{L"auto"};
  bool beautifyWatermarkEnabled{false};
  std::wstring beautifyWatermarkText{L"JJJ"};
  int beautifyWatermarkOpacity{35};
  int beautifyWatermarkCorner{3};

  // Annotation & Color Picker Palette (up to 16 recent colors)
  std::vector<COLORREF> colorHistory;

  // Hotkeys (5 PrtSc defaults + Repeat Last + 6 opt-in unassigned slots)
  std::wstring hotkeyRegion{L"PrtSc"};
  std::wstring hotkeyCopy{L"Shift+PrtSc"};
  std::wstring hotkeyScroll{L"Ctrl+PrtSc"};
  std::wstring hotkeyWindow{L"Alt+PrtSc"};
  std::wstring hotkeyPin{L"Ctrl+Shift+PrtSc"};
  std::wstring hotkeyRepeatLast{L"Ctrl+Alt+PrtSc"};
  std::wstring hotkeyOcr;
  std::wstring hotkeyRecord;
  std::wstring hotkeyPinClipboard;
  std::wstring hotkeyToggleGhostPins;
  std::wstring hotkeyHistoryGallery;
  std::wstring hotkeyColorPicker;

  void AddColorToHistory(COLORREF color);
  std::wstring EffectiveThemeId() const;
  bool EffectiveReducedMotion() const;

  static fs::path DataDirectory();
  static fs::path IniPath();
  static bool MigrateLegacyDirectory(const fs::path& targetDir, const fs::path& legacyDir);
  static Config Load();
  static Config LoadFrom(const fs::path& directory);
  bool Save() const;
  // A blank key preserves the existing encrypted key. Explicit directories also
  // allow portable callers and tests to avoid the current user's settings.
  ConfigSaveResult SaveWithApiKey(std::wstring_view key) const;
  ConfigSaveResult SaveWithApiKey(std::wstring_view key, const fs::path& directory) const;
  static bool SavePinGroupsAtomic(std::wstring_view serializedGroups,
                                  const fs::path& directory = {});
  std::wstring LoadApiKey() const;
  std::wstring LoadApiKey(const fs::path& directory) const;
  bool SaveApiKey(std::wstring_view key) const;
  bool ApplyAutorun(bool enabled) const;
  bool RegisterUrlProtocol() const;

 private:
  bool WriteIniFile(const fs::path& path) const;
};

}  // namespace feather
