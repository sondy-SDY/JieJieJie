#include "glass_ui.h"
#include "i18n.h"
#include "theme.h"
#include <dwmapi.h>

namespace feather {
namespace {

constexpr wchar_t kTrayMenuClass[] = L"FeatherShot.GlassTrayMenu";
constexpr wchar_t kPreviewClass[] = L"FeatherShot.CapturePreview";

constexpr DWORD kDwmwaUseImmersiveDarkMode = 20;
constexpr DWORD kDwmwaWindowCornerPreference = 33;
constexpr DWORD kDwmwaSystemBackdropType = 38;
constexpr DWORD kWdaExcludeFromCapture = 0x00000011;

struct AccentPolicy {
  int state;
  int flags;
  DWORD color;
  int animation;
};

struct CompositionAttributeData {
  int attribute;
  void* data;
  size_t size;
};

using SetWindowCompositionAttributeFn = BOOL(WINAPI*)(HWND, CompositionAttributeData*);

Gdiplus::Color Opaque(Gdiplus::Color color) {
  return Gdiplus::Color(255, color.GetR(), color.GetG(), color.GetB());
}

void DrawTextPx(Gdiplus::Graphics& graphics, std::wstring_view value,
                const Gdiplus::RectF& rect, float pixelSize, Gdiplus::Color color,
                Gdiplus::FontStyle style = Gdiplus::FontStyleRegular,
                Gdiplus::StringAlignment alignment = Gdiplus::StringAlignmentNear,
                const wchar_t* fontFamily = nullptr) {
  Gdiplus::Font font(fontFamily ? fontFamily : UiFontFamily(),
                     pixelSize, style, Gdiplus::UnitPixel);
  Gdiplus::StringFormat format;
  format.SetAlignment(alignment);
  format.SetLineAlignment(Gdiplus::StringAlignmentCenter);
  format.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
  format.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
  std::wstring copy(value);
  Gdiplus::SolidBrush brush(color);
  graphics.DrawString(copy.c_str(), static_cast<INT>(copy.size()), &font, rect, &format, &brush);
}

void PaintGlassSurface(Gdiplus::Graphics& graphics, const Gdiplus::RectF& bounds, float radius) {
  const auto& theme = CurrentTheme();
  graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
  auto path = CreateThemePath(bounds, radius, theme.chamfered);
  Gdiplus::LinearGradientBrush background(
      Gdiplus::PointF(bounds.X, bounds.Y),
      Gdiplus::PointF(bounds.GetRight(), bounds.GetBottom()),
      theme.bgGradientStart, theme.bgGradientEnd);
  graphics.FillPath(&background, path.get());
  Gdiplus::Pen border(theme.borderColor, 1.0f);
  graphics.DrawPath(&border, path.get());
  const float inset = theme.chamfered ? radius + 4.0f : 18.0f;
  if (bounds.Width > inset * 2.0f) {
    Gdiplus::Pen shine(theme.topShineColor, 1.0f);
    graphics.DrawLine(&shine, bounds.X + inset, bounds.Y + 0.5f,
                      bounds.GetRight() - inset, bounds.Y + 0.5f);
  }
}

void PaintBuffered(HWND window, const std::function<void(Gdiplus::Graphics&, int, int)>& draw) {
  PAINTSTRUCT paint{};
  HDC target = BeginPaint(window, &paint);
  RECT client{};
  GetClientRect(window, &client);
  const int width = RectWidth(client), height = RectHeight(client);
  if (width > 0 && height > 0) {
    HDC buffer = CreateCompatibleDC(target);
    HBITMAP bitmap = CreateCompatibleBitmap(target, width, height);
    HGDIOBJ old = SelectObject(buffer, bitmap);
    {
      Gdiplus::Graphics graphics(buffer);
      graphics.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);
      draw(graphics, width, height);
    }
    BitBlt(target, 0, 0, width, height, buffer, 0, 0, SRCCOPY);
    SelectObject(buffer, old);
    DeleteObject(bitmap);
    DeleteDC(buffer);
  }
  EndPaint(window, &paint);
}

void PresentLayeredArgb(HWND window, int width, int height,
                        const std::function<void(Gdiplus::Graphics&)>& draw) {
  if (width <= 0 || height <= 0) return;
  BITMAPINFO info{};
  info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  info.bmiHeader.biWidth = width;
  info.bmiHeader.biHeight = -height;
  info.bmiHeader.biPlanes = 1;
  info.bmiHeader.biBitCount = 32;
  info.bmiHeader.biCompression = BI_RGB;
  void* bits = nullptr;
  HDC screen = GetDC(nullptr);
  HDC mem = CreateCompatibleDC(screen);
  HBITMAP dib = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
  HGDIOBJ old = dib ? SelectObject(mem, dib) : nullptr;
  if (dib && bits) {
    std::memset(bits, 0, static_cast<size_t>(width) * static_cast<size_t>(height) * 4);
    {
      Gdiplus::Bitmap canvas(width, height, width * 4, PixelFormat32bppPARGB,
                             static_cast<BYTE*>(bits));
      Gdiplus::Graphics graphics(&canvas);
      graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
      graphics.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
      draw(graphics);
    }
    SIZE sz{width, height};
    POINT src{0, 0};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    UpdateLayeredWindow(window, screen, nullptr, &sz, mem, &src, 0, &blend, ULW_ALPHA);
  }
  if (old) SelectObject(mem, old);
  if (dib) DeleteObject(dib);
  DeleteDC(mem);
  ReleaseDC(nullptr, screen);
}

void RegisterGlassClass(HINSTANCE instance, const wchar_t* name, WNDPROC proc) {
  WNDCLASSEXW cls{sizeof(cls)};
  cls.style = CS_DBLCLKS;
  cls.hInstance = instance;
  cls.lpfnWndProc = proc;
  cls.lpszClassName = name;
  cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  cls.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
  RegisterClassExW(&cls);
}

// ---------------------------------------------------------------------------
// Shared JJJ Glass Context Menu (supports icons, shortcuts, checkmarks,
// color swatches, disabled states, nested submenus & full keyboard nav)
// ---------------------------------------------------------------------------

struct GlassMenuState {
  HINSTANCE instance{};
  HWND owner{};
  HWND window{};
  GlassMenuState* parent{};
  GlassMenuState* child{};
  int openedChildIndex{-1};
  std::vector<GlassMenuItem> items;
  std::vector<RECT> hitRects;
  GlassMenuOptions options;
  int logicalWidth{248};
  int logicalHeight{0};
  int headerHeight{0};
  int hover{-1};
  float scale{1.0f};
  bool layered{false};
  int shadowPad{0};
};

constexpr int kMenuRowHeight = 32;
constexpr int kMenuSepHeight = 9;
constexpr int kMenuHeaderHeight = 50;
constexpr UINT_PTR kSubmenuTimerId = 41;

std::vector<HWND> g_activeMenus;
bool g_dismissingMenus = false;

bool IsActiveMenuWindow(HWND hwnd) {
  return hwnd && std::find(g_activeMenus.begin(), g_activeMenus.end(), hwnd) != g_activeMenus.end();
}

void DismissAllMenusNow() {
  if (g_dismissingMenus) return;
  g_dismissingMenus = true;
  auto snapshot = g_activeMenus;
  g_activeMenus.clear();
  for (auto it = snapshot.rbegin(); it != snapshot.rend(); ++it) {
    if (IsWindow(*it)) DestroyWindow(*it);
  }
  g_dismissingMenus = false;
}

void ComputeMenuLayout(GlassMenuState& state) {
  state.headerHeight = state.options.showHeader ? kMenuHeaderHeight : 8;
  int maxLabelChars = 14;
  int maxShortcutChars = 0;
  bool anySubmenu = false;
  for (const auto& item : state.items) {
    if (item.separator) continue;
    int weighted = 0;
    for (wchar_t ch : item.label) weighted += (ch > 0x7f) ? 2 : 1;
    maxLabelChars = std::max(maxLabelChars, weighted);
    maxShortcutChars = std::max(maxShortcutChars, static_cast<int>(item.shortcut.size()));
    if (!item.children.empty()) anySubmenu = true;
  }
  const int shortcutPx = maxShortcutChars > 0 ? std::max(104, maxShortcutChars * 8 + 16) : 0;
  const int estimated = 64 + maxLabelChars * 7 + (shortcutPx > 0 ? shortcutPx + 12 : 0) +
                        (anySubmenu ? 16 : 0);
  state.logicalWidth = std::clamp(std::max(state.options.minWidth, estimated), 210, 390);

  state.hitRects.clear();
  int y = state.headerHeight;
  for (const auto& item : state.items) {
    if (item.separator) {
      state.hitRects.push_back(RECT{});
      y += kMenuSepHeight;
    } else {
      state.hitRects.push_back(RECT{8, y, state.logicalWidth - 8, y + kMenuRowHeight});
      y += kMenuRowHeight;
    }
  }
  state.logicalHeight = y + 8;
}

void DrawGlassMenuContent(GlassMenuState& state, Gdiplus::Graphics& graphics) {
  const auto& theme = CurrentTheme();
  const float pad = static_cast<float>(state.shadowPad);
  const float w = static_cast<float>(state.logicalWidth);
  const float h = static_cast<float>(state.logicalHeight);

  graphics.ScaleTransform(state.scale, state.scale);
  if (state.layered) {
    graphics.TranslateTransform(pad, pad);
    // Soft multi-pass shadow for layered CyberHud / Win10 popups.
    for (int i = 3; i >= 1; --i) {
      const float expand = static_cast<float>(i * 2);
      auto sp = CreateThemePath(
          Gdiplus::RectF(-expand * 0.4f, expand * 0.6f, w + expand * 0.8f, h + expand * 0.8f),
          theme.panelRadius + expand * 0.3f, theme.chamfered);
      Gdiplus::SolidBrush sb(Gdiplus::Color(static_cast<BYTE>(28 - i * 6), 0, 0, 0));
      graphics.FillPath(&sb, sp.get());
    }
  }

  PaintGlassSurface(graphics, Gdiplus::RectF(0.5f, 0.5f, w - 1.0f, h - 1.0f), theme.panelRadius);

  if (state.options.showHeader) {
    DrawBrandMark(graphics, Gdiplus::RectF(14.0f, 12.0f, 24.0f, 24.0f), theme);
    DrawTextPx(graphics,
               state.options.headerTitle.empty() ? BrandName() : std::wstring_view(state.options.headerTitle),
               Gdiplus::RectF(44.0f, 8.0f, w - 72.0f, 20.0f), 13.5f,
               theme.textPrimary, Gdiplus::FontStyleBold);
    DrawTextPx(graphics,
               state.options.headerSubtitle.empty() ? BrandTagline() : std::wstring_view(state.options.headerSubtitle),
               Gdiplus::RectF(44.0f, 27.0f, w - 72.0f, 15.0f), 10.5f,
               theme.textMuted);
    if (state.options.showLiveDot) {
      Gdiplus::SolidBrush live(theme.statusDotActive);
      graphics.FillEllipse(&live, w - 22.0f, 20.0f, 6.0f, 6.0f);
    }
    Gdiplus::Pen headerSep(theme.borderSubtle, 1.0f);
    graphics.DrawLine(&headerSep, 14.0f, static_cast<float>(state.headerHeight - 2),
                      w - 14.0f, static_cast<float>(state.headerHeight - 2));
  }

  for (size_t i = 0; i < state.items.size(); ++i) {
    const auto& item = state.items[i];
    if (item.separator) {
      int y = state.headerHeight;
      for (size_t n = 0; n < i; ++n) y += state.items[n].separator ? kMenuSepHeight : kMenuRowHeight;
      Gdiplus::Pen line(theme.borderSubtle, 1.0f);
      graphics.DrawLine(&line, 14.0f, static_cast<float>(y + kMenuSepHeight / 2),
                        w - 14.0f, static_cast<float>(y + kMenuSepHeight / 2));
      continue;
    }

    const RECT& r = state.hitRects[i];
    const bool hovered = (state.hover == static_cast<int>(i) || state.openedChildIndex == static_cast<int>(i)) &&
                         item.enabled;
    if (hovered || item.emphasized) {
      auto pill = CreateThemePath(
          Gdiplus::RectF(static_cast<float>(r.left), static_cast<float>(r.top + 1),
                         static_cast<float>(RectWidth(r)), static_cast<float>(RectHeight(r) - 2)),
          theme.buttonRadius, theme.chamfered);
      Gdiplus::Color fillColor = hovered ? theme.surfaceHover
          : Gdiplus::Color(theme.isLight ? 22 : 28, theme.accentPrimary.GetR(),
                           theme.accentPrimary.GetG(), theme.accentPrimary.GetB());
      Gdiplus::SolidBrush selected(fillColor);
      graphics.FillPath(&selected, pill.get());
    }

    const Gdiplus::Color iconColor = !item.enabled ? theme.textMuted
        : (hovered || item.emphasized ? theme.textAccent : theme.textSecondary);
    const Gdiplus::RectF iconBox(static_cast<float>(r.left + 10),
                                 static_cast<float>(r.top + (kMenuRowHeight - 15) / 2), 15.0f, 15.0f);
    if (item.swatchColor.GetA() > 0) {
      Gdiplus::SolidBrush swatch(item.swatchColor);
      graphics.FillEllipse(&swatch, iconBox.X + 1.5f, iconBox.Y + 1.5f, 12.0f, 12.0f);
      Gdiplus::Pen rim(theme.borderColor, 1.0f);
      graphics.DrawEllipse(&rim, iconBox.X + 1.5f, iconBox.Y + 1.5f, 12.0f, 12.0f);
    } else if (item.checked) {
      DrawUiIcon(graphics, UiIcon::Check, iconBox, theme.textAccent, 1.55f);
    } else if (item.hasIcon) {
      DrawUiIcon(graphics, item.icon, iconBox, iconColor, 1.35f);
    }

    const float rightReserve = !item.children.empty() ? 24.0f
        : (item.shortcut.empty() ? 12.0f : 134.0f);
    const Gdiplus::Color labelColor = item.enabled ? theme.textPrimary : theme.textMuted;
    DrawTextPx(graphics, item.label,
               Gdiplus::RectF(static_cast<float>(r.left + 33), static_cast<float>(r.top),
                              static_cast<float>(RectWidth(r)) - 33.0f - rightReserve,
                              static_cast<float>(kMenuRowHeight)),
               12.5f, labelColor,
               item.emphasized ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular);

    if (!item.children.empty()) {
      const Gdiplus::RectF chev(static_cast<float>(r.right - 20),
                                static_cast<float>(r.top + (kMenuRowHeight - 12) / 2), 12.0f, 12.0f);
      DrawUiIcon(graphics, UiIcon::ChevronRight, chev, theme.textMuted, 1.4f);
    } else if (!item.shortcut.empty()) {
      DrawTextPx(graphics, item.shortcut,
                 Gdiplus::RectF(static_cast<float>(r.right - 138), static_cast<float>(r.top),
                                128.0f, static_cast<float>(kMenuRowHeight)),
                 10.5f, theme.textMuted, Gdiplus::FontStyleRegular,
                 Gdiplus::StringAlignmentFar, MonoFontFamily());
    }
  }
}

void RepaintGlassMenu(GlassMenuState& state) {
  if (state.layered) {
    RECT rc{};
    GetWindowRect(state.window, &rc);
    PresentLayeredArgb(state.window, RectWidth(rc), RectHeight(rc),
                       [&](Gdiplus::Graphics& g) { DrawGlassMenuContent(state, g); });
  } else {
    InvalidateRect(state.window, nullptr, FALSE);
  }
}

void CloseChildSubmenu(GlassMenuState& state) {
  if (state.child) {
    GlassMenuState* child = state.child;
    state.child = nullptr;
    state.openedChildIndex = -1;
    if (IsWindow(child->window)) DestroyWindow(child->window);
  }
}

HWND SpawnMenuWindow(HINSTANCE instance, HWND owner, POINT anchor,
                     std::vector<GlassMenuItem> items, GlassMenuOptions options,
                     GlassMenuState* parent);

void OpenSubmenuForIndex(GlassMenuState& state, int index, bool focusChild) {
  if (index < 0 || index >= static_cast<int>(state.items.size())) return;
  const auto& item = state.items[static_cast<size_t>(index)];
  if (!item.enabled || item.children.empty()) {
    CloseChildSubmenu(state);
    return;
  }
  if (state.openedChildIndex == index && state.child && IsWindow(state.child->window)) {
    if (focusChild) SetForegroundWindow(state.child->window);
    return;
  }
  CloseChildSubmenu(state);
  RECT parentWin{};
  GetWindowRect(state.window, &parentWin);
  const RECT& row = state.hitRects[static_cast<size_t>(index)];
  POINT anchor{
      parentWin.right - static_cast<LONG>(std::round(state.shadowPad * state.scale)) - 2,
      parentWin.top + static_cast<LONG>(std::round((row.top + state.shadowPad) * state.scale))};
  GlassMenuOptions childOpts = state.options;
  childOpts.showHeader = false;
  childOpts.alignBottomRight = false;
  childOpts.minWidth = 216;
  HWND childHwnd = SpawnMenuWindow(state.instance, state.owner, anchor, item.children,
                                   std::move(childOpts), &state);
  if (childHwnd) {
    state.child = reinterpret_cast<GlassMenuState*>(GetWindowLongPtrW(childHwnd, GWLP_USERDATA));
    state.openedChildIndex = index;
    RepaintGlassMenu(state);
    if (focusChild) SetForegroundWindow(childHwnd);
  }
}

void TriggerMenuItem(GlassMenuState& state, int index) {
  if (index < 0 || index >= static_cast<int>(state.items.size())) return;
  const auto& item = state.items[static_cast<size_t>(index)];
  if (item.separator || !item.enabled) return;
  if (!item.children.empty()) {
    OpenSubmenuForIndex(state, index, true);
    return;
  }
  const UINT cmd = item.command;
  auto callback = state.options.onCommand;
  const UINT msg = state.options.commandMessage;
  HWND owner = state.owner;
  DismissAllMenusNow();
  if (cmd != 0) {
    if (callback) callback(cmd);
    else if (owner && IsWindow(owner)) PostMessageW(owner, msg, cmd, 0);
  }
}

LRESULT CALLBACK GlassMenuProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
  auto* state = reinterpret_cast<GlassMenuState*>(GetWindowLongPtrW(window, GWLP_USERDATA));
  if (message == WM_NCCREATE) {
    state = static_cast<GlassMenuState*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
    state->window = window;
    SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
  }
  if (!state) return DefWindowProcW(window, message, wParam, lParam);

