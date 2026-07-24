#pragma once
#include "config.h"

namespace feather {

void ShowSettingsWindow(HINSTANCE instance, HWND owner, Config* config,
                        std::function<void()> saved = {});

}  // namespace feather
