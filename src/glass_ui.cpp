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

void PaintGlassBackground(Gdiplus::Graphics& graphics, int width, int height, float radius) {
  const auto& theme = CurrentTheme();
  graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
  auto path = CreateThemePath(Gdiplus::RectF(0.5f, 0.5f,
      static_cast<float>(width - 1), static_cast<float>(height - 1)),
      radius, theme.chamfered);
  Gdiplus::LinearGradientBrush background(
      Gdiplus::PointF(0.0f, 0.0f),
      Gdiplus::PointF(static_cast<float>(width), static_cast<float>(height)),
      theme.bgGradientStart, theme.bgGradientEnd);
  graphics.FillPath(&background, path.get());
  Gdiplus::Pen border(theme.borderColor, 1.0f);
  graphics.DrawPath(&border, path.get());
  const float inset = theme.chamfered ? radius + 4.0f : 18.0f;
  if (width > inset * 2.0f) {
    Gdiplus::Pen shine(theme.topShineColor, 1.0f);
    graphics.DrawLine(&shine, inset, 1.0f, static_cast<float>(width) - inset, 1.0f);
  }
}

Gdiplus::Color Opaque(Gdiplus::Color color) {
  return Gdiplus::Color(255, color.GetR(), color.GetG(), color.GetB());
}

void DrawTextPx(Gdiplus::Graphics& graphics, std::wstring_view value,
                const Gdiplus::RectF& rect, float pixelSize, Gdiplus::Color color,
                Gdiplus::FontStyle style = Gdiplus::FontStyleRegular,
                Gdiplus::StringAlignment alignment = Gdiplus::StringAlignmentNear) {
  // Using UnitPixel prevents GDI+ from applying system DC DPI on top of ScaleTransform.
  Gdiplus::Font font(L"Microsoft YaHei UI", pixelSize, style, Gdiplus::UnitPixel);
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
    graphics.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);
    draw(graphics, width, height);
  }
  BitBlt(target, 0, 0, width, height, buffer, 0, 0, SRCCOPY);
  SelectObject(buffer, old);
  DeleteObject(bitmap);
  DeleteDC(buffer);
  EndPaint(window, &paint);
}

void ApplyThemeWindowRegion(HWND window, int width, int height, float radius, bool chamfered) {
  if (chamfered) {
    const int cut = std::max(4, static_cast<int>(std::round(radius)));
    const POINT pts[8] = {
      {cut, 0}, {width - cut, 0},
      {width, cut}, {width, height - cut},
      {width - cut, height}, {cut, height},
      {0, height - cut}, {0, cut}
    };
    SetWindowRgn(window, CreatePolygonRgn(pts, 8, WINDING), TRUE);
  } else {
    const int d = std::max(8, static_cast<int>(std::round(radius * 2.0f)));
    SetWindowRgn(window, CreateRoundRectRgn(0, 0, width + 1, height + 1, d, d), TRUE);
  }
}

struct TrayMenuState {
  HINSTANCE instance{};
  HWND owner{};
  HWND window{};
  std::vector<TrayMenuItem> items;
  std::vector<RECT> hitRects;
  int hover{-1};
  float scale{1.0f};
};

constexpr int kTrayWidth = 312;
constexpr int kTrayHeader = 48;
constexpr int kTrayRowHeight = 34;
constexpr int kTraySepHeight = 9;

int TrayHeight(const std::vector<TrayMenuItem>& items) {
  int height = kTrayHeader + 10;
  for (const auto& item : items) height += item.separator ? kTraySepHeight : kTrayRowHeight;
  return height;
}

void LayoutTrayMenu(TrayMenuState& state) {
  state.hitRects.clear();
  int y = kTrayHeader;
  for (const auto& item : state.items) {
    if (item.separator) {
      state.hitRects.push_back(RECT{});
      y += kTraySepHeight;
    } else {
      state.hitRects.push_back(RECT{8, y, kTrayWidth - 8, y + kTrayRowHeight});
      y += kTrayRowHeight;
    }
  }
}