  switch (message) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT:
      if (!state->layered) {
        PaintBuffered(window, [&](Gdiplus::Graphics& g, int, int) {
          DrawGlassMenuContent(*state, g);
        });
      } else {
        PAINTSTRUCT ps{};
        BeginPaint(window, &ps);
        EndPaint(window, &ps);
      }
      return 0;
    case WM_MOUSEMOVE: {
      const float x = GET_X_LPARAM(lParam) / state->scale - static_cast<float>(state->shadowPad);
      const float y = GET_Y_LPARAM(lParam) / state->scale - static_cast<float>(state->shadowPad);
      POINT point{static_cast<LONG>(x), static_cast<LONG>(y)};
      int next = -1;
      for (size_t i = 0; i < state->hitRects.size(); ++i) {
        if (!state->items[i].separator && state->items[i].enabled &&
            PtInRect(&state->hitRects[i], point)) {
          next = static_cast<int>(i);
          break;
        }
      }
      if (next != state->hover) {
        state->hover = next;
        RepaintGlassMenu(*state);
        KillTimer(window, kSubmenuTimerId);
        if (next >= 0 && !state->items[static_cast<size_t>(next)].children.empty()) {
          SetTimer(window, kSubmenuTimerId, 150, nullptr);
        } else if (state->child) {
          SetTimer(window, kSubmenuTimerId, 200, nullptr);
        }
      }
      TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, window, 0};
      TrackMouseEvent(&track);
      return 0;
    }
    case WM_TIMER:
      if (wParam == kSubmenuTimerId) {
        KillTimer(window, kSubmenuTimerId);
        if (state->hover >= 0 &&
            !state->items[static_cast<size_t>(state->hover)].children.empty()) {
          OpenSubmenuForIndex(*state, state->hover, false);
        } else if (state->hover >= 0) {
          CloseChildSubmenu(*state);
          RepaintGlassMenu(*state);
        }
      }
      return 0;
    case WM_MOUSELEAVE:
      if (state->hover != state->openedChildIndex) {
        state->hover = state->openedChildIndex;
        RepaintGlassMenu(*state);
      }
      return 0;
    case WM_LBUTTONUP: {
      const float x = GET_X_LPARAM(lParam) / state->scale - static_cast<float>(state->shadowPad);
      const float y = GET_Y_LPARAM(lParam) / state->scale - static_cast<float>(state->shadowPad);
      POINT point{static_cast<LONG>(x), static_cast<LONG>(y)};
      for (size_t i = 0; i < state->hitRects.size(); ++i) {
        if (!state->items[i].separator && PtInRect(&state->hitRects[i], point)) {
          TriggerMenuItem(*state, static_cast<int>(i));
          return 0;
        }
      }
      DismissAllMenusNow();
      return 0;
    }
    case WM_ACTIVATE:
      if (LOWORD(wParam) == WA_INACTIVE) {
        HWND activated = reinterpret_cast<HWND>(lParam);
        if (!IsActiveMenuWindow(activated)) {
          DismissAllMenusNow();
        }
      }
      return 0;
    case WM_KEYDOWN:
      if (wParam == VK_ESCAPE) {
        if (state->parent) {
          HWND parentHwnd = state->parent->window;
          CloseChildSubmenu(*state->parent);
          if (IsWindow(parentHwnd)) SetForegroundWindow(parentHwnd);
        } else {
          DismissAllMenusNow();
        }
      } else if (wParam == VK_LEFT && state->parent) {
        HWND parentHwnd = state->parent->window;
        CloseChildSubmenu(*state->parent);
        if (IsWindow(parentHwnd)) SetForegroundWindow(parentHwnd);
      } else if (wParam == VK_RIGHT && state->hover >= 0 &&
                 !state->items[static_cast<size_t>(state->hover)].children.empty()) {
        OpenSubmenuForIndex(*state, state->hover, true);
      } else if (wParam == VK_UP || wParam == VK_DOWN) {
        const int count = static_cast<int>(state->items.size());
        int next = state->hover < 0 ? (wParam == VK_UP ? 0 : -1) : state->hover;
        for (int attempt = 0; attempt < count; ++attempt) {
          next = (next + count + (wParam == VK_UP ? -1 : 1)) % count;
          const auto& cand = state->items[static_cast<size_t>(next)];
          if (!cand.separator && cand.enabled && (cand.command != 0 || !cand.children.empty())) {
            state->hover = next;
            RepaintGlassMenu(*state);
            break;
          }
        }
      } else if ((wParam == VK_RETURN || wParam == VK_SPACE) && state->hover >= 0) {
        TriggerMenuItem(*state, state->hover);
      }
      return 0;
    case WM_NCDESTROY:
      KillTimer(window, kSubmenuTimerId);
      if (state->parent && state->parent->child == state) {
        state->parent->child = nullptr;
        state->parent->openedChildIndex = -1;
      }
      g_activeMenus.erase(std::remove(g_activeMenus.begin(), g_activeMenus.end(), window),
                          g_activeMenus.end());
      SetWindowLongPtrW(window, GWLP_USERDATA, 0);
      delete state;
      return DefWindowProcW(window, message, wParam, lParam);
  }
  return DefWindowProcW(window, message, wParam, lParam);
}

HWND SpawnMenuWindow(HINSTANCE instance, HWND owner, POINT anchor,
                     std::vector<GlassMenuItem> items, GlassMenuOptions options,
                     GlassMenuState* parent) {
  RegisterGlassClass(instance, kTrayMenuClass, GlassMenuProc);
  auto* state = new GlassMenuState;
  state->instance = instance;
  state->owner = owner;
  state->parent = parent;
  state->items = std::move(items);
  state->options = std::move(options);
  ComputeMenuLayout(*state);

  const auto& theme = CurrentTheme();
  const bool useLayered = theme.chamfered || !IsWindows11OrLater();
  state->layered = useLayered;
  state->shadowPad = useLayered ? 8 : 0;

  HMONITOR hmon = MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST);
  MONITORINFO monitor{sizeof(monitor)};
  GetMonitorInfoW(hmon, &monitor);
  const int totalLogicalW = state->logicalWidth + state->shadowPad * 2;
  const int totalLogicalH = state->logicalHeight + state->shadowPad * 2;
  state->scale = std::min({
      static_cast<float>(EffectiveMonitorDpi(hmon)) / 96.0f,
      static_cast<float>(RectWidth(monitor.rcWork) - 16) / totalLogicalW,
      static_cast<float>(RectHeight(monitor.rcWork) - 16) / totalLogicalH});
  const int width = static_cast<int>(std::round(totalLogicalW * state->scale));
  const int height = static_cast<int>(std::round(totalLogicalH * state->scale));

  int x = anchor.x;
  int y = anchor.y;
  if (state->options.alignBottomRight) {
    x = anchor.x - width + static_cast<int>(std::round((16 + state->shadowPad) * state->scale));
    y = anchor.y - height + static_cast<int>(std::round((8 + state->shadowPad) * state->scale));
  } else if (parent) {
    // Flip left if submenu overflows monitor right edge.
    if (x + width > monitor.rcWork.right - 6) {
      RECT parentWin{};
      GetWindowRect(parent->window, &parentWin);
      x = parentWin.left - width + static_cast<int>(std::round(state->shadowPad * state->scale)) + 2;
    }
    y -= static_cast<int>(std::round(state->shadowPad * state->scale));
  } else {
    x -= static_cast<int>(std::round(state->shadowPad * state->scale));
    y -= static_cast<int>(std::round(state->shadowPad * state->scale));
  }
  x = std::clamp(x, static_cast<int>(monitor.rcWork.left + 6),
                 static_cast<int>(monitor.rcWork.right - width - 6));
  y = std::clamp(y, static_cast<int>(monitor.rcWork.top + 6),
                 static_cast<int>(monitor.rcWork.bottom - height - 6));

  DWORD exStyle = WS_EX_TOPMOST | WS_EX_TOOLWINDOW;
  if (useLayered) exStyle |= WS_EX_LAYERED;
  HWND window = CreateWindowExW(exStyle, kTrayMenuClass, kAppName,
      WS_POPUP, x, y, width, height, owner, nullptr, instance, state);
  if (!window) {
    delete state;
    return nullptr;
  }
  g_activeMenus.push_back(window);
  if (useLayered) {
    RepaintGlassMenu(*state);
  } else {
    ApplyWindowBackdrop(window, WindowBackdrop::Acrylic, !theme.isLight);
    ApplyWindowCornerPreference(window, theme.panelRadius <= 8.0f
                                            ? WindowCornerStyle::RoundSmall
                                            : WindowCornerStyle::Round);
  }
  ShowWindow(window, SW_SHOWNORMAL);
  if (!parent) SetForegroundWindow(window);
  return window;
}

