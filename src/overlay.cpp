#include "overlay.h"
#include "theme.h"
#include "scroll_capture.h"
#include <dwmapi.h>

namespace feather {
namespace {

constexpr wchar_t kOverlayClass[] = L"FeatherShot.CaptureOverlay";
constexpr UINT kFinishFullscreenMessage = WM_APP + 81;

struct ModeDefinition {
  CaptureMode mode;
  const wchar_t* glyph;
  const wchar_t* label;
};

constexpr ModeDefinition kModes[] = {
  {CaptureMode::Region, L"▣", L"区域"},
  {CaptureMode::Window, L"▤", L"窗口"},
  {CaptureMode::Fullscreen, L"□", L"全屏"},
  {CaptureMode::Scroll, L"↕", L"滚动"},
  {CaptureMode::Pin, L"◇", L"贴屏"},
  {CaptureMode::Translate, L"文", L"翻译"},
};

struct WindowAtContext { POINT point; HWND ignored; RECT result{}; bool found{}; };

BOOL CALLBACK FindWindowAt(HWND window, LPARAM raw) {
  auto& context = *reinterpret_cast<WindowAtContext*>(raw);
  if (window == context.ignored || !IsWindowVisible(window) || IsIconic(window)) return TRUE;
  if (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) return TRUE;
  DWORD cloaked = 0;
  DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
  if (cloaked) return TRUE;
  RECT rect{};
  if (GetWindowRect(window, &rect) && PtInRect(&rect, context.point)) {
    context.result = rect;
    context.found = true;
    return FALSE;
  }
  return TRUE;
}

RECT WindowRectBehind(POINT point, HWND ignored) {
  WindowAtContext context{point, ignored};
  EnumWindows(FindWindowAt, reinterpret_cast<LPARAM>(&context));
  return context.result;
}

std::unique_ptr<Gdiplus::GraphicsPath> RoundedPath(const Gdiplus::RectF& rect, float radius) {
  auto path = std::make_unique<Gdiplus::GraphicsPath>();
  const float diameter = radius * 2.0f;
  path->AddArc(rect.X, rect.Y, diameter, diameter, 180.0f, 90.0f);
  path->AddArc(rect.GetRight() - diameter, rect.Y, diameter, diameter, 270.0f, 90.0f);
  path->AddArc(rect.GetRight() - diameter, rect.GetBottom() - diameter,
              diameter, diameter, 0.0f, 90.0f);
  path->AddArc(rect.X, rect.GetBottom() - diameter, diameter, diameter, 90.0f, 90.0f);
  path->CloseFigure();
  return path;
}

void DrawText(Gdiplus::Graphics& graphics, const wchar_t* value, const Gdiplus::RectF& box,
              float size, Gdiplus::Color color,
              Gdiplus::FontStyle style = Gdiplus::FontStyleRegular,
              Gdiplus::StringAlignment alignment = Gdiplus::StringAlignmentCenter) {
  Gdiplus::Font font(L"Microsoft YaHei UI", size, style, Gdiplus::UnitPoint);
  Gdiplus::StringFormat format;
  format.SetAlignment(alignment);
  format.SetLineAlignment(Gdiplus::StringAlignmentCenter);
  Gdiplus::SolidBrush brush(color);
  graphics.DrawString(value, -1, &font, box, &format, &brush);
}

int ModeIndex(CaptureMode mode) {
  for (int i = 0; i < static_cast<int>(std::size(kModes)); ++i) {
    if (kModes[i].mode == mode) return i;
  }
  return 0;
}

bool ActivateForCapture(HWND window, HWND source) {
  const DWORD currentThread = GetCurrentThreadId();
  const DWORD sourceThread = source && IsWindow(source)
      ? GetWindowThreadProcessId(source, nullptr) : 0;
  const bool attached = sourceThread && sourceThread != currentThread &&
                        AttachThreadInput(currentThread, sourceThread, TRUE) != FALSE;

  SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0,
               SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
  BringWindowToTop(window);
  SetActiveWindow(window);
  SetFocus(window);
  SetForegroundWindow(window);
  const bool activated = GetForegroundWindow() == window;

  if (attached) AttachThreadInput(currentThread, sourceThread, FALSE);
  return activated;
}

}  // namespace

HWND CaptureOverlay::activeWindow_ = nullptr;

CaptureOverlay::CaptureOverlay(HINSTANCE instance, CaptureRequest request, OverlayCallback callback)
    : instance_(instance), request_(request), callback_(std::move(callback)) {}

CaptureOverlay::~CaptureOverlay() {
  if (background_) DeleteObject(background_);
  if (backBuffer_) DeleteObject(backBuffer_);
}

bool CaptureOverlay::Start(HINSTANCE instance, CaptureRequest request,
                           std::optional<RECT> suggestedRect, OverlayCallback callback) {
  auto* overlay = new CaptureOverlay(instance, request, std::move(callback));
  if (!overlay->Create(suggestedRect)) { delete overlay; return false; }
  return true;
}

bool CaptureOverlay::CancelActive() {
  if (!activeWindow_ || !IsWindow(activeWindow_)) return false;
  return PostMessageW(activeWindow_, WM_KEYDOWN, VK_ESCAPE, 0) != FALSE;
}

bool CaptureOverlay::Create(std::optional<RECT> suggestedRect) {
  desktop_ = CaptureDesktop();
  if (desktop_.image.empty()) return false;
  background_ = CreateBitmap(desktop_.image);
  HDC screen = GetDC(nullptr);
  backBuffer_ = CreateCompatibleBitmap(screen, desktop_.image.width, desktop_.image.height);
  ReleaseDC(nullptr, screen);
  if (!background_ || !backBuffer_) return false;

  WNDCLASSEXW cls{sizeof(cls)};
  cls.hInstance = instance_;
  cls.lpfnWndProc = WindowProc;
  cls.lpszClassName = kOverlayClass;
  cls.hCursor = LoadCursorW(nullptr, IDC_CROSS);
  cls.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
  RegisterClassExW(&cls);

  window_ = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, kOverlayClass, kAppName,
      WS_POPUP, desktop_.bounds.left, desktop_.bounds.top,
      RectWidth(desktop_.bounds), RectHeight(desktop_.bounds),
      nullptr, nullptr, instance_, this);
  if (!window_) return false;
  activeWindow_ = window_;

