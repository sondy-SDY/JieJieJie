#pragma once
#include "common.h"

namespace feather {

struct Config {
  bool launchAtLogin{true};
  bool saveByDefault{true};
  bool playSound{false};
  bool showCursor{false};
  int scrollPages{12};
  int scrollDelayMs{220};
  int scrollWheelClicks{6};
  int apiPort{37219};
  bool localApiEnabled{true};
  std::wstring apiToken;
  std::wstring aiEndpoint{L"https://api.openai.com/v1/responses"};
  std::wstring aiModel{L"gpt-5.6-terra"};
  std::wstring targetLanguage{L"简体中文"};
  std::wstring sourceLanguage{L"auto"};
  bool preferLocalOcr{true};
  std::wstring ocrLanguage;

  static fs::path DataDirectory();
  static fs::path IniPath();
  static Config Load();
  bool Save() const;
  std::wstring LoadApiKey() const;
  bool SaveApiKey(std::wstring_view key) const;
  bool ApplyAutorun(bool enabled) const;
  bool RegisterUrlProtocol() const;
};

}  // namespace feather