// ---------------------------------------------------------------------------
// Preview Toast Card v2 (344px logical width, studio row + utility row +
// Copy As glass menu + QR quick pill + 10s smooth countdown progress hairline)
// ---------------------------------------------------------------------------

struct PreviewState {
  HINSTANCE instance{};
  HWND window{};
  HBITMAP thumbnail{};
  int thumbnailWidth{};
  int thumbnailHeight{};
  int thumbStageHeight{};
  int sourceWidth{};
  int sourceHeight{};
  CapturePreviewOptions options;
  CapturePreviewCallbacks callbacks;
  fs::path bridgePath;
  Image image;
  float scale{1.0f};
  HFONT font{};
  HFONT boldFont{};
  int logicalHeight{0};
  int thumbTop{0};
  int qrRowTop{0};
  RECT qrCopyRect{};
  RECT qrOpenRect{};
  bool hasQrRow{false};
  bool hoverThumb{false};
  bool paused{false};
  bool menuOpen{false};
  int elapsedMs{0};
  ULONGLONG lastTickMs{0};
};

constexpr int kPreviewWidth = 344;
constexpr UINT_PTR kPreviewTickTimerId = 1;
constexpr int kPreviewTickIntervalMs = 50;

enum PreviewCommand : int {
  PreviewAnnotate = 201,
  PreviewBeautify,
  PreviewPin,
  PreviewOcrAi,
  PreviewCopyImage,
  PreviewSaveAs,
  PreviewCopyAs,
  PreviewHistory,
  PreviewCopyPath = 220,
  PreviewCopyWsl,
  PreviewCopyMarkdown,
  PreviewCopyBase64,
  PreviewOcrRun,
  PreviewAiRun
};

bool IsHttpUrl(std::wstring_view s) {
  return s.rfind(L"http://", 0) == 0 || s.rfind(L"https://", 0) == 0;
}

void PreviewStatus(PreviewState& state, std::wstring status) {
  state.options.status = std::move(status);
  state.elapsedMs = 0;
  state.lastTickMs = GetTickCount64();
  InvalidateRect(state.window, nullptr, FALSE);
}

fs::path EnsurePreviewFilePath(PreviewState& state) {
  if (!state.options.savedPath.empty()) return state.options.savedPath;
  if (state.bridgePath.empty()) state.bridgePath = SaveClipboardBridge(state.image);
  return state.bridgePath;
}

void ExecuteCopyAsCommand(PreviewState& state, UINT cmd) {
  if (cmd == PreviewCopyPath || cmd == PreviewCopyWsl || cmd == PreviewCopyMarkdown) {
    const fs::path path = EnsurePreviewFilePath(state);
    if (path.empty()) {
      PreviewStatus(state, std::wstring(Tr(StrId::PreviewTempFailed)));
      return;
    }
    std::wstring text;
    StrId okMsg = StrId::PreviewPathCopied;
    if (cmd == PreviewCopyWsl) {
      text = WslPathForWindowsPath(path);
      okMsg = StrId::PreviewWslCopied;
      if (text.empty()) {
        PreviewStatus(state, std::wstring(Tr(StrId::PreviewWslFailed)));
        return;
      }
    } else if (cmd == PreviewCopyMarkdown) {
      std::wstring fwd = path.wstring();
      std::replace(fwd.begin(), fwd.end(), L'\\', L'/');
      text = L"![JJJ](" + fwd + L")";
      okMsg = StrId::PreviewMarkdownCopied;
    } else {
      text = path.wstring();
    }
    PreviewStatus(state, CopyTextToClipboard(state.window, text)
                             ? std::wstring(Tr(okMsg))
                             : std::wstring(Tr(StrId::PreviewClipboardBusy)));
  } else if (cmd == PreviewCopyBase64) {
    const std::wstring uri = EncodePngDataUri(state.image);
    PreviewStatus(state, !uri.empty() && CopyTextToClipboard(state.window, uri)
                             ? std::wstring(Tr(StrId::PreviewBase64Copied))
                             : std::wstring(Tr(StrId::PreviewClipboardBusy)));
  } else if (cmd == PreviewOcrRun && state.callbacks.onOcr) {
    Image copy = state.image;
    auto cb = state.callbacks.onOcr;
    DestroyWindow(state.window);
    cb(copy);
  } else if (cmd == PreviewAiRun && state.callbacks.onAiVision) {
    Image copy = state.image;
    auto cb = state.callbacks.onAiVision;
    DestroyWindow(state.window);
    cb(copy);
  }
}

void PreviewAction(PreviewState& state, int command) {
  state.elapsedMs = 0;
  state.lastTickMs = GetTickCount64();
  switch (command) {
    case PreviewCopyImage:
      PreviewStatus(state, CopyImageToClipboard(state.window, state.image)
                               ? std::wstring(Tr(StrId::PreviewImageCopied))
                               : std::wstring(Tr(StrId::PreviewClipboardBusy)));
      break;
    case PreviewSaveAs: {
      state.paused = true;
      wchar_t file[32768]{};
      const std::wstring suggested = state.options.savedPath.empty()
          ? TimestampFileName(state.options.format) : state.options.savedPath.wstring();
      wcsncpy_s(file, suggested.c_str(), _TRUNCATE);
      OPENFILENAMEW dialog{sizeof(dialog)};
      dialog.hwndOwner = state.window;
      dialog.lpstrFilter = L"PNG (*.png)\0*.png\0JPEG (*.jpg)\0*.jpg;*.jpeg\0BMP (*.bmp)\0*.bmp\0TIFF (*.tif)\0*.tif;*.tiff\0\0";
      dialog.nFilterIndex = state.options.format == ImageFormat::Jpeg ? 2
          : (state.options.format == ImageFormat::Bmp ? 3
          : (state.options.format == ImageFormat::Tiff ? 4 : 1));
      dialog.lpstrFile = file;
      dialog.nMaxFile = _countof(file);
      dialog.lpstrDefExt = L"png";
      dialog.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
      if (GetSaveFileNameW(&dialog)) {
        ImageFormat fmt = ImageFormat::Png;
        if (dialog.nFilterIndex == 2) fmt = ImageFormat::Jpeg;
        else if (dialog.nFilterIndex == 3) fmt = ImageFormat::Bmp;
        else if (dialog.nFilterIndex == 4) fmt = ImageFormat::Tiff;
        else fmt = ParseImageFormat(fs::path(file).extension().wstring());
        if (SaveImage(state.image, file, fmt, 92)) {
          state.options.savedPath = file;
          state.options.format = fmt;
          std::error_code ec;
          state.options.fileSizeBytes = fs::file_size(file, ec);
          PreviewStatus(state, std::wstring(Tr(StrId::PreviewSavedKeepClipboard)));
        } else {
          PreviewStatus(state, std::wstring(Tr(StrId::PreviewSaveFailed)));
        }
      }
      state.paused = false;
      state.lastTickMs = GetTickCount64();
      break;
    }
    case PreviewCopyAs: {
      HWND btn = GetDlgItem(state.window, PreviewCopyAs);
      RECT btnRect{};
      if (btn) GetWindowRect(btn, &btnRect);
      POINT anchor{btnRect.left, btnRect.top - 4};
      std::vector<GlassMenuItem> items = {
          {PreviewCopyPath, UiIcon::Folder, true, std::wstring(Tr(StrId::ActionCopyPath)), L""},
          {PreviewCopyWsl, UiIcon::Monitor, true, std::wstring(Tr(StrId::ActionCopyWslPath)), L""},
          {PreviewCopyMarkdown, UiIcon::Text, true, std::wstring(Tr(StrId::ActionCopyMarkdown)), L""},
          {PreviewCopyBase64, UiIcon::CopyAs, true, std::wstring(Tr(StrId::ActionCopyBase64)), L""},
      };
      GlassMenuOptions opts;
      opts.minWidth = 216;
      opts.commandMessage = WM_COMMAND;
      opts.onCommand = [hwnd = state.window](UINT cmd) {
        if (IsWindow(hwnd)) {
          if (auto* st = reinterpret_cast<PreviewState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA))) {
            st->menuOpen = false;
            ExecuteCopyAsCommand(*st, cmd);
          }
        }
      };
      state.menuOpen = true;
      ShowGlassContextMenu(state.instance, state.window, anchor, std::move(items), std::move(opts));
      break;
    }
    case PreviewHistory:
      if (state.callbacks.onOpenHistory) {
        auto cb = state.callbacks.onOpenHistory;
        DestroyWindow(state.window);
        cb();
      } else {
        ExecuteCopyAsCommand(state, PreviewCopyPath);
      }
      break;
    case PreviewAnnotate:
      if (state.callbacks.onAnnotate) {
        Image copy = state.image;
        auto cb = state.callbacks.onAnnotate;
        DestroyWindow(state.window);
        cb(copy);
      }
      break;
    case PreviewBeautify:
      if (state.callbacks.onBeautify) {
        Image copy = state.image;
        auto cb = state.callbacks.onBeautify;
        DestroyWindow(state.window);
        cb(copy);
      }
      break;
    case PreviewPin:
      if (state.callbacks.onPin) {
        Image copy = state.image;
        auto cb = state.callbacks.onPin;
        DestroyWindow(state.window);
        cb(copy);
      }
      break;
    case PreviewOcrAi:
      if (state.callbacks.onOcr && state.callbacks.onAiVision) {
        HWND btn = GetDlgItem(state.window, PreviewOcrAi);
        RECT btnRect{};
        if (btn) GetWindowRect(btn, &btnRect);
        POINT anchor{btnRect.left, btnRect.top - 4};
        std::vector<GlassMenuItem> items = {
            {PreviewOcrRun, UiIcon::Ocr, true, std::wstring(Tr(StrId::ActionOcr)), L""},
            {PreviewAiRun, UiIcon::Sparkles, true, std::wstring(Tr(StrId::ActionAiVision)), L""},
        };
        GlassMenuOptions opts;
        opts.minWidth = 190;
        opts.onCommand = [hwnd = state.window](UINT cmd) {
          if (IsWindow(hwnd)) {
            if (auto* st = reinterpret_cast<PreviewState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA))) {
              st->menuOpen = false;
              ExecuteCopyAsCommand(*st, cmd);
            }
          }
        };
        state.menuOpen = true;
        ShowGlassContextMenu(state.instance, state.window, anchor, std::move(items), std::move(opts));
      } else if (state.callbacks.onOcr) {
        ExecuteCopyAsCommand(state, PreviewOcrRun);
      } else if (state.callbacks.onAiVision) {
        ExecuteCopyAsCommand(state, PreviewAiRun);
      }
      break;
    default:
      break;
  }
}

HBITMAP MakeThumbnail(const Image& image, int maxWidth, int maxHeight, int& width, int& height) {
  const double scale = std::min({1.0, static_cast<double>(maxWidth) / image.width,
                                 static_cast<double>(maxHeight) / image.height});
  width = std::max(1, static_cast<int>(std::round(image.width * scale)));
  height = std::max(1, static_cast<int>(std::round(image.height * scale)));
  Gdiplus::Bitmap source(image.width, image.height, image.stride(), PixelFormat32bppARGB,
                         const_cast<BYTE*>(image.pixels.data()));
  Gdiplus::Bitmap target(width, height, PixelFormat32bppARGB);
  {
    Gdiplus::Graphics graphics(&target);
    graphics.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
    graphics.Clear(Opaque(CurrentTheme().bgGradientEnd));
    graphics.DrawImage(&source, Gdiplus::Rect(0, 0, width, height),
                       0, 0, image.width, image.height, Gdiplus::UnitPixel);
  }
  HBITMAP bitmap{};
  target.GetHBITMAP(Opaque(CurrentTheme().bgGradientEnd), &bitmap);
  return bitmap;
}