  BuildModeBar();
  if (suggestedRect && IsUsefulRect(*suggestedRect)) {
    RECT clipped{};
    if (IntersectRect(&clipped, &*suggestedRect, &desktop_.bounds) && IsUsefulRect(clipped)) {
      if (request_.mode == CaptureMode::Window) selection_ = clipped;
      else hover_ = clipped;
    }
  }
  if (request_.mode == CaptureMode::Fullscreen) selection_ = desktop_.bounds;
  ShowWindow(window_, SW_SHOW);
  ActivateForCapture(window_, request_.activationSource);
  SetCapture(window_);
  SetCursor(LoadCursorW(nullptr, IDC_CROSS));
  InvalidateRect(window_, nullptr, FALSE);
  if ((request_.mode == CaptureMode::Fullscreen || request_.mode == CaptureMode::Window) &&
      IsUsefulRect(selection_)) {
    PostMessageW(window_, kFinishFullscreenMessage, 0, 0);
  }
  return true;
}

RECT CaptureOverlay::ToClientRect(const RECT& screen) const {
  return RECT{screen.left - desktop_.bounds.left, screen.top - desktop_.bounds.top,
              screen.right - desktop_.bounds.left, screen.bottom - desktop_.bounds.top};
}

POINT CaptureOverlay::ToScreenPoint(POINT client) const {
  return POINT{client.x + desktop_.bounds.left, client.y + desktop_.bounds.top};
}

void CaptureOverlay::BuildModeBar() {
  POINT cursor{};
  GetCursorPos(&cursor);
  MONITORINFO monitor{sizeof(monitor)};
  GetMonitorInfoW(MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST), &monitor);
  constexpr int width = 756, height = 66;
  const int monitorCenter = (monitor.rcMonitor.left + monitor.rcMonitor.right) / 2;
  const int x = monitorCenter - desktop_.bounds.left - width / 2;
  const int y = monitor.rcMonitor.top - desktop_.bounds.top + 18;
  modeBar_ = RECT{x, y, x + width, y + height};
  modeButtons_.clear();
  int buttonX = x + 108;
  for (size_t i = 0; i < std::size(kModes); ++i) {
    modeButtons_.push_back(RECT{buttonX, y + 9, buttonX + 68, y + 57});
    buttonX += 72;
  }
  copyToggle_ = RECT{x + 548, y + 11, x + 741, y + 55};
}

