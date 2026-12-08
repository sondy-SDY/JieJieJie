#pragma once
#include "annotation.h"
#include "color_ruler.h"
#include "glass_ui.h"
#include "image.h"
#include "ocr.h"

namespace feather {

struct OverlayResult {
  Image image;
  RECT screenRect{};
  FinishAction action{FinishAction::Cancel};
  bool temporary{false};
  CaptureMode mode{CaptureMode::Region};
  CaptureShape shape{CaptureShape::Rectangle};
  bool hadAnnotations{false};
  std::optional<COLORREF> pickedColor;
  std::wstring pickedColorText;
  RecordFormat recordFormat{RecordFormat::Gif};
  int recordFps{15};
  int requestedDelaySeconds{0};
};

using CaptureResult = OverlayResult;
using OverlayCallback = std::function<void(OverlayResult)>;

struct OverlayHooks {
  // Optional OCR callback for 1-click Auto-Redact PII in Edit Stage
  // (keeps overlay.cpp link-independent of ocr.cpp).
  std::function<OcrResult(const Image&)> ocrProvider;
  // Notified when user copies/picks a color (C key or Eyedropper) for Config::colorHistory.
  std::function<void(COLORREF, const std::wstring& formatted)> onColorPicked;
  // Optional last captured rect for "Repeat Last" inside the Tools popover.
  std::optional<RECT> lastCaptureRect;
  // Initial 16-color history loaded from Config::colorHistory.
  std::vector<COLORREF> colorHistory;
  // Options sourced from Config.
  bool showCursor{false};
  bool reducedMotion{false};
  bool defaultEditStage{false};
  bool startWithLoupe{false};
  RecordFormat defaultRecordFormat{RecordFormat::Gif};
  int defaultRecordFps{15};
};

class CaptureOverlay final {
 public:
  static bool Start(HINSTANCE instance, CaptureRequest request,
                    std::optional<RECT> suggestedRect, OverlayCallback callback);
  static bool Start(HINSTANCE instance, CaptureRequest request,
                    std::optional<RECT> suggestedRect, OverlayCallback callback,
                    OverlayHooks hooks);
  static bool CancelActive();

  // Sleek 88x88 circular glass countdown ring HUD (WDA_EXCLUDEFROMCAPTURE).
  // Esc cancels; hides 120ms before invoking onComplete so HUD never pollutes capture.
  static bool ShowDelayCountdown(HINSTANCE instance, int seconds,
                                 std::function<void()> onComplete,
                                 std::function<void()> onCancel = {},
                                 bool reducedMotion = false);
  static bool CancelDelayCountdown();

 private:
  enum class Stage : uint8_t { Aiming, Dragging, Editing, Releasing };

  CaptureOverlay(HINSTANCE instance, CaptureRequest request,
                 OverlayCallback callback, OverlayHooks hooks);
  ~CaptureOverlay();

  bool Create(std::optional<RECT> suggestedRect);
  void Paint();
  void Finish(FinishAction action);
  void BeginReleaseAnimation(FinishAction action);
  void EnterEditStage();
  void RefreshEditBase();
  FinishAction CurrentAction() const;
  Image RenderRawSelection() const;
  Image RenderFinalSelection() const;

  void UpdateHover(POINT screen, bool force = false);
  void UpdateScrollHover();
  void PopulateWindowCache();
  void StepSnapDepth(int delta);
  void SetAltHeld(bool held);
  bool IsLoupeActive() const;
  bool IsAutoSnapActive() const;
  void BuildModeBar();
  void BuildEditDock();
  void BuildPropertyPill();
  void BuildToolsPopover();

  RECT ComputeLoupeRect() const;
  RECT ComputeRulerDirtyRect(const PixelEdgeMeasurement& m) const;
  RECT ComputeDimensionBadgeRect(const RECT& activeClient, const RECT& activeScreen,
                                 const Theme& theme, std::wstring* outText = nullptr) const;
  RECT ComputeSelectionDirtyRect(const RECT& screenRect) const;
  void InvalidateActiveTransition(const RECT& nextScreenRect);
  void InvalidateClientRect(const RECT& r, int inflatePx = 6);
  void InvalidateCrosshair(POINT oldPt, POINT newPt);

  int HitModeButton(POINT client) const;
  bool HitMoreButton(POINT client) const;
  bool HitEditToggle(POINT client) const;
  bool HitCopyToggle(POINT client) const;
  bool HitModeBar(POINT client) const;
  int HitRecordPill(POINT client) const;
  int HitToolsPopover(POINT client) const;
  int HitPopoverSwatch(POINT client) const;
  int HitDockButton(POINT client) const;
  bool HitDockGrip(POINT client) const;
  int HitPropControl(POINT client) const;
  int HitSelectionHandle(POINT client) const;

  void SelectMode(CaptureMode mode);
  void ToggleTemporary();
  void ToggleEditStage();
  void CopyLoupeColor();
  void CycleColorFormat();
  void RunAutoRedactPii();
  void ShowInlineStatus(std::wstring message, DWORD durationMs = 1400);
  void StartInternalDelay(int seconds);
  void CommitInlineText(bool keep);
  void ReleaseMouseCapture();

  RECT ToClientRect(const RECT& screen) const;
  POINT ToScreenPoint(POINT client) const;
  POINT ScreenToImagePoint(POINT screen) const;
  bool ReducedMotion() const;