void PaintTrayMenu(TrayMenuState& state) {
  PaintBuffered(state.window, [&](Gdiplus::Graphics& graphics, int, int) {
    const int width = kTrayWidth;
    const int height = TrayHeight(state.items);
    const auto& theme = CurrentTheme();
    graphics.ScaleTransform(state.scale, state.scale);
    PaintGlassBackground(graphics, width, height, theme.panelRadius);

    DrawTextPx(graphics, L"捷截桀", Gdiplus::RectF(16, 8, 130, 22), 14.5f,
               theme.textPrimary, Gdiplus::FontStyleBold);
    DrawTextPx(graphics, L"截图 · 贴屏 · 翻译", Gdiplus::RectF(16, 28, 190, 15), 10.5f,
               theme.textMuted);
    Gdiplus::SolidBrush live(theme.statusDotActive);
    graphics.FillEllipse(&live, width - 22, 19, 6, 6);

    for (size_t i = 0; i < state.items.size(); ++i) {
      const auto& item = state.items[i];
      if (item.separator) {
        int y = kTrayHeader;
        for (size_t n = 0; n < i; ++n) y += state.items[n].separator ? kTraySepHeight : kTrayRowHeight;
        Gdiplus::Color sepColor(42, theme.textMuted.GetR(), theme.textMuted.GetG(), theme.textMuted.GetB());
        Gdiplus::Pen line(sepColor, 1.0f);
        graphics.DrawLine(&line, 16, y + kTraySepHeight / 2, width - 16, y + kTraySepHeight / 2);
        continue;
      }
      const RECT& r = state.hitRects[i];
      if (state.hover == static_cast<int>(i) || item.emphasized) {
        auto pill = CreateThemePath(
            Gdiplus::RectF(static_cast<float>(r.left), static_cast<float>(r.top + 2),
                static_cast<float>(RectWidth(r)), static_cast<float>(RectHeight(r) - 4)),
            theme.buttonRadius, theme.chamfered);
        const BYTE alpha = state.hover == static_cast<int>(i) ? (theme.isLight ? 44 : 62) : (theme.isLight ? 22 : 28);
        const auto accent = theme.accentPrimary;
        Gdiplus::SolidBrush selected(Gdiplus::Color(
            alpha, accent.GetR(), accent.GetG(), accent.GetB()));
        graphics.FillPath(&selected, pill.get());
      }
      const Gdiplus::RectF iconBox(static_cast<float>(r.left + 10),
          static_cast<float>(r.top + (kTrayRowHeight - 14) / 2), 14.0f, 14.0f);
      DrawUiIcon(graphics, item.icon, iconBox,
                 (state.hover == static_cast<int>(i) || item.emphasized)
                     ? theme.textAccent : theme.textSecondary, 1.35f);
      DrawTextPx(graphics, item.label,
          Gdiplus::RectF(static_cast<float>(r.left + 34), static_cast<float>(r.top), 150, static_cast<float>(kTrayRowHeight)),
          12.5f, theme.textPrimary, item.emphasized ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular);
      DrawTextPx(graphics, item.shortcut,
          Gdiplus::RectF(static_cast<float>(r.right - 114), static_cast<float>(r.top), 102, static_cast<float>(kTrayRowHeight)),
          10.5f, theme.textMuted, Gdiplus::FontStyleRegular, Gdiplus::StringAlignmentFar);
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
      POINT point{static_cast<LONG>(GET_X_LPARAM(lParam) / state->scale),
                  static_cast<LONG>(GET_Y_LPARAM(lParam) / state->scale)};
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
    case WM_LBUTTONUP: {
      const POINT point{static_cast<LONG>(GET_X_LPARAM(lParam) / state->scale),
                        static_cast<LONG>(GET_Y_LPARAM(lParam) / state->scale)};
      for (size_t i = 0; i < state->hitRects.size(); ++i) {
        if (PtInRect(&state->hitRects[i], point) && state->items[i].command) {
          PostMessageW(state->owner, kTrayCommandMessage, state->items[i].command, 0);
          break;
        }
      }
      DestroyWindow(window);
      return 0;
    }
    case WM_ACTIVATE:
      if (LOWORD(wParam) == WA_INACTIVE) DestroyWindow(window);
      return 0;
    case WM_KEYDOWN:
      if (wParam == VK_ESCAPE) DestroyWindow(window);
      else if (wParam == VK_UP || wParam == VK_DOWN) {
        const int count = static_cast<int>(state->items.size());
        int next = state->hover < 0 ? (wParam == VK_UP ? 0 : -1) : state->hover;
        for (int attempt = 0; attempt < count; ++attempt) {
          next = (next + count + (wParam == VK_UP ? -1 : 1)) % count;
          if (!state->items[next].separator && state->items[next].command) {
            state->hover = next;
            InvalidateRect(window, nullptr, FALSE);
            break;
          }
        }
      } else if (wParam == VK_RETURN && state->hover >= 0) {
        PostMessageW(state->owner, kTrayCommandMessage, state->items[state->hover].command, 0);
        DestroyWindow(window);
      }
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
  fs::path bridgePath;
  Image image;
  float scale{1.0f};
  HFONT font{};
};

constexpr int kPreviewWidth = 316;
enum PreviewCommand : int { PreviewCopy = 201, PreviewSave, PreviewPath, PreviewWsl };

void PreviewStatus(PreviewState& state, std::wstring status) {
  state.status = std::move(status);
  InvalidateRect(state.window, nullptr, FALSE);
  SetTimer(state.window, 1, 12000, nullptr);
}

void PreviewAction(PreviewState& state, int command) {
  KillTimer(state.window, 1);
  if (command == PreviewCopy) {
    PreviewStatus(state, CopyImageToClipboard(state.window, state.image)
        ? L"图片已复制 · 可直接粘贴" : L"剪贴板被占用 · 请稍后重试");
  } else if (command == PreviewSave) {
    wchar_t file[32768]{};
    const std::wstring suggested = state.savedPath.empty()
        ? TimestampFileName() : state.savedPath.wstring();
    wcsncpy_s(file, suggested.c_str(), _TRUNCATE);
    OPENFILENAMEW dialog{sizeof(dialog)};
    dialog.hwndOwner = state.window;
    dialog.lpstrFilter = L"PNG 图片\0*.png\0\0";
    dialog.lpstrFile = file;
    dialog.nMaxFile = _countof(file);
    dialog.lpstrDefExt = L"png";
    dialog.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetSaveFileNameW(&dialog)) {
      if (SavePng(state.image, file)) {
        state.savedPath = file;
        PreviewStatus(state, L"图片已保存 · 剪贴板内容保持不变");
      } else {
        PreviewStatus(state, L"保存失败 · 请检查目录权限或磁盘空间");
      }
    } else {
      SetTimer(state.window, 1, 12000, nullptr);
    }
  } else if (command == PreviewPath || command == PreviewWsl) {
    fs::path path = state.savedPath;
    if (path.empty()) {
      if (state.bridgePath.empty()) state.bridgePath = SaveClipboardBridge(state.image);
      path = state.bridgePath;
    }
    if (path.empty()) {
      PreviewStatus(state, L"创建临时图片失败 · 可先另存为");
      return;
    }
    const std::wstring text = command == PreviewWsl ? WslPathForWindowsPath(path) : path.wstring();
    if (text.empty()) {
      PreviewStatus(state, L"此目录无法转换为 WSL 路径");
      return;
    }
    PreviewStatus(state, CopyTextToClipboard(state.window, text)
        ? (command == PreviewWsl ? L"WSL 路径已复制 · 点「复制图片」切回"
                                 : L"文件路径已复制 · 点「复制图片」切回")
        : L"剪贴板被占用 · 请稍后重试");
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
  PaintBuffered(state.window, [&](Gdiplus::Graphics& graphics, int width, int height) {
    const auto& theme = CurrentTheme();
    width = static_cast<int>(std::round(width / state.scale));
    height = static_cast<int>(std::round(height / state.scale));
    graphics.ScaleTransform(state.scale, state.scale);
    PaintGlassBackground(graphics, width, height, theme.panelRadius);
    Gdiplus::SolidBrush ok(theme.statusDotActive);
    graphics.FillEllipse(&ok, 16, 17, 6, 6);
    DrawTextPx(graphics, state.status, Gdiplus::RectF(28, 8, static_cast<float>(width - 58), 24),
               12.0f, theme.textPrimary, Gdiplus::FontStyleBold);
    DrawUiIcon(graphics, UiIcon::Close,
               Gdiplus::RectF(static_cast<float>(width - 26), 14.0f, 10.0f, 10.0f),
               theme.textMuted, 1.4f);
    const std::wstring dimensions = std::to_wstring(state.sourceWidth) + L" × " +
                                    std::to_wstring(state.sourceHeight) + L" px  ·  PNG";
    DrawTextPx(graphics, dimensions, Gdiplus::RectF(16, 31, static_cast<float>(width - 32), 18),
               10.5f, theme.textMuted);

    const int imageX = (width - state.thumbnailWidth) / 2;
    const int imageY = 55;
    Gdiplus::SolidBrush shadow(Gdiplus::Color(theme.isLight ? 45 : 85, 0, 0, 0));
    auto shadowPath = CreateThemePath(Gdiplus::RectF(static_cast<float>(imageX - 2),
        static_cast<float>(imageY + 2), static_cast<float>(state.thumbnailWidth + 4),
        static_cast<float>(state.thumbnailHeight + 4)), theme.buttonRadius, theme.chamfered);
    graphics.FillPath(&shadow, shadowPath.get());
    Gdiplus::Bitmap thumbnail(state.thumbnail, nullptr);
    graphics.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    graphics.DrawImage(&thumbnail, imageX, imageY, state.thumbnailWidth, state.thumbnailHeight);
    Gdiplus::Pen imageBorder(theme.borderColor, 1.0f);
    graphics.DrawRectangle(&imageBorder, imageX - 1, imageY - 1,
                           state.thumbnailWidth + 1, state.thumbnailHeight + 1);
    const float footerY = static_cast<float>(height - 22);
    DrawTextPx(graphics, L"默认复制图片，路径按需单独复制",
               Gdiplus::RectF(16, footerY, static_cast<float>(width - 32), 16),
               10.0f, theme.textMuted);
  });
}

void DrawPreviewButton(const DRAWITEMSTRUCT& item, const PreviewState& state) {
  const auto& theme = CurrentTheme();
  Gdiplus::Graphics graphics(item.hDC);
  graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
  const bool primary = item.CtlID == PreviewCopy;
  const bool pressed = (item.itemState & ODS_SELECTED) != 0;
  auto box = CreateThemePath(Gdiplus::RectF(1, 1,
      static_cast<float>(RectWidth(item.rcItem) - 2),
      static_cast<float>(RectHeight(item.rcItem) - 2)),
      theme.buttonRadius * state.scale, theme.chamfered);
  graphics.Clear(Opaque(theme.bgGradientEnd));
  const auto accent = theme.accentPrimary;
  Gdiplus::SolidBrush fill(primary ? Gdiplus::Color(pressed ? 95 : 54,
      accent.GetR(), accent.GetG(), accent.GetB()) : Opaque(theme.bgGradientStart));
  graphics.FillPath(&fill, box.get());
  Gdiplus::Pen border(primary ? theme.accentBorder : theme.borderColor);
  graphics.DrawPath(&border, box.get());
  wchar_t text[64]{};
  GetWindowTextW(item.hwndItem, text, _countof(text));
  HGDIOBJ oldFont = SelectObject(item.hDC, state.font);
  SetBkMode(item.hDC, TRANSPARENT);
  SetTextColor(item.hDC, theme.win32Text);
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
      if (LOWORD(wParam) == IDOK) { PreviewAction(*state, PreviewCopy); return 0; }
      if (HIWORD(wParam) == BN_CLICKED) PreviewAction(*state, LOWORD(wParam));
      return 0;
    case WM_MOUSEMOVE: {
      KillTimer(window, 1);
      TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, window, 0};
      TrackMouseEvent(&track);
      return 0;
    }
    case WM_MOUSELEAVE: SetTimer(window, 1, 12000, nullptr); return 0;
    case WM_TIMER: {
      POINT cursor{};
      RECT bounds{};
      GetCursorPos(&cursor);
      GetWindowRect(window, &bounds);
      const HWND focus = GetFocus();
      if (!IsWindowEnabled(window) || PtInRect(&bounds, cursor) ||
          focus == window || (focus && IsChild(window, focus))) return 0;
      DestroyWindow(window);
      return 0;
    }
    case WM_LBUTTONUP:
      if (GET_X_LPARAM(lParam) >= static_cast<int>((kPreviewWidth - 34) * state->scale) &&
          GET_Y_LPARAM(lParam) < static_cast<int>(36 * state->scale)) {
        DestroyWindow(window);
      } else if (!state->savedPath.empty() && GET_Y_LPARAM(lParam) >= static_cast<int>(55 * state->scale) &&
                 GET_Y_LPARAM(lParam) < static_cast<int>((55 + state->thumbnailHeight) * state->scale)) {
        ShellExecuteW(window, L"open", state->savedPath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
      }
      return 0;
    case WM_RBUTTONUP:
    case WM_CLOSE: DestroyWindow(window); return 0;
    case WM_NCDESTROY:
      KillTimer(window, 1);
      if (state->thumbnail) DeleteObject(state->thumbnail);
      if (state->font) DeleteObject(state->font);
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

void DrawUiIcon(Gdiplus::Graphics& graphics, UiIcon icon,
                const Gdiplus::RectF& bounds, Gdiplus::Color color, float stroke) {
  const float x = bounds.X, y = bounds.Y, w = bounds.Width, h = bounds.Height;
  Gdiplus::Pen pen(color, stroke);
  pen.SetStartCap(Gdiplus::LineCapRound);
  pen.SetEndCap(Gdiplus::LineCapRound);
  pen.SetLineJoin(Gdiplus::LineJoinRound);
  Gdiplus::SolidBrush fill(color);

  switch (icon) {
    case UiIcon::Region: {
      const float a = w * 0.28f;
      graphics.DrawLine(&pen, x + 1, y + a, x + 1, y + 1);
      graphics.DrawLine(&pen, x + 1, y + 1, x + a, y + 1);
      graphics.DrawLine(&pen, x + w - a, y + 1, x + w - 1, y + 1);
      graphics.DrawLine(&pen, x + w - 1, y + 1, x + w - 1, y + a);
      graphics.DrawLine(&pen, x + 1, y + h - a, x + 1, y + h - 1);
      graphics.DrawLine(&pen, x + 1, y + h - 1, x + a, y + h - 1);
      graphics.DrawLine(&pen, x + w - a, y + h - 1, x + w - 1, y + h - 1);
      graphics.DrawLine(&pen, x + w - 1, y + h - 1, x + w - 1, y + h - a);
      break;
    }
    case UiIcon::Copy: {
      graphics.DrawRectangle(&pen, x + 4.5f, y + 1.5f, w - 6.0f, h - 6.0f);
      graphics.DrawLine(&pen, x + 2.0f, y + 5.0f, x + 2.0f, y + h - 2.0f);
      graphics.DrawLine(&pen, x + 2.0f, y + h - 2.0f, x + w - 5.0f, y + h - 2.0f);
      break;
    }
    case UiIcon::Window: {
      graphics.DrawRectangle(&pen, x + 1.5f, y + 2.0f, w - 3.0f, h - 4.0f);
      graphics.DrawLine(&pen, x + 1.5f, y + 5.5f, x + w - 1.5f, y + 5.5f);
      break;
    }
    case UiIcon::Fullscreen: {
      const float a = w * 0.25f;
      graphics.DrawLine(&pen, x + 1.5f, y + a + 1.0f, x + 1.5f, y + 1.5f);
      graphics.DrawLine(&pen, x + 1.5f, y + 1.5f, x + a + 1.0f, y + 1.5f);
      graphics.DrawLine(&pen, x + 1.5f, y + 1.5f, x + w * 0.36f, y + h * 0.36f);
      graphics.DrawLine(&pen, x + w - a - 1.0f, y + h - 1.5f, x + w - 1.5f, y + h - 1.5f);
      graphics.DrawLine(&pen, x + w - 1.5f, y + h - 1.5f, x + w - 1.5f, y + h - a - 1.0f);
      graphics.DrawLine(&pen, x + w - 1.5f, y + h - 1.5f, x + w * 0.64f, y + h * 0.64f);
      break;
    }
    case UiIcon::Scroll: {
      const float cx = x + w * 0.5f;
      graphics.DrawLine(&pen, cx, y + 1.5f, cx, y + h - 1.5f);
      graphics.DrawLine(&pen, cx - 3.0f, y + 4.5f, cx, y + 1.5f);
      graphics.DrawLine(&pen, cx + 3.0f, y + 4.5f, cx, y + 1.5f);
      graphics.DrawLine(&pen, cx - 3.0f, y + h - 4.5f, cx, y + h - 1.5f);
      graphics.DrawLine(&pen, cx + 3.0f, y + h - 4.5f, cx, y + h - 1.5f);
      break;
    }
    case UiIcon::Pin: {
      graphics.DrawEllipse(&pen, x + 3.0f, y + 2.0f, w - 6.0f, h - 6.0f);
      graphics.DrawLine(&pen, x + w * 0.5f, y + h - 4.0f, x + w * 0.5f, y + h - 1.0f);
      graphics.FillEllipse(&fill, x + w * 0.5f - 1.8f, y + h * 0.5f - 2.8f, 3.6f, 3.6f);
      break;
    }
    case UiIcon::Translate: {
      Gdiplus::Font font(L"Microsoft YaHei UI", std::max(9.0f, h * 0.85f), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
      Gdiplus::StringFormat fmt;
      fmt.SetAlignment(Gdiplus::StringAlignmentCenter);
      fmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);
      graphics.DrawString(L"文", 1, &font, Gdiplus::RectF(x - 1, y - 1, w + 2, h + 2), &fmt, &fill);
      break;
    }
    case UiIcon::Delay: {
      graphics.DrawEllipse(&pen, x + 1.5f, y + 1.5f, w - 3.0f, h - 3.0f);
      const float cx = x + w * 0.5f, cy = y + h * 0.5f;
      graphics.DrawLine(&pen, cx, cy, cx, y + 4.0f);
      graphics.DrawLine(&pen, cx, cy, x + w - 4.0f, cy + 1.5f);
      break;
    }
    case UiIcon::Theme: {
      const float cx = x + w * 0.5f, cy = y + h * 0.5f;
      const Gdiplus::PointF diamond[] = {
        {cx, y + 1.5f}, {x + w - 1.5f, cy}, {cx, y + h - 1.5f}, {x + 1.5f, cy}
      };
      graphics.DrawPolygon(&pen, diamond, 4);
      graphics.FillEllipse(&fill, cx - 1.6f, cy - 1.6f, 3.2f, 3.2f);
      break;
    }
    case UiIcon::TogglePins: {
      graphics.DrawEllipse(&pen, x + 1.5f, y + 3.5f, w - 3.0f, h - 7.0f);
      graphics.FillEllipse(&fill, x + w * 0.5f - 2.0f, y + h * 0.5f - 2.0f, 4.0f, 4.0f);
      break;
    }
    case UiIcon::ArrangePins: {
      const float cell = (w - 5.0f) * 0.5f;
      graphics.DrawRectangle(&pen, x + 1.5f, y + 1.5f, cell, cell);
      graphics.DrawRectangle(&pen, x + 3.5f + cell, y + 1.5f, cell, cell);
      graphics.DrawRectangle(&pen, x + 1.5f, y + 3.5f + cell, cell, cell);
      graphics.DrawRectangle(&pen, x + 3.5f + cell, y + 3.5f + cell, cell, cell);
      break;
    }
    case UiIcon::Folder: {
      const Gdiplus::PointF pts[] = {
        {x + 1.5f, y + 3.0f}, {x + 5.5f, y + 3.0f}, {x + 7.0f, y + 4.5f},
        {x + w - 1.5f, y + 4.5f}, {x + w - 1.5f, y + h - 2.0f}, {x + 1.5f, y + h - 2.0f}
      };
      graphics.DrawPolygon(&pen, pts, 6);
      break;
    }
    case UiIcon::Settings: {
      const float cx = x + w * 0.5f, cy = y + h * 0.5f;
      graphics.DrawEllipse(&pen, x + 3.0f, y + 3.0f, w - 6.0f, h - 6.0f);
      graphics.FillEllipse(&fill, cx - 1.6f, cy - 1.6f, 3.2f, 3.2f);
      for (int k = 0; k < 8; ++k) {
        const float angle = k * 3.1415926f / 4.0f;
        const float r1 = w * 0.33f, r2 = w * 0.46f;
        graphics.DrawLine(&pen, cx + std::cos(angle) * r1, cy + std::sin(angle) * r1,
                          cx + std::cos(angle) * r2, cy + std::sin(angle) * r2);
      }
      break;
    }
    case UiIcon::ClosePins:
    case UiIcon::Close: {
      graphics.DrawLine(&pen, x + 2.5f, y + 2.5f, x + w - 2.5f, y + h - 2.5f);
      graphics.DrawLine(&pen, x + w - 2.5f, y + 2.5f, x + 2.5f, y + h - 2.5f);
      break;
    }
  }
}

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
    const float inset = std::max(1.5f, size * 0.11f);
    auto tile = CreateThemePath(Gdiplus::RectF(inset, inset, size - inset * 2, size - inset * 2),
                                size * 0.24f, false);
    Gdiplus::LinearGradientBrush gradient(Gdiplus::PointF(0, 0),
        Gdiplus::PointF(static_cast<float>(size), static_cast<float>(size)),
        CurrentTheme().accentPrimary, CurrentTheme().accentSecondary);
    graphics.FillPath(&gradient, tile.get());
    Gdiplus::Pen mark(Gdiplus::Color(245, 255, 255, 255), std::max(1.2f, size * 0.068f));
    mark.SetStartCap(Gdiplus::LineCapRound);
    mark.SetEndCap(Gdiplus::LineCapRound);
    const float a = size * 0.30f, b = size * 0.70f, arm = size * 0.14f;
    graphics.DrawLine(&mark, a, a + arm, a, a);
    graphics.DrawLine(&mark, a, a, a + arm, a);
    graphics.DrawLine(&mark, b - arm, b, b, b);
    graphics.DrawLine(&mark, b, b, b, b - arm);
    graphics.DrawLine(&mark, size * 0.59f, size * 0.29f, size * 0.44f, size * 0.53f);
    graphics.DrawLine(&mark, size * 0.44f, size * 0.53f, size * 0.59f, size * 0.49f);
    graphics.DrawLine(&mark, size * 0.59f, size * 0.49f, size * 0.43f, size * 0.72f);
  }
  HBITMAP mask = ::CreateBitmap(size, size, 1, 1, nullptr);
  ICONINFO info{TRUE, 0, 0, mask, color};
  HICON icon = CreateIconIndirect(&info);
  DeleteObject(mask);
  DeleteObject(color);
  return icon;
}

void ApplyGlassEffect(HWND window, DWORD tint) {
  BOOL dark = CurrentTheme().isLight ? FALSE : TRUE;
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
  MONITORINFO monitor{sizeof(monitor)};
  GetMonitorInfoW(MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST), &monitor);
  const int logicalHeight = TrayHeight(state->items);
  state->scale = std::min({static_cast<float>(EffectiveMonitorDpi(
      MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST))) / 96.0f,
      static_cast<float>(RectWidth(monitor.rcWork) - 16) / kTrayWidth,
      static_cast<float>(RectHeight(monitor.rcWork) - 16) / logicalHeight});
  const int width = static_cast<int>(std::round(kTrayWidth * state->scale));
  const int height = static_cast<int>(std::round(logicalHeight * state->scale));
  int x = std::clamp(anchor.x - width + 16, monitor.rcWork.left + 8, monitor.rcWork.right - width - 8);
  int y = std::clamp(anchor.y - height + 8, monitor.rcWork.top + 8, monitor.rcWork.bottom - height - 8);
  HWND window = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, kTrayMenuClass, kAppName,
      WS_POPUP, x, y, width, height, owner, nullptr, instance, state);
  if (!window) { delete state; return false; }
  ApplyGlassEffect(window);
  ApplyThemeWindowRegion(window, width, height,
      CurrentTheme().panelRadius * state->scale, CurrentTheme().chamfered);
  ShowWindow(window, SW_SHOWNORMAL);
  SetForegroundWindow(window);
  return true;
}