int CaptureOverlay::HitModeButton(POINT client) const {
  for (int i = 0; i < static_cast<int>(modeButtons_.size()); ++i) {
    if (PtInRect(&modeButtons_[i], client)) return i;
  }
  return -1;
}

bool CaptureOverlay::HitCopyToggle(POINT client) const {
  return PtInRect(&copyToggle_, client) != FALSE;
}

bool CaptureOverlay::HitModeBar(POINT client) const {
  return PtInRect(&modeBar_, client) != FALSE;
}

void CaptureOverlay::ToggleTemporary() {
  request_.temporary = !request_.temporary;
  InvalidateRect(window_, &modeBar_, FALSE);
}

void CaptureOverlay::SelectMode(CaptureMode mode) {
  request_.mode = mode;
  selection_ = {};
  hover_ = {};
  hotModeButton_ = -1;
  if (mode == CaptureMode::Fullscreen) {
    selection_ = desktop_.bounds;
    PostMessageW(window_, kFinishFullscreenMessage, 0, 0);
    return;
  }
  POINT cursor{};
  GetCursorPos(&cursor);
  UpdateHover(cursor);
  InvalidateRect(window_, nullptr, FALSE);
}

void CaptureOverlay::UpdateHover(POINT screen) {
  if (dragging_) return;
  if (request_.mode != CaptureMode::Scroll && request_.mode != CaptureMode::Window) return;
  const ULONGLONG now = GetTickCount64();
  if (now - lastHoverScan_ < 75) return;
  lastHoverScan_ = now;
  RECT next{};
  if (request_.mode == CaptureMode::Scroll) {
    if (auto scrollable = FindScrollableRegionAt(screen)) next = *scrollable;
  }
  if (!IsUsefulRect(next)) next = WindowRectBehind(screen, window_);
  RECT clipped{};
  if (IntersectRect(&clipped, &next, &desktop_.bounds)) next = clipped;
  if (std::memcmp(&next, &hover_, sizeof(RECT)) != 0) {
    hover_ = next;
    InvalidateRect(window_, nullptr, FALSE);
  }
}

FinishAction CaptureOverlay::CurrentAction() const {
  switch (request_.mode) {
    case CaptureMode::Scroll: return FinishAction::Scroll;
    case CaptureMode::Pin: return FinishAction::Pin;
    case CaptureMode::Translate: return FinishAction::Translate;
    default: return FinishAction::Commit;
  }
}

Image CaptureOverlay::RenderSelection() const {
  return CropImage(desktop_, selection_);
}

void CaptureOverlay::Finish(FinishAction action) {
  if (!window_) return;
  if (activeWindow_ == window_) activeWindow_ = nullptr;
  ReleaseCapture();
  ShowWindow(window_, SW_HIDE);
  OverlayResult result;
  result.action = action;
  result.screenRect = selection_;
  result.temporary = request_.temporary;
  if (action != FinishAction::Cancel) result.image = RenderSelection();
  desktop_.image = {};
  if (background_) { DeleteObject(background_); background_ = nullptr; }
  if (backBuffer_) { DeleteObject(backBuffer_); backBuffer_ = nullptr; }
  if (callback_) callback_(std::move(result));
  DestroyWindow(window_);
}

