#include "glass_ui.h"
#include "theme.h"
#include <dwmapi.h>

namespace feather {
namespace {

constexpr wchar_t kTrayMenuClass[] = L"FeatherShot.GlassTrayMenu";
constexpr wchar_t kPreviewClass[] = L"FeatherShot.CapturePreview";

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

std::unique_ptr<Gdiplus::GraphicsPath> RoundedPath(const Gdiplus::RectF& rect, float radius) {
  auto path = std::make_unique<Gdiplus::GraphicsPath>();
  const float diameter = std::min(radius * 2.0f, std::min(rect.Width, rect.Height));
  path->AddArc(rect.X, rect.Y, diameter, diameter, 180.0f, 90.0f);
  path->AddArc(rect.GetRight() - diameter, rect.Y, diameter, diameter, 270.0f, 90.0f);
  path->AddArc(rect.GetRight() - diameter, rect.GetBottom() - diameter,
              diameter, diameter, 0.0f, 90.0f);
  path->AddArc(rect.X, rect.GetBottom() - diameter, diameter, diameter, 90.0f, 90.0f);
  path->CloseFigure();
  return path;
}

void PaintGlassBackground(Gdiplus::Graphics& graphics, int width, int height,
                          float radius = 18.0f) {
  graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
  auto path = RoundedPath(Gdiplus::RectF(0.5f, 0.5f,
      static_cast<float>(width - 1), static_cast<float>(height - 1)), radius);
  Gdiplus::LinearGradientBrush background(
      Gdiplus::PointF(0.0f, 0.0f), Gdiplus::PointF(static_cast<float>(width), static_cast<float>(height)),
      CurrentTheme().bgGradientStart, CurrentTheme().bgGradientEnd);
  graphics.FillPath(&background, path.get());
  Gdiplus::Pen border(CurrentTheme().borderColor, 1.0f);
  graphics.DrawPath(&border, path.get());
  Gdiplus::Pen shine(CurrentTheme().topShineColor, 1.0f);
  graphics.DrawLine(&shine, 22.0f, 1.0f, static_cast<float>(width - 22), 1.0f);
}

Gdiplus::Color Opaque(Gdiplus::Color color) {
  return Gdiplus::Color(255, color.GetR(), color.GetG(), color.GetB());
}

bool IsLightTheme() {
  const COLORREF background = CurrentTheme().win32Bg;
  return (GetRValue(background) * 299 + GetGValue(background) * 587 +
          GetBValue(background) * 114) / 1000 >= 160;
}

void DrawText(Gdiplus::Graphics& graphics, std::wstring_view value,
              const Gdiplus::RectF& rect, float size, Gdiplus::Color color,
              Gdiplus::FontStyle style = Gdiplus::FontStyleRegular,
              Gdiplus::StringAlignment alignment = Gdiplus::StringAlignmentNear) {
  Gdiplus::Font font(L"Microsoft YaHei UI", size, style, Gdiplus::UnitPoint);
  Gdiplus::StringFormat format;
  format.SetAlignment(alignment);
  format.SetLineAlignment(Gdiplus::StringAlignmentCenter);
  format.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
  format.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
  std::wstring copy(value);
  Gdiplus::SolidBrush brush(color);
  graphics.DrawString(copy.c_str(), static_cast<INT>(copy.size()), &font, rect, &format, &brush);
}

void PaintBuffered(HWND window, const std::function<void(Gdiplus::Graphics&, int, int)>& draw) {
  PAINTSTRUCT paint{};
  HDC target = BeginPaint(window, &paint);
  RECT client{};
  GetClientRect(window, &client);
  const int width = RectWidth(client), height = RectHeight(client);
  HDC buffer = CreateCompatibleDC(target);
  HBITMAP bitmap = CreateCompatibleBitmap(target, width, height);
  HGDIOBJ old = SelectObject(buffer, bitmap);
  {
    Gdiplus::Graphics graphics(buffer);
    draw(graphics, width, height);
  }
  BitBlt(target, 0, 0, width, height, buffer, 0, 0, SRCCOPY);
  SelectObject(buffer, old);
  DeleteObject(bitmap);
  DeleteDC(buffer);
  EndPaint(window, &paint);
}

struct TrayMenuState {
  HINSTANCE instance{};
  HWND owner{};
  HWND window{};
  std::vector<TrayMenuItem> items;
  std::vector<RECT> hitRects;
  int hover{-1};
};

int TrayHeight(const std::vector<TrayMenuItem>& items) {
  int height = 62 + 14;
  for (const auto& item : items) height += item.separator ? 13 : 42;
  return height;
}

void LayoutTrayMenu(TrayMenuState& state) {
  state.hitRects.clear();
  int y = 62;
  for (const auto& item : state.items) {
    if (item.separator) {
      state.hitRects.push_back(RECT{});
      y += 13;
    } else {
      state.hitRects.push_back(RECT{10, y, 382, y + 42});
      y += 42;
    }
  }
}

void PaintTrayMenu(TrayMenuState& state) {
  PaintBuffered(state.window, [&](Gdiplus::Graphics& graphics, int width, int height) {
    PaintGlassBackground(graphics, width, height);
    Gdiplus::SolidBrush glow(CurrentTheme().ambientGlowColor);
    graphics.FillEllipse(&glow, -40, -55, 190, 145);
    DrawText(graphics, L"捷截桀", Gdiplus::RectF(20, 10, 160, 29), 14.0f,
             CurrentTheme().textPrimary, Gdiplus::FontStyleBold);
    DrawText(graphics, L"快一点，也漂亮一点", Gdiplus::RectF(20, 34, 240, 20), 8.5f,
             CurrentTheme().textMuted);
    Gdiplus::SolidBrush live(CurrentTheme().statusDotActive);
    graphics.FillEllipse(&live, width - 29, 25, 8, 8);

    for (size_t i = 0; i < state.items.size(); ++i) {
      const auto& item = state.items[i];
      if (item.separator) {
        int y = i < state.hitRects.size() && state.hitRects[i].top ? state.hitRects[i].top : 0;
        if (y == 0) {
          y = 62;
          for (size_t n = 0; n < i; ++n) y += state.items[n].separator ? 13 : 42;
        }
        Gdiplus::Pen line(CurrentTheme().borderColor);
        graphics.DrawLine(&line, 21, y + 6, width - 21, y + 6);
        continue;
      }
      const RECT& r = state.hitRects[i];
      if (state.hover == static_cast<int>(i) || item.emphasized) {
        auto pill = RoundedPath(Gdiplus::RectF(static_cast<float>(r.left), static_cast<float>(r.top + 2),
            static_cast<float>(RectWidth(r)), static_cast<float>(RectHeight(r) - 4)), 11.0f);
        const BYTE alpha = state.hover == static_cast<int>(i) ? 62 : 28;
        const auto accent = CurrentTheme().accentPrimary;
        Gdiplus::SolidBrush selected(Gdiplus::Color(
            alpha, accent.GetR(), accent.GetG(), accent.GetB()));
        graphics.FillPath(&selected, pill.get());
      }
      DrawText(graphics, item.glyph,
          Gdiplus::RectF(static_cast<float>(r.left + 10), static_cast<float>(r.top), 28, 42), 12.0f,
          CurrentTheme().textAccent, Gdiplus::FontStyleBold,
          Gdiplus::StringAlignmentCenter);
      DrawText(graphics, item.label,
          Gdiplus::RectF(static_cast<float>(r.left + 47), static_cast<float>(r.top), 190, 42), 10.0f,
          CurrentTheme().textPrimary, item.emphasized ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular);
      DrawText(graphics, item.shortcut,
          Gdiplus::RectF(static_cast<float>(r.right - 128), static_cast<float>(r.top), 112, 42), 8.5f,
          CurrentTheme().textMuted, Gdiplus::FontStyleRegular,
          Gdiplus::StringAlignmentFar);
    }
  });
}

LRESULT CALLBACK TrayMenuProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
  auto* state = reinterpret_cast<TrayMenuState*>(GetWindowLongPtrW(window, GWLP_USERDATA));
  if (message == WM_NCCREATE) {
    state = static_cast<TrayMenuState*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
    state->window = window;
    SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
  }
  if (!state) return DefWindowProcW(window, message, wParam, lParam);
  switch (message) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: PaintTrayMenu(*state); return 0;
    case WM_MOUSEMOVE: {
      POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
      int next = -1;
      for (size_t i = 0; i < state->hitRects.size(); ++i) {
        if (PtInRect(&state->hitRects[i], point)) { next = static_cast<int>(i); break; }
      }
      if (next != state->hover) {
        state->hover = next;
        InvalidateRect(window, nullptr, FALSE);
      }
      TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, window, 0};
      TrackMouseEvent(&track);
      return 0;
    }
    case WM_MOUSELEAVE:
      state->hover = -1;
      InvalidateRect(window, nullptr, FALSE);
      return 0;
    case WM_LBUTTONUP:
      if (state->hover >= 0 && state->hover < static_cast<int>(state->items.size())) {
        const UINT command = state->items[state->hover].command;
        if (command) PostMessageW(state->owner, kTrayCommandMessage, command, 0);
      }
      DestroyWindow(window);
      return 0;
    case WM_ACTIVATE:
      if (LOWORD(wParam) == WA_INACTIVE) DestroyWindow(window);
      return 0;
    case WM_KEYDOWN:
      if (wParam == VK_ESCAPE) DestroyWindow(window);
      return 0;
    case WM_NCDESTROY:
      SetWindowLongPtrW(window, GWLP_USERDATA, 0);
      delete state;
      return DefWindowProcW(window, message, wParam, lParam);
  }
  return DefWindowProcW(window, message, wParam, lParam);
}

