#pragma once
#include "config.h"

namespace feather {

void ShowSettingsWindow(HINSTANCE instance, HWND owner, Config* config,
                        std::function<void()> saved = {});
// Route the modeless settings window through the Windows dialog manager.
bool HandleSettingsMessage(MSG* message);

}  // namespace feather