void PaintPreview(PreviewState& state) {
  PaintBuffered(state.window, [&](Gdiplus::Graphics& graphics, int widthPx, int heightPx) {
    const auto& theme = CurrentTheme();
    const float w = static_cast<float>(widthPx) / state.scale;
    const float h = static_cast<float>(heightPx) / state.scale;
    graphics.ScaleTransform(state.scale, state.scale);
    PaintGlassSurface(graphics, Gdiplus::RectF(0.5f, 0.5f, w - 1.0f, h - 1.0f), theme.panelRadius);

    // Header: status dot + title + metadata + close X
    Gdiplus::SolidBrush ok(theme.statusDotActive);
    graphics.FillEllipse(&ok, 16.0f, 17.0f, 7.0f, 7.0f);
    DrawTextPx(graphics, state.options.status,
               Gdiplus::RectF(29.0f, 9.0f, w - 60.0f, 22.0f),
               12.5f, theme.textPrimary, Gdiplus::FontStyleBold);
    DrawUiIcon(graphics, UiIcon::Close,
               Gdiplus::RectF(w - 28.0f, 13.0f, 12.0f, 12.0f), theme.textMuted, 1.4f);

    std::wstring meta = std::to_wstring(state.sourceWidth) + L" × " +
                        std::to_wstring(state.sourceHeight) + L"  ·  " +
                        ImageFormatLabel(state.options.format);
    if (state.options.fileSizeBytes > 0) {
      meta += L"  ·  " + FormatByteSize(state.options.fileSizeBytes);
    }
    DrawTextPx(graphics, meta, Gdiplus::RectF(16.0f, 30.0f, w - 32.0f, 16.0f),
               10.5f, theme.textMuted, Gdiplus::FontStyleRegular,
               Gdiplus::StringAlignmentNear, MonoFontFamily());

    // Optional instant QR pill
    if (state.hasQrRow) {
      const float qy = static_cast<float>(state.qrRowTop);
      auto qrPill = CreateThemePath(Gdiplus::RectF(16.0f, qy, w - 32.0f, 26.0f),
                                    theme.buttonRadius, theme.chamfered);
      Gdiplus::SolidBrush qrBg(theme.surfaceHover);
      graphics.FillPath(&qrBg, qrPill.get());
      Gdiplus::Pen qrBorder(theme.accentBorder, 1.0f);
      graphics.DrawPath(&qrBorder, qrPill.get());
      DrawUiIcon(graphics, UiIcon::QrCode, Gdiplus::RectF(23.0f, qy + 6.0f, 14.0f, 14.0f),
                 theme.textAccent, 1.4f);
      const float btnZone = IsHttpUrl(state.options.qrPayload) ? 114.0f : 56.0f;
      DrawTextPx(graphics, state.options.qrPayload,
                 Gdiplus::RectF(42.0f, qy, w - 58.0f - btnZone, 26.0f),
                 10.5f, theme.textPrimary);

      const auto drawMicroChip = [&](const RECT& r, std::wstring_view text, bool accent) {
        auto cp = CreateThemePath(Gdiplus::RectF(static_cast<float>(r.left), static_cast<float>(r.top),
                                                 static_cast<float>(RectWidth(r)), static_cast<float>(RectHeight(r))),
                                  5.0f, theme.chamfered);
        Gdiplus::SolidBrush cb(accent ? theme.accentPrimary : theme.surfaceElevated);
        graphics.FillPath(&cb, cp.get());
        DrawTextPx(graphics, text,
                   Gdiplus::RectF(static_cast<float>(r.left), static_cast<float>(r.top),
                                  static_cast<float>(RectWidth(r)), static_cast<float>(RectHeight(r))),
                   10.0f, accent ? theme.textOnAccent : theme.textPrimary,
                   Gdiplus::FontStyleBold, Gdiplus::StringAlignmentCenter);
      };
      drawMicroChip(state.qrCopyRect, Tr(StrId::ActionCopy), false);
      if (IsHttpUrl(state.options.qrPayload)) {
        drawMicroChip(state.qrOpenRect, Tr(StrId::PreviewOpenUrl), true);
      }
    }

    // Rounded thumbnail stage (min height 56px so ultra-thin captures never crush layout!)
    const float stageX = 16.0f;
    const float stageY = static_cast<float>(state.thumbTop);
    const float stageW = w - 32.0f;
    const float stageH = static_cast<float>(state.thumbStageHeight);
    auto stagePath = CreateThemePath(Gdiplus::RectF(stageX, stageY, stageW, stageH),
                                     theme.buttonRadius, theme.chamfered);
    Gdiplus::SolidBrush stageFill(theme.surfaceCard);
    graphics.FillPath(&stageFill, stagePath.get());

    const float imageX = stageX + (stageW - static_cast<float>(state.thumbnailWidth)) * 0.5f;
    const float imageY = stageY + (stageH - static_cast<float>(state.thumbnailHeight)) * 0.5f;
    Gdiplus::Bitmap thumbnail(state.thumbnail, nullptr);
    graphics.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
    graphics.DrawImage(&thumbnail,
                       Gdiplus::RectF(imageX, imageY,
                                      static_cast<float>(state.thumbnailWidth),
                                      static_cast<float>(state.thumbnailHeight)));

    Gdiplus::Pen stageBorder(state.hoverThumb ? theme.accentBorder : theme.borderSubtle, 1.0f);
    graphics.DrawPath(&stageBorder, stagePath.get());

    if (state.hoverThumb) {
      auto hintPill = CreateThemePath(
          Gdiplus::RectF(stageX + (stageW - 180.0f) * 0.5f, stageY + stageH - 24.0f, 180.0f, 19.0f),
          9.0f, theme.chamfered);
      Gdiplus::SolidBrush hb(Gdiplus::Color(210, 12, 16, 24));
      graphics.FillPath(&hb, hintPill.get());
      DrawTextPx(graphics, Tr(StrId::PreviewDoubleClickHint),
                 Gdiplus::RectF(stageX + (stageW - 180.0f) * 0.5f, stageY + stageH - 24.0f, 180.0f, 19.0f),
                 10.0f, Gdiplus::Color(255, 246, 249, 255), Gdiplus::FontStyleRegular,
                 Gdiplus::StringAlignmentCenter);
    }

    // Sleek 2px bottom auto-dismiss countdown hairline
    if (state.options.autoDismissMs > 0) {
      const float remain = std::clamp(
          1.0f - static_cast<float>(state.elapsedMs) / static_cast<float>(state.options.autoDismissMs),
          0.0f, 1.0f);
      const float trackW = w - 28.0f;
      Gdiplus::SolidBrush track(theme.borderSubtle);
      graphics.FillRectangle(&track, 14.0f, h - 4.0f, trackW, 2.0f);
      Gdiplus::SolidBrush bar(theme.accentPrimary);
      graphics.FillRectangle(&bar, 14.0f, h - 4.0f, trackW * remain, 2.0f);
    }
  });
}

void DrawPreviewButton(const DRAWITEMSTRUCT& item, const PreviewState& state) {
  const auto& theme = CurrentTheme();
  Gdiplus::Graphics graphics(item.hDC);
  graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
  const bool primary = item.CtlID == PreviewCopyImage;
  const bool pressed = (item.itemState & ODS_SELECTED) != 0;
  const bool disabled = (item.itemState & ODS_DISABLED) != 0;
  auto box = CreateThemePath(
      Gdiplus::RectF(1.0f, 1.0f,
                     static_cast<float>(RectWidth(item.rcItem) - 2),
                     static_cast<float>(RectHeight(item.rcItem) - 2)),
      theme.buttonRadius * state.scale, theme.chamfered);
  graphics.Clear(Opaque(theme.bgGradientEnd));

  Gdiplus::Color fillColor = primary
      ? (pressed ? theme.accentSecondary : theme.accentPrimary)
      : (pressed ? theme.surfaceActive : theme.surfaceElevated);
  Gdiplus::SolidBrush fill(fillColor);
  graphics.FillPath(&fill, box.get());
  Gdiplus::Pen border(primary ? theme.accentBorder : theme.borderSubtle, 1.0f);
  graphics.DrawPath(&border, box.get());

  wchar_t text[64]{};
  GetWindowTextW(item.hwndItem, text, _countof(text));
  HGDIOBJ oldFont = SelectObject(item.hDC, primary ? state.boldFont : state.font);
  SetBkMode(item.hDC, TRANSPARENT);
  const Gdiplus::Color tc = disabled ? theme.textMuted : (primary ? theme.textOnAccent : theme.textPrimary);
  SetTextColor(item.hDC, RGB(tc.GetR(), tc.GetG(), tc.GetB()));
  RECT rect = item.rcItem;
  DrawTextW(item.hDC, text, -1, &rect, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
  if (item.itemState & ODS_FOCUS) {
    InflateRect(&rect, -4, -4);
    DrawFocusRect(item.hDC, &rect);
  }
  SelectObject(item.hDC, oldFont);
}

LRESULT CALLBACK PreviewProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
  auto* state = reinterpret_cast<PreviewState*>(GetWindowLongPtrW(window, GWLP_USERDATA));
  if (message == WM_NCCREATE) {
    state = static_cast<PreviewState*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
    state->window = window;
    SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
  }
  if (!state) return DefWindowProcW(window, message, wParam, lParam);

  switch (message) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: PaintPreview(*state); return 0;
    case WM_DRAWITEM:
      DrawPreviewButton(*reinterpret_cast<DRAWITEMSTRUCT*>(lParam), *state);
      return TRUE;
    case WM_COMMAND:
      if (LOWORD(wParam) == IDCANCEL) { DestroyWindow(window); return 0; }
      if (LOWORD(wParam) == IDOK) { PreviewAction(*state, PreviewCopyImage); return 0; }
      if (HIWORD(wParam) == BN_CLICKED) PreviewAction(*state, LOWORD(wParam));
      return 0;
    case WM_MOUSEMOVE: {
      const float x = GET_X_LPARAM(lParam) / state->scale;
      const float y = GET_Y_LPARAM(lParam) / state->scale;
      const bool onThumb = x >= 16.0f && x <= static_cast<float>(kPreviewWidth - 16) &&
                           y >= static_cast<float>(state->thumbTop) &&
                           y <= static_cast<float>(state->thumbTop + state->thumbStageHeight);
      if (onThumb != state->hoverThumb) {
        state->hoverThumb = onThumb;
        InvalidateRect(window, nullptr, FALSE);
      }
      TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, window, 0};
      TrackMouseEvent(&track);
      return 0;
    }
    case WM_MOUSELEAVE:
      if (state->hoverThumb) {
        state->hoverThumb = false;
        InvalidateRect(window, nullptr, FALSE);
      }
      return 0;
    case WM_TIMER:
      if (wParam == kPreviewTickTimerId && state->options.autoDismissMs > 0) {
        const ULONGLONG now = GetTickCount64();
        const int dt = static_cast<int>(std::min<ULONGLONG>(now - state->lastTickMs, 250));
        state->lastTickMs = now;
        POINT cursor{};
        RECT bounds{};
        GetCursorPos(&cursor);
        GetWindowRect(window, &bounds);
        const HWND focus = GetFocus();
        const bool hold = state->paused || state->menuOpen || !g_activeMenus.empty() ||
                          !IsWindowEnabled(window) || PtInRect(&bounds, cursor) ||
                          focus == window || (focus && IsChild(window, focus));
        if (!hold) {
          state->elapsedMs += dt;
          if (state->elapsedMs >= state->options.autoDismissMs) {
            DestroyWindow(window);
            return 0;
          }
          // Repaint only the thin bottom progress strip.
          RECT strip{0, static_cast<LONG>(std::round((state->logicalHeight - 8) * state->scale)),
                     RectWidth(bounds), RectHeight(bounds)};
          InvalidateRect(window, &strip, FALSE);
        }
      }
      return 0;
    case WM_LBUTTONDBLCLK: {
      const float y = GET_Y_LPARAM(lParam) / state->scale;
      if (y >= static_cast<float>(state->thumbTop) &&
          y <= static_cast<float>(state->thumbTop + state->thumbStageHeight)) {
        if (state->callbacks.onAnnotate) {
          PreviewAction(*state, PreviewAnnotate);
        } else if (!state->options.savedPath.empty()) {
          ShellExecuteW(window, L"open", state->options.savedPath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        }
      }
      return 0;
    }
    case WM_LBUTTONUP: {
      const POINT pt{static_cast<LONG>(GET_X_LPARAM(lParam) / state->scale),
                     static_cast<LONG>(GET_Y_LPARAM(lParam) / state->scale)};
      if (pt.x >= kPreviewWidth - 36 && pt.y < 36) {
        DestroyWindow(window);
        return 0;
      }
      if (state->hasQrRow) {
        if (PtInRect(&state->qrCopyRect, pt)) {
          PreviewStatus(*state, CopyTextToClipboard(window, state->options.qrPayload)
                                    ? std::wstring(Tr(StrId::PreviewQrCopied))
                                    : std::wstring(Tr(StrId::PreviewClipboardBusy)));
          return 0;
        }
        if (IsHttpUrl(state->options.qrPayload) && PtInRect(&state->qrOpenRect, pt)) {
          if (state->callbacks.onOpenQr) state->callbacks.onOpenQr(state->options.qrPayload);
          else ShellExecuteW(window, L"open", state->options.qrPayload.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
          return 0;
        }
      }
      if (!state->options.savedPath.empty() &&
          pt.y >= state->thumbTop && pt.y <= state->thumbTop + state->thumbStageHeight) {
        ShellExecuteW(window, L"open", state->options.savedPath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
      }
      return 0;
    }
    case WM_RBUTTONUP:
    case WM_CLOSE:
      DestroyWindow(window);
      return 0;
    case WM_NCDESTROY:
      KillTimer(window, kPreviewTickTimerId);
      if (state->thumbnail) DeleteObject(state->thumbnail);
      if (state->font) DeleteObject(state->font);
      if (state->boldFont) DeleteObject(state->boldFont);
      SetWindowLongPtrW(window, GWLP_USERDATA, 0);
      delete state;
      return DefWindowProcW(window, message, wParam, lParam);
  }
  return DefWindowProcW(window, message, wParam, lParam);
}

}  // namespace

