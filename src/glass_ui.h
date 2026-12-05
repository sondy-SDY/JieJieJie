#pragma once
#include "image.h"

namespace feather {

enum class UiIcon : uint8_t {
  Region,
  Copy,
  Scroll,
  Translate,
  Pin,
  Fullscreen,
  Window,
  Delay,
  Theme,
  TogglePins,
  ArrangePins,
  ClosePins,
  Folder,
  Settings,
  Close
};

struct TrayMenuItem {
  UINT command{};
  UiIcon icon{UiIcon::Region};
  std::wstring label;
  std::wstring shortcut;
  bool separator{false};
  bool emphasized{false};
};

void DrawUiIcon(Gdiplus::Graphics& graphics, UiIcon icon,
                const Gdiplus::RectF& bounds, Gdiplus::Color color, float stroke = 1.35f);
HICON CreateBrandIcon(int size);
void ApplyGlassEffect(HWND window, DWORD tint = 0xD91E1B2A);
bool ShowGlassTrayMenu(HINSTANCE instance, HWND owner, POINT anchor,
                       std::vector<TrayMenuItem> items);
void ShowCapturePreview(HINSTANCE instance, const Image& image,
                        std::wstring status, const fs::path& savedPath = {});
bool DismissCapturePreview();
bool HandleCapturePreviewMessage(MSG* message);

}  // namespace feather
