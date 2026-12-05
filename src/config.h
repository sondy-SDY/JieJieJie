#pragma once
#include "common.h"
#include "theme.h"

namespace feather {

enum class ConfigSaveResult { Saved, ConfigWriteFailed, ApiKeyWriteFailed, RollbackFailed };

struct Config {
  bool launchAtLogin{true};
  bool saveByDefault{true};
  bool playSound{false};
  bool showCursor{false};
  std::wstring captureDirectory;
  int scrollPages{50};
  int scrollDelayMs{220};
  int scrollWheelClicks{6};
  int apiPort{37219};
  bool localApiEnabled{true};
  std::wstring apiToken;
  std::wstring aiProvider{L"custom"};
  std::wstring aiEndpoint{L"https://api.openai.com/v1/responses"};
  std::wstring aiModel{L"gpt-5.6-terra"};
  std::wstring targetLanguage{L"简体中文"};
  std::wstring sourceLanguage{L"auto"};
  bool preferLocalOcr{true};
  std::wstring ocrLanguage;
  std::wstring theme{L"ripple_glass"};
  std::wstring hotkeyRegion{L"PrtSc"};
  std::wstring hotkeyCopy{L"Shift+PrtSc"};
  std::wstring hotkeyScroll{L"Ctrl+PrtSc"};
  std::wstring hotkeyWindow{L"Alt+PrtSc"};
  std::wstring hotkeyPin{L"Ctrl+Shift+PrtSc"};
  std::wstring pinGroups;

  static fs::path DataDirectory();
  static fs::path IniPath();
  static Config Load();
  bool Save() const;
  // A blank key preserves the existing encrypted key. Explicit directories also
  // allow portable callers and tests to avoid the current user's settings.
  ConfigSaveResult SaveWithApiKey(std::wstring_view key) const;
  ConfigSaveResult SaveWithApiKey(std::wstring_view key, const fs::path& directory) const;
  std::wstring LoadApiKey() const;
  bool SaveApiKey(std::wstring_view key) const;
  bool ApplyAutorun(bool enabled) const;
  bool RegisterUrlProtocol() const;

 private:
  bool WriteIniFile(const fs::path& path) const;
};

}  // namespace feather
