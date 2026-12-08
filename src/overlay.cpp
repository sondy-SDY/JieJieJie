#include "overlay.h"
#include "glass_ui.h"
#include "i18n.h"
#include "recorder.h"
#include "scroll_capture.h"
#include "theme.h"

#include <dwmapi.h>
#include <cmath>
#include <cstdio>

namespace feather {
namespace {

constexpr wchar_t kOverlayClass[] = L"FeatherShot.CaptureOverlay";
constexpr wchar_t kCountdownClass[] = L"FeatherShot.DelayCountdown";
constexpr UINT kFinishImmediateMsg = WM_APP + 81;
constexpr UINT_PTR kReleaseTimerId = 71;
constexpr UINT_PTR kStatusTimerId = 72;
constexpr UINT_PTR kCaretTimerId = 73;
constexpr UINT_PTR kCountdownTickTimerId = 74;
constexpr UINT_PTR kCountdownFireTimerId = 75;
constexpr UINT_PTR kScrollProbeTimerId = 76;

// Top Floating Mode Bar: 674 x 52 logical px (#9/#12)
constexpr float kBarWidth = 674.0f;
constexpr float kBarHeight = 52.0f;
constexpr float kLoupeW = 152.0f;
constexpr float kLoupeH = 188.0f;
constexpr float kDockH = 42.0f;
constexpr float kPropPillH = 36.0f;

struct ModeDef {
  CaptureMode mode;
  UiIcon icon;
  StrId labelId;
  wchar_t digit;
};

constexpr ModeDef kModeDefs[] = {
  {CaptureMode::Region,     UiIcon::Region,     StrId::ModeRegion,     L'1'},
  {CaptureMode::Window,     UiIcon::Window,     StrId::ModeWindow,     L'2'},
  {CaptureMode::Fullscreen, UiIcon::Fullscreen, StrId::ModeFullscreen, L'3'},
  {CaptureMode::Scroll,     UiIcon::Scroll,     StrId::ModeScroll,     L'4'},
  {CaptureMode::Pin,        UiIcon::Pin,        StrId::ModePin,        L'5'},
  {CaptureMode::Translate,  UiIcon::Translate,  StrId::ModeTranslate,  L'6'},
  {CaptureMode::Ocr,        UiIcon::Ocr,        StrId::ModeOcr,        L'7'},
  {CaptureMode::Record,     UiIcon::Record,     StrId::ModeRecord,     L'8'},
};

// 9 high-contrast annotation swatches (#9)
constexpr COLORREF kSwatches[9] = {
  RGB(255, 59, 48),   // Coral Red
  RGB(255, 149, 0),   // Amber Orange
  RGB(255, 204, 0),   // Vivid Yellow
  RGB(52, 199, 89),   // Emerald Green
  RGB(0, 199, 190),   // Cyan Teal
  RGB(10, 132, 255),  // Electric Blue
  RGB(175, 82, 222),  // Aurora Purple
  RGB(255, 255, 255), // Crisp White
  RGB(17, 24, 39)     // Deep Ink
};

constexpr float kStrokeWidths[4] = {2.0f, 4.0f, 7.0f, 12.0f};

enum DockId : int {
  DockSelect = 1,
  DockPen,
  DockHighlighter,
  DockArrow,
  DockLine,
  DockShape,
  DockText,
  DockStep,
  DockPrivacy,
  DockEraser,
  DockUndo,
  DockRedo,
  DockBeautify,
  DockOcr,
  DockPin,
  DockSave,
  DockCopy
};

enum PropId : int {
  PropSwatchBase = 100,   // 100..108
  PropEyedropper = 120,
  PropStrokeBase = 130,   // 130..133
  PropArrowSingle = 140,
  PropArrowDouble = 141,
  PropShapeRect = 150,
  PropShapeRound = 151,
  PropShapeEllipse = 152,
  PropShapeFill = 153,
  PropTextSize = 160,
  PropTextBold = 161,
  PropTextBackdrop = 162,
  PropStepStyle = 170,
  PropStepReset = 171,
  PropPrivMosaic = 180,
  PropPrivBlur = 181,
  PropPrivRedact = 182,
  PropPrivSpotlight = 183,
  PropPrivStrength = 184,
  PropAutoRedactPii = 185
};

enum PopoverId : int {
  PopFreehand = 0,
  PopEllipse,
  PopDelay3,
  PopDelay5,
  PopDelay10,
  PopRepeatLast,
  PopPixelRuler,
  PopPaletteHeader
};

Gdiplus::Color WithAlpha(Gdiplus::Color color, BYTE alpha) {
  return Gdiplus::Color(alpha, color.GetR(), color.GetG(), color.GetB());
}

Gdiplus::Color FromColorRef(COLORREF c, BYTE alpha = 255) {
  return Gdiplus::Color(alpha, GetRValue(c), GetGValue(c), GetBValue(c));
}

void DrawTextPx(Gdiplus::Graphics& g, std::wstring_view text, const Gdiplus::RectF& box,
                float pixelSize, Gdiplus::Color color,
                Gdiplus::FontStyle style = Gdiplus::FontStyleRegular,
                Gdiplus::StringAlignment align = Gdiplus::StringAlignmentCenter,
                const wchar_t* fontFamily = nullptr) {
  Gdiplus::Font font(fontFamily ? fontFamily : UiFontFamily(),
                     pixelSize, style, Gdiplus::UnitPixel);
  Gdiplus::StringFormat fmt;
  fmt.SetAlignment(align);
  fmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);
  fmt.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
  fmt.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
  std::wstring s(text);
  Gdiplus::SolidBrush brush(color);
  g.DrawString(s.c_str(), static_cast<INT>(s.size()), &font, box, &fmt, &brush);
}

bool GetAccurateWindowRect(HWND hwnd, RECT* out) {
  if (!hwnd || !out) return false;
  if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, out, sizeof(RECT))) &&
      IsUsefulRect(*out)) {
    return true;
  }
  return GetWindowRect(hwnd, out) != FALSE && IsUsefulRect(*out);
}

bool RectsNearlyEqual(const RECT& a, const RECT& b) {
  return std::abs(a.left - b.left) <= 2 && std::abs(a.top - b.top) <= 2 &&
         std::abs(a.right - b.right) <= 2 && std::abs(a.bottom - b.bottom) <= 2;
}

void AppendUniqueRect(std::vector<RECT>& chain, const RECT& r, const RECT& desktopBounds) {
  RECT clipped{};
  if (!IntersectRect(&clipped, &r, &desktopBounds) || !IsUsefulRect(clipped)) return;
  if (RectWidth(clipped) < 16 || RectHeight(clipped) < 16) return;
  for (const auto& existing : chain) {
    if (RectsNearlyEqual(existing, clipped)) return;
  }
  chain.push_back(clipped);
}

bool IsIgnoredOverlayClass(HWND hwnd) {
  wchar_t cls[96]{};
  GetClassNameW(hwnd, cls, _countof(cls));
  const std::wstring_view sv(cls);
  return sv.rfind(L"FeatherShot.", 0) == 0 || sv.rfind(L"JJJ.", 0) == 0 ||
         sv == L"Progman" || sv == L"WorkerW" || sv == L"Windows.UI.Core.CoreWindow";
}

struct EnumChildrenCtx {
  RECT parentRect{};
  RECT desktopBounds{};
  std::vector<RECT>* out{};
  int count{0};
};

BOOL CALLBACK CollectChildRectProc(HWND child, LPARAM raw) {
  auto& ctx = *reinterpret_cast<EnumChildrenCtx*>(raw);
  if (ctx.count >= 96) return FALSE;
  if (!IsWindowVisible(child)) return TRUE;
  RECT rc{};
  if (!GetWindowRect(child, &rc)) return TRUE;
  RECT clipped{};
  if (!IntersectRect(&clipped, &rc, &ctx.parentRect)) return TRUE;
  if (!IntersectRect(&clipped, &clipped, &ctx.desktopBounds)) return TRUE;
  if (RectWidth(clipped) < 24 || RectHeight(clipped) < 24) return TRUE;
  if (RectsNearlyEqual(clipped, ctx.parentRect)) return TRUE;
  AppendUniqueRect(*ctx.out, clipped, ctx.desktopBounds);
  ++ctx.count;
  return TRUE;
}

void LoadFastChildRects(HWND parent, const RECT& parentRect, const RECT& desktopBounds,
                        std::vector<RECT>& out) {
  out.clear();
  if (!parent || !IsWindow(parent)) return;
  EnumChildrenCtx ctx{parentRect, desktopBounds, &out, 0};
  EnumChildWindows(parent, CollectChildRectProc, reinterpret_cast<LPARAM>(&ctx));
  std::sort(out.begin(), out.end(), [](const RECT& a, const RECT& b) {
    const int64_t areaA = static_cast<int64_t>(RectWidth(a)) * RectHeight(a);
    const int64_t areaB = static_cast<int64_t>(RectWidth(b)) * RectHeight(b);
    return areaA < areaB;
  });
}