void ShowCapturePreview(HINSTANCE instance, const Image& image,
                        std::wstring status, const fs::path& savedPath) {
  if (image.empty()) return;
  if (!DismissCapturePreview()) return;
  RegisterGlassClass(instance, kPreviewClass, PreviewProc);
  auto* state = new PreviewState;
  state->sourceWidth = image.width;
  state->sourceHeight = image.height;
  state->status = std::move(status);
  state->savedPath = savedPath;
  state->image = image;
  state->thumbnail = MakeThumbnail(image, 284, 150, state->thumbnailWidth, state->thumbnailHeight);
  if (!state->thumbnail) { delete state; return; }
  constexpr int logicalWidth = kPreviewWidth;
  const int logicalHeight = 152 + state->thumbnailHeight;
  POINT cursor{};
  GetCursorPos(&cursor);
  MONITORINFO monitor{sizeof(monitor)};
  GetMonitorInfoW(MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST), &monitor);
  state->scale = static_cast<float>(EffectiveMonitorDpi(
      MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST))) / 96.0f;
  state->scale = std::min({state->scale,
      static_cast<float>(RectWidth(monitor.rcWork) - 36) / logicalWidth,
      static_cast<float>(RectHeight(monitor.rcWork) - 36) / logicalHeight});
  const int width = static_cast<int>(std::round(logicalWidth * state->scale));
  const int height = static_cast<int>(std::round(logicalHeight * state->scale));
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
  ApplyGlassEffect(window);
  state->font = CreateFontW(-static_cast<int>(std::round(12 * state->scale)), 0, 0, 0,
      FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
      CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
  const wchar_t* labels[] = {L"复制图片", L"另存为…", L"复制文件路径", L"复制 WSL 路径"};
  for (int i = 0; i < 4; ++i) {
    const int left = 16 + (i % 2) * 145;
    const int top = 66 + state->thumbnailHeight + (i / 2) * 32;
    HWND button = CreateWindowExW(0, WC_BUTTONW, labels[i],
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
        static_cast<int>(std::round(left * state->scale)),
        static_cast<int>(std::round(top * state->scale)),
        static_cast<int>(std::round(139 * state->scale)),
        static_cast<int>(std::round(27 * state->scale)), window,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(PreviewCopy + i)), instance, nullptr);
    SendMessageW(button, WM_SETFONT, reinterpret_cast<WPARAM>(state->font), TRUE);
  }
  ApplyThemeWindowRegion(window, width, height,
      CurrentTheme().panelRadius * state->scale, CurrentTheme().chamfered);
  ShowWindow(window, SW_SHOWNOACTIVATE);
  SetTimer(window, 1, 12000, nullptr);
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
