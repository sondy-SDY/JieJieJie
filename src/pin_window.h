#pragma once
#include "annotation.h"
#include "image.h"
#include "ocr.h"
#include "qr.h"

namespace feather {

struct PinTranslation {
  Image originalImage;
  std::wstring sourceText;
  std::wstring translatedText;
};

enum class PinCardKind : uint8_t {
  Image,
  TextNote,
  ColorSwatch,
  QrCard
};

struct PinCallbacks {
  std::function<void(const Image& image, RECT screenRect)> onBeautify;
  std::function<void(const Image& image,
                     std::optional<OcrResult> ocr,
                     std::optional<QrDecodeResult> qr)> onOpenOcrAiSheet;
  std::function<void(std::wstring serializedGroups)> onGroupsChanged;
  std::function<void(size_t ghostCount)> onGhostCountChanged;
  std::function<void(std::wstring_view url)> onOpenUrl;
};

class PinWindow final {
 public:
  // Backward-compatible static API (preserved for existing callers & Wave 3).
  static bool Create(HINSTANCE instance, Image image, const RECT& screenRect,
                     fs::path captureDirectory = {},
                     std::optional<PinTranslation> translation = std::nullopt);
  static bool CreateTextCard(HINSTANCE instance, std::wstring_view text,
                             std::wstring_view title = {},
                             std::optional<POINT> screenPos = std::nullopt,
                             fs::path captureDirectory = {});
  static bool CreateColorSwatch(HINSTANCE instance, COLORREF color,
                                std::wstring_view label = {},
                                std::optional<POINT> screenPos = std::nullopt,
                                fs::path captureDirectory = {});
  static bool CreateQrCard(HINSTANCE instance, std::wstring_view text,
                           std::optional<POINT> screenPos = std::nullopt,
                           fs::path captureDirectory = {});

  static void ConfigureGroups(std::wstring_view serialized,
                              std::function<void(std::wstring)> changed = {});
  static void SetCallbacks(PinCallbacks callbacks);
  static void SetDefaults(bool showHoverBar, bool showShadow,
                          std::wstring ocrLanguage = {});

  static size_t Count();
  static size_t GhostCount();
  static bool ToggleAll();
  static void UnGhostAll();
  static bool ToggleGhostAll();
  static void TileAll();
  static void CascadeAll();
  static void ArrangeAll();
  static void CloseAll();
  static void RefreshThemeAll();

  static bool SaveSession(const fs::path& directory);
  static size_t RestoreSession(HINSTANCE instance, const fs::path& directory,
                               fs::path captureDirectory = {});

 private:
  friend class PinManager;

  struct PinMetadata {
    PinCardKind kind{PinCardKind::Image};
    std::wstring title;
    std::wstring payloadText;
    COLORREF swatchColor{0};
  };

  struct ToolbarButton {
    UINT command{};
    RECT rect{};
  };

  PinWindow(HINSTANCE instance, Image image, RECT screenRect, fs::path captureDirectory,
            std::optional<PinTranslation> translation, PinMetadata metadata);
  ~PinWindow();

  bool Show();
  void Paint();
  void PaintCollapsed(Gdiplus::Graphics& g, int width, int height);
  void PaintHoverToolbar(Gdiplus::Graphics& g, int width, int height);
  void PaintOcrOverlay(Gdiplus::Graphics& g, int width, int height);
  void PaintHudPill(Gdiplus::Graphics& g, int width, int height);

  const Image& ActiveDisplayImage() const;
  Image ComposedImage() const;
  void RefreshBitmap();
  void SyncWindowSize(POINT anchor, bool keepAnchor);
  void ResizeBy(double factor, POINT anchor);
  void AdjustOpacity(int delta);
  void SetOpacity(BYTE value, bool showHud = true);
  void ShowHud(std::wstring text);

  void SetGhostMode(bool enabled);
  void ToggleCollapsed();
  void SetBorderVisible(bool visible);
  void SetShadowVisible(bool visible);

  void EnterEditMode(ToolKind tool);
  void ExitEditMode();
  void RotateClockwise();
  void FlipHorizontal();
  void FlipVertical();

  void ToggleOcrOverlay();
  void StartOcrScan();
  std::wstring CollectSelectedOcrText() const;
  RECT ImageRectToClient(const RECT& imgRect) const;
  POINT ClientToImagePoint(POINT client) const;
  void UpdateHoverToolbarLayout(int width);

  void ShowMenu(POINT screen);
  void ExecuteMenuCommand(UINT command);
  void CopyAsCommand(UINT command);
  void SaveAsDialog();
  void OpenUrlSafe(std::wstring_view url);

  void SetGroup(int group);
  static void ToggleGroup(int group);
  static void TileGroup(int group);
  static void CascadeGroup(int group);
  static void CloseGroup(int group);
  static void NotifyGhostCountChanged();