struct PreviewState {
  HWND window{};
  HBITMAP thumbnail{};
  int thumbnailWidth{};
  int thumbnailHeight{};
  int sourceWidth{};
  int sourceHeight{};
  std::wstring status;
  fs::path savedPath;
};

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
  PaintBuffered(state.window, [&](Gdiplus::Graphics& graphics, int width, int height) {
    PaintGlassBackground(graphics, width, height, 20.0f);
    Gdiplus::SolidBrush glow(CurrentTheme().ambientGlowColor);
    graphics.FillEllipse(&glow, width - 130, -62, 180, 130);
    Gdiplus::SolidBrush ok(CurrentTheme().statusDotActive);
    graphics.FillEllipse(&ok, 18, 20, 10, 10);
    DrawText(graphics, state.status, Gdiplus::RectF(38, 8, static_cast<float>(width - 58), 34),
             10.5f, CurrentTheme().textPrimary, Gdiplus::FontStyleBold);
    const std::wstring dimensions = std::to_wstring(state.sourceWidth) + L" × " +
                                    std::to_wstring(state.sourceHeight);
    DrawText(graphics, dimensions, Gdiplus::RectF(18, 36, static_cast<float>(width - 36), 24),
             8.5f, CurrentTheme().textMuted);

    const int imageX = (width - state.thumbnailWidth) / 2;
    const int imageY = 66;
    Gdiplus::SolidBrush shadow(Gdiplus::Color(95, 0, 0, 0));
    auto shadowPath = RoundedPath(Gdiplus::RectF(static_cast<float>(imageX - 3),
        static_cast<float>(imageY + 3), static_cast<float>(state.thumbnailWidth + 6),
        static_cast<float>(state.thumbnailHeight + 6)), 12.0f);
    graphics.FillPath(&shadow, shadowPath.get());
    HDC dc = graphics.GetHDC();
    HDC source = CreateCompatibleDC(dc);
    HGDIOBJ old = SelectObject(source, state.thumbnail);
    BitBlt(dc, imageX, imageY, state.thumbnailWidth, state.thumbnailHeight, source, 0, 0, SRCCOPY);
    SelectObject(source, old);
    DeleteDC(source);
    graphics.ReleaseHDC(dc);
    Gdiplus::Pen imageBorder(CurrentTheme().borderColor, 1.0f);
    graphics.DrawRectangle(&imageBorder, imageX - 1, imageY - 1,
                           state.thumbnailWidth + 1, state.thumbnailHeight + 1);
  });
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
    case WM_TIMER: DestroyWindow(window); return 0;
    case WM_LBUTTONUP:
      if (!state->savedPath.empty()) {
        ShellExecuteW(window, L"open", state->savedPath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
      }
      DestroyWindow(window);
      return 0;
    case WM_RBUTTONUP:
    case WM_CLOSE: DestroyWindow(window); return 0;
    case WM_NCDESTROY:
      KillTimer(window, 1);
      if (state->thumbnail) DeleteObject(state->thumbnail);
      SetWindowLongPtrW(window, GWLP_USERDATA, 0);
      delete state;
      return DefWindowProcW(window, message, wParam, lParam);
  }
  return DefWindowProcW(window, message, wParam, lParam);
}