// ---------------------------------------------------------------------------
// Normalized 24x24 UiIcon v2 Vector Library
// ---------------------------------------------------------------------------

void DrawUiIcon(Gdiplus::Graphics& graphics, UiIcon icon,
                const Gdiplus::RectF& bounds, Gdiplus::Color color, float stroke) {
  if (bounds.Width <= 0.0f || bounds.Height <= 0.0f) return;
  const Gdiplus::GraphicsState saved = graphics.Save();
  graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
  graphics.TranslateTransform(bounds.X, bounds.Y);
  graphics.ScaleTransform(bounds.Width / 24.0f, bounds.Height / 24.0f);

  const float logicalStroke = std::clamp(stroke * 1.28f, 1.35f, 2.5f);
  Gdiplus::Pen pen(color, logicalStroke);
  pen.SetStartCap(Gdiplus::LineCapRound);
  pen.SetEndCap(Gdiplus::LineCapRound);
  pen.SetLineJoin(Gdiplus::LineJoinRound);
  Gdiplus::SolidBrush fill(color);

  switch (icon) {
    case UiIcon::Region:
      graphics.DrawLine(&pen, 3.0f, 8.0f, 3.0f, 3.0f);
      graphics.DrawLine(&pen, 3.0f, 3.0f, 8.0f, 3.0f);
      graphics.DrawLine(&pen, 16.0f, 3.0f, 21.0f, 3.0f);
      graphics.DrawLine(&pen, 21.0f, 3.0f, 21.0f, 8.0f);
      graphics.DrawLine(&pen, 3.0f, 16.0f, 3.0f, 21.0f);
      graphics.DrawLine(&pen, 3.0f, 21.0f, 8.0f, 21.0f);
      graphics.DrawLine(&pen, 16.0f, 21.0f, 21.0f, 21.0f);
      graphics.DrawLine(&pen, 21.0f, 21.0f, 21.0f, 16.0f);
      break;
    case UiIcon::Copy:
      graphics.DrawRectangle(&pen, 8.0f, 3.0f, 13.0f, 13.0f);
      graphics.DrawLine(&pen, 4.0f, 8.0f, 4.0f, 20.0f);
      graphics.DrawLine(&pen, 4.0f, 20.0f, 16.0f, 20.0f);
      break;
    case UiIcon::Window:
      graphics.DrawRectangle(&pen, 2.5f, 4.0f, 19.0f, 16.0f);
      graphics.DrawLine(&pen, 2.5f, 9.0f, 21.5f, 9.0f);
      graphics.FillEllipse(&fill, 5.2f, 5.8f, 1.8f, 1.8f);
      graphics.FillEllipse(&fill, 8.4f, 5.8f, 1.8f, 1.8f);
      break;
    case UiIcon::Fullscreen:
      graphics.DrawLine(&pen, 3.0f, 9.0f, 3.0f, 3.0f);
      graphics.DrawLine(&pen, 3.0f, 3.0f, 9.0f, 3.0f);
      graphics.DrawLine(&pen, 3.0f, 3.0f, 9.0f, 9.0f);
      graphics.DrawLine(&pen, 21.0f, 15.0f, 21.0f, 21.0f);
      graphics.DrawLine(&pen, 21.0f, 21.0f, 15.0f, 21.0f);
      graphics.DrawLine(&pen, 21.0f, 21.0f, 15.0f, 15.0f);
      break;
    case UiIcon::Scroll:
      graphics.DrawLine(&pen, 12.0f, 3.0f, 12.0f, 21.0f);
      graphics.DrawLine(&pen, 7.5f, 7.5f, 12.0f, 3.0f);
      graphics.DrawLine(&pen, 16.5f, 7.5f, 12.0f, 3.0f);
      graphics.DrawLine(&pen, 7.5f, 16.5f, 12.0f, 21.0f);
      graphics.DrawLine(&pen, 16.5f, 16.5f, 12.0f, 21.0f);
      break;
    case UiIcon::Pin:
      graphics.DrawEllipse(&pen, 6.0f, 3.0f, 12.0f, 12.0f);
      graphics.DrawLine(&pen, 12.0f, 15.0f, 12.0f, 21.5f);
      graphics.FillEllipse(&fill, 9.8f, 6.8f, 4.4f, 4.4f);
      break;
    case UiIcon::Translate: {
      // Crisp geometric A / 文 translation glyph
      graphics.DrawLine(&pen, 3.5f, 18.5f, 8.0f, 6.0f);
      graphics.DrawLine(&pen, 8.0f, 6.0f, 12.5f, 18.5f);
      graphics.DrawLine(&pen, 5.2f, 14.5f, 10.8f, 14.5f);
      graphics.DrawLine(&pen, 13.5f, 7.0f, 20.5f, 7.0f);
      graphics.DrawLine(&pen, 17.0f, 4.5f, 17.0f, 7.0f);
      graphics.DrawLine(&pen, 19.2f, 7.0f, 14.2f, 17.5f);
      graphics.DrawLine(&pen, 14.8f, 10.5f, 20.5f, 17.5f);
      break;
    }
    case UiIcon::Delay:
      graphics.DrawEllipse(&pen, 3.0f, 3.0f, 18.0f, 18.0f);
      graphics.DrawLine(&pen, 12.0f, 12.0f, 12.0f, 7.0f);
      graphics.DrawLine(&pen, 12.0f, 12.0f, 16.5f, 14.0f);
      break;
    case UiIcon::Theme: {
      const Gdiplus::PointF diamond[] = {{12.0f, 2.5f}, {21.5f, 12.0f}, {12.0f, 21.5f}, {2.5f, 12.0f}};
      graphics.DrawPolygon(&pen, diamond, 4);
      graphics.FillEllipse(&fill, 9.5f, 9.5f, 5.0f, 5.0f);
      break;
    }
    case UiIcon::TogglePins:
      graphics.DrawEllipse(&pen, 2.5f, 6.0f, 19.0f, 12.0f);
      graphics.FillEllipse(&fill, 9.5f, 9.5f, 5.0f, 5.0f);
      break;
    case UiIcon::ArrangePins:
      graphics.DrawRectangle(&pen, 3.0f, 3.0f, 7.5f, 7.5f);
      graphics.DrawRectangle(&pen, 13.5f, 3.0f, 7.5f, 7.5f);
      graphics.DrawRectangle(&pen, 3.0f, 13.5f, 7.5f, 7.5f);
      graphics.DrawRectangle(&pen, 13.5f, 13.5f, 7.5f, 7.5f);
      break;
    case UiIcon::Folder: {
      const Gdiplus::PointF pts[] = {
          {2.5f, 5.0f}, {9.0f, 5.0f}, {11.2f, 7.5f},
          {21.5f, 7.5f}, {21.5f, 19.5f}, {2.5f, 19.5f}
      };
      graphics.DrawPolygon(&pen, pts, 6);
      break;
    }
    case UiIcon::Settings:
      graphics.DrawEllipse(&pen, 6.5f, 6.5f, 11.0f, 11.0f);
      graphics.FillEllipse(&fill, 9.8f, 9.8f, 4.4f, 4.4f);
      for (int k = 0; k < 8; ++k) {
        const float angle = k * 3.14159265f / 4.0f;
        graphics.DrawLine(&pen, 12.0f + std::cos(angle) * 6.5f, 12.0f + std::sin(angle) * 6.5f,
                          12.0f + std::cos(angle) * 9.8f, 12.0f + std::sin(angle) * 9.8f);
      }
      break;
    case UiIcon::ClosePins:
    case UiIcon::Close:
      graphics.DrawLine(&pen, 5.0f, 5.0f, 19.0f, 19.0f);
      graphics.DrawLine(&pen, 19.0f, 5.0f, 5.0f, 19.0f);
      break;
    case UiIcon::Ocr:
      graphics.DrawLine(&pen, 3.0f, 7.0f, 3.0f, 3.0f);
      graphics.DrawLine(&pen, 3.0f, 3.0f, 7.0f, 3.0f);
      graphics.DrawLine(&pen, 17.0f, 3.0f, 21.0f, 3.0f);
      graphics.DrawLine(&pen, 21.0f, 3.0f, 21.0f, 7.0f);
      graphics.DrawLine(&pen, 3.0f, 17.0f, 3.0f, 21.0f);
      graphics.DrawLine(&pen, 3.0f, 21.0f, 7.0f, 21.0f);
      graphics.DrawLine(&pen, 17.0f, 21.0f, 21.0f, 21.0f);
      graphics.DrawLine(&pen, 21.0f, 21.0f, 21.0f, 17.0f);
      graphics.DrawLine(&pen, 7.0f, 9.0f, 17.0f, 9.0f);
      graphics.DrawLine(&pen, 7.0f, 12.5f, 17.0f, 12.5f);
      graphics.DrawLine(&pen, 7.0f, 16.0f, 13.5f, 16.0f);
      break;
    case UiIcon::Record:
      graphics.DrawEllipse(&pen, 3.0f, 3.0f, 18.0f, 18.0f);
      graphics.FillEllipse(&fill, 7.8f, 7.8f, 8.4f, 8.4f);
      break;
    case UiIcon::Freehand: {
      const Gdiplus::PointF curve[] = {
          {4.0f, 14.0f}, {6.0f, 5.5f}, {15.0f, 4.5f},
          {20.0f, 10.0f}, {17.0f, 19.0f}, {8.5f, 19.5f}
      };
      graphics.DrawClosedCurve(&pen, curve, 6);
      break;
    }
    case UiIcon::Ellipse:
      graphics.DrawEllipse(&pen, 3.0f, 5.0f, 18.0f, 14.0f);
      break;
    case UiIcon::Repeat:
      graphics.DrawArc(&pen, 4.0f, 4.0f, 16.0f, 16.0f, 30.0f, 290.0f);
      graphics.DrawLine(&pen, 15.5f, 4.0f, 20.0f, 6.0f);
      graphics.DrawLine(&pen, 20.0f, 6.0f, 18.0f, 10.5f);
      break;
    case UiIcon::Ruler:
      graphics.DrawRectangle(&pen, 3.0f, 7.0f, 18.0f, 10.0f);
      graphics.DrawLine(&pen, 7.5f, 7.0f, 7.5f, 11.5f);
      graphics.DrawLine(&pen, 12.0f, 7.0f, 12.0f, 13.0f);
      graphics.DrawLine(&pen, 16.5f, 7.0f, 16.5f, 11.5f);
      break;
    case UiIcon::Palette:
      graphics.DrawArc(&pen, 3.0f, 3.0f, 18.0f, 18.0f, 130.0f, 295.0f);
      graphics.FillEllipse(&fill, 7.2f, 8.2f, 2.6f, 2.6f);
      graphics.FillEllipse(&fill, 11.0f, 6.2f, 2.6f, 2.6f);
      graphics.FillEllipse(&fill, 15.0f, 8.2f, 2.6f, 2.6f);
      graphics.FillEllipse(&fill, 15.2f, 12.6f, 2.6f, 2.6f);
      break;
    case UiIcon::Eyedropper:
      graphics.DrawLine(&pen, 4.0f, 20.0f, 14.5f, 9.5f);
      graphics.DrawLine(&pen, 12.5f, 7.5f, 16.5f, 11.5f);
      graphics.DrawLine(&pen, 14.5f, 5.5f, 18.5f, 9.5f);
      graphics.DrawLine(&pen, 14.5f, 5.5f, 18.0f, 3.5f);
      graphics.DrawLine(&pen, 18.0f, 3.5f, 20.5f, 6.0f);
      graphics.DrawLine(&pen, 20.5f, 6.0f, 18.5f, 9.5f);
      break;
    case UiIcon::More:
      graphics.FillEllipse(&fill, 4.0f, 10.2f, 3.6f, 3.6f);
      graphics.FillEllipse(&fill, 10.2f, 10.2f, 3.6f, 3.6f);
      graphics.FillEllipse(&fill, 16.4f, 10.2f, 3.6f, 3.6f);
      break;
    case UiIcon::QuickBolt: {
      const Gdiplus::PointF bolt[] = {
          {13.5f, 2.5f}, {5.5f, 13.0f}, {11.5f, 13.0f},
          {10.5f, 21.5f}, {18.5f, 11.0f}, {12.5f, 11.0f}
      };
      graphics.DrawPolygon(&pen, bolt, 6);
      break;
    }
    case UiIcon::EditStage:
    case UiIcon::Pen:
      graphics.DrawLine(&pen, 4.0f, 20.0f, 8.5f, 19.0f);
      graphics.DrawLine(&pen, 8.5f, 19.0f, 19.5f, 8.0f);
      graphics.DrawLine(&pen, 19.5f, 8.0f, 16.0f, 4.5f);
      graphics.DrawLine(&pen, 16.0f, 4.5f, 5.0f, 15.5f);
      graphics.DrawLine(&pen, 5.0f, 15.5f, 4.0f, 20.0f);
      break;
    case UiIcon::Select: {
      const Gdiplus::PointF cursor[] = {
          {5.0f, 3.0f}, {5.0f, 19.5f}, {9.8f, 15.0f},
          {13.0f, 21.0f}, {15.5f, 19.8f}, {12.5f, 14.0f}, {18.5f, 14.0f}
      };
      graphics.DrawPolygon(&pen, cursor, 7);
      break;
    }
    case UiIcon::Highlighter:
      graphics.DrawLine(&pen, 6.0f, 15.0f, 15.0f, 6.0f);
      graphics.DrawLine(&pen, 9.0f, 18.0f, 18.0f, 9.0f);
      graphics.DrawLine(&pen, 15.0f, 6.0f, 18.0f, 9.0f);
      graphics.DrawLine(&pen, 4.0f, 20.0f, 9.0f, 18.0f);
      graphics.DrawLine(&pen, 4.0f, 20.0f, 6.0f, 15.0f);
      graphics.DrawLine(&pen, 4.0f, 21.0f, 19.0f, 21.0f);
      break;
    case UiIcon::Arrow:
      graphics.DrawLine(&pen, 5.0f, 19.0f, 19.0f, 5.0f);
      graphics.DrawLine(&pen, 11.0f, 5.0f, 19.0f, 5.0f);
      graphics.DrawLine(&pen, 19.0f, 5.0f, 19.0f, 13.0f);
      break;
    case UiIcon::Line:
      graphics.DrawLine(&pen, 4.5f, 19.5f, 19.5f, 4.5f);
      break;
    case UiIcon::ShapeRect:
      graphics.DrawRectangle(&pen, 3.5f, 5.0f, 17.0f, 14.0f);
      break;
    case UiIcon::ShapeRoundRect: {
      auto p = CreateThemePath(Gdiplus::RectF(3.5f, 5.0f, 17.0f, 14.0f), 4.0f, false);
      graphics.DrawPath(&pen, p.get());
      break;
    }
    case UiIcon::Text:
      graphics.DrawLine(&pen, 5.0f, 5.0f, 19.0f, 5.0f);
      graphics.DrawLine(&pen, 12.0f, 5.0f, 12.0f, 19.5f);
      graphics.DrawLine(&pen, 8.5f, 19.5f, 15.5f, 19.5f);
      break;
    case UiIcon::StepBadge:
      graphics.DrawEllipse(&pen, 3.0f, 3.0f, 18.0f, 18.0f);
      graphics.DrawLine(&pen, 10.5f, 9.0f, 12.5f, 7.5f);
      graphics.DrawLine(&pen, 12.5f, 7.5f, 12.5f, 16.5f);
      graphics.DrawLine(&pen, 10.0f, 16.5f, 15.0f, 16.5f);
      break;
    case UiIcon::Mosaic:
      for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
          if ((r + c) % 2 == 0) {
            graphics.FillRectangle(&fill, 3.5f + c * 5.8f, 3.5f + r * 5.8f, 4.8f, 4.8f);
          } else {
            graphics.DrawRectangle(&pen, 4.0f + c * 5.8f, 4.0f + r * 5.8f, 3.8f, 3.8f);
          }
        }
      }
      break;
    case UiIcon::Blur:
      graphics.DrawEllipse(&pen, 4.0f, 4.0f, 16.0f, 16.0f);
      graphics.DrawEllipse(&pen, 8.0f, 8.0f, 8.0f, 8.0f);
      graphics.FillEllipse(&fill, 10.6f, 10.6f, 2.8f, 2.8f);
      break;
    case UiIcon::Redact:
      graphics.FillRectangle(&fill, 3.0f, 7.5f, 18.0f, 9.0f);
      break;
    case UiIcon::Spotlight:
      graphics.DrawEllipse(&pen, 4.0f, 4.0f, 16.0f, 16.0f);
      graphics.FillEllipse(&fill, 8.5f, 8.5f, 7.0f, 7.0f);
      break;
    case UiIcon::Eraser:
      graphics.DrawLine(&pen, 4.0f, 14.5f, 12.5f, 6.0f);
      graphics.DrawLine(&pen, 12.5f, 6.0f, 19.5f, 13.0f);
      graphics.DrawLine(&pen, 19.5f, 13.0f, 13.0f, 19.5f);
      graphics.DrawLine(&pen, 13.0f, 19.5f, 7.5f, 19.5f);
      graphics.DrawLine(&pen, 7.5f, 19.5f, 4.0f, 14.5f);
      graphics.DrawLine(&pen, 13.0f, 19.5f, 20.5f, 19.5f);
      break;
    case UiIcon::Undo:
      graphics.DrawLine(&pen, 5.0f, 9.0f, 15.0f, 9.0f);
      graphics.DrawArc(&pen, 10.0f, 9.0f, 10.0f, 10.0f, 270.0f, 180.0f);
      graphics.DrawLine(&pen, 9.0f, 5.0f, 5.0f, 9.0f);
      graphics.DrawLine(&pen, 5.0f, 9.0f, 9.0f, 13.0f);
      break;
    case UiIcon::Redo:
      graphics.DrawLine(&pen, 9.0f, 9.0f, 19.0f, 9.0f);
      graphics.DrawArc(&pen, 4.0f, 9.0f, 10.0f, 10.0f, 90.0f, 180.0f);
      graphics.DrawLine(&pen, 15.0f, 5.0f, 19.0f, 9.0f);
      graphics.DrawLine(&pen, 19.0f, 9.0f, 15.0f, 13.0f);
      break;
    case UiIcon::Beautify:
    case UiIcon::Sparkles:
      graphics.DrawLine(&pen, 12.0f, 2.5f, 12.0f, 15.5f);
      graphics.DrawLine(&pen, 5.5f, 9.0f, 18.5f, 9.0f);
      graphics.DrawLine(&pen, 17.5f, 14.5f, 17.5f, 21.5f);
      graphics.DrawLine(&pen, 14.0f, 18.0f, 21.0f, 18.0f);
      graphics.FillEllipse(&fill, 5.0f, 16.5f, 3.0f, 3.0f);
      break;
    case UiIcon::Save:
      graphics.DrawRectangle(&pen, 3.5f, 3.5f, 17.0f, 17.0f);
      graphics.DrawRectangle(&pen, 7.0f, 3.5f, 9.0f, 6.0f);
      graphics.DrawRectangle(&pen, 7.0f, 13.5f, 10.0f, 7.0f);
      break;
    case UiIcon::CopyAs:
      graphics.DrawRectangle(&pen, 4.0f, 4.0f, 11.0f, 12.0f);
      graphics.DrawLine(&pen, 18.0f, 8.0f, 18.0f, 20.0f);
      graphics.DrawLine(&pen, 8.0f, 20.0f, 18.0f, 20.0f);
      break;
    case UiIcon::History:
      graphics.DrawArc(&pen, 3.5f, 3.5f, 17.0f, 17.0f, 210.0f, 310.0f);
      graphics.DrawLine(&pen, 3.5f, 4.5f, 3.5f, 9.5f);
      graphics.DrawLine(&pen, 3.5f, 9.5f, 8.5f, 9.5f);
      graphics.DrawLine(&pen, 12.0f, 8.0f, 12.0f, 12.5f);
      graphics.DrawLine(&pen, 12.0f, 12.5f, 15.5f, 14.5f);
      break;
    case UiIcon::QrCode:
      graphics.DrawRectangle(&pen, 3.0f, 3.0f, 7.0f, 7.0f);
      graphics.DrawRectangle(&pen, 14.0f, 3.0f, 7.0f, 7.0f);
      graphics.DrawRectangle(&pen, 3.0f, 14.0f, 7.0f, 7.0f);
      graphics.FillRectangle(&fill, 5.2f, 5.2f, 2.6f, 2.6f);
      graphics.FillRectangle(&fill, 16.2f, 5.2f, 2.6f, 2.6f);
      graphics.FillRectangle(&fill, 5.2f, 16.2f, 2.6f, 2.6f);
      graphics.FillRectangle(&fill, 14.0f, 14.0f, 3.0f, 3.0f);
      graphics.FillRectangle(&fill, 18.0f, 18.0f, 3.0f, 3.0f);
      graphics.FillRectangle(&fill, 18.0f, 14.0f, 2.5f, 2.5f);
      break;
    case UiIcon::Ghost:
      graphics.DrawArc(&pen, 4.5f, 3.0f, 15.0f, 14.0f, 180.0f, 180.0f);
      graphics.DrawLine(&pen, 4.5f, 10.0f, 4.5f, 20.5f);
      graphics.DrawLine(&pen, 19.5f, 10.0f, 19.5f, 20.5f);
      graphics.DrawLine(&pen, 4.5f, 20.5f, 8.2f, 18.0f);
      graphics.DrawLine(&pen, 8.2f, 18.0f, 12.0f, 20.5f);
      graphics.DrawLine(&pen, 12.0f, 20.5f, 15.8f, 18.0f);
      graphics.DrawLine(&pen, 15.8f, 18.0f, 19.5f, 20.5f);
      graphics.FillEllipse(&fill, 8.5f, 9.5f, 2.4f, 2.4f);
      graphics.FillEllipse(&fill, 13.1f, 9.5f, 2.4f, 2.4f);
      break;
    case UiIcon::Opacity:
      graphics.DrawEllipse(&pen, 4.0f, 4.0f, 16.0f, 16.0f);
      graphics.FillPie(&fill, 4.0f, 4.0f, 16.0f, 16.0f, 270.0f, 180.0f);
      break;
    case UiIcon::Collapse:
      graphics.DrawLine(&pen, 4.0f, 10.0f, 10.0f, 10.0f);
      graphics.DrawLine(&pen, 10.0f, 10.0f, 10.0f, 4.0f);
      graphics.DrawLine(&pen, 20.0f, 14.0f, 14.0f, 14.0f);
      graphics.DrawLine(&pen, 14.0f, 14.0f, 14.0f, 20.0f);
      break;
    case UiIcon::Star:
    case UiIcon::StarFilled: {
      Gdiplus::PointF pts[10]{};
      for (int i = 0; i < 10; ++i) {
        const float angle = -3.14159265f / 2.0f + i * 3.14159265f / 5.0f;
        const float r = (i % 2 == 0) ? 9.5f : 4.2f;
        pts[i] = {12.0f + std::cos(angle) * r, 12.5f + std::sin(angle) * r};
      }
      if (icon == UiIcon::StarFilled) graphics.FillPolygon(&fill, pts, 10);
      else graphics.DrawPolygon(&pen, pts, 10);
      break;
    }
    case UiIcon::Search:
      graphics.DrawEllipse(&pen, 3.5f, 3.5f, 13.0f, 13.0f);
      graphics.DrawLine(&pen, 14.8f, 14.8f, 20.5f, 20.5f);
      break;
    case UiIcon::Trash:
      graphics.DrawLine(&pen, 4.0f, 6.5f, 20.0f, 6.5f);
      graphics.DrawLine(&pen, 9.0f, 3.5f, 15.0f, 3.5f);
      graphics.DrawRectangle(&pen, 6.0f, 6.5f, 12.0f, 14.0f);
      graphics.DrawLine(&pen, 10.0f, 10.5f, 10.0f, 17.0f);
      graphics.DrawLine(&pen, 14.0f, 10.5f, 14.0f, 17.0f);
      break;
    case UiIcon::Check:
      graphics.DrawLine(&pen, 4.5f, 12.5f, 9.8f, 18.0f);
      graphics.DrawLine(&pen, 9.8f, 18.0f, 19.5f, 6.5f);
      break;
    case UiIcon::ChevronRight:
      graphics.DrawLine(&pen, 9.0f, 5.5f, 15.5f, 12.0f);
      graphics.DrawLine(&pen, 15.5f, 12.0f, 9.0f, 18.5f);
      break;
    case UiIcon::Pause:
      graphics.FillRectangle(&fill, 6.0f, 4.5f, 4.0f, 15.0f);
      graphics.FillRectangle(&fill, 14.0f, 4.5f, 4.0f, 15.0f);
      break;
    case UiIcon::Stop:
      graphics.FillRectangle(&fill, 5.5f, 5.5f, 13.0f, 13.0f);
      break;
    case UiIcon::Play: {
      const Gdiplus::PointF tri[] = {{7.0f, 4.5f}, {19.5f, 12.0f}, {7.0f, 19.5f}};
      graphics.FillPolygon(&fill, tri, 3);
      break;
    }
    case UiIcon::Lock:
      graphics.DrawArc(&pen, 7.5f, 3.5f, 9.0f, 9.0f, 180.0f, 180.0f);
      graphics.DrawLine(&pen, 7.5f, 8.0f, 7.5f, 11.0f);
      graphics.DrawLine(&pen, 16.5f, 8.0f, 16.5f, 11.0f);
      graphics.DrawRectangle(&pen, 5.0f, 11.0f, 14.0f, 9.5f);
      break;
    case UiIcon::Info:
      graphics.DrawEllipse(&pen, 3.0f, 3.0f, 18.0f, 18.0f);
      graphics.FillEllipse(&fill, 10.8f, 7.0f, 2.4f, 2.4f);
      graphics.DrawLine(&pen, 12.0f, 11.5f, 12.0f, 17.0f);
      break;
    case UiIcon::Keyboard:
      graphics.DrawRectangle(&pen, 2.5f, 6.0f, 19.0f, 12.0f);
      graphics.DrawLine(&pen, 6.0f, 10.0f, 8.0f, 10.0f);
      graphics.DrawLine(&pen, 11.0f, 10.0f, 13.0f, 10.0f);
      graphics.DrawLine(&pen, 16.0f, 10.0f, 18.0f, 10.0f);
      graphics.DrawLine(&pen, 7.5f, 14.5f, 16.5f, 14.5f);
      break;
    case UiIcon::Monitor:
      graphics.DrawRectangle(&pen, 2.5f, 4.0f, 19.0f, 13.0f);
      graphics.DrawLine(&pen, 12.0f, 17.0f, 12.0f, 20.5f);
      graphics.DrawLine(&pen, 7.5f, 20.5f, 16.5f, 20.5f);
      break;
    case UiIcon::Sliders:
      graphics.DrawLine(&pen, 4.0f, 7.0f, 20.0f, 7.0f);
      graphics.DrawLine(&pen, 4.0f, 12.0f, 20.0f, 12.0f);
      graphics.DrawLine(&pen, 4.0f, 17.0f, 20.0f, 17.0f);
      graphics.FillEllipse(&fill, 7.0f, 5.0f, 4.0f, 4.0f);
      graphics.FillEllipse(&fill, 13.5f, 10.0f, 4.0f, 4.0f);
      graphics.FillEllipse(&fill, 9.0f, 15.0f, 4.0f, 4.0f);
      break;
  }
  graphics.Restore(saved);
}