void CaptureOverlay::Paint() {
  PAINTSTRUCT paint{};
  HDC windowDc = BeginPaint(window_, &paint);
  const int fullW = RectWidth(desktop_.bounds);
  const int fullH = RectHeight(desktop_.bounds);
  HDC bufferDc = CreateCompatibleDC(windowDc);
  HGDIOBJ oldBuffer = SelectObject(bufferDc, backBuffer_);
  HDC source = CreateCompatibleDC(bufferDc);
  HGDIOBJ old = SelectObject(source, background_);
  BitBlt(bufferDc, 0, 0, fullW, fullH, source, 0, 0, SRCCOPY);
  SelectObject(source, old);
  DeleteDC(source);

  {
    Gdiplus::Graphics graphics(bufferDc);
    graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    const RECT activeScreen = dragging_ ? selection_ : hover_;
    const bool hasActiveRect = IsUsefulRect(activeScreen);
    const RECT active = hasActiveRect ? ToClientRect(activeScreen) : RECT{};
    Gdiplus::SolidBrush shade(CurrentTheme().overlayShade);
    if (!hasActiveRect) {
      graphics.FillRectangle(&shade, 0, 0, fullW, fullH);
    } else {
      graphics.FillRectangle(&shade, 0, 0, fullW, std::max(0L, active.top));
      graphics.FillRectangle(&shade, 0, active.bottom, fullW, std::max(0L, fullH - active.bottom));
      graphics.FillRectangle(&shade, 0, active.top, std::max(0L, active.left), RectHeight(active));
      graphics.FillRectangle(&shade, active.right, active.top,
                             std::max(0L, fullW - active.right), RectHeight(active));
      Gdiplus::Pen glow(CurrentTheme().selectionGlow, 5.0f);
      graphics.DrawRectangle(&glow, active.left, active.top,
                             RectWidth(active) - 1, RectHeight(active) - 1);
      Gdiplus::Pen border(CurrentTheme().selectionBorder, 1.5f);
      graphics.DrawRectangle(&border, active.left, active.top,
                             RectWidth(active) - 1, RectHeight(active) - 1);
      if (dragging_) {
        wchar_t dimensions[64]{};
        swprintf_s(dimensions, L"%d × %d", RectWidth(selection_), RectHeight(selection_));
        Gdiplus::RectF badge(static_cast<float>(active.left),
            static_cast<float>(std::max(94L, active.top - 31)), 108.0f, 25.0f);
        auto badgePath = RoundedPath(badge, 8.0f);
        Gdiplus::SolidBrush badgeFill(CurrentTheme().bgGradientStart);
        graphics.FillPath(&badgeFill, badgePath.get());
        DrawText(graphics, dimensions, badge, 9.0f,
                 CurrentTheme().textPrimary);
      }
    }

    Gdiplus::RectF shadowRect(static_cast<float>(modeBar_.left - 5),
        static_cast<float>(modeBar_.top + 6), static_cast<float>(RectWidth(modeBar_) + 10),
        static_cast<float>(RectHeight(modeBar_) + 8));
    auto shadowPath = RoundedPath(shadowRect, 24.0f);
    Gdiplus::SolidBrush shadow(Gdiplus::Color(100, 0, 0, 0));
    graphics.FillPath(&shadow, shadowPath.get());
    Gdiplus::RectF barRect(static_cast<float>(modeBar_.left), static_cast<float>(modeBar_.top),
                          static_cast<float>(RectWidth(modeBar_)), static_cast<float>(RectHeight(modeBar_)));
    auto barPath = RoundedPath(barRect, 21.0f);
    Gdiplus::LinearGradientBrush bar(
        Gdiplus::PointF(barRect.X, barRect.Y), Gdiplus::PointF(barRect.GetRight(), barRect.GetBottom()),
        CurrentTheme().bgGradientStart, CurrentTheme().bgGradientEnd);
    graphics.FillPath(&bar, barPath.get());
    Gdiplus::Pen barBorder(CurrentTheme().borderColor, 1.0f);
    graphics.DrawPath(&barBorder, barPath.get());
    Gdiplus::Pen topShine(CurrentTheme().topShineColor, 1.0f);
    graphics.DrawLine(&topShine, static_cast<int>(modeBar_.left + 22),
                      static_cast<int>(modeBar_.top + 1),
                      static_cast<int>(modeBar_.right - 22),
                      static_cast<int>(modeBar_.top + 1));
    DrawText(graphics, L"捷截桀", Gdiplus::RectF(static_cast<float>(modeBar_.left + 14),
        static_cast<float>(modeBar_.top + 8), 90.0f, 31.0f), 10.5f,
        CurrentTheme().textPrimary, Gdiplus::FontStyleBold,
        Gdiplus::StringAlignmentNear);
    DrawText(graphics, L"CAPTURE", Gdiplus::RectF(static_cast<float>(modeBar_.left + 15),
        static_cast<float>(modeBar_.top + 35), 80.0f, 18.0f), 6.8f,
        CurrentTheme().textAccent, Gdiplus::FontStyleBold,
        Gdiplus::StringAlignmentNear);

    const int activeMode = ModeIndex(request_.mode);
    for (int i = 0; i < static_cast<int>(modeButtons_.size()); ++i) {
      const RECT& button = modeButtons_[i];
      if (i == activeMode || i == hotModeButton_) {
        Gdiplus::RectF buttonRect(static_cast<float>(button.left), static_cast<float>(button.top),
                                  static_cast<float>(RectWidth(button)), static_cast<float>(RectHeight(button)));
        auto buttonPath = RoundedPath(buttonRect, 13.0f);
        if (i == activeMode) {
          Gdiplus::LinearGradientBrush selected(
              Gdiplus::PointF(buttonRect.X, buttonRect.Y),
              Gdiplus::PointF(buttonRect.GetRight(), buttonRect.GetBottom()),
              CurrentTheme().accentGradStart, CurrentTheme().accentGradEnd);
          graphics.FillPath(&selected, buttonPath.get());
          Gdiplus::Pen selectedBorder(CurrentTheme().accentBorder, 1.0f);
          graphics.DrawPath(&selectedBorder, buttonPath.get());
        } else {
          const auto accent = CurrentTheme().accentPrimary;
          Gdiplus::SolidBrush hovered(Gdiplus::Color(
              38, accent.GetR(), accent.GetG(), accent.GetB()));
          graphics.FillPath(&hovered, buttonPath.get());
        }
      }
      DrawText(graphics, kModes[i].glyph,
          Gdiplus::RectF(static_cast<float>(button.left), static_cast<float>(button.top + 3),
                         static_cast<float>(RectWidth(button)), 20.0f), 10.0f,
          CurrentTheme().textPrimary, Gdiplus::FontStyleBold);
      DrawText(graphics, kModes[i].label,
          Gdiplus::RectF(static_cast<float>(button.left), static_cast<float>(button.top + 22),
                         static_cast<float>(RectWidth(button)), 22.0f), 8.0f,
          CurrentTheme().textSecondary);
    }

    Gdiplus::RectF toggleRect(static_cast<float>(copyToggle_.left), static_cast<float>(copyToggle_.top),
                              static_cast<float>(RectWidth(copyToggle_)), static_cast<float>(RectHeight(copyToggle_)));
    auto togglePath = RoundedPath(toggleRect, 14.0f);
    const Gdiplus::Color toggleColor = request_.temporary
        ? CurrentTheme().tempToggleFill
        : Gdiplus::Color(hotCopyToggle_ ? 50 : 30,
            CurrentTheme().accentPrimary.GetR(), CurrentTheme().accentPrimary.GetG(),
            CurrentTheme().accentPrimary.GetB());
    Gdiplus::SolidBrush toggleFill(toggleColor);
    graphics.FillPath(&toggleFill, togglePath.get());
    Gdiplus::Pen toggleBorder(request_.temporary ? CurrentTheme().tempToggleBorder
                                                 : CurrentTheme().borderColor, 1.0f);
    graphics.DrawPath(&toggleBorder, togglePath.get());
    Gdiplus::SolidBrush statusDot(request_.temporary ? CurrentTheme().statusDotActive
                                                     : CurrentTheme().statusDotNormal);
    graphics.FillEllipse(&statusDot, copyToggle_.left + 13, copyToggle_.top + 12, 8, 8);
    DrawText(graphics, request_.temporary ? L"仅复制 · 不保存" : L"保存并复制",
        Gdiplus::RectF(static_cast<float>(copyToggle_.left + 28), static_cast<float>(copyToggle_.top + 1),
                       static_cast<float>(RectWidth(copyToggle_) - 36), 24.0f), 8.8f,
        CurrentTheme().textPrimary, Gdiplus::FontStyleBold,
        Gdiplus::StringAlignmentNear);
    DrawText(graphics, L"Shift 切换",
        Gdiplus::RectF(static_cast<float>(copyToggle_.left + 28), static_cast<float>(copyToggle_.top + 20),
                       static_cast<float>(RectWidth(copyToggle_) - 36), 18.0f), 7.0f,
        CurrentTheme().textMuted, Gdiplus::FontStyleRegular,
        Gdiplus::StringAlignmentNear);
  }

  BitBlt(windowDc, 0, 0, fullW, fullH, bufferDc, 0, 0, SRCCOPY);
  SelectObject(bufferDc, oldBuffer);
  DeleteDC(bufferDc);
  EndPaint(window_, &paint);
}