void RegisterGlassClass(HINSTANCE instance, const wchar_t* name, WNDPROC proc) {
  WNDCLASSEXW cls{sizeof(cls)};
  cls.hInstance = instance;
  cls.lpfnWndProc = proc;
  cls.lpszClassName = name;
  cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  cls.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
  RegisterClassExW(&cls);
}

}  // namespace

HICON CreateBrandIcon(int size) {
  BITMAPV5HEADER header{};
  header.bV5Size = sizeof(header);
  header.bV5Width = size;
  header.bV5Height = -size;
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
    Gdiplus::Bitmap bitmap(size, size, size * 4, PixelFormat32bppARGB,
                           static_cast<BYTE*>(pixels));
    Gdiplus::Graphics graphics(&bitmap);
    graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    graphics.Clear(Gdiplus::Color(0, 0, 0, 0));
    const float inset = std::max(1.0f, size * 0.06f);
    auto tile = RoundedPath(Gdiplus::RectF(inset, inset, size - inset * 2, size - inset * 2),
                            size * 0.27f);
    Gdiplus::LinearGradientBrush gradient(Gdiplus::PointF(0, 0),
        Gdiplus::PointF(static_cast<float>(size), static_cast<float>(size)),
        CurrentTheme().accentPrimary, CurrentTheme().accentSecondary);
    graphics.FillPath(&gradient, tile.get());
    Gdiplus::Pen mark(Gdiplus::Color(245, 255, 255, 255), std::max(1.4f, size * 0.075f));
    mark.SetStartCap(Gdiplus::LineCapRound);
    mark.SetEndCap(Gdiplus::LineCapRound);
    const float a = size * 0.28f, b = size * 0.72f, arm = size * 0.15f;
    graphics.DrawLine(&mark, a, a + arm, a, a);
    graphics.DrawLine(&mark, a, a, a + arm, a);
    graphics.DrawLine(&mark, b - arm, b, b, b);
    graphics.DrawLine(&mark, b, b, b, b - arm);
    graphics.DrawLine(&mark, size * 0.60f, size * 0.27f, size * 0.43f, size * 0.54f);
    graphics.DrawLine(&mark, size * 0.43f, size * 0.54f, size * 0.61f, size * 0.50f);
    graphics.DrawLine(&mark, size * 0.61f, size * 0.50f, size * 0.42f, size * 0.76f);
  }
  HBITMAP mask = ::CreateBitmap(size, size, 1, 1, nullptr);
  ICONINFO info{TRUE, 0, 0, mask, color};
  HICON icon = CreateIconIndirect(&info);
  DeleteObject(mask);
  DeleteObject(color);
  return icon;
}