HBITMAP CreateDimmedBitmap(const Image& src, Gdiplus::Color shade) {
  if (src.empty()) return nullptr;
  Image dimmed;
  dimmed.width = src.width;
  dimmed.height = src.height;
  dimmed.pixels.resize(src.pixels.size());

  const uint32_t a = shade.GetA();
  const uint32_t invA = 255u - a;
  const uint32_t sb = static_cast<uint32_t>(shade.GetB()) * a;
  const uint32_t sg = static_cast<uint32_t>(shade.GetG()) * a;
  const uint32_t sr = static_cast<uint32_t>(shade.GetR()) * a;

  const uint8_t* in = src.pixels.data();
  uint8_t* out = dimmed.pixels.data();
  const size_t pixelCount = static_cast<size_t>(src.width) * static_cast<size_t>(src.height);
  for (size_t i = 0; i < pixelCount; ++i) {
    const size_t off = i * 4;
    out[off + 0] = static_cast<uint8_t>((static_cast<uint32_t>(in[off + 0]) * invA + sb + 127u) / 255u);
    out[off + 1] = static_cast<uint8_t>((static_cast<uint32_t>(in[off + 1]) * invA + sg + 127u) / 255u);
    out[off + 2] = static_cast<uint8_t>((static_cast<uint32_t>(in[off + 2]) * invA + sr + 127u) / 255u);
    out[off + 3] = 255u;
  }
  return CreateBitmap(dimmed);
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

float ReleaseDurationMs(ThemeStyle style) {
  switch (style) {
    case ThemeStyle::RippleGlass: return 255.0f;
    case ThemeStyle::StudioMono: return 195.0f;
    case ThemeStyle::CyberHud: return 235.0f;
    case ThemeStyle::FrostedPaper: return 220.0f;
  }
  return 240.0f;
}

void DrawCornerBrackets(Gdiplus::Graphics& g, const Gdiplus::RectF& r,
                        Gdiplus::Color color, float len, float thickness, float offset = 0.0f) {
  Gdiplus::Pen pen(color, thickness);
  pen.SetStartCap(Gdiplus::LineCapSquare);
  pen.SetEndCap(Gdiplus::LineCapSquare);
  const float l = r.X - offset, t = r.Y - offset;
  const float ri = r.GetRight() + offset, b = r.GetBottom() + offset;
  const float a = std::min(len, std::min(r.Width, r.Height) * 0.45f);
  g.DrawLine(&pen, l, t + a, l, t);
  g.DrawLine(&pen, l, t, l + a, t);
  g.DrawLine(&pen, ri - a, t, ri, t);
  g.DrawLine(&pen, ri, t, ri, t + a);
  g.DrawLine(&pen, ri, b - a, ri, b);
  g.DrawLine(&pen, ri, b, ri - a, b);
  g.DrawLine(&pen, l + a, b, l, b);
  g.DrawLine(&pen, l, b, l, b - a);
}

void DrawHandleNodes(Gdiplus::Graphics& g, const RECT& rect, float scale,
                     const Theme& theme, bool prominent) {
  const float r = (prominent ? 4.2f : 3.0f) * scale;
  const float l = static_cast<float>(rect.left), t = static_cast<float>(rect.top);
  const float ri = static_cast<float>(rect.right), b = static_cast<float>(rect.bottom);
  const float mx = (l + ri) * 0.5f, my = (t + b) * 0.5f;
  const Gdiplus::PointF pts[] = {
    {l, t}, {mx, t}, {ri, t}, {ri, my}, {ri, b}, {mx, b}, {l, b}, {l, my}
  };
  Gdiplus::SolidBrush fill(theme.selectionHandle);
  Gdiplus::Pen ring(theme.selectionBorder, std::max(1.2f, 1.5f * scale));
  for (const auto& p : pts) {
    g.FillEllipse(&fill, p.X - r, p.Y - r, r * 2.0f, r * 2.0f);
    g.DrawEllipse(&ring, p.X - r, p.Y - r, r * 2.0f, r * 2.0f);
  }
}

void DrawReleaseEffect(Gdiplus::Graphics& g, const RECT& active,
                       float t, float scale, const Theme& theme) {
  const Gdiplus::RectF base(static_cast<float>(active.left), static_cast<float>(active.top),
                            static_cast<float>(RectWidth(active)), static_cast<float>(RectHeight(active)));
  if (theme.style == ThemeStyle::RippleGlass) {
    if (t < 0.48f) {
      const float flash = 1.0f - (t / 0.48f);
      Gdiplus::SolidBrush fill(WithAlpha(theme.selectionBorder, static_cast<BYTE>(64.0f * flash * flash)));
      g.FillRectangle(&fill, base);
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
      g.DrawPath(&glowPen, ringPath.get());
      Gdiplus::Pen pen(WithAlpha(baseColor, alpha),
                       std::max(0.8f, (2.4f - 1.6f * ease) * scale));
      g.DrawPath(&pen, ringPath.get());
    }
    return;
  }

  if (theme.style == ThemeStyle::StudioMono) {
    if (t < 0.55f) {
      const float flash = 1.0f - (t / 0.55f);
      Gdiplus::SolidBrush shutter(Gdiplus::Color(static_cast<BYTE>(115.0f * flash * flash), 255, 255, 255));
      g.FillRectangle(&shutter, base);
    }
    const float snap = t < 0.25f ? (-4.5f * (t / 0.25f)) : (-4.5f + 18.0f * ((t - 0.25f) / 0.75f));
    const BYTE alpha = static_cast<BYTE>(std::clamp(245.0f * (1.0f - t), 0.0f, 255.0f));
    DrawCornerBrackets(g, base, WithAlpha(theme.selectionBorder, alpha),
                       16.0f * scale, std::max(1.5f, 2.4f * scale), snap * scale);
    return;
  }

  if (theme.style == ThemeStyle::CyberHud) {
    const float scanY = base.Y + base.Height * std::min(1.0f, t * 1.15f);
    if (t < 0.85f) {
      const float scanAlpha = 1.0f - t / 0.85f;
      Gdiplus::Pen scanGlow(WithAlpha(theme.accentPrimary, static_cast<BYTE>(95.0f * scanAlpha)),
                            std::max(2.0f, 5.0f * scale));
      g.DrawLine(&scanGlow, base.X, scanY, base.GetRight(), scanY);
      Gdiplus::Pen scanCore(WithAlpha(theme.selectionHandle, static_cast<BYTE>(220.0f * scanAlpha)),
                            std::max(1.0f, 1.5f * scale));
      g.DrawLine(&scanCore, base.X, scanY, base.GetRight(), scanY);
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
      g.DrawPath(&pen, ringPath.get());
    }
    return;
  }

  // FrostedPaper
  if (t < 0.5f) {
    const float flash = 1.0f - (t / 0.5f);
    Gdiplus::SolidBrush bloom(Gdiplus::Color(static_cast<BYTE>(78.0f * flash), 255, 255, 255));
    g.FillRectangle(&bloom, base);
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
    g.DrawPath(&pen, ringPath.get());
  }
}

bool IsPrivacyTool(ToolKind t) {
  return t == ToolKind::Mosaic || t == ToolKind::GaussianBlur ||
         t == ToolKind::SolidRedact || t == ToolKind::Spotlight;
}

bool IsShapeTool(ToolKind t) {
  return t == ToolKind::Rect || t == ToolKind::RoundRect || t == ToolKind::Ellipse;
}

bool IsArrowTool(ToolKind t) {
  return t == ToolKind::Arrow || t == ToolKind::DoubleArrow;
}

bool IsTextTool(ToolKind t) {
  return t == ToolKind::Text || t == ToolKind::Callout;
}

int ModeButtonIndexFor(CaptureMode mode) {
  for (int i = 0; i < static_cast<int>(std::size(kModeDefs)); ++i) {
    if (kModeDefs[i].mode == mode) return i;
  }
  return 0;
}

// ---------------------------------------------------------------------------
// Sleek 88x88 Circular Glass Delay Countdown HUD (WDA_EXCLUDEFROMCAPTURE)
// ---------------------------------------------------------------------------

struct DelayCountdownState {
  HWND hwnd{};
  int totalSeconds{3};
  ULONGLONG startMs{0};
  float scale{1.0f};
  bool reducedMotion{false};
  bool finishing{false};
  std::function<void()> onComplete;
  std::function<void()> onCancel;
};

HWND g_countdownHwnd = nullptr;

void PaintCountdownHud(DelayCountdownState& st) {
  if (!st.hwnd || !IsWindow(st.hwnd)) return;
  RECT rc{};
  GetWindowRect(st.hwnd, &rc);
  const int w = RectWidth(rc), h = RectHeight(rc);
  if (w <= 0 || h <= 0) return;

  BITMAPINFO bi{};
  bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  bi.bmiHeader.biWidth = w;
  bi.bmiHeader.biHeight = -h;
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  bi.bmiHeader.biCompression = BI_RGB;
  void* bits = nullptr;
  HDC screen = GetDC(nullptr);
  HDC mem = CreateCompatibleDC(screen);
  HBITMAP dib = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
  HGDIOBJ old = dib ? SelectObject(mem, dib) : nullptr;

  if (dib && bits) {
    std::memset(bits, 0, static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
    {
      Gdiplus::Bitmap canvas(w, h, w * 4, PixelFormat32bppPARGB, static_cast<BYTE*>(bits));
      Gdiplus::Graphics g(&canvas);
      g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
      g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
      g.ScaleTransform(st.scale, st.scale);

      const auto& theme = CurrentTheme();
      const ULONGLONG elapsed = GetTickCount64() - st.startMs;
      const float totalMs = static_cast<float>(st.totalSeconds) * 1000.0f;
      const float remainMs = std::max(0.0f, totalMs - static_cast<float>(elapsed));
      const int remainSec = std::max(1, static_cast<int>(std::ceil(remainMs / 1000.0f)));
      const float frac = st.reducedMotion
          ? static_cast<float>(remainSec) / static_cast<float>(st.totalSeconds)
          : (remainMs / totalMs);

      // Soft drop shadow
      Gdiplus::SolidBrush shadow(Gdiplus::Color(70, 0, 0, 0));
      g.FillEllipse(&shadow, 4.0f, 6.0f, 80.0f, 80.0f);

      // Circular glass disc
      Gdiplus::LinearGradientBrush disc(
          Gdiplus::PointF(6.0f, 4.0f), Gdiplus::PointF(82.0f, 84.0f),
          theme.bgGradientStart, theme.bgGradientEnd);
      g.FillEllipse(&disc, 4.0f, 4.0f, 80.0f, 80.0f);

      Gdiplus::Pen track(theme.borderSubtle, 4.5f);
      g.DrawEllipse(&track, 10.0f, 10.0f, 68.0f, 68.0f);

      // Animated progress arc
      Gdiplus::Pen glowArc(WithAlpha(theme.accentPrimary, 72), 8.0f);
      glowArc.SetStartCap(Gdiplus::LineCapRound);
      glowArc.SetEndCap(Gdiplus::LineCapRound);
      Gdiplus::Pen progArc(theme.accentPrimary, 4.5f);
      progArc.SetStartCap(Gdiplus::LineCapRound);
      progArc.SetEndCap(Gdiplus::LineCapRound);
      const float sweep = std::clamp(frac, 0.0f, 1.0f) * 360.0f;
      if (sweep > 1.0f) {
        g.DrawArc(&glowArc, 10.0f, 10.0f, 68.0f, 68.0f, -90.0f, sweep);
        g.DrawArc(&progArc, 10.0f, 10.0f, 68.0f, 68.0f, -90.0f, sweep);
      }

      wchar_t num[16]{};
      swprintf_s(num, L"%d", remainSec);
      DrawTextPx(g, num, Gdiplus::RectF(12.0f, 16.0f, 64.0f, 42.0f),
                 30.0f, theme.textPrimary, Gdiplus::FontStyleBold,
                 Gdiplus::StringAlignmentCenter, MonoFontFamily());
      DrawTextPx(g, L"Esc", Gdiplus::RectF(12.0f, 58.0f, 64.0f, 16.0f),
                 9.5f, theme.textMuted, Gdiplus::FontStyleRegular,
                 Gdiplus::StringAlignmentCenter, MonoFontFamily());
    }
    SIZE sz{w, h};
    POINT src{0, 0};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    UpdateLayeredWindow(st.hwnd, screen, nullptr, &sz, mem, &src, 0, &blend, ULW_ALPHA);
  }
  if (old) SelectObject(mem, old);
  if (dib) DeleteObject(dib);
  DeleteDC(mem);
  ReleaseDC(nullptr, screen);
}

LRESULT CALLBACK CountdownWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  auto* st = reinterpret_cast<DelayCountdownState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  if (msg == WM_NCCREATE) {
    st = static_cast<DelayCountdownState*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
    st->hwnd = hwnd;
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
  }
  if (!st) return DefWindowProcW(hwnd, msg, wp, lp);

  auto cancelNow = [&] {
    if (st->finishing) return;
    st->finishing = true;
    KillTimer(hwnd, kCountdownTickTimerId);
    KillTimer(hwnd, kCountdownFireTimerId);
    auto cb = std::move(st->onCancel);
    DestroyWindow(hwnd);
    if (cb) cb();
  };

  switch (msg) {
    case WM_TIMER:
      if (wp == kCountdownTickTimerId && !st->finishing) {
        if ((GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0) {
          cancelNow();
          return 0;
        }
        const ULONGLONG elapsed = GetTickCount64() - st->startMs;
        const ULONGLONG totalMs = static_cast<ULONGLONG>(st->totalSeconds) * 1000ULL;
        if (elapsed >= totalMs) {
          st->finishing = true;
          KillTimer(hwnd, kCountdownTickTimerId);
          ShowWindow(hwnd, SW_HIDE);
          // Hide 120ms pre-capture so DWM fully clears HUD before CaptureDesktop().
          SetTimer(hwnd, kCountdownFireTimerId, 120, nullptr);
        } else {
          PaintCountdownHud(*st);
        }
      } else if (wp == kCountdownFireTimerId) {
        KillTimer(hwnd, kCountdownFireTimerId);
        auto cb = std::move(st->onComplete);
        DestroyWindow(hwnd);
        if (cb) cb();
      }
      return 0;
    case WM_KEYDOWN:
      if (wp == VK_ESCAPE) cancelNow();
      return 0;
    case WM_RBUTTONDOWN:
      cancelNow();
      return 0;
    case WM_NCDESTROY:
      KillTimer(hwnd, kCountdownTickTimerId);
      KillTimer(hwnd, kCountdownFireTimerId);
      if (g_countdownHwnd == hwnd) g_countdownHwnd = nullptr;
      SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
      delete st;
      return DefWindowProcW(hwnd, msg, wp, lp);
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

}  // namespace

HWND CaptureOverlay::activeWindow_ = nullptr;

CaptureOverlay::CaptureOverlay(HINSTANCE instance, CaptureRequest request,
                               OverlayCallback callback, OverlayHooks hooks)
    : instance_(instance),
      request_(request),
      callback_(std::move(callback)),
      hooks_(std::move(hooks)),
      altHeld_((GetKeyState(VK_MENU) & 0x8000) != 0),
      loupeManual_(hooks_.startWithLoupe),
      recordFormat_(hooks_.defaultRecordFormat),
      recordFps_(hooks_.defaultRecordFps) {
  colorHistory_.LoadFrom(hooks_.colorHistory);
  if (!request_.editStage && hooks_.defaultEditStage &&
      request_.mode != CaptureMode::Scroll && request_.mode != CaptureMode::Record) {
    request_.editStage = true;
  }
  if (request_.mode == CaptureMode::Freehand) {
    request_.shape = CaptureShape::Freehand;
  } else if (request_.mode == CaptureMode::Ellipse) {
    request_.shape = CaptureShape::Ellipse;
  }
}

CaptureOverlay::~CaptureOverlay() {
  if (background_) DeleteObject(background_);
  if (dimmedBackground_) DeleteObject(dimmedBackground_);
  if (backBuffer_) DeleteObject(backBuffer_);
}

bool CaptureOverlay::Start(HINSTANCE instance, CaptureRequest request,
                           std::optional<RECT> suggestedRect, OverlayCallback callback) {
  return Start(instance, request, suggestedRect, std::move(callback), OverlayHooks{});
}

bool CaptureOverlay::Start(HINSTANCE instance, CaptureRequest request,
                           std::optional<RECT> suggestedRect, OverlayCallback callback,
                           OverlayHooks hooks) {
  if (request.delaySeconds > 0) {
    const int secs = request.delaySeconds;
    request.delaySeconds = 0;
    auto cbShared = std::make_shared<OverlayCallback>(std::move(callback));
    auto hooksShared = std::make_shared<OverlayHooks>(std::move(hooks));
    return ShowDelayCountdown(
        instance, secs,
        [instance, request, suggestedRect, cbShared, hooksShared]() mutable {
          if (!CaptureOverlay::Start(instance, request, suggestedRect,
                                     std::move(*cbShared), std::move(*hooksShared))) {
            if (*cbShared) {
              OverlayResult cancelled;
              cancelled.action = FinishAction::Cancel;
              (*cbShared)(std::move(cancelled));
            }
          }
        },
        [cbShared]() {
          if (*cbShared) {
            OverlayResult cancelled;
            cancelled.action = FinishAction::Cancel;
            (*cbShared)(std::move(cancelled));
          }
        },
        hooksShared->reducedMotion || IsSystemReducedMotionEnabled());
  }

  auto* overlay = new CaptureOverlay(instance, request, std::move(callback), std::move(hooks));
  if (!overlay->Create(suggestedRect)) {
    delete overlay;
    return false;
  }
  return true;
}

bool CaptureOverlay::CancelActive() {
  if (CancelDelayCountdown()) return true;
  if (!activeWindow_ || !IsWindow(activeWindow_)) return false;
  return PostMessageW(activeWindow_, WM_KEYDOWN, VK_ESCAPE, 0) != FALSE;
}

bool CaptureOverlay::ShowDelayCountdown(HINSTANCE instance, int seconds,
                                        std::function<void()> onComplete,
                                        std::function<void()> onCancel,
                                        bool reducedMotion) {
  CancelDelayCountdown();
  const int clamped = std::clamp(seconds, 1, 30);
  HINSTANCE inst = instance ? instance : GetModuleHandleW(nullptr);

  WNDCLASSEXW cls{sizeof(cls)};
  cls.hInstance = inst;
  cls.lpfnWndProc = CountdownWndProc;
  cls.lpszClassName = kCountdownClass;
  cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  RegisterClassExW(&cls);

  POINT cursor{};
  GetCursorPos(&cursor);
  HMONITOR mon = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
  MONITORINFO mi{sizeof(mi)};
  GetMonitorInfoW(mon, &mi);
  const float scale = static_cast<float>(EffectiveMonitorDpi(mon)) / 96.0f;
  const int size = static_cast<int>(std::lround(88.0f * scale));
  const int x = (mi.rcWork.left + mi.rcWork.right - size) / 2;
  const int y = mi.rcWork.top + static_cast<int>(std::lround(72.0f * scale));

  auto* st = new DelayCountdownState;
  st->totalSeconds = clamped;
  st->startMs = GetTickCount64();
  st->scale = scale;
  st->reducedMotion = reducedMotion;
  st->onComplete = std::move(onComplete);
  st->onCancel = std::move(onCancel);

  HWND hwnd = CreateWindowExW(
      WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED,
      kCountdownClass, kAppName, WS_POPUP,
      x, y, size, size, nullptr, nullptr, inst, st);
  if (!hwnd) {
    delete st;
    return false;
  }
  g_countdownHwnd = hwnd;
  SetWindowExcludeFromCapture(hwnd, true);
  ShowWindow(hwnd, SW_SHOWNOACTIVATE);
  PaintCountdownHud(*st);
  SetTimer(hwnd, kCountdownTickTimerId, reducedMotion ? 100 : 16, nullptr);
  return true;
}

bool CaptureOverlay::CancelDelayCountdown() {
  if (!g_countdownHwnd || !IsWindow(g_countdownHwnd)) return false;
  PostMessageW(g_countdownHwnd, WM_KEYDOWN, VK_ESCAPE, 0);
  return true;
}

bool CaptureOverlay::ReducedMotion() const {
  return hooks_.reducedMotion || IsSystemReducedMotionEnabled();
}

bool CaptureOverlay::Create(std::optional<RECT> suggestedRect) {
  desktop_ = CaptureDesktop(hooks_.showCursor);
  if (desktop_.image.empty()) return false;
  background_ = CreateBitmap(desktop_.image);
  dimmedBackground_ = CreateDimmedBitmap(desktop_.image, CurrentTheme().overlayShade);
  HDC screen = GetDC(nullptr);
  backBuffer_ = CreateCompatibleBitmap(screen, desktop_.image.width, desktop_.image.height);
  ReleaseDC(nullptr, screen);
  if (!background_ || !dimmedBackground_ || !backBuffer_) return false;

  // Snapshot visible top-level windows ONCE in Z-order before showing our overlay (<2ms).
  PopulateWindowCache();

  WNDCLASSEXW cls{sizeof(cls)};
  cls.style = CS_DBLCLKS;
  cls.hInstance = instance_;
  cls.lpfnWndProc = WindowProc;
  cls.lpszClassName = kOverlayClass;
  cls.hCursor = LoadCursorW(nullptr, IDC_CROSS);
  cls.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
  RegisterClassExW(&cls);

  window_ = CreateWindowExW(
      WS_EX_TOPMOST | WS_EX_TOOLWINDOW, kOverlayClass, kAppName, WS_POPUP,
      desktop_.bounds.left, desktop_.bounds.top,
      RectWidth(desktop_.bounds), RectHeight(desktop_.bounds),
      nullptr, nullptr, instance_, this);
  if (!window_) return false;
  activeWindow_ = window_;

  BuildModeBar();
  POINT cursor{};
  GetCursorPos(&cursor);
  cursorClient_ = POINT{cursor.x - desktop_.bounds.left, cursor.y - desktop_.bounds.top};
  hasCursor_ = true;

  // Repeat-last direct capture
  if (request_.repeatRect && IsUsefulRect(*request_.repeatRect)) {
    RECT clipped{};
    if (IntersectRect(&clipped, &*request_.repeatRect, &desktop_.bounds) && IsUsefulRect(clipped)) {
      selection_ = clipped;
      ShowWindow(window_, SW_SHOW);
      ActivateForCapture(window_, request_.activationSource);
      if (request_.editStage) {
        EnterEditStage();
      } else {
        PostMessageW(window_, kFinishImmediateMsg, 0, 0);
      }
      return true;
    }
  }

  if (suggestedRect && IsUsefulRect(*suggestedRect)) {
    RECT clipped{};
    if (IntersectRect(&clipped, &*suggestedRect, &desktop_.bounds) && IsUsefulRect(clipped)) {
      if (request_.mode == CaptureMode::Window) selection_ = clipped;
      else if (IsAutoSnapActive()) hover_ = clipped;
    }
  }
  if (request_.mode == CaptureMode::Fullscreen) selection_ = desktop_.bounds;

  ShowWindow(window_, SW_SHOW);
  ActivateForCapture(window_, request_.activationSource);
  SetCursor(LoadCursorW(nullptr, IDC_CROSS));
  prevLoupeRect_ = ComputeLoupeRect();
  InvalidateRect(window_, nullptr, FALSE);

  if ((request_.mode == CaptureMode::Fullscreen || request_.mode == CaptureMode::Window) &&
      IsUsefulRect(selection_)) {
    if (request_.editStage) {
      EnterEditStage();
    } else {
      PostMessageW(window_, kFinishImmediateMsg, 0, 0);
    }
  } else if (IsAutoSnapActive()) {
    UpdateHover(cursor, true);
  }
  return true;
}

void CaptureOverlay::PopulateWindowCache() {
  cachedWindows_.clear();
  struct EnumCtx {
    RECT desktopBounds{};
    std::vector<CachedWindow>* out{};
  } ctx{desktop_.bounds, &cachedWindows_};

  EnumWindows(
      [](HWND hwnd, LPARAM raw) -> BOOL {
        auto& c = *reinterpret_cast<EnumCtx*>(raw);
        if (!IsWindowVisible(hwnd) || IsIconic(hwnd)) return TRUE;
        const LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
        if (ex & WS_EX_TOOLWINDOW) return TRUE;
        if ((ex & WS_EX_LAYERED) && (ex & WS_EX_TRANSPARENT)) return TRUE;
        if (IsIgnoredOverlayClass(hwnd)) return TRUE;
        DWORD cloaked = 0;
        DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
        if (cloaked) return TRUE;
        RECT rect{};
        if (!GetAccurateWindowRect(hwnd, &rect)) return TRUE;
        RECT clipped{};
        if (!IntersectRect(&clipped, &rect, &c.desktopBounds) ||
            RectWidth(clipped) < 24 || RectHeight(clipped) < 24) {
          return TRUE;
        }
        CachedWindow entry;
        entry.hwnd = hwnd;
        entry.rect = clipped;
        c.out->push_back(std::move(entry));
        return TRUE;
      },
      reinterpret_cast<LPARAM>(&ctx));
}

bool CaptureOverlay::IsLoupeActive() const {
  return hasCursor_ && stage_ != Stage::Editing && stage_ != Stage::Releasing &&
         (altHeld_ || loupeManual_);
}

bool CaptureOverlay::IsAutoSnapActive() const {
  return stage_ == Stage::Aiming && !toolsPopoverOpen_ &&
         (altHeld_ || request_.mode == CaptureMode::Window || request_.mode == CaptureMode::Scroll);
}

void CaptureOverlay::SetAltHeld(bool held) {
  if (held == altHeld_) return;
  altHeld_ = held;
  if (!window_) return;

  if (stage_ == Stage::Aiming) {
    if (IsAutoSnapActive()) {
      UpdateHover(ToScreenPoint(cursorClient_), true);
    } else {
      hover_ = {};
      snapChain_.clear();
      snapDepth_ = 0;
      lastActiveDirty_ = {};
    }
    prevLoupeRect_ = ComputeLoupeRect();
    InvalidateRect(window_, nullptr, FALSE);
  } else if (stage_ == Stage::Dragging) {
    const RECT oldLoupe = prevLoupeRect_;
    prevLoupeRect_ = ComputeLoupeRect();
    if (!IsRectEmpty(&oldLoupe)) InvalidateClientRect(oldLoupe, 12);
    if (!IsRectEmpty(&prevLoupeRect_)) InvalidateClientRect(prevLoupeRect_, 12);
  }
}

RECT CaptureOverlay::ToClientRect(const RECT& screen) const {
  return RECT{screen.left - desktop_.bounds.left, screen.top - desktop_.bounds.top,
              screen.right - desktop_.bounds.left, screen.bottom - desktop_.bounds.top};
}

POINT CaptureOverlay::ToScreenPoint(POINT client) const {
  return POINT{client.x + desktop_.bounds.left, client.y + desktop_.bounds.top};
}

POINT CaptureOverlay::ScreenToImagePoint(POINT screen) const {
  return POINT{screen.x - selection_.left, screen.y - selection_.top};
}

void CaptureOverlay::InvalidateClientRect(const RECT& r, int inflatePx) {
  if (!window_ || IsRectEmpty(&r)) return;
  RECT dirty = r;
  const int pad = static_cast<int>(std::ceil(inflatePx * uiScale_));
  InflateRect(&dirty, pad, pad);
  RECT bounds{0, 0, RectWidth(desktop_.bounds), RectHeight(desktop_.bounds)};
  RECT clipped{};
  if (IntersectRect(&clipped, &dirty, &bounds)) {
    InvalidateRect(window_, &clipped, FALSE);
  }
}

void CaptureOverlay::InvalidateCrosshair(POINT oldPt, POINT newPt) {
  const int fullW = RectWidth(desktop_.bounds);
  const int fullH = RectHeight(desktop_.bounds);
  InvalidateClientRect(RECT{0, oldPt.y - 2, fullW, oldPt.y + 3}, 1);
  InvalidateClientRect(RECT{oldPt.x - 2, 0, oldPt.x + 3, fullH}, 1);
  InvalidateClientRect(RECT{0, newPt.y - 2, fullW, newPt.y + 3}, 1);
  InvalidateClientRect(RECT{newPt.x - 2, 0, newPt.x + 3, fullH}, 1);
}

RECT CaptureOverlay::ComputeLoupeRect() const {
  if (!IsLoupeActive()) {
    return RECT{};
  }
  const int lw = static_cast<int>(std::lround(kLoupeW * uiScale_));
  const int lh = static_cast<int>(std::lround(kLoupeH * uiScale_));
  const int off = static_cast<int>(std::lround(18.0f * uiScale_));

  const POINT screenPt = ToScreenPoint(cursorClient_);
  HMONITOR mon = MonitorFromPoint(screenPt, MONITOR_DEFAULTTONEAREST);
  MONITORINFO mi{sizeof(mi)};
  GetMonitorInfoW(mon, &mi);
  const RECT monClient = ToClientRect(mi.rcMonitor);

  int x = cursorClient_.x + off;
  int y = cursorClient_.y + off;
  if (x + lw > monClient.right - 8) x = cursorClient_.x - off - lw;
  if (y + lh > monClient.bottom - 8) y = cursorClient_.y - off - lh;
  x = std::clamp(x, static_cast<int>(monClient.left + 4),
                 std::max(static_cast<int>(monClient.left + 4), static_cast<int>(monClient.right - lw - 4)));
  y = std::clamp(y, static_cast<int>(monClient.top + 4),
                 std::max(static_cast<int>(monClient.top + 4), static_cast<int>(monClient.bottom - lh - 4)));
  return RECT{x, y, x + lw, y + lh};
}

RECT CaptureOverlay::ComputeRulerDirtyRect(const PixelEdgeMeasurement& m) const {
  if (!m.valid) return RECT{};
  const int pad = static_cast<int>(std::ceil(36.0f * uiScale_));
  return RECT{std::min(m.leftX, m.originX) - pad,
              std::min(m.topY, m.originY) - pad,
              std::max(m.rightX, m.originX) + pad,
              std::max(m.bottomY, m.originY) + pad};
}

RECT CaptureOverlay::ComputeDimensionBadgeRect(const RECT& activeClient, const RECT& activeScreen,
                                               const Theme& theme, std::wstring* outText) const {
  RECT displayRect = activeScreen;
  if (request_.mode == CaptureMode::Record && recordFormat_ == RecordFormat::Mp4) {
    displayRect = SnapRectForMp4(activeScreen);
  }
  wchar_t dims[96]{};
  if (stage_ == Stage::Aiming && snapChain_.size() > 1) {
    swprintf_s(dims, L"%d \u00D7 %d  \u00B7  %d/%zu",
               RectWidth(displayRect), RectHeight(displayRect),
               snapDepth_ + 1, snapChain_.size());
  } else if (theme.style == ThemeStyle::StudioMono) {
    swprintf_s(dims, L"%d \u00D7 %d  \u00B7  %d,%d",
               RectWidth(displayRect), RectHeight(displayRect),
               displayRect.left, displayRect.top);
  } else {
    swprintf_s(dims, L"%d \u00D7 %d", RectWidth(displayRect), RectHeight(displayRect));
  }
  if (outText) *outText = dims;

  const size_t chars = std::wcslen(dims);
  const float badgeW = std::max(88.0f, static_cast<float>(chars) * 7.4f + 24.0f) * uiScale_;
  const float badgeH = 24.0f * uiScale_;

  const POINT anchorScreen{activeScreen.left, activeScreen.top};
  HMONITOR mon = MonitorFromPoint(anchorScreen, MONITOR_DEFAULTTONEAREST);
  MONITORINFO mi{sizeof(mi)};
  GetMonitorInfoW(mon, &mi);
  const RECT monClient = ToClientRect(mi.rcMonitor);

  const int bw = static_cast<int>(std::ceil(badgeW));
  const int bh = static_cast<int>(std::ceil(badgeH));
  const int gap = static_cast<int>(std::ceil(8.0f * uiScale_));
  int bx = std::clamp(static_cast<int>(activeClient.left),
                      static_cast<int>(monClient.left + 4),
                      std::max(static_cast<int>(monClient.left + 4),
                               static_cast<int>(monClient.right - bw - 4)));
  int by = (activeClient.top - bh - gap >= monClient.top + 4)
      ? (activeClient.top - bh - gap)
      : (activeClient.top + gap);
  by = std::clamp(by, static_cast<int>(monClient.top + 4),
                  std::max(static_cast<int>(monClient.top + 4),
                           static_cast<int>(monClient.bottom - bh - 4)));
  return RECT{bx, by, bx + bw, by + bh};
}

RECT CaptureOverlay::ComputeSelectionDirtyRect(const RECT& screenRect) const {
  if (!IsUsefulRect(screenRect)) return RECT{};
  const RECT c = ToClientRect(screenRect);
  const int pad = static_cast<int>(std::ceil(24.0f * uiScale_));
  RECT dirty{c.left - pad, c.top - pad, c.right + pad, c.bottom + pad};
  RECT badge = ComputeDimensionBadgeRect(c, screenRect, CurrentTheme());
  const int bPad = static_cast<int>(std::ceil(8.0f * uiScale_));
  InflateRect(&badge, bPad, bPad);
  RECT combined{};
  UnionRect(&combined, &dirty, &badge);
  return combined;
}

void CaptureOverlay::InvalidateActiveTransition(const RECT& nextScreenRect) {
  const RECT nextDirty = ComputeSelectionDirtyRect(nextScreenRect);
  if (!IsRectEmpty(&lastActiveDirty_)) {
    InvalidateClientRect(lastActiveDirty_, 4);
  }
  if (!IsRectEmpty(&nextDirty)) {
    InvalidateClientRect(nextDirty, 4);
  }
  lastActiveDirty_ = nextDirty;
}

void CaptureOverlay::BuildModeBar() {
  POINT cursor{};
  GetCursorPos(&cursor);
  HMONITOR mon = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
  MONITORINFO monitor{sizeof(monitor)};
  GetMonitorInfoW(mon, &monitor);
  activeMonitorClient_ = ToClientRect(monitor.rcWork);
  uiScale_ = static_cast<float>(EffectiveMonitorDpi(mon)) / 96.0f;
  uiScale_ = std::min(uiScale_, static_cast<float>(RectWidth(monitor.rcWork) - 24) / kBarWidth);

  const auto px = [this](float v) { return static_cast<int>(std::lround(v * uiScale_)); };
  const int width = px(kBarWidth), height = px(kBarHeight);
  const int monitorCenter = (monitor.rcMonitor.left + monitor.rcMonitor.right) / 2;
  const int x = monitorCenter - desktop_.bounds.left - width / 2;
  const int y = monitor.rcWork.top - desktop_.bounds.top + px(14.0f);
  modeBar_ = RECT{x, y, x + width, y + height};

  // 8 mode buttons: x = 76..482 (each 49px wide, 2px gap -> step 51px)
  modeButtons_.clear();
  for (int i = 0; i < static_cast<int>(std::size(kModeDefs)); ++i) {
    const float bx = 76.0f + i * 50.5f;
    modeButtons_.push_back(RECT{x + px(bx), y + px(6.0f), x + px(bx + 48.5f), y + px(46.0f)});
  }

  moreButton_ = RECT{x + px(484.0f), y + px(8.0f), x + px(514.0f), y + px(44.0f)};
  editToggle_ = RECT{x + px(524.0f), y + px(7.0f), x + px(592.0f), y + px(45.0f)};
  copyToggle_ = RECT{x + px(596.0f), y + px(7.0f), x + px(666.0f), y + px(45.0f)};

  // Record format quick pill (shown beneath Mode Bar when mode == Record)
  const int recW = px(208.0f), recH = px(30.0f);
  const int rx = x + (width - recW) / 2;
  const int ry = y + height + px(8.0f);
  recordPill_ = RECT{rx, ry, rx + recW, ry + recH};
  recordGifBtn_ = RECT{rx + px(6.0f), ry + px(4.0f), rx + px(62.0f), ry + recH - px(4.0f)};
  recordMp4Btn_ = RECT{rx + px(66.0f), ry + px(4.0f), rx + px(124.0f), ry + recH - px(4.0f)};
  recordFpsBtn_ = RECT{rx + px(132.0f), ry + px(4.0f), rx + recW - px(6.0f), ry + recH - px(4.0f)};

  // Contextual bottom hint pill
  const int hintW = px(500.0f), hintH = px(24.0f);
  const int hx = x + (width - hintW) / 2;
  const int hy = y + height + px(request_.mode == CaptureMode::Record ? 44.0f : 8.0f);
  hintPill_ = RECT{hx, hy, hx + hintW, hy + hintH};

  BuildToolsPopover();
}

void CaptureOverlay::BuildToolsPopover() {
  const auto px = [this](float v) { return static_cast<int>(std::lround(v * uiScale_)); };
  const int pw = px(216.0f);
  const int rowH = px(30.0f);
  const int swatchAreaH = colorHistory_.Empty() ? px(26.0f) : px(54.0f);
  const int ph = px(12.0f) + rowH * 7 + px(12.0f) + swatchAreaH;
  int x = moreButton_.left - pw / 2 + RectWidth(moreButton_) / 2;
  x = std::clamp(x, static_cast<int>(activeMonitorClient_.left + 8),
                 std::max(static_cast<int>(activeMonitorClient_.left + 8),
                          static_cast<int>(activeMonitorClient_.right - pw - 8)));
  const int y = modeBar_.bottom + px(6.0f);
  toolsPopover_ = RECT{x, y, x + pw, y + ph};

  popoverItemRects_.clear();
  int cy = y + px(6.0f);
  for (int i = 0; i < 7; ++i) {
    if (i == 2 || i == 6) cy += px(6.0f);
    popoverItemRects_.push_back(RECT{x + px(6.0f), cy, x + pw - px(6.0f), cy + rowH});
    cy += rowH;
  }

  popoverSwatchRects_.clear();
  const int sy = cy + px(22.0f);
  const int swSize = px(18.0f);
  const int swGap = px(5.0f);
  const int perRow = 8;
  for (size_t i = 0; i < colorHistory_.Size(); ++i) {
    const int col = static_cast<int>(i % perRow);
    const int row = static_cast<int>(i / perRow);
    const int sx = x + px(12.0f) + col * (swSize + swGap);
    const int syRow = sy + row * (swSize + swGap);
    popoverSwatchRects_.push_back(RECT{sx, syRow, sx + swSize, syRow + swSize});
  }
}

void CaptureOverlay::BuildEditDock() {
  const auto px = [this](float v) { return static_cast<int>(std::lround(v * uiScale_)); };
  dockItems_.clear();

  struct Spec { int id; UiIcon icon; bool action; bool primary; bool sep; int width; };
  const Spec specs[] = {
    {DockSelect,      UiIcon::Select,      false, false, false, 30},
    {DockPen,         UiIcon::Pen,         false, false, false, 30},
    {DockHighlighter, UiIcon::Highlighter, false, false, false, 30},
    {DockArrow,       UiIcon::Arrow,       false, false, false, 30},
    {DockLine,        UiIcon::Line,        false, false, false, 30},
    {DockShape,       UiIcon::ShapeRect,   false, false, false, 30},
    {DockText,        UiIcon::Text,        false, false, false, 30},
    {DockStep,        UiIcon::StepBadge,   false, false, false, 30},
    {DockPrivacy,     UiIcon::Mosaic,      false, false, false, 30},
    {DockEraser,      UiIcon::Eraser,      false, false, false, 30},
    {DockUndo,        UiIcon::Undo,        true,  false, true,  28},
    {DockRedo,        UiIcon::Redo,        true,  false, false, 28},
    {DockBeautify,    UiIcon::Beautify,    true,  false, true,  30},
    {DockOcr,         UiIcon::Ocr,         true,  false, false, 30},
    {DockPin,         UiIcon::Pin,         true,  false, false, 30},
    {DockSave,        UiIcon::Save,        true,  false, false, 30},
    {DockCopy,        UiIcon::Copy,        true,  true,  true,  64},
  };

  const int gripW = px(16.0f);
  int totalW = gripW + px(12.0f);
  for (const auto& sp : specs) {
    if (sp.sep) totalW += px(9.0f);
    totalW += px(static_cast<float>(sp.width)) + px(2.0f);
  }
  const int dockH = px(kDockH);
  const RECT selClient = ToClientRect(selection_);

  int dx = selClient.right - totalW;
  int dy = selClient.bottom + px(10.0f);
  if (dockCustomPos_) {
    dx = dockOffset_.x;
    dy = dockOffset_.y;
  } else {
    const POINT center{(selection_.left + selection_.right) / 2,
                       (selection_.top + selection_.bottom) / 2};
    HMONITOR mon = MonitorFromPoint(center, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(mon, &mi);
    const RECT monWork = ToClientRect(mi.rcWork);
    if (dy + dockH + px(kPropPillH + 14.0f) > monWork.bottom) {
      dy = selClient.top - dockH - px(10.0f);
      if (dy < monWork.top + px(68.0f)) {
        dy = selClient.bottom - dockH - px(10.0f);
      }
    }
    dx = std::clamp(dx, static_cast<int>(monWork.left + 8),
                    std::max(static_cast<int>(monWork.left + 8),
                             static_cast<int>(monWork.right - totalW - 8)));
    dy = std::clamp(dy, static_cast<int>(monWork.top + 8),
                    std::max(static_cast<int>(monWork.top + 8),
                             static_cast<int>(monWork.bottom - dockH - 8)));
  }

  dockRect_ = RECT{dx, dy, dx + totalW, dy + dockH};
  dockGripRect_ = RECT{dx + px(4.0f), dy + px(6.0f), dx + gripW, dy + dockH - px(6.0f)};

  int cx = dx + gripW + px(4.0f);
  for (const auto& sp : specs) {
    if (sp.sep) cx += px(9.0f);
    const int bw = px(static_cast<float>(sp.width));
    DockItem item;
    item.id = sp.id;
    item.icon = sp.icon;
    item.isAction = sp.action;
    item.isPrimary = sp.primary;
    item.separatorBefore = sp.sep;
    item.rect = RECT{cx, dy + px(5.0f), cx + bw, dy + dockH - px(5.0f)};
    dockItems_.push_back(item);
    cx += bw + px(2.0f);
  }

  BuildPropertyPill();
}

void CaptureOverlay::BuildPropertyPill() {
  propControls_.clear();
  propPillRect_ = {};
  if (stage_ != Stage::Editing || activeTool_ == ToolKind::Select || activeTool_ == ToolKind::Eraser) {
    return;
  }

  const auto px = [this](float v) { return static_cast<int>(std::lround(v * uiScale_)); };
  const int pillH = px(kPropPillH);
  int cx = px(10.0f);

  // 9 Swatches + Eyedropper (shown for all drawing tools except pure privacy filters)
  if (!IsPrivacyTool(activeTool_)) {
    for (int i = 0; i < 9; ++i) {
      PropControl pc;
      pc.id = PropSwatchBase + i;
      pc.isSwatch = true;
      pc.swatch = kSwatches[i];
      pc.active = (style_.color == kSwatches[i]);
      pc.rect = RECT{cx, px(8.0f), cx + px(20.0f), px(28.0f)};
      propControls_.push_back(pc);
      cx += px(22.0f);
    }
    PropControl eye;
    eye.id = PropEyedropper;
    eye.label = L"EYE";
    eye.active = eyedropperActive_;
    eye.rect = RECT{cx + px(2.0f), px(6.0f), cx + px(26.0f), px(30.0f)};
    propControls_.push_back(eye);
    cx += px(34.0f);
  }

  // Tool-specific controls
  if (activeTool_ == ToolKind::Pen || activeTool_ == ToolKind::Highlighter ||
      IsArrowTool(activeTool_) || activeTool_ == ToolKind::Line || IsShapeTool(activeTool_)) {
    for (int i = 0; i < 4; ++i) {
      PropControl dot;
      dot.id = PropStrokeBase + i;
      dot.strokeDotSize = static_cast<int>(kStrokeWidths[i]);
      dot.active = (std::abs(style_.strokeWidth - kStrokeWidths[i]) < 0.6f);
      dot.rect = RECT{cx, px(6.0f), cx + px(24.0f), px(30.0f)};
      propControls_.push_back(dot);
      cx += px(26.0f);
    }
    cx += px(6.0f);
  }

  auto addChip = [&](int id, std::wstring_view label, int logicalW, bool active) {
    PropControl chip;
    chip.id = id;
    chip.label = std::wstring(label);
    chip.active = active;
    chip.rect = RECT{cx, px(6.0f), cx + px(static_cast<float>(logicalW)), px(30.0f)};
    propControls_.push_back(std::move(chip));
    cx += px(static_cast<float>(logicalW) + 4.0f);
  };

  if (IsArrowTool(activeTool_)) {
    addChip(PropArrowSingle, TrDual(L"1-Way", L"单向"), 44, activeTool_ == ToolKind::Arrow);
    addChip(PropArrowDouble, TrDual(L"2-Way", L"双向"), 44, activeTool_ == ToolKind::DoubleArrow);
  } else if (IsShapeTool(activeTool_)) {
    addChip(PropShapeRect, TrDual(L"Rect", L"矩形"), 40, activeTool_ == ToolKind::Rect);
    addChip(PropShapeRound, TrDual(L"Round", L"圆角"), 44, activeTool_ == ToolKind::RoundRect);
    addChip(PropShapeEllipse, TrDual(L"Oval", L"椭圆"), 40, activeTool_ == ToolKind::Ellipse);
    addChip(PropShapeFill, style_.filled ? TrDual(L"Fill", L"填充") : TrDual(L"Line", L"描边"), 42, style_.filled);
  } else if (IsTextTool(activeTool_)) {
    wchar_t szLbl[16]{};
    swprintf_s(szLbl, L"%dpx", static_cast<int>(std::lround(style_.fontSize)));
    addChip(PropTextSize, szLbl, 42, false);
    addChip(PropTextBold, L"B", 26, style_.bold);
    const wchar_t* bdLabel = style_.textBackdrop == TextBackdropStyle::None ? L"Plain"
        : (style_.textBackdrop == TextBackdropStyle::Halo ? L"Halo"
           : (style_.textBackdrop == TextBackdropStyle::Pill ? L"Pill" : L"Bubble"));
    addChip(PropTextBackdrop, bdLabel, 48, style_.textBackdrop != TextBackdropStyle::None);
  } else if (activeTool_ == ToolKind::StepBadge) {
    addChip(PropStepStyle, style_.stepStyle == StepSequenceStyle::Numeric ? L"1·2·3" : L"A·B·C", 46, true);
    addChip(PropStepReset, TrDual(L"Reset", L"重置"), 44, false);
  } else if (IsPrivacyTool(activeTool_)) {
    addChip(PropPrivMosaic, TrDual(L"Mosaic", L"马赛克"), 52, activeTool_ == ToolKind::Mosaic);
    addChip(PropPrivBlur, TrDual(L"Blur", L"模糊"), 42, activeTool_ == ToolKind::GaussianBlur);
    addChip(PropPrivRedact, TrDual(L"Redact", L"涂黑"), 50, activeTool_ == ToolKind::SolidRedact);
    addChip(PropPrivSpotlight, TrDual(L"Spot", L"聚光"), 44, activeTool_ == ToolKind::Spotlight);
    const wchar_t* strLbl = style_.privacyStrength <= 8 ? L"S" : (style_.privacyStrength <= 14 ? L"M" : L"L");
    addChip(PropPrivStrength, strLbl, 28, false);
    addChip(PropAutoRedactPii, std::wstring(Tr(StrId::ToolAutoRedactPii)), 104, false);
  }

  const int totalW = cx + px(8.0f);
  int pxLeft = dockRect_.left;
  int pxTop = dockRect_.bottom + px(6.0f);
  if (pxTop + pillH > activeMonitorClient_.bottom - 8) {
    pxTop = dockRect_.top - pillH - px(6.0f);
  }
  pxLeft = std::clamp(pxLeft, static_cast<int>(activeMonitorClient_.left + 8),
                      std::max(static_cast<int>(activeMonitorClient_.left + 8),
                               static_cast<int>(activeMonitorClient_.right - totalW - 8)));
  propPillRect_ = RECT{pxLeft, pxTop, pxLeft + totalW, pxTop + pillH};

  for (auto& pc : propControls_) {
    OffsetRect(&pc.rect, pxLeft, pxTop);
  }
}

int CaptureOverlay::HitModeButton(POINT client) const {
  for (int i = 0; i < static_cast<int>(modeButtons_.size()); ++i) {
    if (PtInRect(&modeButtons_[i], client)) return i;
  }
  return -1;
}

bool CaptureOverlay::HitMoreButton(POINT client) const { return PtInRect(&moreButton_, client) != FALSE; }
bool CaptureOverlay::HitEditToggle(POINT client) const { return PtInRect(&editToggle_, client) != FALSE; }
bool CaptureOverlay::HitCopyToggle(POINT client) const { return PtInRect(&copyToggle_, client) != FALSE; }
bool CaptureOverlay::HitModeBar(POINT client) const { return PtInRect(&modeBar_, client) != FALSE; }

int CaptureOverlay::HitRecordPill(POINT client) const {
  if (request_.mode != CaptureMode::Record || stage_ != Stage::Aiming) return 0;
  if (PtInRect(&recordGifBtn_, client)) return 1;
  if (PtInRect(&recordMp4Btn_, client)) return 2;
  if (PtInRect(&recordFpsBtn_, client)) return 3;
  return 0;
}

int CaptureOverlay::HitToolsPopover(POINT client) const {
  if (!toolsPopoverOpen_) return -1;
  for (int i = 0; i < static_cast<int>(popoverItemRects_.size()); ++i) {
    if (PtInRect(&popoverItemRects_[i], client)) return i;
  }
  return -1;
}

int CaptureOverlay::HitPopoverSwatch(POINT client) const {
  if (!toolsPopoverOpen_) return -1;
  for (int i = 0; i < static_cast<int>(popoverSwatchRects_.size()); ++i) {
    if (PtInRect(&popoverSwatchRects_[i], client)) return i;
  }
  return -1;
}

int CaptureOverlay::HitDockButton(POINT client) const {
  if (stage_ != Stage::Editing) return -1;
  for (int i = 0; i < static_cast<int>(dockItems_.size()); ++i) {
    if (PtInRect(&dockItems_[i].rect, client)) return i;
  }
  return -1;
}

bool CaptureOverlay::HitDockGrip(POINT client) const {
  return stage_ == Stage::Editing && PtInRect(&dockGripRect_, client) != FALSE;
}

int CaptureOverlay::HitPropControl(POINT client) const {
  if (stage_ != Stage::Editing || IsRectEmpty(&propPillRect_)) return -1;
  for (int i = 0; i < static_cast<int>(propControls_.size()); ++i) {
    if (PtInRect(&propControls_[i].rect, client)) return i;
  }
  return -1;
}

int CaptureOverlay::HitSelectionHandle(POINT client) const {
  if (stage_ != Stage::Editing || !IsUsefulRect(selection_)) return -1;
  const RECT r = ToClientRect(selection_);
  const int mx = (r.left + r.right) / 2;
  const int my = (r.top + r.bottom) / 2;
  const POINT pts[8] = {
    {r.left, r.top}, {mx, r.top}, {r.right, r.top}, {r.right, my},
    {r.right, r.bottom}, {mx, r.bottom}, {r.left, r.bottom}, {r.left, my}
  };
  const int tol = static_cast<int>(std::lround(9.0f * uiScale_));
  for (int i = 0; i < 8; ++i) {
    if (std::abs(client.x - pts[i].x) <= tol && std::abs(client.y - pts[i].y) <= tol) {
      return i;
    }
  }
  return -1;
}

void CaptureOverlay::ToggleTemporary() {
  request_.temporary = !request_.temporary;
  InvalidateClientRect(modeBar_, 4);
}

void CaptureOverlay::ToggleEditStage() {
  request_.editStage = !request_.editStage;
  InvalidateClientRect(modeBar_, 4);
  InvalidateClientRect(hintPill_, 4);
}

void CaptureOverlay::SelectMode(CaptureMode mode) {
  if (typingText_) CommitInlineText(false);
  request_.mode = mode;
  if (mode == CaptureMode::Freehand) request_.shape = CaptureShape::Freehand;
  else if (mode == CaptureMode::Ellipse) request_.shape = CaptureShape::Ellipse;
  else request_.shape = CaptureShape::Rectangle;

  stage_ = Stage::Aiming;
  toolsPopoverOpen_ = false;
  selection_ = {};
  hover_ = {};
  clickSnapRect_ = {};
  lastActiveDirty_ = {};
  lassoPoints_.clear();
  snapChain_.clear();
  snapDepth_ = 0;
  annotations_.Clear();
  hotModeButton_ = -1;
  BuildModeBar();

  if (mode == CaptureMode::Fullscreen) {
    selection_ = desktop_.bounds;
    if (request_.editStage) {
      EnterEditStage();
    } else {
      PostMessageW(window_, kFinishImmediateMsg, 0, 0);
    }
    return;
  }
  POINT cursor{};
  GetCursorPos(&cursor);
  if (IsAutoSnapActive()) UpdateHover(cursor, true);
  prevLoupeRect_ = ComputeLoupeRect();
  InvalidateRect(window_, nullptr, FALSE);
}

void CaptureOverlay::UpdateHover(POINT screen, bool force) {
  if (!IsAutoSnapActive()) {
    if (!IsRectEmpty(&hover_)) {
      hover_ = {};
      snapChain_.clear();
      snapDepth_ = 0;
      InvalidateActiveTransition(RECT{});
    }
    return;
  }
  if (!force && std::abs(screen.x - lastSnapCursor_.x) < 2 &&
      std::abs(screen.y - lastSnapCursor_.y) < 2) {
    return;
  }
  lastSnapCursor_ = screen;

  // Instant pure in-memory Z-order lookup (~5 microseconds, zero UIA/COM RPC stalls!).
  CachedWindow* matched = nullptr;
  for (auto& cw : cachedWindows_) {
    if (PtInRect(&cw.rect, screen)) {
      matched = &cw;
      break;
    }
  }

  std::vector<RECT> nextChain;
  if (matched) {
    if (request_.mode == CaptureMode::Scroll) {
      if (scrollCacheHwnd_ == matched->hwnd && IsUsefulRect(scrollCacheRect_) &&
          PtInRect(&scrollCacheRect_, screen)) {
        AppendUniqueRect(nextChain, scrollCacheRect_, desktop_.bounds);
      } else if (window_) {
        scrollProbePending_ = true;
        SetTimer(window_, kScrollProbeTimerId, 120, nullptr);
      }
    } else {
      if (!matched->childrenLoaded) {
        matched->childrenLoaded = true;
        LoadFastChildRects(matched->hwnd, matched->rect, desktop_.bounds, matched->children);
      }
      for (const RECT& childRc : matched->children) {
        if (PtInRect(&childRc, screen)) {
          AppendUniqueRect(nextChain, childRc, desktop_.bounds);
        }
      }
    }
    AppendUniqueRect(nextChain, matched->rect, desktop_.bounds);
  }

  const RECT prevHover = hover_;
  snapChain_ = std::move(nextChain);
  if (snapChain_.empty()) {
    snapDepth_ = 0;
    hover_ = {};
  } else {
    if (request_.mode == CaptureMode::Window) {
      snapDepth_ = static_cast<int>(snapChain_.size()) - 1;  // Top-level window first
    } else {
      snapDepth_ = std::clamp(snapDepth_, 0, static_cast<int>(snapChain_.size()) - 1);
    }
    hover_ = snapChain_[static_cast<size_t>(snapDepth_)];
  }

  if (std::memcmp(&prevHover, &hover_, sizeof(RECT)) != 0) {
    InvalidateActiveTransition(hover_);
  }
}

void CaptureOverlay::UpdateScrollHover() {
  scrollProbePending_ = false;
  if (stage_ != Stage::Aiming || request_.mode != CaptureMode::Scroll || toolsPopoverOpen_) return;
  const POINT screen = ToScreenPoint(cursorClient_);
  CachedWindow* matched = nullptr;
  for (auto& cw : cachedWindows_) {
    if (PtInRect(&cw.rect, screen)) {
      matched = &cw;
      break;
    }
  }
  if (!matched) return;
  if (auto scrollable = FindScrollableRegionAt(screen)) {
    RECT clipped{};
    if (IntersectRect(&clipped, &*scrollable, &desktop_.bounds) && IsUsefulRect(clipped)) {
      scrollCacheHwnd_ = matched->hwnd;
      scrollCacheRect_ = clipped;
      std::vector<RECT> nextChain;
      AppendUniqueRect(nextChain, clipped, desktop_.bounds);
      AppendUniqueRect(nextChain, matched->rect, desktop_.bounds);
      const RECT prevHover = hover_;
      snapChain_ = std::move(nextChain);
      snapDepth_ = 0;
      hover_ = snapChain_.empty() ? RECT{} : snapChain_.front();
      if (std::memcmp(&prevHover, &hover_, sizeof(RECT)) != 0) {
        InvalidateActiveTransition(hover_);
      }
    }
  }
}

void CaptureOverlay::StepSnapDepth(int delta) {
  if (!IsAutoSnapActive() || snapChain_.empty()) return;
  const int nextDepth = std::clamp(snapDepth_ + delta, 0,
                                   static_cast<int>(snapChain_.size()) - 1);
  if (nextDepth == snapDepth_) return;
  snapDepth_ = nextDepth;
  hover_ = snapChain_[static_cast<size_t>(snapDepth_)];
  InvalidateActiveTransition(hover_);
}

void CaptureOverlay::CopyLoupeColor() {
  RgbColor rgb{};
  if (!SamplePixel(desktop_.image, cursorClient_.x, cursorClient_.y, &rgb)) return;
  const std::wstring formatted = FormatColor(rgb.r, rgb.g, rgb.b, colorFormat_);
  CopyTextToClipboard(window_, formatted);
  const COLORREF cr = RGB(rgb.r, rgb.g, rgb.b);
  pickedColor_ = cr;
  pickedColorText_ = formatted;
  colorHistory_.Add(cr);
  BuildToolsPopover();
  if (hooks_.onColorPicked) hooks_.onColorPicked(cr, formatted);
  ShowInlineStatus(std::wstring(Tr(StrId::CopiedToast)) + L" " + formatted, 1100);
}

void CaptureOverlay::CycleColorFormat() {
  colorFormat_ = NextColorFormat(colorFormat_);
  InvalidateClientRect(ComputeLoupeRect(), 6);
}

void CaptureOverlay::ShowInlineStatus(std::wstring message, DWORD durationMs) {
  statusText_ = std::move(message);
  statusUntilMs_ = GetTickCount64() + durationMs;
  SetTimer(window_, kStatusTimerId, durationMs + 30, nullptr);
  InvalidateClientRect(ComputeLoupeRect(), 10);
  if (stage_ == Stage::Editing) InvalidateClientRect(dockRect_, 24);
}

void CaptureOverlay::RunAutoRedactPii() {
  if (stage_ != Stage::Editing) return;
  if (!hooks_.ocrProvider) {
    ShowInlineStatus(std::wstring(TrDual(L"OCR engine unavailable", L"未配置本地 OCR 引擎")), 1600);
    return;
  }
  const Image current = RenderFinalSelection();
  if (current.empty()) return;
  const OcrResult ocr = hooks_.ocrProvider(current);
  if (!ocr.ok || ocr.lines.empty()) {
    ShowInlineStatus(std::wstring(TrDual(L"No text detected", L"未检测到可脱敏文本")), 1600);
    return;
  }
  const ToolKind privTool = IsPrivacyTool(activeTool_) ? activeTool_ : ToolKind::Mosaic;
  const size_t count = annotations_.AutoRedactPii(ocr.lines, privTool, style_.privacyStrength);
  if (count > 0) {
    wchar_t msg[96]{};
    swprintf_s(msg, IsChinese() ? L"已自动打码 %zu 处敏感信息" : L"Redacted %zu PII items", count);
    ShowInlineStatus(msg, 1800);
    InvalidateClientRect(ComputeSelectionDirtyRect(selection_), 12);
    InvalidateClientRect(dockRect_, 6);
  } else {
    ShowInlineStatus(std::wstring(TrDual(L"No PII patterns found", L"未检测到敏感信息")), 1600);
  }
}

void CaptureOverlay::StartInternalDelay(int seconds) {
  if (!window_ || finishing_) return;
  finishing_ = true;
  KillTimer(window_, kReleaseTimerId);
  KillTimer(window_, kStatusTimerId);
  KillTimer(window_, kCaretTimerId);
  KillTimer(window_, kScrollProbeTimerId);
  if (activeWindow_ == window_) activeWindow_ = nullptr;
  ReleaseMouseCapture();
  ShowWindow(window_, SW_HIDE);

  HINSTANCE inst = instance_;
  CaptureRequest req = request_;
  req.delaySeconds = seconds;
  auto cb = std::move(callback_);
  auto hk = std::move(hooks_);
  desktop_.image = {};
  if (background_) { DeleteObject(background_); background_ = nullptr; }
  if (dimmedBackground_) { DeleteObject(dimmedBackground_); dimmedBackground_ = nullptr; }
  if (backBuffer_) { DeleteObject(backBuffer_); backBuffer_ = nullptr; }
  DestroyWindow(window_);

  CaptureOverlay::Start(inst, req, std::nullopt, std::move(cb), std::move(hk));
}

void CaptureOverlay::EnterEditStage() {
  if (request_.mode == CaptureMode::Record && recordFormat_ == RecordFormat::Mp4) {
    selection_ = SnapRectForMp4(selection_);
  }
  stage_ = Stage::Editing;
  toolsPopoverOpen_ = false;
  rulerEnabled_ = false;
  activeTool_ = ToolKind::Select;
  annotations_.Clear();
  dockCustomPos_ = false;
  RefreshEditBase();
  BuildEditDock();
  lastActiveDirty_ = ComputeSelectionDirtyRect(selection_);
  InvalidateRect(window_, nullptr, FALSE);
}

void CaptureOverlay::RefreshEditBase() {
  editBaseImage_ = RenderRawSelection();
}

FinishAction CaptureOverlay::CurrentAction() const {
  switch (request_.mode) {
    case CaptureMode::Scroll:    return FinishAction::Scroll;
    case CaptureMode::Pin:       return FinishAction::Pin;
    case CaptureMode::Translate: return FinishAction::Translate;
    case CaptureMode::Ocr:       return FinishAction::Ocr;
    case CaptureMode::Record:    return FinishAction::Record;
    default:                     return FinishAction::Commit;
  }
}

Image CaptureOverlay::RenderRawSelection() const {
  if (request_.shape == CaptureShape::Freehand && lassoPoints_.size() >= 3) {
    const RECT bbox = PolygonBoundingBox(lassoPoints_);
    RECT clipped{};
    if (!IntersectRect(&clipped, &bbox, &desktop_.bounds) || !IsUsefulRect(clipped)) return {};
    Image crop = CropImage(desktop_, clipped);
    if (crop.empty()) return {};
    std::vector<POINT> localPoly;
    localPoly.reserve(lassoPoints_.size());
    for (const POINT& pt : lassoPoints_) {
      localPoly.push_back(POINT{pt.x - clipped.left, pt.y - clipped.top});
    }
    return ApplyPolygonMask(crop, localPoly);
  }
  Image crop = CropImage(desktop_, selection_);
  if (crop.empty()) return {};
  if (request_.shape == CaptureShape::Ellipse) {
    return ApplyEllipseMask(crop);
  }
  return crop;
}

Image CaptureOverlay::RenderFinalSelection() const {
  Image base = (stage_ == Stage::Editing && !editBaseImage_.empty())
      ? editBaseImage_
      : RenderRawSelection();
  if (base.empty()) return {};
  if (!annotations_.Empty()) {
    return annotations_.Flatten(base);
  }
  return base;
}

void CaptureOverlay::BeginReleaseAnimation(FinishAction action) {
  pendingAction_ = action;
  pendingImage_ = RenderFinalSelection();
  if (pendingImage_.empty()) {
    Finish(FinishAction::Cancel);
    return;
  }
  if (ReducedMotion() || action == FinishAction::Scroll || action == FinishAction::Record) {
    Finish(action);
    return;
  }
  stage_ = Stage::Releasing;
  releaseStartMs_ = GetTickCount64();
  SetTimer(window_, kReleaseTimerId, 16, nullptr);
  InvalidateRect(window_, nullptr, FALSE);
}

void CaptureOverlay::Finish(FinishAction action) {
  if (!window_ || finishing_) return;
  if (typingText_) CommitInlineText(action != FinishAction::Cancel);
  finishing_ = true;
  KillTimer(window_, kReleaseTimerId);
  KillTimer(window_, kStatusTimerId);
  KillTimer(window_, kCaretTimerId);
  KillTimer(window_, kScrollProbeTimerId);
  if (activeWindow_ == window_) activeWindow_ = nullptr;
  ReleaseMouseCapture();
  ShowWindow(window_, SW_HIDE);

  OverlayResult result;
  result.action = action;
  result.mode = request_.mode;
  result.shape = request_.shape;
  result.temporary = request_.temporary;
  result.hadAnnotations = !annotations_.Empty();
  result.pickedColor = pickedColor_;
  result.pickedColorText = pickedColorText_;
  result.recordFormat = recordFormat_;
  result.recordFps = recordFps_;

  if (request_.shape == CaptureShape::Freehand && lassoPoints_.size() >= 3) {
    RECT bbox = PolygonBoundingBox(lassoPoints_);
    RECT clipped{};
    if (IntersectRect(&clipped, &bbox, &desktop_.bounds)) selection_ = clipped;
  }
  if (action == FinishAction::Record && recordFormat_ == RecordFormat::Mp4 && IsUsefulRect(selection_)) {
    selection_ = SnapRectForMp4(selection_);
  }
  result.screenRect = selection_;

  if (action != FinishAction::Cancel) {
    result.image = pendingImage_.empty() ? RenderFinalSelection() : std::move(pendingImage_);
  }

  desktop_.image = {};
  editBaseImage_ = {};
  if (background_) { DeleteObject(background_); background_ = nullptr; }
  if (dimmedBackground_) { DeleteObject(dimmedBackground_); dimmedBackground_ = nullptr; }
  if (backBuffer_) { DeleteObject(backBuffer_); backBuffer_ = nullptr; }

  auto callback = std::move(callback_);
  const HWND wnd = window_;
  DestroyWindow(wnd);
  if (callback) callback(std::move(result));
}

void CaptureOverlay::ReleaseMouseCapture() {
  if (window_ && GetCapture() == window_) {
    releasingCapture_ = true;
    ReleaseCapture();
    releasingCapture_ = false;
  }
}

void CaptureOverlay::CommitInlineText(bool keep) {
  if (!typingText_) return;
  typingText_ = false;
  KillTimer(window_, kCaretTimerId);
  if (!keep || typingBuffer_.empty()) {
    if (typingAnnoId_ != 0) annotations_.Remove(typingAnnoId_);
  } else if (typingAnnoId_ != 0) {
    annotations_.SetText(typingAnnoId_, typingBuffer_);
  }
  typingAnnoId_ = 0;
  typingBuffer_.clear();
  InvalidateClientRect(ComputeSelectionDirtyRect(selection_), 12);
}

void CaptureOverlay::Paint() {
  PAINTSTRUCT paint{};
  HDC windowDc = BeginPaint(window_, &paint);
  const int fullW = RectWidth(desktop_.bounds);
  const int fullH = RectHeight(desktop_.bounds);
  RECT clip = paint.rcPaint;
  if (IsRectEmpty(&clip)) clip = RECT{0, 0, fullW, fullH};
  const int clipW = std::max(1, RectWidth(clip)), clipH = std::max(1, RectHeight(clip));

  const bool isSelectionLive = (stage_ == Stage::Dragging || stage_ == Stage::Editing ||
                                stage_ == Stage::Releasing);
  const RECT activeScreen = isSelectionLive ? selection_ : hover_;
  const bool hasActiveRect = IsUsefulRect(activeScreen);
  const RECT active = hasActiveRect ? ToClientRect(activeScreen) : RECT{};

  HDC bufferDc = CreateCompatibleDC(windowDc);
  HGDIOBJ oldBuffer = SelectObject(bufferDc, backBuffer_);
  HDC source = CreateCompatibleDC(bufferDc);

  // 1. Ultra-fast pre-dimmed desktop BitBlt (zero full-screen software alpha blending!)
  HGDIOBJ old = SelectObject(source, dimmedBackground_);
  BitBlt(bufferDc, clip.left, clip.top, clipW, clipH, source, clip.left, clip.top, SRCCOPY);

  // Restore clean bright pixels inside active rectangular selection / hover via direct BitBlt.
  const bool isRectCutout = hasActiveRect &&
      !(isSelectionLive && (request_.shape == CaptureShape::Freehand ||
                            request_.shape == CaptureShape::Ellipse));
  if (isRectCutout) {
    RECT bright{};
    if (IntersectRect(&bright, &active, &clip)) {
      SelectObject(source, background_);
      BitBlt(bufferDc, bright.left, bright.top, RectWidth(bright), RectHeight(bright),
             source, bright.left, bright.top, SRCCOPY);
    }
  }
  SelectObject(source, old);
  DeleteDC(source);

  {
    const auto& theme = CurrentTheme();
    Gdiplus::Graphics g(bufferDc);
    g.SetClip(Gdiplus::Rect(clip.left, clip.top, clipW, clipH));
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);

    // Non-rectangular cutouts (Freehand Lasso / Ellipse): reveal bright pixels inside path.
    if (isSelectionLive && request_.shape == CaptureShape::Freehand && lassoPoints_.size() >= 3) {
      Gdiplus::GraphicsPath polyPath;
      std::vector<Gdiplus::PointF> pts;
      pts.reserve(lassoPoints_.size());
      for (const POINT& p : lassoPoints_) {
        pts.emplace_back(static_cast<float>(p.x - desktop_.bounds.left),
                         static_cast<float>(p.y - desktop_.bounds.top));
      }
      polyPath.AddPolygon(pts.data(), static_cast<INT>(pts.size()));
      const auto saveCut = g.Save();
      g.SetClip(&polyPath, Gdiplus::CombineModeIntersect);
      Gdiplus::Bitmap brightBmp(desktop_.image.width, desktop_.image.height,
                                desktop_.image.stride(), PixelFormat32bppARGB,
                                const_cast<uint8_t*>(desktop_.image.pixels.data()));
      g.DrawImage(&brightBmp, clip.left, clip.top, clip.left, clip.top, clipW, clipH, Gdiplus::UnitPixel);
      g.Restore(saveCut);
    } else if (isSelectionLive && request_.shape == CaptureShape::Ellipse && hasActiveRect) {
      Gdiplus::GraphicsPath ellPath;
      ellPath.AddEllipse(static_cast<float>(active.left), static_cast<float>(active.top),
                         static_cast<float>(RectWidth(active)), static_cast<float>(RectHeight(active)));
      const auto saveCut = g.Save();
      g.SetClip(&ellPath, Gdiplus::CombineModeIntersect);
      Gdiplus::Bitmap brightBmp(desktop_.image.width, desktop_.image.height,
                                desktop_.image.stride(), PixelFormat32bppARGB,
                                const_cast<uint8_t*>(desktop_.image.pixels.data()));
      g.DrawImage(&brightBmp, clip.left, clip.top, clip.left, clip.top, clipW, clipH, Gdiplus::UnitPixel);
      g.Restore(saveCut);
    }

    // 2. CyberHud full-screen crosshair guides while aiming
    if (theme.style == ThemeStyle::CyberHud && stage_ == Stage::Aiming && hasCursor_) {
      Gdiplus::Pen guide(WithAlpha(theme.accentPrimary, 46), 1.0f);
      g.DrawLine(&guide, 0, cursorClient_.y, fullW, cursorClient_.y);
      g.DrawLine(&guide, cursorClient_.x, 0, cursorClient_.x, fullH);
    }

    // 3. Edit Stage non-destructive vector annotations rendered live over selection!
    if (stage_ == Stage::Editing && dragSelHandle_ < 0 && hasActiveRect &&
        !editBaseImage_.empty() && !annotations_.Empty()) {
      const Gdiplus::RectF destF(static_cast<float>(active.left), static_cast<float>(active.top),
                                 static_cast<float>(RectWidth(active)), static_cast<float>(RectHeight(active)));
      annotations_.Render(g, editBaseImage_, destF, activeTool_ == ToolKind::Select);
    }

    // 4. Freehand lasso live contour
    if (request_.shape == CaptureShape::Freehand && lassoPoints_.size() >= 2 && isSelectionLive) {
      std::vector<Gdiplus::PointF> pts;
      pts.reserve(lassoPoints_.size());
      for (const POINT& p : lassoPoints_) {
        pts.emplace_back(static_cast<float>(p.x - desktop_.bounds.left),
                         static_cast<float>(p.y - desktop_.bounds.top));
      }
      Gdiplus::Pen glow(theme.selectionGlow, 4.0f * uiScale_);
      Gdiplus::Pen pen(theme.selectionBorder, 1.8f * uiScale_);
      if (stage_ == Stage::Dragging) {
        g.DrawLines(&glow, pts.data(), static_cast<INT>(pts.size()));
        g.DrawLines(&pen, pts.data(), static_cast<INT>(pts.size()));
      } else {
        g.DrawPolygon(&glow, pts.data(), static_cast<INT>(pts.size()));
        g.DrawPolygon(&pen, pts.data(), static_cast<INT>(pts.size()));
      }
    }

    // 5. Active Selection / Hover frame, handles, dimension pill & release animation
    if (hasActiveRect && (request_.shape != CaptureShape::Freehand || stage_ == Stage::Aiming)) {
      const Gdiplus::RectF activeF(static_cast<float>(active.left), static_cast<float>(active.top),
                                   static_cast<float>(RectWidth(active) - 1),
                                   static_cast<float>(RectHeight(active) - 1));

      if (theme.style == ThemeStyle::StudioMono && stage_ == Stage::Dragging &&
          request_.shape == CaptureShape::Rectangle &&
          RectWidth(active) > 36 && RectHeight(active) > 36) {
        Gdiplus::Pen darkThirds(Gdiplus::Color(36, 0, 0, 0), 1.0f);
        Gdiplus::Pen lightThirds(Gdiplus::Color(60, 255, 255, 255), 1.0f);
        const float w3 = activeF.Width / 3.0f, h3 = activeF.Height / 3.0f;
        g.DrawLine(&darkThirds, activeF.X + w3 + 1.0f, activeF.Y, activeF.X + w3 + 1.0f, activeF.GetBottom());
        g.DrawLine(&darkThirds, activeF.X + w3 * 2.0f + 1.0f, activeF.Y, activeF.X + w3 * 2.0f + 1.0f, activeF.GetBottom());
        g.DrawLine(&darkThirds, activeF.X, activeF.Y + h3 + 1.0f, activeF.GetRight(), activeF.Y + h3 + 1.0f);
        g.DrawLine(&darkThirds, activeF.X, activeF.Y + h3 * 2.0f + 1.0f, activeF.GetRight(), activeF.Y + h3 * 2.0f + 1.0f);
        g.DrawLine(&lightThirds, activeF.X + w3, activeF.Y, activeF.X + w3, activeF.GetBottom());
        g.DrawLine(&lightThirds, activeF.X + w3 * 2.0f, activeF.Y, activeF.X + w3 * 2.0f, activeF.GetBottom());
        g.DrawLine(&lightThirds, activeF.X, activeF.Y + h3, activeF.GetRight(), activeF.Y + h3);
        g.DrawLine(&lightThirds, activeF.X, activeF.Y + h3 * 2.0f, activeF.GetRight(), activeF.Y + h3 * 2.0f);
      }

      if (stage_ != Stage::Releasing) {
        if (request_.shape == CaptureShape::Ellipse && isSelectionLive) {
          Gdiplus::Pen glow(theme.selectionGlow, 4.0f * uiScale_);
          g.DrawEllipse(&glow, activeF);
          Gdiplus::Pen border(theme.selectionBorder, 1.8f);
          g.DrawEllipse(&border, activeF);
        } else {
          if (theme.style != ThemeStyle::StudioMono) {
            Gdiplus::Pen glow(theme.selectionGlow, 4.0f * uiScale_);
            g.DrawRectangle(&glow, active.left, active.top,
                            RectWidth(active) - 1, RectHeight(active) - 1);
          }
          Gdiplus::Pen border(theme.selectionBorder, 1.6f);
          g.DrawRectangle(&border, active.left, active.top,
                          RectWidth(active) - 1, RectHeight(active) - 1);
        }

        if (stage_ == Stage::Editing) {
          DrawHandleNodes(g, active, uiScale_, theme, true);
        } else if (theme.style == ThemeStyle::StudioMono) {
          DrawCornerBrackets(g, activeF, theme.selectionBorder,
                             13.0f * uiScale_, std::max(1.8f, 2.2f * uiScale_));
        } else if (theme.style == ThemeStyle::CyberHud) {
          DrawCornerBrackets(g, activeF, theme.selectionHandle,
                             12.0f * uiScale_, std::max(1.6f, 2.0f * uiScale_), 2.0f * uiScale_);
        } else if (stage_ == Stage::Dragging) {
          DrawHandleNodes(g, active, uiScale_, theme, false);
        }

        // Dimension pill (computed by the exact same helper used for dirty-rect invalidation!)
        if (stage_ == Stage::Dragging || stage_ == Stage::Editing || snapChain_.size() > 1) {
          std::wstring dims;
          const RECT badgeRc = ComputeDimensionBadgeRect(active, activeScreen, theme, &dims);
          const Gdiplus::RectF badge(static_cast<float>(badgeRc.left),
                                     static_cast<float>(badgeRc.top),
                                     static_cast<float>(RectWidth(badgeRc)),
                                     static_cast<float>(RectHeight(badgeRc)));
          auto badgePath = CreateThemePath(badge, theme.buttonRadius * uiScale_, theme.chamfered);
          Gdiplus::SolidBrush badgeFill(theme.bgGradientStart);
          g.FillPath(&badgeFill, badgePath.get());
          Gdiplus::Pen badgeBorder(theme.borderColor, 1.0f);
          g.DrawPath(&badgeBorder, badgePath.get());
          DrawTextPx(g, dims, badge, 11.0f * uiScale_, theme.textPrimary,
                     Gdiplus::FontStyleRegular, Gdiplus::StringAlignmentCenter, MonoFontFamily());
        }
      } else {
        const float duration = ReleaseDurationMs(theme.style);
        const float t = std::clamp(
            static_cast<float>(GetTickCount64() - releaseStartMs_) / duration, 0.0f, 1.0f);
        Gdiplus::Pen border(WithAlpha(theme.selectionBorder,
            static_cast<BYTE>(std::clamp(230.0f * (1.0f - t), 0.0f, 255.0f))), 1.5f);
        g.DrawRectangle(&border, active.left, active.top,
                        RectWidth(active) - 1, RectHeight(active) - 1);
        DrawReleaseEffect(g, active, t, uiScale_, theme);
      }
    }

    // 6. Shottr-style 4-Way Smart Pixel Ruler (M toggle when aiming)
    if (rulerEnabled_ && stage_ == Stage::Aiming && currentRuler_.valid) {
      const auto& m = currentRuler_;
      Gdiplus::Pen rayPen(theme.accentSecondary, std::max(1.2f, 1.5f * uiScale_));
      Gdiplus::Pen capPen(theme.accentPrimary, std::max(1.4f, 1.8f * uiScale_));
      const float cap = 5.0f * uiScale_;

      g.DrawLine(&rayPen, m.leftX, m.originY, m.rightX - 1, m.originY);
      g.DrawLine(&rayPen, m.originX, m.topY, m.originX, m.bottomY - 1);

      // End caps
      g.DrawLine(&capPen, static_cast<float>(m.leftX), m.originY - cap,
                 static_cast<float>(m.leftX), m.originY + cap);
      g.DrawLine(&capPen, static_cast<float>(m.rightX - 1), m.originY - cap,
                 static_cast<float>(m.rightX - 1), m.originY + cap);
      g.DrawLine(&capPen, m.originX - cap, static_cast<float>(m.topY),
                 m.originX + cap, static_cast<float>(m.topY));
      g.DrawLine(&capPen, m.originX - cap, static_cast<float>(m.bottomY - 1),
                 m.originX + cap, static_cast<float>(m.bottomY - 1));

      auto drawRulerPill = [&](float cx, float cy, const wchar_t* txt) {
        const float pw = 48.0f * uiScale_, ph = 18.0f * uiScale_;
        Gdiplus::RectF box(cx - pw * 0.5f, cy - ph * 0.5f, pw, ph);
        auto p = CreateThemePath(box, 5.0f * uiScale_, theme.chamfered);
        Gdiplus::SolidBrush bg(theme.bgGradientStart);
        g.FillPath(&bg, p.get());
        Gdiplus::Pen bd(theme.accentSecondary, 1.0f);
        g.DrawPath(&bd, p.get());
        DrawTextPx(g, txt, box, 10.0f * uiScale_, theme.textPrimary,
                   Gdiplus::FontStyleBold, Gdiplus::StringAlignmentCenter, MonoFontFamily());
      };

      wchar_t buf[32]{};
      swprintf_s(buf, L"%dpx", m.width);
      drawRulerPill((m.leftX + m.rightX) * 0.5f, m.originY - 14.0f * uiScale_, buf);
      swprintf_s(buf, L"%dpx", m.height);
      drawRulerPill(m.originX + 30.0f * uiScale_, (m.topY + m.bottomY) * 0.5f, buf);
    }

    // 7. 11x11 Precision Loupe & Color Picker (152 x 188 logical px)
    const RECT loupeRect = ComputeLoupeRect();
    if (!IsRectEmpty(&loupeRect)) {
      const auto saveLoupe = g.Save();
      g.TranslateTransform(static_cast<float>(loupeRect.left), static_cast<float>(loupeRect.top));
      g.ScaleTransform(uiScale_, uiScale_);

      Gdiplus::RectF box(0.0f, 0.0f, kLoupeW, kLoupeH);
      auto lPath = CreateThemePath(box, theme.panelRadius * 0.85f, theme.chamfered);
      Gdiplus::LinearGradientBrush lBg(Gdiplus::PointF(0, 0), Gdiplus::PointF(kLoupeW, kLoupeH),
                                       theme.bgGradientStart, theme.bgGradientEnd);
      g.FillPath(&lBg, lPath.get());
      Gdiplus::Pen lBorder(theme.borderColor, 1.0f);
      g.DrawPath(&lBorder, lPath.get());

      // 11x11 crisp pixel-aligned magnified grid (zero AA seams at 125%-200% DPI!)
      constexpr int kCells = 11;
      constexpr int kHalf = 5;
      constexpr float kCell = 12.0f;
      constexpr float kGridX = 10.0f;
      constexpr float kGridY = 10.0f;

      {
        const auto saveGrid = g.Save();
        g.SetSmoothingMode(Gdiplus::SmoothingModeNone);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        for (int dy = -kHalf; dy <= kHalf; ++dy) {
          for (int dx = -kHalf; dx <= kHalf; ++dx) {
            RgbColor pxCol{18, 20, 26};
            SamplePixel(desktop_.image, cursorClient_.x + dx, cursorClient_.y + dy, &pxCol);
            Gdiplus::SolidBrush cellBrush(Gdiplus::Color(255, pxCol.r, pxCol.g, pxCol.b));
            g.FillRectangle(&cellBrush,
                            kGridX + (dx + kHalf) * kCell,
                            kGridY + (dy + kHalf) * kCell,
                            kCell, kCell);
          }
        }
        Gdiplus::Pen gridPen(theme.loupeGridLine, 1.0f);
        for (int i = 0; i <= kCells; ++i) {
          const float pos = i * kCell;
          g.DrawLine(&gridPen, kGridX + pos, kGridY, kGridX + pos, kGridY + kCells * kCell);
          g.DrawLine(&gridPen, kGridX, kGridY + pos, kGridX + kCells * kCell, kGridY + pos);
        }
        g.Restore(saveGrid);
      }

      // Glowing accent center pixel reticle
      const float cx = kGridX + kHalf * kCell;
      const float cy = kGridY + kHalf * kCell;
      Gdiplus::Pen reticleOuter(Gdiplus::Color(220, 0, 0, 0), 2.4f);
      Gdiplus::Pen reticleInner(theme.accentPrimary, 1.5f);
      g.DrawRectangle(&reticleOuter, cx, cy, kCell, kCell);
      g.DrawRectangle(&reticleInner, cx, cy, kCell, kCell);

      // Footer color info + coordinates
      RgbColor centerRgb{};
      SamplePixel(desktop_.image, cursorClient_.x, cursorClient_.y, &centerRgb);
      Gdiplus::SolidBrush swatch(Gdiplus::Color(255, centerRgb.r, centerRgb.g, centerRgb.b));
      g.FillEllipse(&swatch, 10.0f, 149.0f, 14.0f, 14.0f);
      Gdiplus::Pen swRim(theme.borderStrong, 1.0f);
      g.DrawEllipse(&swRim, 10.0f, 149.0f, 14.0f, 14.0f);

      const bool showStatus = !statusText_.empty() && GetTickCount64() < statusUntilMs_;
      const std::wstring colorText = showStatus
          ? statusText_
          : FormatColor(centerRgb.r, centerRgb.g, centerRgb.b, colorFormat_);
      DrawTextPx(g, colorText, Gdiplus::RectF(28.0f, 146.0f, 114.0f, 19.0f),
                 10.0f, showStatus ? theme.semanticSuccess : theme.textPrimary,
                 Gdiplus::FontStyleBold, Gdiplus::StringAlignmentNear, MonoFontFamily());

      wchar_t meta[48]{};
      if (stage_ == Stage::Dragging && IsUsefulRect(selection_)) {
        swprintf_s(meta, L"%d×%d · %s", RectWidth(selection_), RectHeight(selection_),
                   ColorFormatLabel(colorFormat_).c_str());
      } else {
        const POINT sp = ToScreenPoint(cursorClient_);
        swprintf_s(meta, L"%d,%d · C/Tab", sp.x, sp.y);
      }
      DrawTextPx(g, meta, Gdiplus::RectF(10.0f, 167.0f, 132.0f, 16.0f),
                 9.0f, theme.textMuted, Gdiplus::FontStyleRegular,
                 Gdiplus::StringAlignmentNear, MonoFontFamily());

      g.Restore(saveLoupe);
    }

    // 8. Top Floating Mode Bar (auto-hides during Dragging so top of screen stays unobstructed!)
    if (stage_ != Stage::Releasing && stage_ != Stage::Dragging) {
      const auto saveBar = g.Save();
      g.TranslateTransform(static_cast<float>(modeBar_.left), static_cast<float>(modeBar_.top));
      g.ScaleTransform(uiScale_, uiScale_);

      // Shadow
      auto shadowPath = CreateThemePath(Gdiplus::RectF(-2.0f, 3.0f, kBarWidth + 4.0f, kBarHeight + 5.0f),
                                        theme.panelRadius + 1.0f, theme.chamfered);
      Gdiplus::SolidBrush shadow(Gdiplus::Color(theme.isLight ? 36 : 64, 0, 0, 0));
      g.FillPath(&shadow, shadowPath.get());

      // Main glass pill
      Gdiplus::RectF barRect(0.0f, 0.0f, kBarWidth, kBarHeight);
      auto barPath = CreateThemePath(barRect, theme.panelRadius, theme.chamfered);
      Gdiplus::LinearGradientBrush barBg(
          Gdiplus::PointF(0, 0), Gdiplus::PointF(kBarWidth, kBarHeight),
          theme.bgGradientStart, theme.bgGradientEnd);
      g.FillPath(&barBg, barPath.get());
      Gdiplus::Pen barBorder(theme.borderColor, 1.0f);
      g.DrawPath(&barBorder, barPath.get());
      const float shineInset = theme.chamfered ? theme.panelRadius + 4.0f : 18.0f;
      Gdiplus::Pen topShine(theme.topShineColor, 1.0f);
      g.DrawLine(&topShine, shineInset, 1.0f, kBarWidth - shineInset, 1.0f);

      // Left Brand Lockup (60px)
      DrawBrandMark(g, Gdiplus::RectF(10.0f, 14.0f, 24.0f, 24.0f), theme);
      DrawTextPx(g, kBrandShort, Gdiplus::RectF(37.0f, IsChinese() ? 9.0f : 14.0f, 32.0f, 18.0f),
                 12.5f, theme.textPrimary, Gdiplus::FontStyleBold, Gdiplus::StringAlignmentNear);
      if (IsChinese()) {
        DrawTextPx(g, kLegacyAppName, Gdiplus::RectF(37.0f, 27.0f, 34.0f, 13.0f),
                   8.5f, theme.textAccent, Gdiplus::FontStyleRegular, Gdiplus::StringAlignmentNear);
      }

      Gdiplus::Pen divPen(theme.borderSubtle, 1.0f);
      g.DrawLine(&divPen, 71.0f, 11.0f, 71.0f, 41.0f);

      // Center 8 Mode Buttons
      const int activeIdx = ModeButtonIndexFor(request_.mode);
      for (int i = 0; i < static_cast<int>(std::size(kModeDefs)); ++i) {
        const float bx = 76.0f + i * 50.5f;
        const Gdiplus::RectF btnRect(bx, 6.0f, 48.5f, 40.0f);
        const bool isActive = (i == activeIdx && request_.shape == CaptureShape::Rectangle);
        const bool isHot = (i == hotModeButton_);
        if (isActive || isHot) {
          auto bp = CreateThemePath(btnRect, theme.buttonRadius, theme.chamfered);
          if (isActive) {
            Gdiplus::LinearGradientBrush sel(
                Gdiplus::PointF(btnRect.X, btnRect.Y),
                Gdiplus::PointF(btnRect.GetRight(), btnRect.GetBottom()),
                theme.accentGradStart, theme.accentGradEnd);
            g.FillPath(&sel, bp.get());
            Gdiplus::Pen sb(theme.accentBorder, 1.0f);
            g.DrawPath(&sb, bp.get());
          } else {
            Gdiplus::SolidBrush hov(theme.surfaceHover);
            g.FillPath(&hov, bp.get());
          }
        }
        const Gdiplus::Color fg = isActive ? theme.textOnAccent : theme.textPrimary;
        const Gdiplus::Color sub = isActive ? theme.textOnAccent : theme.textSecondary;
        DrawUiIcon(g, kModeDefs[i].icon,
                   Gdiplus::RectF(bx + 17.5f, 10.5f, 13.5f, 13.5f), fg, 1.4f);
        DrawTextPx(g, Tr(kModeDefs[i].labelId),
                   Gdiplus::RectF(bx, 25.5f, 48.5f, 16.0f), 9.5f, sub);
        wchar_t dStr[2]{kModeDefs[i].digit, L'\0'};
        DrawTextPx(g, dStr, Gdiplus::RectF(bx + 36.0f, 7.5f, 10.0f, 10.0f),
                   7.5f, isActive ? theme.textOnAccent : theme.textMuted,
                   Gdiplus::FontStyleRegular, Gdiplus::StringAlignmentCenter, MonoFontFamily());
      }

      // Compact "..." Tools Popover Button
      Gdiplus::RectF moreF(484.0f, 8.0f, 30.0f, 36.0f);
      if (toolsPopoverOpen_ || hotMoreButton_ || request_.shape != CaptureShape::Rectangle || rulerEnabled_) {
        auto mp = CreateThemePath(moreF, theme.buttonRadius, theme.chamfered);
        Gdiplus::SolidBrush mb(toolsPopoverOpen_ ? theme.surfaceActive : theme.surfaceHover);
        g.FillPath(&mb, mp.get());
      }
      DrawUiIcon(g, UiIcon::More, Gdiplus::RectF(492.0f, 19.0f, 14.0f, 14.0f),
                 (toolsPopoverOpen_ || rulerEnabled_ || request_.shape != CaptureShape::Rectangle)
                     ? theme.textAccent : theme.textPrimary, 1.5f);

      g.DrawLine(&divPen, 519.0f, 11.0f, 519.0f, 41.0f);

      // Edit Stage Pill (E)
      Gdiplus::RectF editF(524.0f, 7.0f, 68.0f, 38.0f);
      auto ep = CreateThemePath(editF, theme.buttonRadius, theme.chamfered);
      if (request_.editStage) {
        Gdiplus::LinearGradientBrush ef(Gdiplus::PointF(editF.X, editF.Y),
                                        Gdiplus::PointF(editF.GetRight(), editF.GetBottom()),
                                        theme.accentGradStart, theme.accentGradEnd);
        g.FillPath(&ef, ep.get());
        Gdiplus::Pen eb(theme.accentBorder, 1.0f);
        g.DrawPath(&eb, ep.get());
      } else {
        Gdiplus::SolidBrush ef(hotEditToggle_ ? theme.surfaceHover : theme.surfaceCard);
        g.FillPath(&ef, ep.get());
        Gdiplus::Pen eb(theme.borderSubtle, 1.0f);
        g.DrawPath(&eb, ep.get());
      }
      const Gdiplus::Color editFg = request_.editStage ? theme.textOnAccent : theme.textPrimary;
      DrawUiIcon(g, request_.editStage ? UiIcon::EditStage : UiIcon::QuickBolt,
                 Gdiplus::RectF(531.0f, 12.0f, 12.0f, 12.0f), editFg, 1.4f);
      DrawTextPx(g, Tr(request_.editStage ? StrId::EditStage : StrId::QuickStage),
                 Gdiplus::RectF(544.0f, 9.0f, 45.0f, 18.0f), 10.0f, editFg,
                 Gdiplus::FontStyleBold, Gdiplus::StringAlignmentNear);
      DrawTextPx(g, L"E", Gdiplus::RectF(544.0f, 26.0f, 44.0f, 14.0f), 8.5f,
                 request_.editStage ? theme.textOnAccent : theme.textMuted,
                 Gdiplus::FontStyleRegular, Gdiplus::StringAlignmentNear, MonoFontFamily());

      // Save / Copy-Only Pill (Shift)
      Gdiplus::RectF copyF(596.0f, 7.0f, 70.0f, 38.0f);
      auto cp = CreateThemePath(copyF, theme.buttonRadius, theme.chamfered);
      Gdiplus::SolidBrush cf(request_.temporary
          ? theme.tempToggleFill
          : (hotCopyToggle_ ? theme.surfaceHover : theme.surfaceCard));
      g.FillPath(&cf, cp.get());
      Gdiplus::Pen cb(request_.temporary ? theme.tempToggleBorder : theme.borderSubtle, 1.0f);
      g.DrawPath(&cb, cp.get());
      Gdiplus::SolidBrush dot(request_.temporary ? theme.statusDotActive : theme.statusDotNormal);
      g.FillEllipse(&dot, 603.0f, 15.0f, 6.0f, 6.0f);
      DrawTextPx(g, request_.temporary
                    ? TrDual(L"Copy", L"仅复制")
                    : TrDual(L"Save", L"保存"),
                 Gdiplus::RectF(612.0f, 9.0f, 52.0f, 18.0f), 10.0f, theme.textPrimary,
                 Gdiplus::FontStyleBold, Gdiplus::StringAlignmentNear);
      DrawTextPx(g, L"Shift", Gdiplus::RectF(612.0f, 26.0f, 52.0f, 14.0f), 8.5f,
                 theme.textMuted, Gdiplus::FontStyleRegular,
                 Gdiplus::StringAlignmentNear, MonoFontFamily());

      g.Restore(saveBar);

      // 8b. Record Mode Format & FPS Quick Selector Pill
      if (request_.mode == CaptureMode::Record && stage_ == Stage::Aiming) {
        Gdiplus::RectF rpF(static_cast<float>(recordPill_.left), static_cast<float>(recordPill_.top),
                           static_cast<float>(RectWidth(recordPill_)), static_cast<float>(RectHeight(recordPill_)));
        auto rp = CreateThemePath(rpF, theme.buttonRadius * uiScale_, theme.chamfered);
        Gdiplus::SolidBrush rBg(theme.bgGradientEnd);
        g.FillPath(&rBg, rp.get());
        Gdiplus::Pen rBd(theme.borderColor, 1.0f);
        g.DrawPath(&rBd, rp.get());

        auto drawRecOpt = [&](const RECT& r, std::wstring_view lbl, bool active, bool hot) {
          Gdiplus::RectF rf(static_cast<float>(r.left), static_cast<float>(r.top),
                            static_cast<float>(RectWidth(r)), static_cast<float>(RectHeight(r)));
          auto p = CreateThemePath(rf, 6.0f * uiScale_, theme.chamfered);
          Gdiplus::SolidBrush b(active ? theme.accentPrimary : (hot ? theme.surfaceHover : theme.surfaceInput));
          g.FillPath(&b, p.get());
          DrawTextPx(g, lbl, rf, 10.0f * uiScale_,
                     active ? theme.textOnAccent : theme.textSecondary,
                     active ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular,
                     Gdiplus::StringAlignmentCenter, MonoFontFamily());
        };
        drawRecOpt(recordGifBtn_, L"GIF", recordFormat_ == RecordFormat::Gif, hotRecordBtn_ == 1);
        drawRecOpt(recordMp4Btn_, L"MP4", recordFormat_ == RecordFormat::Mp4, hotRecordBtn_ == 2);
        wchar_t fpsBuf[24]{};
        swprintf_s(fpsBuf, L"%d FPS", recordFps_);
        drawRecOpt(recordFpsBtn_, fpsBuf, false, hotRecordBtn_ == 3);
      }

      // 8c. Contextual Hint Pill (auto-hides as soon as dragging or editing starts)
      if (stage_ == Stage::Aiming && !toolsPopoverOpen_) {
        Gdiplus::RectF hF(static_cast<float>(hintPill_.left), static_cast<float>(hintPill_.top),
                          static_cast<float>(RectWidth(hintPill_)), static_cast<float>(RectHeight(hintPill_)));
        auto hp = CreateThemePath(hF, theme.buttonRadius * uiScale_, theme.chamfered);
        Gdiplus::SolidBrush hBg(theme.bgGradientEnd);
        g.FillPath(&hBg, hp.get());
        Gdiplus::Pen hBd(WithAlpha(theme.borderColor, 72), 1.0f);
        g.DrawPath(&hBd, hp.get());

        std::wstring_view hintText;
        if (request_.mode == CaptureMode::Scroll) {
          hintText = TrDual(L"Click scrollable area or drag  ·  Wheel snap  ·  Esc cancel",
                            L"点击滚动区或拖动框选  ·  滚轮切换层级  ·  Esc 取消");
        } else if (request_.mode == CaptureMode::Record) {
          hintText = TrDual(L"Drag region to start GIF/MP4 recording  ·  Esc cancel",
                            L"拖动框选录制区域（支持 GIF / MP4）  ·  Esc 取消");
        } else if (altHeld_) {
          hintText = TrDual(L"Alt Precision: Click highlighted window  ·  Wheel depth  ·  Release enters Edit  ·  C Color",
                            L"Alt 增强模式：点击捕获高亮窗口  ·  滚轮切换层级  ·  松开鼠标进标注  ·  C 取色");
        } else {
          hintText = TrDual(L"Drag to capture  ·  Hold Alt for Magnifier / Snap / Edit  ·  E Edit  ·  Esc Cancel",
                            L"直接拖动快速截屏  ·  按住 Alt 放大镜/自动识别/进标注  ·  E 编辑  ·  Esc 取消");
        }
        DrawTextPx(g, hintText, hF, 10.5f * uiScale_, theme.textSecondary);
      }

      // 8d. Inline "..." Tools Popover
      if (toolsPopoverOpen_) {
        Gdiplus::RectF popF(static_cast<float>(toolsPopover_.left), static_cast<float>(toolsPopover_.top),
                            static_cast<float>(RectWidth(toolsPopover_)), static_cast<float>(RectHeight(toolsPopover_)));
        auto popPath = CreateThemePath(popF, theme.panelRadius * uiScale_, theme.chamfered);
        Gdiplus::LinearGradientBrush popBg(
            Gdiplus::PointF(popF.X, popF.Y), Gdiplus::PointF(popF.GetRight(), popF.GetBottom()),
            theme.bgGradientStart, theme.bgGradientEnd);
        g.FillPath(&popBg, popPath.get());
        Gdiplus::Pen popBd(theme.borderColor, 1.0f);
        g.DrawPath(&popBd, popPath.get());

        struct PopDef { UiIcon icon; std::wstring_view label; std::wstring_view shortcut; bool checked; bool enabled; };
        const PopDef popDefs[7] = {
          {UiIcon::Freehand, Tr(StrId::ModeFreehand), L"", request_.shape == CaptureShape::Freehand, true},
          {UiIcon::Ellipse,  Tr(StrId::ModeEllipse),  L"", request_.shape == CaptureShape::Ellipse,  true},
          {UiIcon::Delay,    TrDual(L"Delay 3s", L"延时 3 秒"),  L"3s",  false, true},
          {UiIcon::Delay,    TrDual(L"Delay 5s", L"延时 5 秒"),  L"5s",  false, true},
          {UiIcon::Delay,    TrDual(L"Delay 10s", L"延时 10 秒"), L"10s", false, true},
          {UiIcon::Repeat,   Tr(StrId::RepeatLast),   L"", false, hooks_.lastCaptureRect.has_value()},
          {UiIcon::Ruler,    Tr(StrId::PixelRuler),   L"M", rulerEnabled_, true},
        };

        for (int i = 0; i < 7 && i < static_cast<int>(popoverItemRects_.size()); ++i) {
          const RECT& r = popoverItemRects_[i];
          Gdiplus::RectF rf(static_cast<float>(r.left), static_cast<float>(r.top),
                            static_cast<float>(RectWidth(r)), static_cast<float>(RectHeight(r)));
          if (i == hotPopoverItem_ && popDefs[i].enabled) {
            auto ip = CreateThemePath(rf, theme.buttonRadius * uiScale_, theme.chamfered);
            Gdiplus::SolidBrush ib(theme.surfaceHover);
            g.FillPath(&ib, ip.get());
          }
          const Gdiplus::Color fg = popDefs[i].enabled
              ? (popDefs[i].checked ? theme.textAccent : theme.textPrimary)
              : theme.textMuted;
          const float icSz = 14.0f * uiScale_;
          DrawUiIcon(g, popDefs[i].checked ? UiIcon::Check : popDefs[i].icon,
                     Gdiplus::RectF(rf.X + 8.0f * uiScale_, rf.Y + (rf.Height - icSz) * 0.5f, icSz, icSz),
                     fg, 1.4f);
          DrawTextPx(g, popDefs[i].label,
                     Gdiplus::RectF(rf.X + 28.0f * uiScale_, rf.Y, rf.Width - 62.0f * uiScale_, rf.Height),
                     11.5f * uiScale_, fg, Gdiplus::FontStyleRegular, Gdiplus::StringAlignmentNear);
          if (!popDefs[i].shortcut.empty()) {
            DrawTextPx(g, popDefs[i].shortcut,
                       Gdiplus::RectF(rf.GetRight() - 36.0f * uiScale_, rf.Y, 28.0f * uiScale_, rf.Height),
                       9.5f * uiScale_, theme.textMuted, Gdiplus::FontStyleRegular,
                       Gdiplus::StringAlignmentFar, MonoFontFamily());
          }
        }

        // 16-Color History Palette Strip
        if (!popoverItemRects_.empty()) {
          const float palY = static_cast<float>(popoverItemRects_.back().bottom) + 4.0f * uiScale_;
          DrawTextPx(g, Tr(StrId::ColorPalette),
                     Gdiplus::RectF(popF.X + 12.0f * uiScale_, palY, popF.Width - 24.0f * uiScale_, 16.0f * uiScale_),
                     9.5f * uiScale_, theme.textMuted, Gdiplus::FontStyleBold, Gdiplus::StringAlignmentNear);
          if (colorHistory_.Empty()) {
            DrawTextPx(g, TrDual(L"Press C to sample colors", L"按 C 取色将自动保存在此"),
                       Gdiplus::RectF(popF.X + 12.0f * uiScale_, palY + 14.0f * uiScale_,
                                      popF.Width - 24.0f * uiScale_, 16.0f * uiScale_),
                       9.5f * uiScale_, theme.textMuted, Gdiplus::FontStyleRegular, Gdiplus::StringAlignmentNear);
          } else {
            for (size_t i = 0; i < popoverSwatchRects_.size() && i < colorHistory_.Size(); ++i) {
              const RECT& sr = popoverSwatchRects_[i];
              Gdiplus::RectF sf(static_cast<float>(sr.left), static_cast<float>(sr.top),
                                static_cast<float>(RectWidth(sr)), static_cast<float>(RectHeight(sr)));
              Gdiplus::SolidBrush sb(FromColorRef(colorHistory_.Colors()[i]));
              g.FillEllipse(&sb, sf);
              Gdiplus::Pen rim(static_cast<int>(i) == hotPopoverSwatch_ ? theme.accentPrimary : theme.borderColor,
                               static_cast<int>(i) == hotPopoverSwatch_ ? 2.0f : 1.0f);
              g.DrawEllipse(&rim, sf);
            }
          }
        }
      }
    }

    // 9. Edit Stage Floating Glass Annotation Dock + Contextual Property Pill
    if (stage_ == Stage::Editing) {
      Gdiplus::RectF dockF(static_cast<float>(dockRect_.left), static_cast<float>(dockRect_.top),
                           static_cast<float>(RectWidth(dockRect_)), static_cast<float>(RectHeight(dockRect_)));
      auto dPath = CreateThemePath(dockF, theme.panelRadius * uiScale_, theme.chamfered);
      Gdiplus::LinearGradientBrush dBg(
          Gdiplus::PointF(dockF.X, dockF.Y), Gdiplus::PointF(dockF.GetRight(), dockF.GetBottom()),
          theme.bgGradientStart, theme.bgGradientEnd);
      g.FillPath(&dBg, dPath.get());
      Gdiplus::Pen dBorder(theme.borderColor, 1.0f);
      g.DrawPath(&dBorder, dPath.get());

      // Drag grip dots
      Gdiplus::SolidBrush gripBrush(theme.textMuted);
      const float gx = static_cast<float>(dockGripRect_.left) + 3.0f * uiScale_;
      const float gy = static_cast<float>(dockGripRect_.top) + 6.0f * uiScale_;
      for (int row = 0; row < 3; ++row) {
        g.FillEllipse(&gripBrush, gx, gy + row * 6.0f * uiScale_, 2.2f * uiScale_, 2.2f * uiScale_);
        g.FillEllipse(&gripBrush, gx + 4.5f * uiScale_, gy + row * 6.0f * uiScale_, 2.2f * uiScale_, 2.2f * uiScale_);
      }

      auto isToolActive = [&](int id) {
        switch (id) {
          case DockSelect:      return activeTool_ == ToolKind::Select;
          case DockPen:         return activeTool_ == ToolKind::Pen;
          case DockHighlighter: return activeTool_ == ToolKind::Highlighter;
          case DockArrow:       return IsArrowTool(activeTool_);
          case DockLine:        return activeTool_ == ToolKind::Line;
          case DockShape:       return IsShapeTool(activeTool_);
          case DockText:        return IsTextTool(activeTool_);
          case DockStep:        return activeTool_ == ToolKind::StepBadge;
          case DockPrivacy:     return IsPrivacyTool(activeTool_);
          case DockEraser:      return activeTool_ == ToolKind::Eraser;
          default:              return false;
        }
      };

      for (int i = 0; i < static_cast<int>(dockItems_.size()); ++i) {
        const auto& it = dockItems_[i];
        if (it.separatorBefore) {
          const float sx = static_cast<float>(it.rect.left) - 4.5f * uiScale_;
          Gdiplus::Pen sep(theme.borderSubtle, 1.0f);
          g.DrawLine(&sep, sx, dockF.Y + 9.0f * uiScale_, sx, dockF.GetBottom() - 9.0f * uiScale_);
        }

        const bool toolActive = isToolActive(it.id);
        const bool hot = (i == hotDockItem_);
        const bool enabled = (it.id != DockUndo || annotations_.CanUndo()) &&
                             (it.id != DockRedo || annotations_.CanRedo());

        Gdiplus::RectF rf(static_cast<float>(it.rect.left), static_cast<float>(it.rect.top),
                          static_cast<float>(RectWidth(it.rect)), static_cast<float>(RectHeight(it.rect)));
        if (it.isPrimary || toolActive || (hot && enabled)) {
          auto bp = CreateThemePath(rf, theme.buttonRadius * uiScale_, theme.chamfered);
          if (it.isPrimary || toolActive) {
            Gdiplus::LinearGradientBrush ab(
                Gdiplus::PointF(rf.X, rf.Y), Gdiplus::PointF(rf.GetRight(), rf.GetBottom()),
                theme.accentGradStart, theme.accentGradEnd);
            g.FillPath(&ab, bp.get());
            Gdiplus::Pen abd(theme.accentBorder, 1.0f);
            g.DrawPath(&abd, bp.get());
          } else {
            Gdiplus::SolidBrush hb(theme.surfaceHover);
            g.FillPath(&hb, bp.get());
          }
        }

        const Gdiplus::Color fg = (it.isPrimary || toolActive)
            ? theme.textOnAccent
            : (enabled ? theme.textPrimary : theme.textMuted);

        if (it.isPrimary) {
          const float ic = 13.0f * uiScale_;
          DrawUiIcon(g, it.icon,
                     Gdiplus::RectF(rf.X + 7.0f * uiScale_, rf.Y + (rf.Height - ic) * 0.5f, ic, ic),
                     fg, 1.5f);
          DrawTextPx(g, Tr(StrId::ActionCopy),
                     Gdiplus::RectF(rf.X + 22.0f * uiScale_, rf.Y, rf.Width - 25.0f * uiScale_, rf.Height),
                     11.0f * uiScale_, fg, Gdiplus::FontStyleBold);
        } else {
          const float ic = 15.0f * uiScale_;
          DrawUiIcon(g, it.icon,
                     Gdiplus::RectF(rf.X + (rf.Width - ic) * 0.5f, rf.Y + (rf.Height - ic) * 0.5f, ic, ic),
                     fg, 1.45f);
        }
      }

      // Contextual Property Pill (36px)
      if (!IsRectEmpty(&propPillRect_)) {
        Gdiplus::RectF pf(static_cast<float>(propPillRect_.left), static_cast<float>(propPillRect_.top),
                          static_cast<float>(RectWidth(propPillRect_)), static_cast<float>(RectHeight(propPillRect_)));
        auto pPath = CreateThemePath(pf, theme.panelRadius * 0.8f * uiScale_, theme.chamfered);
        Gdiplus::LinearGradientBrush pBg(
            Gdiplus::PointF(pf.X, pf.Y), Gdiplus::PointF(pf.GetRight(), pf.GetBottom()),
            theme.bgGradientStart, theme.bgGradientEnd);
        g.FillPath(&pBg, pPath.get());
        Gdiplus::Pen pBorder(theme.borderColor, 1.0f);
        g.DrawPath(&pBorder, pPath.get());

        for (int i = 0; i < static_cast<int>(propControls_.size()); ++i) {
          const auto& pc = propControls_[i];
          const bool hot = (i == hotPropControl_);
          Gdiplus::RectF rf(static_cast<float>(pc.rect.left), static_cast<float>(pc.rect.top),
                            static_cast<float>(RectWidth(pc.rect)), static_cast<float>(RectHeight(pc.rect)));
          if (pc.isSwatch) {
            const float pad = 2.0f * uiScale_;
            Gdiplus::SolidBrush sb(FromColorRef(pc.swatch));
            g.FillEllipse(&sb, rf.X + pad, rf.Y + pad, rf.Width - pad * 2.0f, rf.Height - pad * 2.0f);
            Gdiplus::Pen rim(pc.active ? theme.accentPrimary : (hot ? theme.textPrimary : theme.borderColor),
                             pc.active ? 2.2f : 1.0f);
            g.DrawEllipse(&rim, rf.X + pad, rf.Y + pad, rf.Width - pad * 2.0f, rf.Height - pad * 2.0f);
          } else if (pc.id == PropEyedropper) {
            if (pc.active || hot) {
              auto bp = CreateThemePath(rf, 6.0f * uiScale_, theme.chamfered);
              Gdiplus::SolidBrush hb(pc.active ? theme.surfaceActive : theme.surfaceHover);
              g.FillPath(&hb, bp.get());
            }
            const float ic = 14.0f * uiScale_;
            DrawUiIcon(g, UiIcon::Eyedropper,
                       Gdiplus::RectF(rf.X + (rf.Width - ic) * 0.5f, rf.Y + (rf.Height - ic) * 0.5f, ic, ic),
                       pc.active ? theme.textAccent : theme.textPrimary, 1.4f);
          } else if (pc.strokeDotSize > 0) {
            if (pc.active || hot) {
              auto bp = CreateThemePath(rf, 6.0f * uiScale_, theme.chamfered);
              Gdiplus::SolidBrush hb(pc.active ? theme.surfaceActive : theme.surfaceHover);
              g.FillPath(&hb, bp.get());
            }
            const float d = std::clamp(static_cast<float>(pc.strokeDotSize) + 2.5f, 4.5f, 13.0f) * uiScale_;
            Gdiplus::SolidBrush db(pc.active ? theme.accentPrimary : theme.textPrimary);
            g.FillEllipse(&db, rf.X + (rf.Width - d) * 0.5f, rf.Y + (rf.Height - d) * 0.5f, d, d);
          } else {
            auto bp = CreateThemePath(rf, 6.0f * uiScale_, theme.chamfered);
            const bool isPii = (pc.id == PropAutoRedactPii);
            Gdiplus::Color fill = pc.active
                ? theme.surfaceActive
                : (isPii ? Gdiplus::Color(hot ? 96 : 64, theme.semanticWarning.GetR(),
                                          theme.semanticWarning.GetG(), theme.semanticWarning.GetB())
                         : (hot ? theme.surfaceHover : theme.surfaceInput));
            Gdiplus::SolidBrush fb(fill);
            g.FillPath(&fb, bp.get());
            Gdiplus::Pen bd(pc.active ? theme.accentBorder
                            : (isPii ? theme.semanticWarning : theme.borderSubtle), 1.0f);
            g.DrawPath(&bd, bp.get());
            DrawTextPx(g, pc.label, rf, 10.0f * uiScale_,
                       pc.active ? theme.textPrimary : (isPii ? theme.semanticWarning : theme.textSecondary),
                       (pc.active || isPii) ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular);
          }
        }
      }

      // Inline Edit Status Toast (e.g. Auto-Redact PII result)
      if (!statusText_.empty() && GetTickCount64() < statusUntilMs_) {
        const float sw = 210.0f * uiScale_, sh = 24.0f * uiScale_;
        Gdiplus::RectF sf(dockF.X + (dockF.Width - sw) * 0.5f, dockF.Y - sh - 6.0f * uiScale_, sw, sh);
        auto sp = CreateThemePath(sf, 8.0f * uiScale_, theme.chamfered);
        Gdiplus::SolidBrush sb(theme.bgGradientStart);
        g.FillPath(&sb, sp.get());
        Gdiplus::Pen sbd(theme.semanticSuccess, 1.0f);
        g.DrawPath(&sbd, sp.get());
        DrawTextPx(g, statusText_, sf, 10.5f * uiScale_, theme.semanticSuccess, Gdiplus::FontStyleBold);
      }

      // Inline text typing caret hint
      if (typingText_) {
        const float cx = static_cast<float>(active.left + typingOriginImg_.x);
        const float cy = static_cast<float>(active.top + typingOriginImg_.y);
        Gdiplus::Pen caretPen(theme.accentPrimary, 2.0f);
        g.DrawLine(&caretPen, cx, cy, cx, cy + style_.fontSize);
      }
    }
  }

  BitBlt(windowDc, clip.left, clip.top, clipW, clipH, bufferDc, clip.left, clip.top, SRCCOPY);
  SelectObject(bufferDc, oldBuffer);
  DeleteDC(bufferDc);
  EndPaint(window_, &paint);
}

LRESULT CALLBACK CaptureOverlay::WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
  auto* self = reinterpret_cast<CaptureOverlay*>(GetWindowLongPtrW(window, GWLP_USERDATA));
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
      if (stage_ == Stage::Releasing) {
        Finish(pendingAction_);
        return 0;
      }
      if (!finishing_ && !releasingCapture_ && reinterpret_cast<HWND>(lParam) != window_) {
        if (stage_ == Stage::Dragging) {
          stage_ = Stage::Aiming;
          selection_ = {};
          clickSnapRect_ = {};
          lastActiveDirty_ = {};
          lassoPoints_.clear();
          InvalidateRect(window_, nullptr, FALSE);
        } else if (stage_ == Stage::Editing) {
          draggingDock_ = false;
          if (dragSelHandle_ >= 0) {
            dragSelHandle_ = -1;
            RefreshEditBase();
            BuildEditDock();
            InvalidateRect(window_, nullptr, FALSE);
          }
          if (drawingAnno_ || dragAnnoHandle_ >= 0) {
            drawingAnno_ = false;
            dragAnnoHandle_ = -1;
            activeAnnoId_ = 0;
            annotations_.CommitTransaction();
          }
          erasingAnno_ = false;
        }
      }
      return 0;
    case WM_DISPLAYCHANGE:
      Finish(FinishAction::Cancel);
      return 0;
    case kFinishImmediateMsg:
      Finish(CurrentAction());
      return 0;
    case WM_ERASEBKGND:
      return 1;
    case WM_PAINT:
      Paint();
      return 0;
    case WM_TIMER:
      if (wParam == kReleaseTimerId && stage_ == Stage::Releasing) {
        const float duration = ReleaseDurationMs(CurrentTheme().style);
        if (static_cast<float>(GetTickCount64() - releaseStartMs_) >= duration) {
          Finish(pendingAction_);
        } else {
          RECT dirty = ToClientRect(selection_);
          const int pad = static_cast<int>(std::ceil(95.0f * uiScale_));
          InflateRect(&dirty, pad, pad);
          InvalidateRect(window_, &dirty, FALSE);
        }
      } else if (wParam == kStatusTimerId) {
        KillTimer(window_, kStatusTimerId);
        statusText_.clear();
        InvalidateClientRect(ComputeLoupeRect(), 10);
        if (stage_ == Stage::Editing) InvalidateClientRect(dockRect_, 32);
      } else if (wParam == kCaretTimerId && typingText_) {
        InvalidateClientRect(ComputeSelectionDirtyRect(selection_), 12);
      } else if (wParam == kScrollProbeTimerId) {
        KillTimer(window_, kScrollProbeTimerId);
        if (scrollProbePending_) UpdateScrollHover();
      }
      return 0;

    case WM_MOUSEWHEEL: {
      if (stage_ == Stage::Aiming) {
        const short delta = GET_WHEEL_DELTA_WPARAM(wParam);
        StepSnapDepth(delta > 0 ? 1 : -1);
      }
      return 0;
    }

    case WM_MOUSEMOVE: {
      if (stage_ == Stage::Releasing) return 0;
      const POINT prevCursor = cursorClient_;
      cursorClient_ = client;
      hasCursor_ = true;
      SetAltHeld((GetKeyState(VK_MENU) & 0x8000) != 0);

      // Dirty-rect invalidation for Loupe (generous 12px margin covers AA border & shadow!)
      const RECT nextLoupe = ComputeLoupeRect();
      if (!IsRectEmpty(&prevLoupeRect_)) InvalidateClientRect(prevLoupeRect_, 12);
      if (!IsRectEmpty(&nextLoupe)) InvalidateClientRect(nextLoupe, 12);
      prevLoupeRect_ = nextLoupe;

      // Mode bar & popover hover states (hidden during Dragging!)
      if (stage_ != Stage::Dragging) {
        const int nextBtn = HitModeButton(client);
        const bool nextMore = HitMoreButton(client);
        const bool nextEdit = HitEditToggle(client);
        const bool nextCopy = HitCopyToggle(client);
        if (nextBtn != hotModeButton_ || nextMore != hotMoreButton_ ||
            nextEdit != hotEditToggle_ || nextCopy != hotCopyToggle_) {
          hotModeButton_ = nextBtn;
          hotMoreButton_ = nextMore;
          hotEditToggle_ = nextEdit;
          hotCopyToggle_ = nextCopy;
          InvalidateClientRect(modeBar_, 10);
        }
        if (request_.mode == CaptureMode::Record && stage_ == Stage::Aiming) {
          const int nextRec = HitRecordPill(client);
          if (nextRec != hotRecordBtn_) {
            hotRecordBtn_ = nextRec;
            InvalidateClientRect(recordPill_, 8);
          }
        }
        if (toolsPopoverOpen_) {
          const int nextPop = HitToolsPopover(client);
          const int nextSw = HitPopoverSwatch(client);
          if (nextPop != hotPopoverItem_ || nextSw != hotPopoverSwatch_) {
            hotPopoverItem_ = nextPop;
            hotPopoverSwatch_ = nextSw;
            InvalidateClientRect(toolsPopover_, 8);
          }
        }
      }

      if (stage_ == Stage::Dragging) {
        if (request_.shape == CaptureShape::Freehand) {
          if (lassoPoints_.empty() ||
              std::abs(screen.x - lassoPoints_.back().x) + std::abs(screen.y - lassoPoints_.back().y) >= 3) {
            lassoPoints_.push_back(screen);
            selection_ = PolygonBoundingBox(lassoPoints_);
            InvalidateActiveTransition(selection_);
          }
        } else if ((GetKeyState(VK_SPACE) & 0x8000) != 0) {
          // Space-hold pans the selection smoothly
          const int dx = screen.x - lastDragScreen_.x;
          const int dy = screen.y - lastDragScreen_.y;
          OffsetRect(&selection_, dx, dy);
          dragStart_.x += dx;
          dragStart_.y += dy;
          InvalidateActiveTransition(selection_);
        } else {
          POINT endPt = screen;
          if ((GetKeyState(VK_SHIFT) & 0x8000) != 0) {
            const int dx = endPt.x - dragStart_.x;
            const int dy = endPt.y - dragStart_.y;
            const int side = std::max(std::abs(dx), std::abs(dy));
            endPt.x = dragStart_.x + (dx >= 0 ? side : -side);
            endPt.y = dragStart_.y + (dy >= 0 ? side : -side);
          }
          selection_ = NormalizeRect(dragStart_, endPt);
          InvalidateActiveTransition(selection_);
        }
        lastDragScreen_ = screen;
        return 0;
      }

      if (stage_ == Stage::Editing) {
        if (draggingDock_) {
          const RECT oldDock = dockRect_;
          const RECT oldProp = propPillRect_;
          dockCustomPos_ = true;
          dockOffset_ = POINT{client.x - dockDragAnchor_.x, client.y - dockDragAnchor_.y};
          BuildEditDock();
          InvalidateClientRect(oldDock, 12);
          InvalidateClientRect(oldProp, 12);
          InvalidateClientRect(dockRect_, 12);
          InvalidateClientRect(propPillRect_, 12);
          return 0;
        }

        if (dragSelHandle_ >= 0) {
          const RECT oldDock = dockRect_;
          const RECT oldProp = propPillRect_;
          const int dx = screen.x - dragStart_.x;
          const int dy = screen.y - dragStart_.y;
          RECT r = dragSelInitial_;
          if (dragSelHandle_ == 8) {
            OffsetRect(&r, dx, dy);
          } else {
            if (dragSelHandle_ == 0 || dragSelHandle_ == 6 || dragSelHandle_ == 7) r.left += dx;
            if (dragSelHandle_ == 2 || dragSelHandle_ == 3 || dragSelHandle_ == 4) r.right += dx;
            if (dragSelHandle_ == 0 || dragSelHandle_ == 1 || dragSelHandle_ == 2) r.top += dy;
            if (dragSelHandle_ == 4 || dragSelHandle_ == 5 || dragSelHandle_ == 6) r.bottom += dy;
            r = NormalizeRect(POINT{r.left, r.top}, POINT{r.right, r.bottom});
          }
          RECT clipped{};
          if (IntersectRect(&clipped, &r, &desktop_.bounds) && RectWidth(clipped) >= 8 && RectHeight(clipped) >= 8) {
            selection_ = clipped;
            BuildEditDock();
          }
          InvalidateActiveTransition(selection_);
          InvalidateClientRect(oldDock, 12);
          InvalidateClientRect(oldProp, 12);
          InvalidateClientRect(dockRect_, 12);
          InvalidateClientRect(propPillRect_, 12);
          return 0;
        }

        if (erasingAnno_) {
          const POINT imgPt = ScreenToImagePoint(screen);
          if (const uint64_t hit = annotations_.HitTest(imgPt, 12)) {
            annotations_.Remove(hit);
            InvalidateClientRect(ComputeSelectionDirtyRect(selection_), 12);
            InvalidateClientRect(dockRect_, 4);
          }
          return 0;
        }

        if (drawingAnno_ && activeAnnoId_ != 0) {
          const POINT imgPt = ScreenToImagePoint(screen);
          if (const auto* existing = annotations_.Find(activeAnnoId_)) {
            AnnotationObject updated = *existing;
            if (updated.kind == ToolKind::Pen || updated.kind == ToolKind::Highlighter) {
              if (updated.points.empty() ||
                  std::abs(imgPt.x - updated.points.back().x) + std::abs(imgPt.y - updated.points.back().y) >= 2) {
                updated.points.push_back(imgPt);
              }
            } else if (IsArrowTool(updated.kind) || updated.kind == ToolKind::Line) {
              POINT target = imgPt;
              if ((GetKeyState(VK_SHIFT) & 0x8000) != 0 && !updated.points.empty()) {
                const double dx = static_cast<double>(target.x - updated.points.front().x);
                const double dy = static_cast<double>(target.y - updated.points.front().y);
                const double len = std::hypot(dx, dy);
                const double ang = std::round(std::atan2(dy, dx) / (3.14159265 / 4.0)) * (3.14159265 / 4.0);
                target.x = updated.points.front().x + static_cast<LONG>(std::lround(std::cos(ang) * len));
                target.y = updated.points.front().y + static_cast<LONG>(std::lround(std::sin(ang) * len));
              }
              if (updated.points.size() < 2) updated.points.resize(2, updated.points.front());
              updated.points[1] = target;
            } else {
              POINT target = imgPt;
              if ((GetKeyState(VK_SHIFT) & 0x8000) != 0) {
                const int dx = target.x - annoDragStartImg_.x;
                const int dy = target.y - annoDragStartImg_.y;
                const int side = std::max(std::abs(dx), std::abs(dy));
                target.x = annoDragStartImg_.x + (dx >= 0 ? side : -side);
                target.y = annoDragStartImg_.y + (dy >= 0 ? side : -side);
              }
              updated.bounds = NormalizeRect(annoDragStartImg_, target);
            }
            annotations_.Update(activeAnnoId_, updated);
            InvalidateClientRect(ComputeSelectionDirtyRect(selection_), 12);
          }
          return 0;
        }

        if (dragAnnoHandle_ >= 0 && activeAnnoId_ != 0) {
          const POINT imgPt = ScreenToImagePoint(screen);
          const int dx = imgPt.x - annoDragStartImg_.x;
          const int dy = imgPt.y - annoDragStartImg_.y;
          if (dragAnnoHandle_ == 10) {
            annotations_.Update(activeAnnoId_, annoInitial_);
            annotations_.Move(activeAnnoId_, dx, dy);
          } else if (dragAnnoHandle_ == 8 || dragAnnoHandle_ == 9) {
            AnnotationObject updated = annoInitial_;
            const size_t idx = (dragAnnoHandle_ == 8) ? 0 : (updated.points.size() - 1);
            if (idx < updated.points.size()) {
              updated.points[idx] = imgPt;
              annotations_.Update(activeAnnoId_, updated);
            }
          } else {
            RECT r = annoInitial_.bounds;
            if (dragAnnoHandle_ == 0 || dragAnnoHandle_ == 6 || dragAnnoHandle_ == 7) r.left += dx;
            if (dragAnnoHandle_ == 2 || dragAnnoHandle_ == 3 || dragAnnoHandle_ == 4) r.right += dx;
            if (dragAnnoHandle_ == 0 || dragAnnoHandle_ == 1 || dragAnnoHandle_ == 2) r.top += dy;
            if (dragAnnoHandle_ == 4 || dragAnnoHandle_ == 5 || dragAnnoHandle_ == 6) r.bottom += dy;
            annotations_.Resize(activeAnnoId_, NormalizeRect(POINT{r.left, r.top}, POINT{r.right, r.bottom}));
          }
          InvalidateClientRect(ComputeSelectionDirtyRect(selection_), 12);
          return 0;
        }

        const int nextDock = HitDockButton(client);
        if (nextDock != hotDockItem_) {
          hotDockItem_ = nextDock;
          InvalidateClientRect(dockRect_, 4);
        }
        const int nextProp = HitPropControl(client);
        if (nextProp != hotPropControl_) {
          hotPropControl_ = nextProp;
          InvalidateClientRect(propPillRect_, 4);
        }
        return 0;
      }

      // Stage::Aiming dirty-rect updates
      if (CurrentTheme().style == ThemeStyle::CyberHud) {
        InvalidateCrosshair(prevCursor, cursorClient_);
      }
      if (rulerEnabled_) {
        if (!IsRectEmpty(&prevRulerDirty_)) InvalidateClientRect(prevRulerDirty_, 8);
        currentRuler_ = MeasurePixelEdges(desktop_.image, cursorClient_.x, cursorClient_.y, 26);
        prevRulerDirty_ = ComputeRulerDirtyRect(currentRuler_);
        InvalidateClientRect(prevRulerDirty_, 8);
      }
      if (!HitModeBar(client) && IsAutoSnapActive()) {
        UpdateHover(screen);
      }
      return 0;
    }

    case WM_LBUTTONDBLCLK: {
      if (stage_ == Stage::Editing && activeTool_ == ToolKind::Select &&
          !HitModeBar(client) && HitDockButton(client) < 0 && HitPropControl(client) < 0 &&
          PtInRect(&selection_, screen)) {
        const POINT imgPt = ScreenToImagePoint(screen);
        if (annotations_.HitTest(imgPt, 10) == 0) {
          const FinishAction act = CurrentAction();
          BeginReleaseAnimation(act == FinishAction::Commit && request_.temporary
                                    ? FinishAction::CopyOnly : act);
        }
      }
      return 0;
    }

    case WM_LBUTTONDOWN: {
      if (stage_ == Stage::Releasing) return 0;

      // Eyedropper mode in Edit Stage
      if (eyedropperActive_) {
        RgbColor rgb{};
        if (SamplePixel(desktop_.image, client.x, client.y, &rgb)) {
          style_.color = RGB(rgb.r, rgb.g, rgb.b);
          style_.fillColor = style_.color;
          colorHistory_.Add(style_.color);
          const std::wstring fmt = FormatColor(rgb.r, rgb.g, rgb.b, colorFormat_);
          if (hooks_.onColorPicked) hooks_.onColorPicked(style_.color, fmt);
          if (annotations_.SelectedId() != 0) {
            annotations_.SetStyle(annotations_.SelectedId(), style_);
          }
          ShowInlineStatus(fmt, 1100);
        }
        eyedropperActive_ = false;
        BuildPropertyPill();
        InvalidateClientRect(propPillRect_, 6);
        InvalidateClientRect(ComputeSelectionDirtyRect(selection_), 12);
        return 0;
      }

      // Tools Popover click handling
      if (toolsPopoverOpen_) {
        const int swIdx = HitPopoverSwatch(client);
        if (swIdx >= 0 && swIdx < static_cast<int>(colorHistory_.Size())) {
          const COLORREF c = colorHistory_.Colors()[static_cast<size_t>(swIdx)];
          const std::wstring txt = FormatColor(GetRValue(c), GetGValue(c), GetBValue(c), colorFormat_);
          CopyTextToClipboard(window_, txt);
          style_.color = c;
          pickedColor_ = c;
          pickedColorText_ = txt;
          toolsPopoverOpen_ = false;
          InvalidateClientRect(toolsPopover_, 6);
          ShowInlineStatus(std::wstring(Tr(StrId::CopiedToast)) + L" " + txt, 1100);
          return 0;
        }
        const int popIdx = HitToolsPopover(client);
        if (popIdx >= 0) {
          toolsPopoverOpen_ = false;
          InvalidateClientRect(toolsPopover_, 6);
          switch (popIdx) {
            case PopFreehand:
              request_.mode = CaptureMode::Freehand;
              request_.shape = CaptureShape::Freehand;
              InvalidateClientRect(modeBar_, 4);
              break;
            case PopEllipse:
              request_.mode = CaptureMode::Ellipse;
              request_.shape = CaptureShape::Ellipse;
              InvalidateClientRect(modeBar_, 4);
              break;
            case PopDelay3:  StartInternalDelay(3);  return 0;
            case PopDelay5:  StartInternalDelay(5);  return 0;
            case PopDelay10: StartInternalDelay(10); return 0;
            case PopRepeatLast:
              if (hooks_.lastCaptureRect && IsUsefulRect(*hooks_.lastCaptureRect)) {
                RECT clipped{};
                if (IntersectRect(&clipped, &*hooks_.lastCaptureRect, &desktop_.bounds) && IsUsefulRect(clipped)) {
                  selection_ = clipped;
                  if (request_.editStage) EnterEditStage();
                  else BeginReleaseAnimation(CurrentAction());
                }
              }
              return 0;
            case PopPixelRuler:
              rulerEnabled_ = !rulerEnabled_;
              if (rulerEnabled_) {
                currentRuler_ = MeasurePixelEdges(desktop_.image, cursorClient_.x, cursorClient_.y, 26);
                prevRulerDirty_ = ComputeRulerDirtyRect(currentRuler_);
                InvalidateClientRect(prevRulerDirty_, 8);
              } else {
                InvalidateClientRect(prevRulerDirty_, 8);
                prevRulerDirty_ = {};
              }
              InvalidateClientRect(modeBar_, 4);
              break;
          }
          return 0;
        }
        if (!PtInRect(&toolsPopover_, client) && !HitMoreButton(client)) {
          toolsPopoverOpen_ = false;
          InvalidateClientRect(toolsPopover_, 6);
        }
      }

      // Mode Bar clicks
      if (HitModeBar(client)) {
        uiPressed_ = true;
        if (const int btn = HitModeButton(client); btn >= 0) {
          SelectMode(kModeDefs[btn].mode);
          return 0;
        }
        if (HitMoreButton(client)) {
          toolsPopoverOpen_ = !toolsPopoverOpen_;
          BuildToolsPopover();
          InvalidateClientRect(modeBar_, 4);
          InvalidateClientRect(toolsPopover_, 6);
          return 0;
        }
        if (HitEditToggle(client)) {
          ToggleEditStage();
          return 0;
        }
        if (HitCopyToggle(client)) {
          ToggleTemporary();
          return 0;
        }
        return 0;
      }

      // Record format pill clicks
      if (const int recHit = HitRecordPill(client); recHit > 0) {
        uiPressed_ = true;
        if (recHit == 1) {
          recordFormat_ = RecordFormat::Gif;
          recordFps_ = 15;
        } else if (recHit == 2) {
          recordFormat_ = RecordFormat::Mp4;
          recordFps_ = 30;
        } else if (recHit == 3) {
          recordFps_ = (recordFormat_ == RecordFormat::Mp4)
              ? (recordFps_ == 24 ? 30 : 24)
              : (recordFps_ == 10 ? 15 : (recordFps_ == 15 ? 20 : 10));
        }
        InvalidateClientRect(recordPill_, 4);
        return 0;
      }

      // Edit Stage clicks: Dock, Property Pill, Resize Handles, or Annotation Canvas
      if (stage_ == Stage::Editing) {
        if (typingText_) CommitInlineText(true);

        if (HitDockGrip(client)) {
          draggingDock_ = true;
          dockDragAnchor_ = POINT{client.x - dockRect_.left, client.y - dockRect_.top};
          SetCapture(window_);
          return 0;
        }
        if (const int dIdx = HitDockButton(client); dIdx >= 0) {
          uiPressed_ = true;
          const int id = dockItems_[static_cast<size_t>(dIdx)].id;
          const RECT oldProp = propPillRect_;
          switch (id) {
            case DockSelect:      activeTool_ = ToolKind::Select; break;
            case DockPen:         activeTool_ = ToolKind::Pen; break;
            case DockHighlighter: activeTool_ = ToolKind::Highlighter; break;
            case DockArrow:       activeTool_ = lastArrowTool_; break;
            case DockLine:        activeTool_ = ToolKind::Line; break;
            case DockShape:       activeTool_ = lastShapeTool_; break;
            case DockText:        activeTool_ = ToolKind::Text; break;
            case DockStep:        activeTool_ = ToolKind::StepBadge; break;
            case DockPrivacy:     activeTool_ = lastPrivacyTool_; break;
            case DockEraser:      activeTool_ = ToolKind::Eraser; break;
            case DockUndo:
              if (annotations_.Undo()) InvalidateClientRect(ComputeSelectionDirtyRect(selection_), 12);
              break;
            case DockRedo:
              if (annotations_.Redo()) InvalidateClientRect(ComputeSelectionDirtyRect(selection_), 12);
              break;
            case DockBeautify: BeginReleaseAnimation(FinishAction::Beautify); return 0;
            case DockOcr:      BeginReleaseAnimation(FinishAction::Ocr); return 0;
            case DockPin:      BeginReleaseAnimation(FinishAction::Pin); return 0;
            case DockSave:     BeginReleaseAnimation(FinishAction::SaveAs); return 0;
            case DockCopy:     BeginReleaseAnimation(request_.temporary ? FinishAction::CopyOnly : FinishAction::Commit); return 0;
          }
          BuildPropertyPill();
          InvalidateClientRect(oldProp, 6);
          InvalidateClientRect(dockRect_, 4);
          InvalidateClientRect(propPillRect_, 6);
          return 0;
        }
        if (const int pIdx = HitPropControl(client); pIdx >= 0) {
          uiPressed_ = true;
          const auto& pc = propControls_[static_cast<size_t>(pIdx)];
          if (pc.isSwatch) {
            style_.color = pc.swatch;
            style_.fillColor = pc.swatch;
            if (annotations_.SelectedId() != 0) annotations_.SetStyle(annotations_.SelectedId(), style_);
          } else if (pc.id == PropEyedropper) {
            eyedropperActive_ = !eyedropperActive_;
          } else if (pc.id >= PropStrokeBase && pc.id < PropStrokeBase + 4) {
            style_.strokeWidth = kStrokeWidths[pc.id - PropStrokeBase];
            if (annotations_.SelectedId() != 0) annotations_.SetStyle(annotations_.SelectedId(), style_);
          } else if (pc.id == PropArrowSingle) {
            activeTool_ = lastArrowTool_ = ToolKind::Arrow;
          } else if (pc.id == PropArrowDouble) {
            activeTool_ = lastArrowTool_ = ToolKind::DoubleArrow;
          } else if (pc.id == PropShapeRect) {
            activeTool_ = lastShapeTool_ = ToolKind::Rect;
          } else if (pc.id == PropShapeRound) {
            activeTool_ = lastShapeTool_ = ToolKind::RoundRect;
          } else if (pc.id == PropShapeEllipse) {
            activeTool_ = lastShapeTool_ = ToolKind::Ellipse;
          } else if (pc.id == PropShapeFill) {
            style_.filled = !style_.filled;
          } else if (pc.id == PropTextSize) {
            style_.fontSize = (style_.fontSize < 20.0f) ? 22.0f
                : (style_.fontSize < 28.0f ? 30.0f : (style_.fontSize < 38.0f ? 40.0f : 16.0f));
          } else if (pc.id == PropTextBold) {
            style_.bold = !style_.bold;
          } else if (pc.id == PropTextBackdrop) {
            const int next = (static_cast<int>(style_.textBackdrop) + 1) % 4;
            style_.textBackdrop = static_cast<TextBackdropStyle>(next);
          } else if (pc.id == PropStepStyle) {
            style_.stepStyle = (style_.stepStyle == StepSequenceStyle::Numeric)
                ? StepSequenceStyle::UpperAlpha : StepSequenceStyle::Numeric;
          } else if (pc.id == PropStepReset) {
            annotations_.ResetStepCounter(1);
          } else if (pc.id == PropPrivMosaic) {
            activeTool_ = lastPrivacyTool_ = ToolKind::Mosaic;
          } else if (pc.id == PropPrivBlur) {
            activeTool_ = lastPrivacyTool_ = ToolKind::GaussianBlur;
          } else if (pc.id == PropPrivRedact) {
            activeTool_ = lastPrivacyTool_ = ToolKind::SolidRedact;
          } else if (pc.id == PropPrivSpotlight) {
            activeTool_ = lastPrivacyTool_ = ToolKind::Spotlight;
          } else if (pc.id == PropPrivStrength) {
            style_.privacyStrength = (style_.privacyStrength <= 8) ? 12
                : (style_.privacyStrength <= 14 ? 20 : 6);
          } else if (pc.id == PropAutoRedactPii) {
            RunAutoRedactPii();
          }
          BuildPropertyPill();
          InvalidateClientRect(propPillRect_, 6);
          InvalidateClientRect(ComputeSelectionDirtyRect(selection_), 12);
          return 0;
        }

        // Selection 8-handle resize
        if (const int sh = HitSelectionHandle(client); sh >= 0) {
          dragSelHandle_ = sh;
          dragStart_ = screen;
          dragSelInitial_ = selection_;
          SetCapture(window_);
          return 0;
        }

        const POINT imgPt = ScreenToImagePoint(screen);
        const bool inSelection = PtInRect(&selection_, screen) != FALSE;

        if (activeTool_ == ToolKind::Select) {
          if (const uint64_t selId = annotations_.SelectedId()) {
            const int h = annotations_.HitTestHandle(selId, imgPt, 10);
            if (h >= 0) {
              if (const auto* obj = annotations_.Find(selId)) {
                activeAnnoId_ = selId;
                dragAnnoHandle_ = h;
                annoDragStartImg_ = imgPt;
                annoInitial_ = *obj;
                annotations_.BeginTransaction();
                SetCapture(window_);
                return 0;
              }
            }
          }
          if (const uint64_t hitId = annotations_.HitTest(imgPt, 10)) {
            annotations_.Select(hitId);
            if (const auto* obj = annotations_.Find(hitId)) {
              activeAnnoId_ = hitId;
              dragAnnoHandle_ = 10;
              annoDragStartImg_ = imgPt;
              annoInitial_ = *obj;
              annotations_.BeginTransaction();
              SetCapture(window_);
            }
            InvalidateClientRect(ComputeSelectionDirtyRect(selection_), 12);
            return 0;
          }
          annotations_.ClearSelection();
          if (inSelection) {
            dragSelHandle_ = 8;  // Move entire selection
            dragStart_ = screen;
            dragSelInitial_ = selection_;
            SetCapture(window_);
          }
          InvalidateClientRect(ComputeSelectionDirtyRect(selection_), 12);
          return 0;
        }

        if (!inSelection) return 0;

        if (activeTool_ == ToolKind::Eraser) {
          erasingAnno_ = true;
          SetCapture(window_);
          if (const uint64_t hit = annotations_.HitTest(imgPt, 12)) {
            annotations_.Remove(hit);
            InvalidateClientRect(ComputeSelectionDirtyRect(selection_), 12);
            InvalidateClientRect(dockRect_, 4);
          }
          return 0;
        }

        if (activeTool_ == ToolKind::StepBadge) {
          AnnotationObject obj;
          obj.kind = ToolKind::StepBadge;
          obj.style = style_;
          obj.stepNumber = annotations_.NextStepNumber();
          obj.bounds = RECT{imgPt.x - 14, imgPt.y - 14, imgPt.x + 14, imgPt.y + 14};
          annotations_.Add(std::move(obj));
          InvalidateClientRect(ComputeSelectionDirtyRect(selection_), 12);
          InvalidateClientRect(dockRect_, 4);
          return 0;
        }

        if (IsTextTool(activeTool_)) {
          typingText_ = true;
          typingOriginImg_ = imgPt;
          typingBuffer_.clear();
          AnnotationObject obj;
          obj.kind = activeTool_;
          obj.style = style_;
          obj.bounds = RECT{imgPt.x, imgPt.y, imgPt.x + 180, imgPt.y + static_cast<LONG>(style_.fontSize + 14)};
          typingAnnoId_ = annotations_.Add(std::move(obj));
          SetTimer(window_, kCaretTimerId, 500, nullptr);
          InvalidateClientRect(ComputeSelectionDirtyRect(selection_), 12);
          return 0;
        }

        // Start drawing a stroke/arrow/line/shape/privacy object
        AnnotationObject obj;
        obj.kind = activeTool_;
        obj.style = style_;
        if (activeTool_ == ToolKind::Highlighter) {
          obj.style.opacity = 110;
          obj.style.strokeWidth = std::max(14.0f, style_.strokeWidth * 3.5f);
        }
        if (activeTool_ == ToolKind::Pen || activeTool_ == ToolKind::Highlighter) {
          obj.points.push_back(imgPt);
        } else if (IsArrowTool(activeTool_) || activeTool_ == ToolKind::Line) {
          obj.points.push_back(imgPt);
          obj.points.push_back(imgPt);
        } else {
          obj.bounds = RECT{imgPt.x, imgPt.y, imgPt.x + 1, imgPt.y + 1};
        }
        annotations_.BeginTransaction();
        activeAnnoId_ = annotations_.Add(std::move(obj));
        drawingAnno_ = true;
        annoDragStartImg_ = imgPt;
        SetCapture(window_);
        InvalidateClientRect(ComputeSelectionDirtyRect(selection_), 12);
        return 0;
      }

      // Stage::Aiming -> start dragging (full clean repaint eliminates bright-window / dark-ring ghosting!)
      if (PtInRect(&hintPill_, client)) {
        uiPressed_ = true;
        return 0;
      }
      if (shiftToggledThisHold_ && (GetKeyState(VK_SHIFT) & 0x8000) != 0) {
        // User held Shift intending to draw a 1:1 square — undo the Shift-tap CopyOnly flip.
        ToggleTemporary();
        shiftToggledThisHold_ = false;
      }
      altHeld_ = (GetKeyState(VK_MENU) & 0x8000) != 0;
      clickSnapRect_ = (IsAutoSnapActive() && IsUsefulRect(hover_)) ? hover_ : RECT{};
      hover_ = {};
      lastActiveDirty_ = {};
      stage_ = Stage::Dragging;
      dragStart_ = screen;
      lastDragScreen_ = screen;
      selection_ = RECT{screen.x, screen.y, screen.x, screen.y};
      lassoPoints_.clear();
      if (request_.shape == CaptureShape::Freehand) {
        lassoPoints_.push_back(screen);
      }
      SetCapture(window_);
      InvalidateRect(window_, nullptr, FALSE);
      return 0;
    }

    case WM_LBUTTONUP: {
      ReleaseMouseCapture();
      if (stage_ == Stage::Releasing) return 0;
      if (uiPressed_) { uiPressed_ = false; return 0; }
      if (draggingDock_) { draggingDock_ = false; return 0; }
      if (dragSelHandle_ >= 0) {
        dragSelHandle_ = -1;
        RefreshEditBase();
        BuildEditDock();
        InvalidateRect(window_, nullptr, FALSE);
        return 0;
      }
      if (erasingAnno_) { erasingAnno_ = false; return 0; }
      if (drawingAnno_) {
        drawingAnno_ = false;
        activeAnnoId_ = 0;
        annotations_.CommitTransaction();
        InvalidateClientRect(dockRect_, 6);
        return 0;
      }
      if (dragAnnoHandle_ >= 0) {
        dragAnnoHandle_ = -1;
        activeAnnoId_ = 0;
        annotations_.CommitTransaction();
        InvalidateClientRect(dockRect_, 6);
        return 0;
      }

      if (stage_ == Stage::Dragging) {
        if (request_.shape == CaptureShape::Freehand) {
          if (lassoPoints_.size() >= 3) {
            selection_ = PolygonBoundingBox(lassoPoints_);
          } else {
            selection_ = {};
          }
        } else if ((GetKeyState(VK_SPACE) & 0x8000) == 0) {
          POINT endPt = screen;
          if ((GetKeyState(VK_SHIFT) & 0x8000) != 0) {
            const int dx = endPt.x - dragStart_.x;
            const int dy = endPt.y - dragStart_.y;
            const int side = std::max(std::abs(dx), std::abs(dy));
            endPt.x = dragStart_.x + (dx >= 0 ? side : -side);
            endPt.y = dragStart_.y + (dy >= 0 ? side : -side);
          }
          selection_ = NormalizeRect(dragStart_, endPt);
        }

        RECT clipped{};
        if (IntersectRect(&clipped, &selection_, &desktop_.bounds)) selection_ = clipped;
        if (!IsUsefulRect(selection_) && request_.shape != CaptureShape::Freehand &&
            IsUsefulRect(clickSnapRect_)) {
          selection_ = clickSnapRect_;
        }
        clickSnapRect_ = {};

        if (IsUsefulRect(selection_)) {
          altHeld_ = (GetKeyState(VK_MENU) & 0x8000) != 0;
          const FinishAction action = CurrentAction();
          const bool goEdit = (request_.editStage || altHeld_) &&
                              action != FinishAction::Scroll &&
                              action != FinishAction::Record;
          if (goEdit) {
            EnterEditStage();
          } else {
            BeginReleaseAnimation(action);
          }
        } else {
          stage_ = Stage::Aiming;
          lastActiveDirty_ = {};
          lassoPoints_.clear();
          if (IsAutoSnapActive()) UpdateHover(screen, true);
          InvalidateRect(window_, nullptr, FALSE);
        }
      }
      return 0;
    }

    case WM_RBUTTONDOWN:
      if (stage_ == Stage::Editing && activeTool_ != ToolKind::Select) {
        activeTool_ = ToolKind::Select;
        BuildPropertyPill();
        InvalidateRect(window_, nullptr, FALSE);
      } else {
        Finish(FinishAction::Cancel);
      }
      return 0;

    case WM_CHAR: {
      if (stage_ == Stage::Editing && typingText_) {
        const wchar_t ch = static_cast<wchar_t>(wParam);
        if (ch >= 0x20 && ch != 0x7F) {
          typingBuffer_.push_back(ch);
          if (typingAnnoId_ != 0) annotations_.SetText(typingAnnoId_, typingBuffer_);
          InvalidateClientRect(ComputeSelectionDirtyRect(selection_), 12);
        }
      }
      return 0;
    }

    case WM_KEYDOWN: {
      if (stage_ == Stage::Releasing) return 0;

      // Inline text entry keys
      if (stage_ == Stage::Editing && typingText_) {
        if (wParam == VK_ESCAPE) {
          CommitInlineText(false);
        } else if (wParam == VK_RETURN) {
          if ((GetKeyState(VK_SHIFT) & 0x8000) != 0) {
            typingBuffer_.push_back(L'\n');
            if (typingAnnoId_ != 0) annotations_.SetText(typingAnnoId_, typingBuffer_);
            InvalidateClientRect(ComputeSelectionDirtyRect(selection_), 12);
          } else {
            CommitInlineText(true);
          }
        } else if (wParam == VK_BACK && !typingBuffer_.empty()) {
          typingBuffer_.pop_back();
          if (typingAnnoId_ != 0) annotations_.SetText(typingAnnoId_, typingBuffer_);
          InvalidateClientRect(ComputeSelectionDirtyRect(selection_), 12);
        }
        return 0;
      }

      const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
      const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
      const bool firstPress = (lParam & (1LL << 30)) == 0;

      if (wParam == VK_ESCAPE) {
        if (toolsPopoverOpen_) {
          toolsPopoverOpen_ = false;
          InvalidateClientRect(toolsPopover_, 6);
          return 0;
        }
        if (eyedropperActive_) {
          eyedropperActive_ = false;
          BuildPropertyPill();
          InvalidateClientRect(propPillRect_, 6);
          return 0;
        }
        // Two-step Esc in Edit Stage (#9)
        if (stage_ == Stage::Editing && activeTool_ != ToolKind::Select) {
          const RECT oldProp = propPillRect_;
          activeTool_ = ToolKind::Select;
          BuildPropertyPill();
          InvalidateClientRect(oldProp, 6);
          InvalidateClientRect(dockRect_, 4);
          return 0;
        }
        Finish(FinishAction::Cancel);
        return 0;
      }

      // Edit Stage hotkeys
      if (stage_ == Stage::Editing) {
        if (ctrl && wParam == 'Z') {
          if (shift ? annotations_.Redo() : annotations_.Undo()) {
            InvalidateClientRect(ComputeSelectionDirtyRect(selection_), 12);
            InvalidateClientRect(dockRect_, 4);
          }
          return 0;
        }
        if (ctrl && wParam == 'Y') {
          if (annotations_.Redo()) {
            InvalidateClientRect(ComputeSelectionDirtyRect(selection_), 12);
            InvalidateClientRect(dockRect_, 4);
          }
          return 0;
        }
        if (ctrl && wParam == 'S') { BeginReleaseAnimation(FinishAction::SaveAs); return 0; }
        if ((ctrl && wParam == 'C') || wParam == VK_RETURN) {
          const FinishAction act = (wParam == VK_RETURN) ? CurrentAction() : FinishAction::Commit;
          BeginReleaseAnimation(act == FinishAction::Commit && request_.temporary
                                    ? FinishAction::CopyOnly : act);
          return 0;
        }
        if (wParam == VK_DELETE || wParam == VK_BACK) {
          if (const uint64_t selId = annotations_.SelectedId()) {
            annotations_.Remove(selId);
            InvalidateClientRect(ComputeSelectionDirtyRect(selection_), 12);
            InvalidateClientRect(dockRect_, 4);
          }
          return 0;
        }
        // Arrow keys: 1px nudge / Shift+Arrow 10px nudge / Ctrl+Arrow 1px resize
        if (wParam == VK_LEFT || wParam == VK_RIGHT || wParam == VK_UP || wParam == VK_DOWN) {
          const int step = shift ? 10 : 1;
          const int dx = (wParam == VK_LEFT ? -step : (wParam == VK_RIGHT ? step : 0));
          const int dy = (wParam == VK_UP ? -step : (wParam == VK_DOWN ? step : 0));
          const RECT prevSel = selection_;
          const RECT oldDock = dockRect_;
          const RECT oldProp = propPillRect_;
          RECT next = selection_;
          if (ctrl) {
            next.right = std::max(next.left + 8, next.right + dx);
            next.bottom = std::max(next.top + 8, next.bottom + dy);
          } else {
            OffsetRect(&next, dx, dy);
          }
          RECT clipped{};
          if (IntersectRect(&clipped, &next, &desktop_.bounds) && IsUsefulRect(clipped)) {
            selection_ = clipped;
            RefreshEditBase();
            BuildEditDock();
            InvalidateActiveTransition(selection_);
            InvalidateClientRect(oldDock, 12);
            InvalidateClientRect(oldProp, 12);
            InvalidateClientRect(dockRect_, 12);
            InvalidateClientRect(propPillRect_, 12);
          }
          return 0;
        }

        const RECT oldProp = propPillRect_;
        bool toolChanged = true;
        switch (wParam) {
          case 'V': activeTool_ = ToolKind::Select; break;
          case 'P': activeTool_ = ToolKind::Pen; break;
          case 'H': activeTool_ = ToolKind::Highlighter; break;
          case 'A': activeTool_ = lastArrowTool_; break;
          case 'L': activeTool_ = ToolKind::Line; break;
          case 'R': activeTool_ = lastShapeTool_; break;
          case 'T': activeTool_ = ToolKind::Text; break;
          case 'N': activeTool_ = ToolKind::StepBadge; break;
          case 'M': activeTool_ = lastPrivacyTool_; break;
          case 'X': activeTool_ = ToolKind::Eraser; break;
          case 'B': BeginReleaseAnimation(FinishAction::Beautify); return 0;
          case 'O': BeginReleaseAnimation(FinishAction::Ocr); return 0;
          case 'F': BeginReleaseAnimation(FinishAction::Pin); return 0;
          default:  toolChanged = false; break;
        }
        if (toolChanged) {
          BuildPropertyPill();
          InvalidateClientRect(oldProp, 6);
          InvalidateClientRect(dockRect_, 4);
          InvalidateClientRect(propPillRect_, 6);
        }
        return 0;
      }

      // Stage::Aiming hotkeys (conflict-free per #9)
      if (stage_ == Stage::Aiming) {
        if (wParam == VK_SHIFT && firstPress) {
          ToggleTemporary();
          shiftToggledThisHold_ = true;
        } else if (wParam == 'E' && firstPress) {
          ToggleEditStage();
        } else if (wParam >= '1' && wParam <= '8') {
          SelectMode(kModeDefs[wParam - '1'].mode);
        } else if (wParam == 'C' && firstPress) {
          if (shift) {
            if (shiftToggledThisHold_) {
              ToggleTemporary();
              shiftToggledThisHold_ = false;
            }
            CycleColorFormat();
          } else {
            CopyLoupeColor();
          }
        } else if (wParam == VK_TAB && firstPress) {
          CycleColorFormat();
        } else if (wParam == 'M' && firstPress) {
          rulerEnabled_ = !rulerEnabled_;
          if (rulerEnabled_) {
            currentRuler_ = MeasurePixelEdges(desktop_.image, cursorClient_.x, cursorClient_.y, 26);
            prevRulerDirty_ = ComputeRulerDirtyRect(currentRuler_);
            InvalidateClientRect(prevRulerDirty_, 8);
          } else {
            InvalidateClientRect(prevRulerDirty_, 8);
            prevRulerDirty_ = {};
          }
          InvalidateClientRect(modeBar_, 4);
        } else if (wParam == 'Z' && firstPress) {
          if (!IsRectEmpty(&prevLoupeRect_)) InvalidateClientRect(prevLoupeRect_, 12);
          loupeManual_ = !loupeManual_;
          prevLoupeRect_ = ComputeLoupeRect();
          if (!IsRectEmpty(&prevLoupeRect_)) InvalidateClientRect(prevLoupeRect_, 12);
        } else if (wParam == VK_UP) {
          StepSnapDepth(1);
        } else if (wParam == VK_DOWN) {
          StepSnapDepth(-1);
        }
      }
      return 0;
    }

    case WM_SYSKEYDOWN:
      if (wParam == VK_MENU) {
        SetAltHeld(true);
      } else if (wParam == VK_F4) {
        Finish(FinishAction::Cancel);
      } else if (stage_ == Stage::Aiming && wParam == 'C' && (lParam & (1LL << 30)) == 0) {
        CopyLoupeColor();
      } else if (stage_ == Stage::Aiming && wParam == VK_TAB && (lParam & (1LL << 30)) == 0) {
        CycleColorFormat();
      }
      return 0;

    case WM_SYSKEYUP:
      if (wParam == VK_MENU) {
        SetAltHeld(false);
      }
      return 0;

    case WM_SYSCHAR:
      // Swallow Alt+<key> system char so Windows never beeps or enters system menu loop.
      return 0;

    case WM_KEYUP:
      if (wParam == VK_SHIFT) shiftToggledThisHold_ = false;
      if (wParam == VK_MENU) SetAltHeld(false);
      return 0;

    case WM_SETCURSOR: {
      POINT cursor{};
      GetCursorPos(&cursor);
      ScreenToClient(window_, &cursor);
      LPCWSTR cur = IDC_CROSS;
      if (HitModeBar(cursor) || HitRecordPill(cursor) > 0 ||
          (toolsPopoverOpen_ && PtInRect(&toolsPopover_, cursor)) ||
          HitDockButton(cursor) >= 0 || HitPropControl(cursor) >= 0) {
        cur = IDC_HAND;
      } else if (HitDockGrip(cursor)) {
        cur = IDC_SIZEALL;
      } else if (stage_ == Stage::Editing) {
        const int sh = HitSelectionHandle(cursor);
        if (sh == 0 || sh == 4) cur = IDC_SIZENWSE;
        else if (sh == 2 || sh == 6) cur = IDC_SIZENESW;
        else if (sh == 1 || sh == 5) cur = IDC_SIZENS;
        else if (sh == 3 || sh == 7) cur = IDC_SIZEWE;
        else if (activeTool_ == ToolKind::Select) cur = IDC_ARROW;
        else if (IsTextTool(activeTool_)) cur = IDC_IBEAM;
      }
      SetCursor(LoadCursorW(nullptr, cur));
      return TRUE;
    }

    case WM_NCDESTROY:
      KillTimer(window_, kReleaseTimerId);
      KillTimer(window_, kStatusTimerId);
      KillTimer(window_, kCaretTimerId);
      KillTimer(window_, kScrollProbeTimerId);
      return DefWindowProcW(window_, message, wParam, lParam);
  }
  return DefWindowProcW(window_, message, wParam, lParam);
}

}  // namespace feather