LRESULT CALLBACK CaptureOverlay::WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
  CaptureOverlay* self = reinterpret_cast<CaptureOverlay*>(GetWindowLongPtrW(window, GWLP_USERDATA));
  if (message == WM_NCCREATE) {
    self = static_cast<CaptureOverlay*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
    SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    self->window_ = window;
  }
  if (!self) return DefWindowProcW(window, message, wParam, lParam);
  const LRESULT result = self->Handle(message, wParam, lParam);
  if (message == WM_NCDESTROY) {
    if (activeWindow_ == window) activeWindow_ = nullptr;
    SetWindowLongPtrW(window, GWLP_USERDATA, 0);
    delete self;
  }
  return result;
}

LRESULT CaptureOverlay::Handle(UINT message, WPARAM wParam, LPARAM lParam) {
  POINT client{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
  POINT screen = ToScreenPoint(client);
  switch (message) {
    case kFinishFullscreenMessage: Finish(CurrentAction()); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: Paint(); return 0;
    case WM_MOUSEMOVE: {
      const int nextButton = HitModeButton(client);
      const bool nextToggle = HitCopyToggle(client);
      if (nextButton != hotModeButton_ || nextToggle != hotCopyToggle_) {
        hotModeButton_ = nextButton;
        hotCopyToggle_ = nextToggle;
        InvalidateRect(window_, &modeBar_, FALSE);
      }
      if (dragging_) {
        selection_ = NormalizeRect(dragStart_, screen);
        InvalidateRect(window_, nullptr, FALSE);
      } else if (!HitModeBar(client)) {
        UpdateHover(screen);
      }
      return 0;
    }
    case WM_LBUTTONDOWN:
      if (HitModeBar(client)) {
        modeBarPressed_ = true;
        const int button = HitModeButton(client);
        if (button >= 0) { SelectMode(kModes[button].mode); return 0; }
        if (HitCopyToggle(client)) { ToggleTemporary(); return 0; }
        return 0;
      }
      dragging_ = true;
      dragStart_ = screen;
      selection_ = RECT{screen.x, screen.y, screen.x, screen.y};
      return 0;
    case WM_LBUTTONUP:
      if (modeBarPressed_) { modeBarPressed_ = false; return 0; }
      if (dragging_) {
        dragging_ = false;
        selection_ = NormalizeRect(dragStart_, screen);
        RECT clipped{};
        if (IntersectRect(&clipped, &selection_, &desktop_.bounds)) selection_ = clipped;
        if (!IsUsefulRect(selection_) && IsUsefulRect(hover_)) selection_ = hover_;
        if (IsUsefulRect(selection_)) Finish(CurrentAction());
        else InvalidateRect(window_, nullptr, FALSE);
      }
      return 0;
    case WM_RBUTTONDOWN: Finish(FinishAction::Cancel); return 0;
    case WM_KEYDOWN:
      if (wParam == VK_ESCAPE) Finish(FinishAction::Cancel);
      else if (wParam == VK_SHIFT && (lParam & (1LL << 30)) == 0) ToggleTemporary();
      else if (wParam >= '1' && wParam <= '6') SelectMode(kModes[wParam - '1'].mode);
      return 0;
    case WM_SETCURSOR: {
      POINT cursor{};
      GetCursorPos(&cursor);
      ScreenToClient(window_, &cursor);
      SetCursor(LoadCursorW(nullptr, HitModeBar(cursor) ? IDC_HAND : IDC_CROSS));
      return TRUE;
    }
    case WM_NCDESTROY: return DefWindowProcW(window_, message, wParam, lParam);
  }
  return DefWindowProcW(window_, message, wParam, lParam);
}

}  // namespace feather