// ---------------------------------------------------------------------------
// JJJ Shutter-Prism Brand Mark (normalized 24x24, shared with res/jjj.ico)
// ---------------------------------------------------------------------------

void DrawBrandMark(Gdiplus::Graphics& graphics, const Gdiplus::RectF& bounds,
                   const Theme& theme, Gdiplus::Color statusDot) {
  if (bounds.Width <= 0.0f || bounds.Height <= 0.0f) return;
  const Gdiplus::GraphicsState saved = graphics.Save();
  graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
  graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
  graphics.TranslateTransform(bounds.X, bounds.Y);
  graphics.ScaleTransform(bounds.Width / 24.0f, bounds.Height / 24.0f);

  const Gdiplus::RectF squircleRect(1.5f, 1.5f, 21.0f, 21.0f);
  auto squircle = CreateThemePath(squircleRect, 5.5f, false);

  // 135-degree rich gradient tile
  const Gdiplus::Color gradStart = theme.isLight
      ? Gdiplus::Color(255, 67, 56, 202)
      : Gdiplus::Color(255, theme.accentGradStart.GetR(),
                       theme.accentGradStart.GetG(), theme.accentGradStart.GetB());
  const Gdiplus::Color gradEnd = theme.isLight
      ? Gdiplus::Color(255, 99, 102, 241)
      : Gdiplus::Color(255, theme.accentGradEnd.GetR(),
                       theme.accentGradEnd.GetG(), theme.accentGradEnd.GetB());
  Gdiplus::LinearGradientBrush bgBrush(
      Gdiplus::PointF(1.5f, 1.5f), Gdiplus::PointF(22.5f, 22.5f), gradStart, gradEnd);
  graphics.FillPath(&bgBrush, squircle.get());

  // Top specular sheen clipped to squircle
  {
    const Gdiplus::GraphicsState clipState = graphics.Save();
    graphics.SetClip(squircle.get(), Gdiplus::CombineModeIntersect);
    Gdiplus::LinearGradientBrush sheen(
        Gdiplus::PointF(0.0f, 1.5f), Gdiplus::PointF(0.0f, 12.0f),
        Gdiplus::Color(58, 255, 255, 255), Gdiplus::Color(0, 255, 255, 255));
    graphics.FillRectangle(&sheen, 1.5f, 1.5f, 21.0f, 10.5f);
    graphics.Restore(clipState);
  }

  // Crisp 0.8px inner rim
  auto rimPath = CreateThemePath(Gdiplus::RectF(1.9f, 1.9f, 20.2f, 20.2f), 5.1f, false);
  Gdiplus::Pen rimPen(Gdiplus::Color(92, 255, 255, 255), 0.8f);
  graphics.DrawPath(&rimPen, rimPath.get());

  // 4 corner viewfinder micro-ticks (single DrawLines per corner to avoid alpha overlap; omitted at <=16px)
  if (bounds.Width > 16.5f) {
    Gdiplus::Pen tickPen(Gdiplus::Color(185, 255, 255, 255), 1.05f);
    tickPen.SetStartCap(Gdiplus::LineCapRound);
    tickPen.SetEndCap(Gdiplus::LineCapRound);
    tickPen.SetLineJoin(Gdiplus::LineJoinRound);
    const float a = 4.6f, b = 19.4f, arm = 2.0f;
    const Gdiplus::PointF tl[] = {{a, a + arm}, {a, a}, {a + arm, a}};
    const Gdiplus::PointF tr[] = {{b - arm, a}, {b, a}, {b, a + arm}};
    const Gdiplus::PointF bl[] = {{a, b - arm}, {a, b}, {a + arm, b}};
    const Gdiplus::PointF br[] = {{b - arm, b}, {b, b}, {b, b - arm}};
    graphics.DrawLines(&tickPen, tl, 3);
    graphics.DrawLines(&tickPen, tr, 3);
    graphics.DrawLines(&tickPen, bl, 3);
    graphics.DrawLines(&tickPen, br, 3);
  }

  // Interlocked triple-J stepped shutter prism in crisp white
  Gdiplus::Pen jPen(Gdiplus::Color(250, 255, 255, 255), 1.9f);
  jPen.SetStartCap(Gdiplus::LineCapRound);
  jPen.SetEndCap(Gdiplus::LineCapRound);
  jPen.SetLineJoin(Gdiplus::LineJoinRound);

  auto drawJBlade = [&](float x, float yTop, float yBottom) {
    Gdiplus::GraphicsPath jPath;
    jPath.AddLine(x, yTop, x, yBottom - 1.3f);
    jPath.AddArc(x - 2.6f, yBottom - 2.6f, 2.6f, 2.6f, 0.0f, 165.0f);
    graphics.DrawPath(&jPen, &jPath);
  };
  drawJBlade(8.6f, 6.4f, 12.6f);
  drawJBlade(13.2f, 6.0f, 15.0f);
  drawJBlade(17.6f, 8.0f, 16.9f);

  // Optional 5px bottom-right live status dot
  if (statusDot.GetA() > 0) {
    Gdiplus::SolidBrush halo(Gdiplus::Color(230, 12, 16, 24));
    graphics.FillEllipse(&halo, 16.5f, 16.5f, 6.8f, 6.8f);
    Gdiplus::SolidBrush dot(statusDot);
    graphics.FillEllipse(&dot, 17.4f, 17.4f, 5.0f, 5.0f);
  }

  graphics.Restore(saved);
}