  static LRESULT CALLBACK WindowProc(HWND, UINT, WPARAM, LPARAM);
  LRESULT Handle(UINT, WPARAM, LPARAM);

  HINSTANCE instance_{};
  HWND window_{};
  HBITMAP background_{};
  HBITMAP dimmedBackground_{};
  HBITMAP backBuffer_{};
  VirtualDesktop desktop_;
  CaptureRequest request_;
  OverlayCallback callback_;
  OverlayHooks hooks_;

  struct CachedWindow {
    HWND hwnd{};
    RECT rect{};
    bool childrenLoaded{false};
    std::vector<RECT> children;
  };
  std::vector<CachedWindow> cachedWindows_;
  HWND scrollCacheHwnd_{};
  RECT scrollCacheRect_{};
  bool scrollProbePending_{false};

  Stage stage_{Stage::Aiming};
  POINT dragStart_{};
  POINT lastDragScreen_{};
  POINT cursorClient_{};
  bool hasCursor_{false};
  RECT selection_{};
  RECT hover_{};
  RECT clickSnapRect_{};
  RECT lastActiveDirty_{};
  std::vector<RECT> snapChain_;
  int snapDepth_{0};
  POINT lastSnapCursor_{-9999, -9999};

  // Freehand lasso points (screen coordinates)
  std::vector<POINT> lassoPoints_;

  // Color picker, loupe & smart pixel ruler
  bool altHeld_{false};
  bool loupeManual_{false};
  bool rulerEnabled_{false};
  ColorFormat colorFormat_{ColorFormat::Hex};
  ColorHistoryRing colorHistory_;
  PixelEdgeMeasurement currentRuler_;
  RECT prevRulerDirty_{};
  RECT prevLoupeRect_{};
  std::optional<COLORREF> pickedColor_;
  std::wstring pickedColorText_;
  ULONGLONG statusUntilMs_{0};
  std::wstring statusText_;

  // Record mode quick options
  RecordFormat recordFormat_{RecordFormat::Gif};
  int recordFps_{15};

  // Release animation
  bool finishing_{false};
  ULONGLONG releaseStartMs_{0};
  FinishAction pendingAction_{FinishAction::Commit};
  Image pendingImage_;

  // UI scaling & Mode Bar layout (674 x 52 logical px)
  float uiScale_{1.0f};
  RECT activeMonitorClient_{};
  RECT modeBar_{};
  std::vector<RECT> modeButtons_;
  RECT moreButton_{};
  RECT editToggle_{};
  RECT copyToggle_{};
  RECT recordPill_{};
  RECT recordGifBtn_{};
  RECT recordMp4Btn_{};
  RECT recordFpsBtn_{};
  RECT hintPill_{};

  bool toolsPopoverOpen_{false};
  RECT toolsPopover_{};
  std::vector<RECT> popoverItemRects_;
  std::vector<RECT> popoverSwatchRects_;

  int hotModeButton_{-1};
  bool hotMoreButton_{false};
  bool hotEditToggle_{false};
  bool hotCopyToggle_{false};
  int hotRecordBtn_{0};
  int hotPopoverItem_{-1};
  int hotPopoverSwatch_{-1};
  bool uiPressed_{false};
  bool releasingCapture_{false};
  bool shiftToggledThisHold_{false};

  // Edit Stage & Vector Annotation Dock
  Image editBaseImage_;
  AnnotationDocument annotations_;
  ToolKind activeTool_{ToolKind::Select};
  ToolKind lastShapeTool_{ToolKind::Rect};
  ToolKind lastArrowTool_{ToolKind::Arrow};
  ToolKind lastPrivacyTool_{ToolKind::Mosaic};
  AnnotationStyle style_;
  bool eyedropperActive_{false};

  // Interactive edit drag state
  int dragSelHandle_{-1};       // 0..7 selection resize handle, 8 move selection
  RECT dragSelInitial_{};
  uint64_t activeAnnoId_{0};
  int dragAnnoHandle_{-1};      // -1 none, 0..9 handle, 10 move object
  bool drawingAnno_{false};
  bool erasingAnno_{false};
  POINT annoDragStartImg_{};
  AnnotationObject annoInitial_;

  // Inline text editing
  bool typingText_{false};
  uint64_t typingAnnoId_{0};
  POINT typingOriginImg_{};
  std::wstring typingBuffer_;

  // Edit Dock & Contextual Property Pill geometry
  RECT dockRect_{};
  RECT dockGripRect_{};
  bool dockCustomPos_{false};
  POINT dockOffset_{};
  bool draggingDock_{false};
  POINT dockDragAnchor_{};
  struct DockItem {
    int id{};
    UiIcon icon{UiIcon::Select};
    bool isAction{false};
    bool isPrimary{false};
    bool separatorBefore{false};
    RECT rect{};
  };
  std::vector<DockItem> dockItems_;
  int hotDockItem_{-1};

  RECT propPillRect_{};
  struct PropControl {
    int id{};
    RECT rect{};
    COLORREF swatch{0};
    bool isSwatch{false};
    std::wstring label;
    bool active{false};
    int strokeDotSize{0};
  };
  std::vector<PropControl> propControls_;
  int hotPropControl_{-1};

  static HWND activeWindow_;
};

}  // namespace feather
