#pragma once
#include "image.h"

namespace feather {

struct TrayMenuItem {
  UINT command{};
  std::wstring glyph;
  std::wstring label;
  std::wstring shortcut;
  bool separator{false};
  bool emphasized{false};
};

HICON CreateBrandIcon(int size);
void ApplyGlassEffect(HWND window, DWORD tint = 0xD91E1B2A);
bool ShowGlassTrayMenu(HINSTANCE instance, HWND owner, POINT anchor,
                       std::vector<TrayMenuItem> items);
void ShowCapturePreview(HINSTANCE instance, const Image& image,
                        std::wstring status, const fs::path& savedPath = {});

}  // namespace feather