HICON CreateBrandIcon(int size, const Theme& theme, Gdiplus::Color statusDot) {
  const int safeSize = std::clamp(size, 16, 256);
  BITMAPV5HEADER header{};
  header.bV5Size = sizeof(header);
  header.bV5Width = safeSize;
  header.bV5Height = -safeSize;
  header.bV5Planes = 1;
  header.bV5BitCount = 32;
  header.bV5Compression = BI_BITFIELDS;
  header.bV5RedMask = 0x00FF0000;
  header.bV5GreenMask = 0x0000FF00;
  header.bV5BlueMask = 0x000000FF;
  header.bV5AlphaMask = 0xFF000000;
  void* pixels = nullptr;
  HBITMAP color = CreateDIBSection(nullptr, reinterpret_cast<BITMAPINFO*>(&header),
                                   DIB_RGB_COLORS, &pixels, nullptr, 0);
  if (!color || !pixels) return LoadIconW(nullptr, IDI_APPLICATION);
  {
    Gdiplus::Bitmap bitmap(safeSize, safeSize, safeSize * 4, PixelFormat32bppARGB,
                           static_cast<BYTE*>(pixels));
    Gdiplus::Graphics graphics(&bitmap);
    graphics.Clear(Gdiplus::Color(0, 0, 0, 0));
    DrawBrandMark(graphics, Gdiplus::RectF(0.0f, 0.0f, static_cast<float>(safeSize),
                                           static_cast<float>(safeSize)),
                  theme, statusDot);
  }
  HBITMAP mask = ::CreateBitmap(safeSize, safeSize, 1, 1, nullptr);
  ICONINFO info{TRUE, 0, 0, mask, color};
  HICON icon = CreateIconIndirect(&info);
  DeleteObject(mask);
  DeleteObject(color);
  return icon;
}

HICON CreateBrandIcon(int size) {
  return CreateBrandIcon(size, CurrentTheme());
}

// ---------------------------------------------------------------------------
// Win11 DWM Corners, Backdrops & Capture Exclusion
// ---------------------------------------------------------------------------

void ApplyWindowCornerPreference(HWND window, WindowCornerStyle style) {
  if (!window || !IsWindow(window) || !IsWindows11OrLater()) return;
  int preference = 0;  // DWMWCP_DEFAULT
  switch (style) {
    case WindowCornerStyle::DoNotRound: preference = 1; break;
    case WindowCornerStyle::Round:      preference = 2; break;
    case WindowCornerStyle::RoundSmall: preference = 3; break;
    case WindowCornerStyle::Default:
    default:                            preference = 0; break;
  }
  DwmSetWindowAttribute(window, kDwmwaWindowCornerPreference, &preference, sizeof(preference));
}

void ApplyWindowBackdrop(HWND window, WindowBackdrop backdrop, bool darkMode) {
  if (!window || !IsWindow(window)) return;
  BOOL dark = darkMode ? TRUE : FALSE;
  DwmSetWindowAttribute(window, kDwmwaUseImmersiveDarkMode, &dark, sizeof(dark));

  if (IsWindows11OrLater()) {
    int dwmBackdrop = 1;  // DWMSBT_NONE
    switch (backdrop) {
      case WindowBackdrop::Mica:    dwmBackdrop = 2; break;  // DWMSBT_MAINWINDOW
      case WindowBackdrop::Acrylic: dwmBackdrop = 3; break;  // DWMSBT_TRANSIENTWINDOW
      case WindowBackdrop::MicaAlt:
      case WindowBackdrop::Tabbed:  dwmBackdrop = 4; break;  // DWMSBT_TABBEDWINDOW
      case WindowBackdrop::None:
      default:                      dwmBackdrop = 1; break;
    }
    DwmSetWindowAttribute(window, kDwmwaSystemBackdropType, &dwmBackdrop, sizeof(dwmBackdrop));
    return;
  }

  // Win10 fallback via SetWindowCompositionAttribute
  if (backdrop != WindowBackdrop::None) {
    auto setComposition = reinterpret_cast<SetWindowCompositionAttributeFn>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetWindowCompositionAttribute"));
    if (setComposition) {
      AccentPolicy policy{4, 2, CurrentTheme().windowTint, 0};
      CompositionAttributeData data{19, &policy, sizeof(policy)};
      setComposition(window, &data);
    }
  }
}