  static LRESULT CALLBACK WindowProc(HWND, UINT, WPARAM, LPARAM);
  LRESULT Handle(UINT, WPARAM, LPARAM);

  HINSTANCE instance_{};
  HWND window_{};
  Image image_;
  RECT screenRect_{};
  fs::path captureDirectory_;
  std::optional<PinTranslation> translation_;
  PinMetadata metadata_;

  bool showingOriginal_{false};
  HBITMAP bitmap_{};
  BYTE opacity_{255};
  BYTE preGhostOpacity_{255};
  double zoom_{1.0};
  int group_{-1};

  // Visual state
  bool showBorder_{true};
  bool showShadow_{true};
  bool ghostMode_{false};
  bool collapsed_{false};
  RECT restoreRect_{};
  double restoreZoom_{1.0};

  // Hover mini-toolbar state (120ms delay)
  bool mouseInside_{false};
  bool hoverBarVisible_{false};
  int hoverBtnIndex_{-1};
  std::vector<ToolbarButton> toolbarButtons_;
  RECT toolbarRect_{};

  // Center fade-out HUD pill (zoom / opacity / copied feedback)
  std::wstring hudText_;
  BYTE hudAlpha_{0};
  ULONGLONG hudStartMs_{0};

  // Non-destructive vector annotation state
  AnnotationDocument annotations_;
  bool editing_{false};
  bool editDragging_{false};
  ToolKind editTool_{ToolKind::Pen};
  AnnotationStyle editStyle_{};
  uint64_t activeDragId_{0};
  int activeDragHandle_{-1};
  POINT editStartImg_{};
  POINT editLastImg_{};

  // Live inline OCR & QR overlay state
  bool ocrActive_{false};
  bool ocrScanning_{false};
  bool ocrSelecting_{false};
  OcrResult ocrResult_;
  QrDecodeResult qrResult_;
  POINT ocrSelStart_{};
  POINT ocrSelEnd_{};
  RECT ocrMiniBarRect_{};
  RECT ocrBtnCopyRect_{};
  RECT ocrBtnTsvRect_{};
  RECT ocrBtnStudioRect_{};
  RECT ocrBtnDoneRect_{};
  RECT qrBannerRect_{};
  RECT qrCopyBtnRect_{};
  RECT qrOpenBtnRect_{};
  std::shared_ptr<std::atomic<bool>> alive_{std::make_shared<std::atomic<bool>>(true)};

  static std::vector<PinWindow*> pins_;
};

// High-level Pinboard v2 manager facade for Wave 3 App & Tray integration.
class PinManager final {
 public:
  static void SetCallbacks(PinCallbacks callbacks);
  static void SetDefaults(bool showHoverBar, bool showShadow, std::wstring ocrLanguage = {});
  static void ConfigureGroups(std::wstring_view serialized,
                              std::function<void(std::wstring)> changed = {});

  static bool PinImage(HINSTANCE instance, Image image, const RECT& screenRect,
                       fs::path captureDirectory = {},
                       std::optional<PinTranslation> translation = std::nullopt);
  static bool PinTextCard(HINSTANCE instance, std::wstring_view text,
                          std::wstring_view title = {},
                          std::optional<POINT> screenPos = std::nullopt,
                          fs::path captureDirectory = {});
  static bool PinColorSwatch(HINSTANCE instance, COLORREF color,
                             std::wstring_view label = {},
                             std::optional<POINT> screenPos = std::nullopt,
                             fs::path captureDirectory = {});
  static bool PinQrCard(HINSTANCE instance, std::wstring_view text,
                        std::optional<POINT> screenPos = std::nullopt,
                        fs::path captureDirectory = {});
  static bool PinClipboard(HINSTANCE instance, HWND owner = nullptr,
                           std::optional<POINT> screenPos = std::nullopt,
                           fs::path captureDirectory = {});

  // Pure headless-callable card renderers
  static Image RenderTextCardImage(std::wstring_view text, std::wstring_view title = {},
                                   int targetWidth = 420);
  static Image RenderColorSwatchImage(COLORREF color, std::wstring_view label = {},
                                      int targetWidth = 256);

  static size_t Count();
  static size_t GhostCount();
  static bool ToggleAll();
  static void UnGhostAll();
  static bool ToggleGhostAll();
  static void TileAll();
  static void CascadeAll();
  static void ArrangeAll();
  static void CloseAll();
  static void RefreshThemeAll();

  static bool SaveSession(const fs::path& directory);
  static size_t RestoreSession(HINSTANCE instance, const fs::path& directory,
                               fs::path captureDirectory = {});

 private:
  PinManager() = delete;
};

}  // namespace feather
