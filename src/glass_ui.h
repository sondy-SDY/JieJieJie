#pragma once
#include "image.h"
#include "theme.h"

namespace feather {

enum class UiIcon : uint8_t {
  // Original v0.5 icons (order preserved for compatibility)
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
  Close,

  // JJJ v1.0 expanded normalized 24x24 icon set
  Ocr,
  Record,
  Freehand,
  Ellipse,
  Repeat,
  Ruler,
  Palette,
  Eyedropper,
  More,
  QuickBolt,
  EditStage,
  Select,
  Pen,
  Highlighter,
  Arrow,
  Line,
  ShapeRect,
  ShapeRoundRect,
  Text,
  StepBadge,
  Mosaic,
  Blur,
  Redact,
  Spotlight,
  Eraser,
  Undo,
  Redo,
  Beautify,
  Save,
  CopyAs,
  History,
  QrCode,
  Ghost,
  Opacity,
  Collapse,
  Star,
  StarFilled,
  Search,
  Trash,
  Sparkles,
  Check,
  ChevronRight,
  Pause,
  Stop,
  Play,
  Lock,
  Info,
  Keyboard,
  Monitor,
  Sliders
};

enum class WindowCornerStyle : uint8_t { Default, DoNotRound, Round, RoundSmall };
enum class WindowBackdrop : uint8_t { None, Acrylic, Mica, MicaAlt, Tabbed };

struct TrayMenuItem {
  UINT command{};
  UiIcon icon{UiIcon::Region};
  std::wstring label;
  std::wstring shortcut;
  bool separator{false};
  bool emphasized{false};
};

struct GlassMenuItem {
  UINT command{};
  UiIcon icon{UiIcon::Region};
  bool hasIcon{true};
  std::wstring label;
  std::wstring shortcut;
  bool separator{false};
  bool emphasized{false};
  bool checked{false};
  bool enabled{true};
  Gdiplus::Color swatchColor{0, 0, 0, 0};
  std::vector<GlassMenuItem> children;
};

struct GlassMenuOptions {
  std::wstring headerTitle;
  std::wstring headerSubtitle;
  bool showHeader{false};
  bool showLiveDot{false};
  int minWidth{248};
  UINT commandMessage{kGlassMenuCommandMessage};
  std::function<void(UINT)> onCommand;
  bool alignBottomRight{false};
};

struct CapturePreviewOptions {
  std::wstring status;
  fs::path savedPath;
  ImageFormat format{ImageFormat::Png};
  uint64_t fileSizeBytes{0};
  std::wstring qrPayload;
  int autoDismissMs{10000};
  bool showQuickStudioRow{true};
};

struct CapturePreviewCallbacks {
  std::function<void(const Image&)> onAnnotate;
  std::function<void(const Image&)> onBeautify;
  std::function<void(const Image&)> onPin;
  std::function<void(const Image&)> onOcr;
  std::function<void(const Image&)> onAiVision;
  std::function<void()> onOpenHistory;
  std::function<void(const std::wstring&)> onOpenQr;
};

void DrawUiIcon(Gdiplus::Graphics& graphics, UiIcon icon,
                const Gdiplus::RectF& bounds, Gdiplus::Color color, float stroke = 1.35f);

void DrawBrandMark(Gdiplus::Graphics& graphics, const Gdiplus::RectF& bounds,
                   const Theme& theme, Gdiplus::Color statusDot = Gdiplus::Color(0, 0, 0, 0));
HICON CreateBrandIcon(int size);
HICON CreateBrandIcon(int size, const Theme& theme,
                      Gdiplus::Color statusDot = Gdiplus::Color(0, 0, 0, 0));

void ApplyWindowCornerPreference(HWND window, WindowCornerStyle style);
void ApplyWindowBackdrop(HWND window, WindowBackdrop backdrop, bool darkMode);
bool SetWindowExcludeFromCapture(HWND window, bool exclude = true);
void ApplyGlassEffect(HWND window, DWORD tint = 0xD91E1B2A);

bool ShowGlassContextMenu(HINSTANCE instance, HWND owner, POINT anchor,
                          std::vector<GlassMenuItem> items,
                          GlassMenuOptions options = {});
void DismissGlassContextMenu();

bool ShowGlassTrayMenu(HINSTANCE instance, HWND owner, POINT anchor,
                       std::vector<TrayMenuItem> items);

void ShowCapturePreviewV2(HINSTANCE instance, const Image& image,
                          CapturePreviewOptions options,
                          CapturePreviewCallbacks callbacks = {});
void ShowCapturePreview(HINSTANCE instance, const Image& image,
                        std::wstring status, const fs::path& savedPath = {});
bool DismissCapturePreview();
bool HandleCapturePreviewMessage(MSG* message);

}  // namespace feather
