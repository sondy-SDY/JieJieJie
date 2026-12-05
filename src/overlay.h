#pragma once
#include "image.h"

namespace feather {

struct OverlayResult {
  Image image;
  RECT screenRect{};
  FinishAction action{FinishAction::Cancel};
  bool temporary{false};
};

using OverlayCallback = std::function<void(OverlayResult)>;

class CaptureOverlay final {
 public:
  static bool Start(HINSTANCE instance, CaptureRequest request,
                    std::optional<RECT> suggestedRect, OverlayCallback callback);
  static bool CancelActive();

 private:
  CaptureOverlay(HINSTANCE instance, CaptureRequest request, OverlayCallback callback);
  ~CaptureOverlay();
  bool Create(std::optional<RECT> suggestedRect);
  void Paint();
  void Finish(FinishAction action);
  void BeginReleaseAnimation(FinishAction action);
  FinishAction CurrentAction() const;
  Image RenderSelection() const;
  void UpdateHover(POINT screen);
  void BuildModeBar();
  int HitModeButton(POINT client) const;
  bool HitCopyToggle(POINT client) const;
  bool HitModeBar(POINT client) const;
  void SelectMode(CaptureMode mode);
  void ToggleTemporary();
  RECT ToClientRect(const RECT& screen) const;
  POINT ToScreenPoint(POINT client) const;
  static LRESULT CALLBACK WindowProc(HWND, UINT, WPARAM, LPARAM);
  LRESULT Handle(UINT, WPARAM, LPARAM);

  HINSTANCE instance_{};
  HWND window_{};
  HBITMAP background_{};
  HBITMAP backBuffer_{};
  VirtualDesktop desktop_;
  CaptureRequest request_;
  OverlayCallback callback_;
  POINT dragStart_{};
  POINT cursorClient_{};
  bool hasCursor_{false};
  RECT selection_{};
  RECT hover_{};
  bool dragging_{false};
  bool modeBarPressed_{false};
  bool finishing_{false};
  bool animatingRelease_{false};
  ULONGLONG releaseStartMs_{0};
  FinishAction pendingAction_{FinishAction::Commit};
  Image pendingImage_;
  float uiScale_{1.0f};
  RECT modeBar_{};
  RECT copyToggle_{};
  std::vector<RECT> modeButtons_;
  int hotModeButton_{-1};
  bool hotCopyToggle_{false};
  ULONGLONG lastHoverScan_{};
  static HWND activeWindow_;
};

}  // namespace feather
