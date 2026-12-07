#pragma once
#include "beautifier.h"
#include "config.h"

namespace feather {

struct BeautifierCallbacks {
  std::function<void(const Image&)> onCopy;
  std::function<void(const Image&)> onSaveAs;
  std::function<void(const Image&)> onPin;
  std::function<void(const BeautifySettings&)> onSaveDefault;
  std::function<void()> onClose;
};

BeautifySettings BeautifySettingsFromConfig(const Config& config);
void ApplyBeautifySettingsToConfig(const BeautifySettings& settings, Config& config);

void ShowBeautifierWindow(HINSTANCE instance, HWND owner, const Image& source,
                          const BeautifySettings& initialSettings = {},
                          BeautifierCallbacks callbacks = {});
bool IsBeautifierWindowOpen();
void CloseBeautifierWindow();
void RefreshBeautifierTheme();
bool HandleBeautifierMessage(MSG* message);

}  // namespace feather