bool SetWindowExcludeFromCapture(HWND window, bool exclude) {
  if (!window || !IsWindow(window)) return false;
  if (SetWindowDisplayAffinity(window, exclude ? kWdaExcludeFromCapture : WDA_NONE)) {
    return true;
  }
  return exclude ? (SetWindowDisplayAffinity(window, WDA_MONITOR) != FALSE) : false;
}

void ApplyGlassEffect(HWND window, DWORD tint) {
  if (!window || !IsWindow(window)) return;
  const auto& theme = CurrentTheme();
  ApplyWindowBackdrop(window, WindowBackdrop::Acrylic, !theme.isLight);
  if (IsWindows11OrLater()) {
    ApplyWindowCornerPreference(window, theme.panelRadius <= 8.0f
                                            ? WindowCornerStyle::RoundSmall
                                            : WindowCornerStyle::Round);
    return;
  }
  auto setComposition = reinterpret_cast<SetWindowCompositionAttributeFn>(
      GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetWindowCompositionAttribute"));
  if (setComposition) {
    AccentPolicy policy{4, 2, (tint == 0xD91E1B2A) ? theme.windowTint : tint, 0};
    CompositionAttributeData data{19, &policy, sizeof(policy)};
    setComposition(window, &data);
  }
}

// ---------------------------------------------------------------------------
// Public Context Menu & Tray Menu Entry Points
// ---------------------------------------------------------------------------

bool ShowGlassContextMenu(HINSTANCE instance, HWND owner, POINT anchor,
                          std::vector<GlassMenuItem> items,
                          GlassMenuOptions options) {
  DismissAllMenusNow();
  if (items.empty()) return false;
  return SpawnMenuWindow(instance, owner, anchor, std::move(items), std::move(options), nullptr) != nullptr;
}

void DismissGlassContextMenu() {
  DismissAllMenusNow();
}

bool ShowGlassTrayMenu(HINSTANCE instance, HWND owner, POINT anchor,
                       std::vector<TrayMenuItem> items) {
  std::vector<GlassMenuItem> converted;
  converted.reserve(items.size());
  for (auto& src : items) {
    GlassMenuItem dst;
    dst.command = src.command;
    dst.icon = src.icon;
    dst.hasIcon = !src.separator;
    dst.label = std::move(src.label);
    dst.shortcut = std::move(src.shortcut);
    dst.separator = src.separator;
    dst.emphasized = src.emphasized;
    converted.push_back(std::move(dst));
  }
  GlassMenuOptions opts;
  opts.showHeader = true;
  opts.showLiveDot = true;
  opts.headerTitle = std::wstring(BrandName());
  opts.headerSubtitle = std::wstring(BrandTagline());
  opts.minWidth = 312;
  opts.commandMessage = kTrayCommandMessage;
  opts.alignBottomRight = true;
  return ShowGlassContextMenu(instance, owner, anchor, std::move(converted), std::move(opts));
}

// ---------------------------------------------------------------------------
// Public Preview Toast Card v2 (+ Legacy Compat)
// ---------------------------------------------------------------------------

void ShowCapturePreviewV2(HINSTANCE instance, const Image& image,
                          CapturePreviewOptions options,
                          CapturePreviewCallbacks callbacks) {
  if (image.empty()) return;
  if (!DismissCapturePreview()) return;
  RegisterGlassClass(instance, kPreviewClass, PreviewProc);

  auto* state = new PreviewState;
  state->instance = instance;
  state->sourceWidth = image.width;
  state->sourceHeight = image.height;
  state->options = std::move(options);
  state->callbacks = std::move(callbacks);
  state->image = image;
  if (state->options.fileSizeBytes == 0 && !state->options.savedPath.empty()) {
    std::error_code ec;
    state->options.fileSizeBytes = fs::file_size(state->options.savedPath, ec);
  }
  POINT cursor{};
  GetCursorPos(&cursor);
  HMONITOR hmon = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
  MONITORINFO monitor{sizeof(monitor)};
  GetMonitorInfoW(hmon, &monitor);
  const float dpiScale = static_cast<float>(EffectiveMonitorDpi(hmon)) / 96.0f;

  // Compute exact aspect-preserving logical thumbnail dimensions, while baking crisp DPI bitmap!
  const double thumbFit = std::min({1.0, 304.0 / image.width, 152.0 / image.height});
  state->thumbnailWidth = std::max(1, static_cast<int>(std::round(image.width * thumbFit)));
  state->thumbnailHeight = std::max(1, static_cast<int>(std::round(image.height * thumbFit)));
  state->thumbStageHeight = std::max(56, state->thumbnailHeight + 10);

  int physThumbW = 0, physThumbH = 0;
  state->thumbnail = MakeThumbnail(
      image,
      std::max(1, static_cast<int>(std::round(state->thumbnailWidth * dpiScale))),
      std::max(1, static_cast<int>(std::round(state->thumbnailHeight * dpiScale))),
      physThumbW, physThumbH);
  if (!state->thumbnail) {
    delete state;
    return;
  }

  state->hasQrRow = !state->options.qrPayload.empty();
  int yCursor = 52;
  if (state->hasQrRow) {
    state->qrRowTop = yCursor;
    const bool url = IsHttpUrl(state->options.qrPayload);
    if (url) {
      state->qrOpenRect = RECT{kPreviewWidth - 82, yCursor + 3, kPreviewWidth - 20, yCursor + 23};
      state->qrCopyRect = RECT{kPreviewWidth - 134, yCursor + 3, kPreviewWidth - 86, yCursor + 23};
    } else {
      state->qrCopyRect = RECT{kPreviewWidth - 74, yCursor + 3, kPreviewWidth - 20, yCursor + 23};
    }
    yCursor += 34;
  }

  state->thumbTop = yCursor;
  yCursor += state->thumbStageHeight + 8;

  const bool hasStudioCallbacks = state->callbacks.onAnnotate || state->callbacks.onBeautify ||
                                  state->callbacks.onPin || state->callbacks.onOcr ||
                                  state->callbacks.onAiVision;
  const bool showStudioRow = state->options.showQuickStudioRow && hasStudioCallbacks;
  const int studioRowY = yCursor;
  if (showStudioRow) yCursor += 34;
  const int utilityRowY = yCursor;
  yCursor += 38;
  state->logicalHeight = yCursor + 6;

  state->scale = std::min({
      dpiScale,
      static_cast<float>(RectWidth(monitor.rcWork) - 36) / kPreviewWidth,
      static_cast<float>(RectHeight(monitor.rcWork) - 36) / state->logicalHeight});

  const int width = static_cast<int>(std::round(kPreviewWidth * state->scale));
  const int height = static_cast<int>(std::round(state->logicalHeight * state->scale));
  const int x = monitor.rcWork.right - width - 18;
  const int y = monitor.rcWork.bottom - height - 18;

  HWND window = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
      kPreviewClass, kAppName, WS_POPUP, x, y, width, height,
      nullptr, nullptr, instance, state);
  if (!window) {
    DeleteObject(state->thumbnail);
    delete state;
    return;
  }

  const auto& theme = CurrentTheme();
  ApplyWindowBackdrop(window, WindowBackdrop::Acrylic, !theme.isLight);
  ApplyWindowCornerPreference(window, theme.panelRadius <= 8.0f
                                          ? WindowCornerStyle::RoundSmall
                                          : WindowCornerStyle::Round);

  state->font = CreateFontW(-static_cast<int>(std::round(11.5f * state->scale)), 0, 0, 0,
      FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
      CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, UiFontFamily());
  state->boldFont = CreateFontW(-static_cast<int>(std::round(11.5f * state->scale)), 0, 0, 0,
      FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
      CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, UiFontFamily());

  auto addButton = [&](int id, std::wstring_view text, int left, int top, int bw, int bh, bool enabled) {
    std::wstring label(text);
    DWORD style = WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW | (enabled ? 0 : WS_DISABLED);
    HWND btn = CreateWindowExW(0, WC_BUTTONW, label.c_str(), style,
        static_cast<int>(std::round(left * state->scale)),
        static_cast<int>(std::round(top * state->scale)),
        static_cast<int>(std::round(bw * state->scale)),
        static_cast<int>(std::round(bh * state->scale)),
        window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance, nullptr);
    SendMessageW(btn, WM_SETFONT, reinterpret_cast<WPARAM>(state->font), TRUE);
  };

  if (showStudioRow) {
    const int gap = 6;
    const int bw = (kPreviewWidth - 32 - gap * 3) / 4;
    addButton(PreviewAnnotate, Tr(StrId::ActionAnnotate), 16, studioRowY, bw, 27,
              static_cast<bool>(state->callbacks.onAnnotate));
    addButton(PreviewBeautify, Tr(StrId::ActionBeautify), 16 + (bw + gap), studioRowY, bw, 27,
              static_cast<bool>(state->callbacks.onBeautify));
    addButton(PreviewPin, Tr(StrId::ActionPin), 16 + (bw + gap) * 2, studioRowY, bw, 27,
              static_cast<bool>(state->callbacks.onPin));
    const std::wstring ocrLabel = state->callbacks.onOcr && state->callbacks.onAiVision
        ? std::wstring(Tr(StrId::ActionOcr)) + L" ▾"
        : std::wstring(state->callbacks.onAiVision ? Tr(StrId::ActionAiVision) : Tr(StrId::ActionOcr));
    addButton(PreviewOcrAi, ocrLabel, 16 + (bw + gap) * 3, studioRowY, bw, 27,
              static_cast<bool>(state->callbacks.onOcr || state->callbacks.onAiVision));
  }

  // Utility Row: Copy Image (primary) | Save As | Copy As ▾ | History/Path
  const int uGap = 6;
  const int wCopy = 90;
  const int wSave = 74;
  const int wCopyAs = 74;
  const int wHist = kPreviewWidth - 32 - wCopy - wSave - wCopyAs - uGap * 3;
  addButton(PreviewCopyImage, Tr(StrId::ActionCopyImage), 16, utilityRowY, wCopy, 28, true);
  addButton(PreviewSaveAs, Tr(StrId::ActionSaveAs), 16 + wCopy + uGap, utilityRowY, wSave, 28, true);
  addButton(PreviewCopyAs, std::wstring(Tr(StrId::ActionCopyAs)) + L" ▾",
            16 + wCopy + wSave + uGap * 2, utilityRowY, wCopyAs, 28, true);
  addButton(PreviewHistory,
            state->callbacks.onOpenHistory ? Tr(StrId::ActionHistory) : Tr(StrId::ActionCopyPath),
            16 + wCopy + wSave + wCopyAs + uGap * 3, utilityRowY, wHist, 28, true);

  state->lastTickMs = GetTickCount64();
  ShowWindow(window, SW_SHOWNOACTIVATE);
  if (state->options.autoDismissMs > 0) {
    SetTimer(window, kPreviewTickTimerId, kPreviewTickIntervalMs, nullptr);
  }
}

void ShowCapturePreview(HINSTANCE instance, const Image& image,
                        std::wstring status, const fs::path& savedPath) {
  CapturePreviewOptions opts;
  opts.status = std::move(status);
  opts.savedPath = savedPath;
  opts.showQuickStudioRow = false;
  ShowCapturePreviewV2(instance, image, std::move(opts), {});
}

bool DismissCapturePreview() {
  if (HWND existing = FindWindowW(kPreviewClass, nullptr)) {
    if (!IsWindowEnabled(existing)) return false;
    ShowWindow(existing, SW_HIDE);
    DestroyWindow(existing);
    DwmFlush();
  }
  return true;
}

bool HandleCapturePreviewMessage(MSG* message) {
  HWND window = FindWindowW(kPreviewClass, nullptr);
  if (!message || !window || !IsWindowEnabled(window) ||
      (message->hwnd != window && !IsChild(window, message->hwnd))) return false;
  const HWND focus = GetFocus();
  if (message->message == WM_KEYDOWN && message->wParam == VK_RETURN &&
      focus && IsChild(window, focus)) {
    wchar_t className[32]{};
    GetClassNameW(focus, className, _countof(className));
    if (_wcsicmp(className, WC_BUTTONW) == 0 && IsWindowEnabled(focus)) {
      SendMessageW(focus, BM_CLICK, 0, 0);
      return true;
    }
  }
  return IsDialogMessageW(window, message) != FALSE;
}

}  // namespace feather
