#include "overlay.h"
#include "glass_ui.h"
#include "theme.h"
#include "scroll_capture.h"
#include <dwmapi.h>

namespace feather {
namespace {

constexpr wchar_t kOverlayClass[] = L"FeatherShot.CaptureOverlay";
constexpr UINT kFinishFullscreenMessage = WM_APP + 81;
constexpr UINT_PTR kReleaseTimerId = 71;

constexpr float kBarWidth = 620.0f;
constexpr float kBarHeight = 54.0f;
constexpr int kButtonStartX = 94;
constexpr int kButtonWidth = 56;
constexpr int kButtonStep = 60;
constexpr int kToggleLeft = 460;
constexpr int kToggleRight = 608;

struct ModeDefinition {
  CaptureMode mode;
  UiIcon icon;
  const wchar_t* label;
};

constexpr ModeDefinition kModes[] = {
  {CaptureMode::Region, UiIcon::Region, L"区域"},
  {CaptureMode::Window, UiIcon::Window, L"窗口"},
  {CaptureMode::Fullscreen, UiIcon::Fullscreen, L"全屏"},
  {CaptureMode::Scroll, UiIcon::Scroll, L"滚动"},
  {CaptureMode::Pin, UiIcon::Pin, L"贴屏"},
  {CaptureMode::Translate, UiIcon::Translate, L"翻译"},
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

void DrawTextPx(Gdiplus::Graphics& graphics, const wchar_t* value, const Gdiplus::RectF& box,
                float pixelSize, Gdiplus::Color color,
                Gdiplus::FontStyle style = Gdiplus::FontStyleRegular,
                Gdiplus::StringAlignment alignment = Gdiplus::StringAlignmentCenter) {
  Gdiplus::Font font(L"Microsoft YaHei UI", pixelSize, style, Gdiplus::UnitPixel);
  Gdiplus::StringFormat format;
  format.SetAlignment(alignment);
  format.SetLineAlignment(Gdiplus::StringAlignmentCenter);
  format.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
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

Gdiplus::Color WithAlpha(Gdiplus::Color color, BYTE alpha) {
  return Gdiplus::Color(alpha, color.GetR(), color.GetG(), color.GetB());
}

float ReleaseDurationMs(ThemeStyle style) {
  switch (style) {
    case ThemeStyle::RippleGlass: return 255.0f;
    case ThemeStyle::StudioMono: return 195.0f;
    case ThemeStyle::CyberHud: return 235.0f;
    case ThemeStyle::FrostedPaper: return 220.0f;
  }
  return 240.0f;
}

void DrawCornerBrackets(Gdiplus::Graphics& graphics, const Gdiplus::RectF& r,
                        Gdiplus::Color color, float len, float thickness, float offset = 0.0f) {
  Gdiplus::Pen pen(color, thickness);
  pen.SetStartCap(Gdiplus::LineCapSquare);
  pen.SetEndCap(Gdiplus::LineCapSquare);
  const float l = r.X - offset, t = r.Y - offset;
  const float ri = r.GetRight() + offset, b = r.GetBottom() + offset;
  const float a = std::min(len, std::min(r.Width, r.Height) * 0.45f);
  graphics.DrawLine(&pen, l, t + a, l, t);
  graphics.DrawLine(&pen, l, t, l + a, t);
  graphics.DrawLine(&pen, ri - a, t, ri, t);
  graphics.DrawLine(&pen, ri, t, ri, t + a);
  graphics.DrawLine(&pen, ri, b - a, ri, b);
  graphics.DrawLine(&pen, ri, b, ri - a, b);
  graphics.DrawLine(&pen, l + a, b, l, b);
  graphics.DrawLine(&pen, l, b, l, b - a);
}

void DrawHandleNodes(Gdiplus::Graphics& graphics, const RECT& rect, float scale,
                     const Theme& theme) {
  const float r = 3.0f * scale;
  const float l = static_cast<float>(rect.left), t = static_cast<float>(rect.top);
  const float ri = static_cast<float>(rect.right), b = static_cast<float>(rect.bottom);
  const float mx = (l + ri) * 0.5f, my = (t + b) * 0.5f;
  const Gdiplus::PointF pts[] = {
    {l, t}, {mx, t}, {ri, t}, {ri, my}, {ri, b}, {mx, b}, {l, b}, {l, my}
  };
  Gdiplus::SolidBrush fill(theme.selectionHandle);
  Gdiplus::Pen ring(theme.selectionBorder, std::max(1.0f, 1.2f * scale));
  for (const auto& p : pts) {
    graphics.FillEllipse(&fill, p.X - r, p.Y - r, r * 2.0f, r * 2.0f);
    graphics.DrawEllipse(&ring, p.X - r, p.Y - r, r * 2.0f, r * 2.0f);
  }
}

void DrawReleaseEffect(Gdiplus::Graphics& graphics, const RECT& active,
                       float t, float scale, const Theme& theme) {
  const Gdiplus::RectF base(static_cast<float>(active.left), static_cast<float>(active.top),
                            static_cast<float>(RectWidth(active)), static_cast<float>(RectHeight(active)));
  if (theme.style == ThemeStyle::RippleGlass) {
    if (t < 0.48f) {
      const float flash = 1.0f - (t / 0.48f);
      Gdiplus::SolidBrush fill(WithAlpha(theme.selectionBorder, static_cast<BYTE>(64.0f * flash * flash)));
      graphics.FillRectangle(&fill, base);
    }
    constexpr float kStarts[] = {0.0f, 0.14f, 0.28f};
    const float maxSpread = 68.0f * scale;
    for (int i = 0; i < 3; ++i) {
      const float local = (t - kStarts[i]) / (1.0f - kStarts[i]);
      if (local <= 0.0f || local >= 1.0f) continue;
      const float ease = 1.0f - std::pow(1.0f - local, 3.0f);
      const float spread = maxSpread * ease;
      const float fade = std::pow(1.0f - local, 1.45f);
      const BYTE alpha = static_cast<BYTE>(std::clamp((i == 0 ? 225.0f : 185.0f) * fade, 0.0f, 255.0f));
      const Gdiplus::Color baseColor = (i == 1) ? theme.accentSecondary : theme.selectionBorder;
      const Gdiplus::RectF ringRect(base.X - spread, base.Y - spread,
                                    base.Width + spread * 2.0f, base.Height + spread * 2.0f);
      const float radius = (4.0f + 18.0f * ease) * scale;
      auto ringPath = CreateThemePath(ringRect, radius, false);
      Gdiplus::Pen glowPen(WithAlpha(baseColor, static_cast<BYTE>(alpha / 3)),
                           std::max(1.5f, (6.0f - 3.5f * ease) * scale));
      graphics.DrawPath(&glowPen, ringPath.get());
      Gdiplus::Pen pen(WithAlpha(baseColor, alpha),
                       std::max(0.8f, (2.4f - 1.6f * ease) * scale));
      graphics.DrawPath(&pen, ringPath.get());
    }
    return;
  }

  if (theme.style == ThemeStyle::StudioMono) {
    if (t < 0.55f) {
      const float flash = 1.0f - (t / 0.55f);
      Gdiplus::SolidBrush shutter(Gdiplus::Color(static_cast<BYTE>(115.0f * flash * flash), 255, 255, 255));
      graphics.FillRectangle(&shutter, base);
    }
    const float snap = t < 0.25f ? (-4.5f * (t / 0.25f)) : (-4.5f + 18.0f * ((t - 0.25f) / 0.75f));
    const BYTE alpha = static_cast<BYTE>(std::clamp(245.0f * (1.0f - t), 0.0f, 255.0f));
    DrawCornerBrackets(graphics, base, WithAlpha(theme.selectionBorder, alpha),
                       16.0f * scale, std::max(1.5f, 2.4f * scale), snap * scale);
    return;
  }

  if (theme.style == ThemeStyle::CyberHud) {
    const float scanY = base.Y + base.Height * std::min(1.0f, t * 1.15f);
    if (t < 0.85f) {
      const float scanAlpha = 1.0f - t / 0.85f;
      Gdiplus::Pen scanGlow(WithAlpha(theme.accentPrimary, static_cast<BYTE>(95.0f * scanAlpha)),
                            std::max(2.0f, 5.0f * scale));
      graphics.DrawLine(&scanGlow, base.X, scanY, base.GetRight(), scanY);
      Gdiplus::Pen scanCore(WithAlpha(theme.selectionHandle, static_cast<BYTE>(220.0f * scanAlpha)),
                            std::max(1.0f, 1.5f * scale));
      graphics.DrawLine(&scanCore, base.X, scanY, base.GetRight(), scanY);
    }
    constexpr float kStarts[] = {0.0f, 0.18f};
    const float maxSpread = 74.0f * scale;
    for (int i = 0; i < 2; ++i) {
      const float local = (t - kStarts[i]) / (1.0f - kStarts[i]);
      if (local <= 0.0f || local >= 1.0f) continue;
      const float ease = 1.0f - std::pow(1.0f - local, 2.8f);
      const float spread = maxSpread * ease;
      const BYTE alpha = static_cast<BYTE>(std::clamp(225.0f * std::pow(1.0f - local, 1.4f), 0.0f, 255.0f));
      const Gdiplus::RectF ringRect(base.X - spread, base.Y - spread,
                                    base.Width + spread * 2.0f, base.Height + spread * 2.0f);
      auto ringPath = CreateThemePath(ringRect, (10.0f + 14.0f * ease) * scale, true);
      Gdiplus::Pen pen(WithAlpha(i == 0 ? theme.selectionBorder : theme.accentSecondary, alpha),
                       std::max(1.0f, (2.2f - 1.2f * ease) * scale));
      graphics.DrawPath(&pen, ringPath.get());
    }
    return;
  }

  // FrostedPaper
  if (t < 0.5f) {
    const float flash = 1.0f - (t / 0.5f);
    Gdiplus::SolidBrush bloom(Gdiplus::Color(static_cast<BYTE>(78.0f * flash), 255, 255, 255));
    graphics.FillRectangle(&bloom, base);
  }
  constexpr float kStarts[] = {0.0f, 0.16f};
  const float maxSpread = 54.0f * scale;
  for (int i = 0; i < 2; ++i) {
    const float local = (t - kStarts[i]) / (1.0f - kStarts[i]);
    if (local <= 0.0f || local >= 1.0f) continue;
    const float ease = 1.0f - std::pow(1.0f - local, 2.6f);
    const float spread = maxSpread * ease;
    const BYTE alpha = static_cast<BYTE>(std::clamp(190.0f * std::pow(1.0f - local, 1.5f), 0.0f, 255.0f));
    const Gdiplus::RectF ringRect(base.X - spread, base.Y - spread,
                                  base.Width + spread * 2.0f, base.Height + spread * 2.0f);
    auto ringPath = CreateThemePath(ringRect, (8.0f + 14.0f * ease) * scale, false);
    Gdiplus::Pen pen(WithAlpha(theme.selectionBorder, alpha),
                     std::max(1.0f, (2.2f - 1.2f * ease) * scale));
    graphics.DrawPath(&pen, ringPath.get());
  }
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
  POINT cursor{};
  GetCursorPos(&cursor);
  cursorClient_ = POINT{cursor.x - desktop_.bounds.left, cursor.y - desktop_.bounds.top};
  hasCursor_ = true;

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
  uiScale_ = static_cast<float>(EffectiveMonitorDpi(
      MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST))) / 96.0f;
  uiScale_ = std::min(uiScale_, static_cast<float>(RectWidth(monitor.rcWork) - 24) / kBarWidth);
  const auto px = [this](int value) { return static_cast<int>(std::round(value * uiScale_)); };
  const int width = px(static_cast<int>(kBarWidth)), height = px(static_cast<int>(kBarHeight));
  const int monitorCenter = (monitor.rcMonitor.left + monitor.rcMonitor.right) / 2;
  const int x = monitorCenter - desktop_.bounds.left - width / 2;
  const int y = monitor.rcWork.top - desktop_.bounds.top + px(14);
  modeBar_ = RECT{x, y, x + width, y + height};
  modeButtons_.clear();
  int buttonX = x + px(kButtonStartX);
  for (size_t i = 0; i < std::size(kModes); ++i) {
    modeButtons_.push_back(RECT{buttonX, y + px(7), buttonX + px(kButtonWidth), y + px(47)});
    buttonX += px(kButtonStep);
  }
  copyToggle_ = RECT{x + px(kToggleLeft), y + px(8), x + px(kToggleRight), y + px(46)};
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
  if (dragging_ || animatingRelease_) return;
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

void CaptureOverlay::BeginReleaseAnimation(FinishAction action) {
  pendingAction_ = action;
  pendingImage_ = RenderSelection();
  if (pendingImage_.empty()) {
    Finish(FinishAction::Cancel);
    return;
  }
  animatingRelease_ = true;
  releaseStartMs_ = GetTickCount64();
  SetTimer(window_, kReleaseTimerId, 16, nullptr);
  InvalidateRect(window_, nullptr, FALSE);
}

void CaptureOverlay::Finish(FinishAction action) {
  if (!window_ || finishing_) return;
  finishing_ = true;
  animatingRelease_ = false;
  KillTimer(window_, kReleaseTimerId);
  if (activeWindow_ == window_) activeWindow_ = nullptr;
  ReleaseCapture();
  ShowWindow(window_, SW_HIDE);
  OverlayResult result;
  result.action = action;
  result.screenRect = selection_;
  result.temporary = request_.temporary;
  if (action != FinishAction::Cancel) {
    result.image = pendingImage_.empty() ? RenderSelection() : std::move(pendingImage_);
  }
  desktop_.image = {};
  if (background_) { DeleteObject(background_); background_ = nullptr; }
  if (backBuffer_) { DeleteObject(backBuffer_); backBuffer_ = nullptr; }
  auto callback = std::move(callback_);
  const HWND window = window_;
  DestroyWindow(window);
  if (callback) callback(std::move(result));
}

void CaptureOverlay::Paint() {
  PAINTSTRUCT paint{};
  HDC windowDc = BeginPaint(window_, &paint);
  const int fullW = RectWidth(desktop_.bounds);
  const int fullH = RectHeight(desktop_.bounds);
  RECT clip = paint.rcPaint;
  if (IsRectEmpty(&clip)) clip = RECT{0, 0, fullW, fullH};
  const int clipW = std::max(1, RectWidth(clip)), clipH = std::max(1, RectHeight(clip));
  HDC bufferDc = CreateCompatibleDC(windowDc);
  HGDIOBJ oldBuffer = SelectObject(bufferDc, backBuffer_);
  HDC source = CreateCompatibleDC(bufferDc);
  HGDIOBJ old = SelectObject(source, background_);
  BitBlt(bufferDc, clip.left, clip.top, clipW, clipH, source, clip.left, clip.top, SRCCOPY);
  SelectObject(source, old);
  DeleteDC(source);

  {
    const auto& theme = CurrentTheme();
    Gdiplus::Graphics graphics(bufferDc);
    graphics.SetClip(Gdiplus::Rect(clip.left, clip.top, clipW, clipH));
    graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    graphics.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);

    const RECT activeScreen = (dragging_ || animatingRelease_) ? selection_ : hover_;
    const bool hasActiveRect = IsUsefulRect(activeScreen);
    const RECT active = hasActiveRect ? ToClientRect(activeScreen) : RECT{};

    Gdiplus::SolidBrush shade(theme.overlayShade);
    if (!hasActiveRect) {
      graphics.FillRectangle(&shade, 0, 0, fullW, fullH);
    } else {
      graphics.FillRectangle(&shade, 0, 0, fullW, std::max(0L, active.top));
      graphics.FillRectangle(&shade, 0, active.bottom, fullW, std::max(0L, fullH - active.bottom));
      graphics.FillRectangle(&shade, 0, active.top, std::max(0L, active.left), RectHeight(active));
      graphics.FillRectangle(&shade, active.right, active.top,
                             std::max(0L, fullW - active.right), RectHeight(active));
    }

    // Cyber HUD full-screen crosshair guides while aiming (before dragging/release)
    if (theme.style == ThemeStyle::CyberHud && !dragging_ && !animatingRelease_ && hasCursor_) {
      Gdiplus::Pen guide(WithAlpha(theme.accentPrimary, 42), 1.0f);
      graphics.DrawLine(&guide, 0, cursorClient_.y, fullW, cursorClient_.y);
      graphics.DrawLine(&guide, cursorClient_.x, 0, cursorClient_.x, fullH);
    }

    if (hasActiveRect) {
      const Gdiplus::RectF activeF(static_cast<float>(active.left), static_cast<float>(active.top),
                                   static_cast<float>(RectWidth(active) - 1),
                                   static_cast<float>(RectHeight(active) - 1));
      if (theme.style == ThemeStyle::StudioMono && dragging_ && !animatingRelease_ &&
          RectWidth(active) > 36 && RectHeight(active) > 36) {
        Gdiplus::Pen darkThirds(Gdiplus::Color(36, 0, 0, 0), 1.0f);
        Gdiplus::Pen lightThirds(Gdiplus::Color(60, 255, 255, 255), 1.0f);
        const float w3 = activeF.Width / 3.0f, h3 = activeF.Height / 3.0f;
        graphics.DrawLine(&darkThirds, activeF.X + w3 + 1.0f, activeF.Y, activeF.X + w3 + 1.0f, activeF.GetBottom());
        graphics.DrawLine(&darkThirds, activeF.X + w3 * 2.0f + 1.0f, activeF.Y, activeF.X + w3 * 2.0f + 1.0f, activeF.GetBottom());
        graphics.DrawLine(&darkThirds, activeF.X, activeF.Y + h3 + 1.0f, activeF.GetRight(), activeF.Y + h3 + 1.0f);
        graphics.DrawLine(&darkThirds, activeF.X, activeF.Y + h3 * 2.0f + 1.0f, activeF.GetRight(), activeF.Y + h3 * 2.0f + 1.0f);
        graphics.DrawLine(&lightThirds, activeF.X + w3, activeF.Y, activeF.X + w3, activeF.GetBottom());
        graphics.DrawLine(&lightThirds, activeF.X + w3 * 2.0f, activeF.Y, activeF.X + w3 * 2.0f, activeF.GetBottom());
        graphics.DrawLine(&lightThirds, activeF.X, activeF.Y + h3, activeF.GetRight(), activeF.Y + h3);
        graphics.DrawLine(&lightThirds, activeF.X, activeF.Y + h3 * 2.0f, activeF.GetRight(), activeF.Y + h3 * 2.0f);
      }

      if (!animatingRelease_) {
        if (theme.style != ThemeStyle::StudioMono) {
          Gdiplus::Pen glow(theme.selectionGlow, 4.0f * uiScale_);
          graphics.DrawRectangle(&glow, active.left, active.top,
                                 RectWidth(active) - 1, RectHeight(active) - 1);
        }
        Gdiplus::Pen border(theme.selectionBorder, 1.5f);
        graphics.DrawRectangle(&border, active.left, active.top,
                               RectWidth(active) - 1, RectHeight(active) - 1);

        if (theme.style == ThemeStyle::StudioMono) {
          DrawCornerBrackets(graphics, activeF, theme.selectionBorder,
                             13.0f * uiScale_, std::max(1.8f, 2.2f * uiScale_));
        } else if (theme.style == ThemeStyle::CyberHud) {
          DrawCornerBrackets(graphics, activeF, theme.selectionHandle,
                             12.0f * uiScale_, std::max(1.6f, 2.0f * uiScale_), 2.0f * uiScale_);
        } else if (dragging_) {
          DrawHandleNodes(graphics, active, uiScale_, theme);
        }

        if (dragging_) {
          wchar_t dimensions[96]{};
          if (theme.style == ThemeStyle::StudioMono) {
            swprintf_s(dimensions, L"%d × %d  ·  %d,%d",
                       RectWidth(selection_), RectHeight(selection_),
                       selection_.left, selection_.top);
          } else {
            swprintf_s(dimensions, L"%d × %d", RectWidth(selection_), RectHeight(selection_));
          }
          const float badgeW = (theme.style == ThemeStyle::StudioMono ? 162.0f : 96.0f) * uiScale_;
          const float badgeH = 23.0f * uiScale_;
          const float badgeY = active.top - badgeH - 8.0f * uiScale_ >= 4.0f
              ? active.top - badgeH - 8.0f * uiScale_
              : static_cast<float>(active.top + 8);
          Gdiplus::RectF badge(static_cast<float>(active.left), badgeY, badgeW, badgeH);
          auto badgePath = CreateThemePath(badge, theme.buttonRadius * uiScale_, theme.chamfered);
          Gdiplus::SolidBrush badgeFill(theme.bgGradientStart);
          graphics.FillPath(&badgeFill, badgePath.get());
          Gdiplus::Pen badgeBorder(theme.borderColor, 1.0f);
          graphics.DrawPath(&badgeBorder, badgePath.get());
          DrawTextPx(graphics, dimensions, badge, 11.5f * uiScale_, theme.textPrimary);
        }
      } else {
        const float duration = ReleaseDurationMs(theme.style);
        const float t = std::clamp(static_cast<float>(GetTickCount64() - releaseStartMs_) / duration, 0.0f, 1.0f);
        Gdiplus::Pen border(WithAlpha(theme.selectionBorder,
            static_cast<BYTE>(std::clamp(230.0f * (1.0f - t), 0.0f, 255.0f))), 1.5f);
        graphics.DrawRectangle(&border, active.left, active.top,
                               RectWidth(active) - 1, RectHeight(active) - 1);
        DrawReleaseEffect(graphics, active, t, uiScale_, theme);
      }
    }

    if (!animatingRelease_) {
      const auto transform = graphics.Save();
      graphics.TranslateTransform(static_cast<float>(modeBar_.left), static_cast<float>(modeBar_.top));
      graphics.ScaleTransform(uiScale_, uiScale_);

      Gdiplus::RectF shadowRect(-2.0f, 3.0f, kBarWidth + 4.0f, kBarHeight + 5.0f);
      auto shadowPath = CreateThemePath(shadowRect, theme.panelRadius + 1.0f, theme.chamfered);
      Gdiplus::SolidBrush shadow(Gdiplus::Color(theme.isLight ? 36 : 60, 0, 0, 0));
      graphics.FillPath(&shadow, shadowPath.get());

      Gdiplus::RectF barRect(0, 0, kBarWidth, kBarHeight);
      auto barPath = CreateThemePath(barRect, theme.panelRadius, theme.chamfered);
      Gdiplus::LinearGradientBrush bar(
          Gdiplus::PointF(barRect.X, barRect.Y), Gdiplus::PointF(barRect.GetRight(), barRect.GetBottom()),
          theme.bgGradientStart, theme.bgGradientEnd);
      graphics.FillPath(&bar, barPath.get());
      Gdiplus::Pen barBorder(theme.borderColor, 1.0f);
      graphics.DrawPath(&barBorder, barPath.get());
      const float shineInset = theme.chamfered ? theme.panelRadius + 4.0f : 18.0f;
      Gdiplus::Pen topShine(theme.topShineColor, 1.0f);
      graphics.DrawLine(&topShine, shineInset, 1.0f, kBarWidth - shineInset, 1.0f);

      DrawTextPx(graphics, L"捷截桀", Gdiplus::RectF(14.0f, 7.0f, 74.0f, 21.0f), 13.0f,
          theme.textPrimary, Gdiplus::FontStyleBold, Gdiplus::StringAlignmentNear);
      DrawTextPx(graphics, L"随手截 · 随处贴", Gdiplus::RectF(14.0f, 28.0f, 78.0f, 15.0f), 9.0f,
          theme.textAccent, Gdiplus::FontStyleRegular, Gdiplus::StringAlignmentNear);

      const int activeMode = ModeIndex(request_.mode);
      for (int i = 0; i < static_cast<int>(modeButtons_.size()); ++i) {
        const RECT button{kButtonStartX + i * kButtonStep, 7,
                          kButtonStartX + i * kButtonStep + kButtonWidth, 47};
        if (i == activeMode || i == hotModeButton_) {
          Gdiplus::RectF buttonRect(static_cast<float>(button.left), static_cast<float>(button.top),
                                    static_cast<float>(RectWidth(button)), static_cast<float>(RectHeight(button)));
          auto buttonPath = CreateThemePath(buttonRect, theme.buttonRadius, theme.chamfered);
          if (i == activeMode) {
            Gdiplus::LinearGradientBrush selected(
                Gdiplus::PointF(buttonRect.X, buttonRect.Y),
                Gdiplus::PointF(buttonRect.GetRight(), buttonRect.GetBottom()),
                theme.accentGradStart, theme.accentGradEnd);
            graphics.FillPath(&selected, buttonPath.get());
            Gdiplus::Pen selectedBorder(theme.accentBorder, 1.0f);
            graphics.DrawPath(&selectedBorder, buttonPath.get());
          } else {
            const auto accent = theme.accentPrimary;
            Gdiplus::SolidBrush hovered(Gdiplus::Color(
                36, accent.GetR(), accent.GetG(), accent.GetB()));
            graphics.FillPath(&hovered, buttonPath.get());
          }
        }
        const Gdiplus::Color iconColor = (i == activeMode && theme.isLight)
            ? Gdiplus::Color(255, 255, 255, 255) : theme.textPrimary;
        const Gdiplus::Color labelColor = (i == activeMode && theme.isLight)
            ? Gdiplus::Color(245, 255, 255, 255) : theme.textSecondary;
        const Gdiplus::RectF iconBox(static_cast<float>(button.left + (kButtonWidth - 13) / 2),
                                     static_cast<float>(button.top + 5), 13.0f, 13.0f);
        DrawUiIcon(graphics, kModes[i].icon, iconBox, iconColor, 1.35f);
        DrawTextPx(graphics, kModes[i].label,
            Gdiplus::RectF(static_cast<float>(button.left), static_cast<float>(button.top + 21),
                           static_cast<float>(RectWidth(button)), 17.0f), 10.5f, labelColor);
      }

      const RECT copyToggle{kToggleLeft, 8, kToggleRight, 46};
      Gdiplus::RectF toggleRect(static_cast<float>(copyToggle.left), static_cast<float>(copyToggle.top),
                                static_cast<float>(RectWidth(copyToggle)), static_cast<float>(RectHeight(copyToggle)));
      auto togglePath = CreateThemePath(toggleRect, theme.buttonRadius, theme.chamfered);
      const Gdiplus::Color toggleColor = request_.temporary
          ? theme.tempToggleFill
          : Gdiplus::Color(hotCopyToggle_ ? 48 : 28,
              theme.accentPrimary.GetR(), theme.accentPrimary.GetG(),
              theme.accentPrimary.GetB());
      Gdiplus::SolidBrush toggleFill(toggleColor);
      graphics.FillPath(&toggleFill, togglePath.get());
      Gdiplus::Pen toggleBorder(request_.temporary ? theme.tempToggleBorder : theme.borderColor, 1.0f);
      graphics.DrawPath(&toggleBorder, togglePath.get());
      Gdiplus::SolidBrush statusDot(request_.temporary ? theme.statusDotActive : theme.statusDotNormal);
      graphics.FillEllipse(&statusDot, copyToggle.left + 11, copyToggle.top + 10, 6, 6);
      DrawTextPx(graphics, request_.temporary ? L"仅复制图片" : L"复制图片并保存",
          Gdiplus::RectF(static_cast<float>(copyToggle.left + 22), static_cast<float>(copyToggle.top + 2),
                         static_cast<float>(RectWidth(copyToggle) - 26), 19.0f), 11.0f,
          theme.textPrimary, Gdiplus::FontStyleBold, Gdiplus::StringAlignmentNear);
      DrawTextPx(graphics, L"Shift 切换",
          Gdiplus::RectF(static_cast<float>(copyToggle.left + 22), static_cast<float>(copyToggle.top + 19),
                         static_cast<float>(RectWidth(copyToggle) - 26), 15.0f), 9.0f,
          theme.textMuted, Gdiplus::FontStyleRegular, Gdiplus::StringAlignmentNear);

      const wchar_t* hint = request_.mode == CaptureMode::Scroll
          ? L"点击滚动区域或拖动框选   ·   1–6 切换模式   ·   Esc 取消"
          : L"拖动框选，松开即完成   ·   1–6 切换模式   ·   Esc / 右键取消";
      auto hintPath = CreateThemePath(Gdiplus::RectF(95.0f, 62.0f, 430.0f, 24.0f),
                                      theme.buttonRadius, theme.chamfered);
      Gdiplus::SolidBrush hintFill(theme.bgGradientEnd);
      graphics.FillPath(&hintFill, hintPath.get());
      Gdiplus::Pen hintBorder(Gdiplus::Color(56, theme.borderColor.GetR(),
          theme.borderColor.GetG(), theme.borderColor.GetB()), 1.0f);
      graphics.DrawPath(&hintBorder, hintPath.get());
      DrawTextPx(graphics, hint, Gdiplus::RectF(103.0f, 62.0f, 414.0f, 24.0f),
                 10.5f, theme.textSecondary);
      graphics.Restore(transform);
    }
  }

  BitBlt(windowDc, clip.left, clip.top, clipW, clipH, bufferDc, clip.left, clip.top, SRCCOPY);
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
    case WM_CAPTURECHANGED:
      if (animatingRelease_) {
        Finish(pendingAction_);
        return 0;
      }
      if (!finishing_ && reinterpret_cast<HWND>(lParam) != window_) {
        PostMessageW(window_, WM_KEYDOWN, VK_ESCAPE, 0);
      }
      return 0;
    case WM_DISPLAYCHANGE:
      Finish(FinishAction::Cancel);
      return 0;
    case kFinishFullscreenMessage: Finish(CurrentAction()); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: Paint(); return 0;
    case WM_TIMER:
      if (wParam == kReleaseTimerId && animatingRelease_) {
        const float duration = ReleaseDurationMs(CurrentTheme().style);
        if (static_cast<float>(GetTickCount64() - releaseStartMs_) >= duration) {
          Finish(pendingAction_);
        } else {
          RECT dirty = ToClientRect(selection_);
          const int pad = static_cast<int>(std::ceil(95.0f * uiScale_));
          InflateRect(&dirty, pad, pad);
          InvalidateRect(window_, &dirty, FALSE);
        }
      }
      return 0;
    case WM_MOUSEMOVE: {
      if (animatingRelease_) return 0;
      cursorClient_ = client;
      hasCursor_ = true;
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
      } else {
        if (CurrentTheme().style == ThemeStyle::CyberHud) InvalidateRect(window_, nullptr, FALSE);
        if (!HitModeBar(client)) UpdateHover(screen);
      }
      return 0;
    }
    case WM_LBUTTONDOWN:
      if (animatingRelease_) return 0;
      if (client.y >= modeBar_.bottom && client.y < modeBar_.bottom + static_cast<int>(34 * uiScale_) &&
          client.x >= modeBar_.left + static_cast<int>(95 * uiScale_) &&
          client.x < modeBar_.left + static_cast<int>(525 * uiScale_)) {
        modeBarPressed_ = true;
        return 0;
      }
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
      if (animatingRelease_) return 0;
      if (modeBarPressed_) { modeBarPressed_ = false; return 0; }
      if (dragging_) {
        dragging_ = false;
        selection_ = NormalizeRect(dragStart_, screen);
        RECT clipped{};
        if (IntersectRect(&clipped, &selection_, &desktop_.bounds)) selection_ = clipped;
        if (!IsUsefulRect(selection_) && IsUsefulRect(hover_)) selection_ = hover_;
        if (IsUsefulRect(selection_)) {
          const FinishAction action = CurrentAction();
          if (action == FinishAction::Scroll) Finish(action);
          else BeginReleaseAnimation(action);
        } else {
          InvalidateRect(window_, nullptr, FALSE);
        }
      }
      return 0;
    case WM_RBUTTONDOWN: Finish(FinishAction::Cancel); return 0;
    case WM_KEYDOWN:
      if (wParam == VK_ESCAPE) Finish(FinishAction::Cancel);
      else if (!animatingRelease_ && wParam == VK_SHIFT && (lParam & (1LL << 30)) == 0) ToggleTemporary();
      else if (!animatingRelease_ && wParam >= '1' && wParam <= '6') SelectMode(kModes[wParam - '1'].mode);
      return 0;
    case WM_SETCURSOR: {
      POINT cursor{};
      GetCursorPos(&cursor);
      ScreenToClient(window_, &cursor);
      SetCursor(LoadCursorW(nullptr, HitModeBar(cursor) ? IDC_HAND : IDC_CROSS));
      return TRUE;
    }
    case WM_NCDESTROY:
      KillTimer(window_, kReleaseTimerId);
      return DefWindowProcW(window_, message, wParam, lParam);
  }
  return DefWindowProcW(window_, message, wParam, lParam);
}

}  // namespace feather