void ApplyGlassEffect(HWND window, DWORD tint) {
  BOOL dark = IsLightTheme() ? FALSE : TRUE;
  DwmSetWindowAttribute(window, 20, &dark, sizeof(dark));
  const int corner = 2;
  DwmSetWindowAttribute(window, 33, &corner, sizeof(corner));
  auto setComposition = reinterpret_cast<SetWindowCompositionAttributeFn>(
      GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetWindowCompositionAttribute"));
  if (setComposition) {
    AccentPolicy policy{4, 2, (tint == 0xD91E1B2A) ? CurrentTheme().windowTint : tint, 0};
    CompositionAttributeData data{19, &policy, sizeof(policy)};
    setComposition(window, &data);
  }
}

bool ShowGlassTrayMenu(HINSTANCE instance, HWND owner, POINT anchor,
                       std::vector<TrayMenuItem> items) {
  if (HWND existing = FindWindowW(kTrayMenuClass, nullptr)) DestroyWindow(existing);
  RegisterGlassClass(instance, kTrayMenuClass, TrayMenuProc);
  auto* state = new TrayMenuState{instance, owner, nullptr, std::move(items)};
  LayoutTrayMenu(*state);
  constexpr int width = 392;
  const int height = TrayHeight(state->items);
  MONITORINFO monitor{sizeof(monitor)};
  GetMonitorInfoW(MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST), &monitor);
  int x = std::clamp(anchor.x - width + 16, monitor.rcWork.left + 8, monitor.rcWork.right - width - 8);
  int y = std::clamp(anchor.y - height + 8, monitor.rcWork.top + 8, monitor.rcWork.bottom - height - 8);
  HWND window = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, kTrayMenuClass, kAppName,
      WS_POPUP, x, y, width, height, owner, nullptr, instance, state);
  if (!window) { delete state; return false; }
  ApplyGlassEffect(window);
  ShowWindow(window, SW_SHOWNORMAL);
  SetForegroundWindow(window);
  return true;
}

void ShowCapturePreview(HINSTANCE instance, const Image& image,
                        std::wstring status, const fs::path& savedPath) {
  if (image.empty()) return;
  if (HWND existing = FindWindowW(kPreviewClass, nullptr)) DestroyWindow(existing);
  RegisterGlassClass(instance, kPreviewClass, PreviewProc);
  auto* state = new PreviewState;
  state->sourceWidth = image.width;
  state->sourceHeight = image.height;
  state->status = std::move(status);
  state->savedPath = savedPath;
  state->thumbnail = MakeThumbnail(image, 312, 176, state->thumbnailWidth, state->thumbnailHeight);
  if (!state->thumbnail) { delete state; return; }
  constexpr int width = 344;
  const int height = 82 + state->thumbnailHeight;
  POINT cursor{};
  GetCursorPos(&cursor);
  MONITORINFO monitor{sizeof(monitor)};
  GetMonitorInfoW(MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST), &monitor);
  const int x = monitor.rcWork.right - width - 18;
  const int y = monitor.rcWork.bottom - height - 18;
  HWND window = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
      kPreviewClass, kAppName, WS_POPUP, x, y, width, height,
      nullptr, nullptr, instance, state);
  if (!window) {
    DeleteObject(state->thumbnail);
    delete state;
    return;
  }
  ApplyGlassEffect(window);
  SetWindowRgn(window, CreateRoundRectRgn(0, 0, width + 1, height + 1, 24, 24), TRUE);
  ShowWindow(window, SW_SHOWNOACTIVATE);
  SetTimer(window, 1, 6000, nullptr);
}

}  // namespace feather
