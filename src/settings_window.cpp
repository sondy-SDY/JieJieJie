#include "settings_window.h"
#include "ai.h"
#include "glass_ui.h"
#include "hotkey.h"
#include "theme.h"
#include <cerrno>
#include <dwmapi.h>
#include <uxtheme.h>

namespace feather {
namespace {

constexpr wchar_t kSettingsClass[] = L"FeatherShot.Settings";
constexpr wchar_t kContentClass[] = L"FeatherShot.SettingsContent";
constexpr wchar_t kMutedProperty[] = L"FeatherShot.SettingsMuted";
constexpr int kSidebar = 196, kHeader = 96, kFooter = 72, kContentWidth = 662;

enum : int {
  IdTabGeneral = 80, IdTabHotkeys, IdTabScroll, IdTabAi,
  IdEndpoint = 100, IdModel, IdTarget, IdOcrLanguage, IdApiKey,
  IdAutorun, IdSaveDefault, IdLocalApi, IdSave, IdOpenConfig,
  IdTheme, IdCaptureFolder, IdBrowseFolder, IdOpenCaptureFolder,
  IdHotkeyRegion, IdHotkeyCopy, IdHotkeyScroll, IdHotkeyWindow, IdHotkeyPin,
  IdScrollPages, IdScrollDelay, IdScrollClicks, IdShowCursor, IdProvider,
  IdCancel, IdProviderNote, IdShowKey, IdThemeNote
};

enum SettingsPage : int { PageGeneral, PageHotkeys, PageScroll, PageAi, PageCount };
enum FontKind : int { FontUi, FontSmall, FontSection, FontHeading, FontBrand, FontCount };
struct Placement { HWND window{}; int page{-1}; RECT bounds{}; FontKind font{FontUi}; };
struct Card { int page; RECT bounds; };

struct OcrLanguageOption {
  std::wstring tag;
  std::wstring label;
};

struct SettingsState {
  Config* config{};
  std::function<void()> saved;
  std::wstring pendingTheme;
  bool committed{false};
  int page{PageGeneral};
  UINT dpi{96};
  HWND window{}, content{};
  HFONT fonts[FontCount]{};
  std::vector<Placement> controls;
  std::vector<Card> cards;
  std::vector<OcrLanguageOption> ocrOptions;
  int scrollX{}, scrollY{};
  bool choosingPreset{}, building{true};
  std::wstring selectedProvider{L"custom"}, customEndpoint, customModel;
};

SettingsState* State(HWND window) {
  return reinterpret_cast<SettingsState*>(GetWindowLongPtrW(window, GWLP_USERDATA));
}

int Scale(const SettingsState& state, int value) {
  return MulDiv(value, state.dpi, 96);
}

COLORREF MixColor(COLORREF a, COLORREF b, int percent) {
  return RGB((GetRValue(a) * (100 - percent) + GetRValue(b) * percent) / 100,
             (GetGValue(a) * (100 - percent) + GetGValue(b) * percent) / 100,
             (GetBValue(a) * (100 - percent) + GetBValue(b) * percent) / 100);
}

bool IsLightTheme() { return CurrentTheme().isLight; }
COLORREF CardColor() { return MixColor(CurrentTheme().win32Bg, RGB(255, 255, 255), IsLightTheme() ? 72 : 4); }
COLORREF MutedColor() { return MixColor(CurrentTheme().win32Text, CurrentTheme().win32Bg, 35); }

HBRUSH CachedBrush(int slot, COLORREF color) {
  static HBRUSH brushes[4]{};
  static COLORREF colors[4]{};
  if (!brushes[slot] || colors[slot] != color) {
    if (brushes[slot]) DeleteObject(brushes[slot]);
    brushes[slot] = CreateSolidBrush(color);
    colors[slot] = color;
  }
  return brushes[slot];
}

void ApplySettingsFrame(HWND window) {
  BOOL dark = IsLightTheme() ? FALSE : TRUE;
  DwmSetWindowAttribute(window, 20, &dark, sizeof(dark));
  const int corner = 2;
  DwmSetWindowAttribute(window, 33, &corner, sizeof(corner));
}

void UpdateFonts(SettingsState& state) {
  const int sizes[] = {14, 12, 15, 25, 19};
  for (int i = 0; i < FontCount; ++i) {
    if (state.fonts[i]) DeleteObject(state.fonts[i]);
    state.fonts[i] = CreateFontW(-Scale(state, sizes[i]), 0, 0, 0,
        i >= FontSection ? FW_SEMIBOLD : FW_NORMAL,
        FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
        CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
  }
  for (const auto& item : state.controls) {
    SendMessageW(item.window, WM_SETFONT, reinterpret_cast<WPARAM>(state.fonts[item.font]), TRUE);
  }
}

void ApplyChildControlTheme(HWND window) {
  EnumChildWindows(window, [](HWND child, LPARAM) -> BOOL {
    SetWindowTheme(child, IsLightTheme() ? L"Explorer" : L"DarkMode_Explorer", nullptr);
    InvalidateRect(child, nullptr, TRUE);
    return TRUE;
  }, 0);
}

HWND Control(HWND window, int id) {
  auto* state = State(window);
  HWND result = GetDlgItem(window, id);
  return result ? result : (state ? GetDlgItem(state->content, id) : nullptr);
}

HWND AddControl(HWND window, int page, const wchar_t* cls, const wchar_t* text, DWORD style,
                int x, int y, int w, int h, int id, FontKind font = FontUi) {
  auto& state = *State(window);
  const bool edit = wcscmp(cls, WC_EDITW) == 0;
  const bool label = wcscmp(cls, WC_STATICW) == 0;
  if (wcscmp(cls, WC_BUTTONW) == 0) style |= BS_NOTIFY;
  HWND control = CreateWindowExW(0, cls, text,
      WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | style | (label ? 0 : WS_TABSTOP) | (edit ? WS_BORDER : 0),
      0, 0, 0, 0, page < 0 ? window : state.content,
      reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
  SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(state.fonts[font]), TRUE);
  SetWindowTheme(control, IsLightTheme() ? L"Explorer" : L"DarkMode_Explorer", nullptr);
  if (edit) {
    SendMessageW(control, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN,
                 MAKELPARAM(Scale(state, 7), Scale(state, 7)));
  }
  state.controls.push_back({control, page, {x, y, x + w, y + h}, font});
  return control;
}

HWND AddLabel(HWND window, int page, const wchar_t* text, int x, int y, int w,
              int h = 22, bool muted = false, FontKind font = FontUi, int id = 0) {
  HWND result = AddControl(window, page, WC_STATICW, text, SS_LEFT, x, y, w, h, id, font);
  if (muted) SetPropW(result, kMutedProperty, reinterpret_cast<HANDLE>(1));
  return result;
}

HWND AddEdit(HWND window, int page, int id, std::wstring_view text, int x, int y, int w,
             bool password = false, bool numeric = false) {
  return AddControl(window, page, WC_EDITW, std::wstring(text).c_str(),
      ES_AUTOHSCROLL | (password ? ES_PASSWORD : 0) | (numeric ? ES_NUMBER : 0),
      x, y, w, 32, id);
}

void AddCheck(HWND window, int page, int id, const wchar_t* text, int x, int y, int w, bool checked) {
  HWND control = AddControl(window, page, WC_BUTTONW, text, BS_AUTOCHECKBOX, x, y, w, 26, id);
  SendMessageW(control, BM_SETCHECK, checked ? BST_CHECKED : BST_UNCHECKED, 0);
}

void AddCard(HWND window, int page, int y, int h, const wchar_t* title) {
  State(window)->cards.push_back({page, {24, y, 638, y + h}});
  AddLabel(window, page, title, 44, y + 19, 570, 24, false, FontSection);
}

std::wstring ControlText(HWND window, int id) {
  HWND control = Control(window, id);
  const int length = GetWindowTextLengthW(control);
  std::wstring result(static_cast<size_t>(length) + 1, L'\0');
  GetWindowTextW(control, result.data(), length + 1);
  result.resize(length);
  return result;
}

std::wstring Trim(std::wstring value) {
  const auto start = value.find_first_not_of(L" \t\r\n");
  return start == std::wstring::npos ? L"" : value.substr(start, value.find_last_not_of(L" \t\r\n") - start + 1);
}

LRESULT CALLBACK HotkeyEditProc(HWND control, UINT message, WPARAM wParam, LPARAM lParam,
                                UINT_PTR subclassId, DWORD_PTR) {
  if (message == WM_GETDLGCODE) {
    const auto* key = reinterpret_cast<MSG*>(lParam);
    if (key && (key->wParam == VK_TAB || key->wParam == VK_ESCAPE || key->wParam == VK_RETURN)) return 0;
    return DLGC_WANTALLKEYS;
  }
  if (message == WM_KEYDOWN || message == WM_SYSKEYDOWN) {
    const UINT key = static_cast<UINT>(wParam);
    if (key == VK_TAB || key == VK_ESCAPE || key == VK_RETURN) return DefSubclassProc(control, message, wParam, lParam);
    if (key == VK_CONTROL || key == VK_LCONTROL || key == VK_RCONTROL ||
        key == VK_SHIFT || key == VK_LSHIFT || key == VK_RSHIFT ||
        key == VK_MENU || key == VK_LMENU || key == VK_RMENU ||
        key == VK_LWIN || key == VK_RWIN) return 0;
    UINT modifiers = 0;
    if (GetKeyState(VK_CONTROL) & 0x8000) modifiers |= MOD_CONTROL;
    if (GetKeyState(VK_SHIFT) & 0x8000) modifiers |= MOD_SHIFT;
    if (GetKeyState(VK_MENU) & 0x8000) modifiers |= MOD_ALT;
    if ((GetKeyState(VK_LWIN) | GetKeyState(VK_RWIN)) & 0x8000) modifiers |= MOD_WIN;
    const std::wstring formatted = FormatShortcut(Shortcut{key, modifiers});
    if (!formatted.empty()) {
      SetWindowTextW(control, formatted.c_str());
      SendMessageW(control, EM_SETSEL, formatted.size(), formatted.size());
    }
    return 0;
  }
  if (message == WM_CHAR || message == WM_SYSCHAR) return 0;
  if (message == WM_NCDESTROY) RemoveWindowSubclass(control, HotkeyEditProc, subclassId);
  return DefSubclassProc(control, message, wParam, lParam);
}

int PageHeight(int page) {
  constexpr int heights[] = {632, 440, 502, 672};
  return heights[page];
}

void LayoutContent(SettingsState& state) {
  RECT client{};
  GetClientRect(state.content, &client);
  const int totalH = Scale(state, PageHeight(state.page));
  const int totalW = Scale(state, kContentWidth);

  SCROLLINFO vertical{sizeof(vertical), SIF_RANGE | SIF_PAGE | SIF_POS};
  vertical.nMin = 0;
  vertical.nMax = std::max(0, totalH - 1);
  vertical.nPage = static_cast<UINT>(std::max(1, RectHeight(client)));
  vertical.nPos = std::clamp(state.scrollY, 0, std::max(0, totalH - RectHeight(client)));
  SetScrollInfo(state.content, SB_VERT, &vertical, TRUE);

  SCROLLINFO horizontal{sizeof(horizontal), SIF_RANGE | SIF_PAGE | SIF_POS};
  horizontal.nMin = 0;
  horizontal.nMax = std::max(0, totalW - 1);
  horizontal.nPage = static_cast<UINT>(std::max(1, RectWidth(client)));
  horizontal.nPos = std::clamp(state.scrollX, 0, std::max(0, totalW - RectWidth(client)));
  SetScrollInfo(state.content, SB_HORZ, &horizontal, TRUE);

  GetClientRect(state.content, &client);
  vertical.nPage = static_cast<UINT>(std::max(1, RectHeight(client)));
  vertical.nPos = std::clamp(state.scrollY, 0, std::max(0, totalH - RectHeight(client)));
  horizontal.nPage = static_cast<UINT>(std::max(1, RectWidth(client)));
  horizontal.nPos = std::clamp(state.scrollX, 0, std::max(0, totalW - RectWidth(client)));
  SetScrollInfo(state.content, SB_VERT, &vertical, TRUE);
  SetScrollInfo(state.content, SB_HORZ, &horizontal, TRUE);
  state.scrollY = GetScrollPos(state.content, SB_VERT);
  state.scrollX = GetScrollPos(state.content, SB_HORZ);

  int pageCount = 0;
  for (const auto& item : state.controls) if (item.page >= 0) ++pageCount;
  HDWP defer = BeginDeferWindowPos(pageCount);
  for (const auto& item : state.controls) {
    if (item.page < 0) continue;
    const bool visible = item.page == state.page;
    const int x = Scale(state, item.bounds.left) - state.scrollX;
    const int y = Scale(state, item.bounds.top) - state.scrollY;
    const int w = Scale(state, RectWidth(item.bounds));
    const int h = Scale(state, RectHeight(item.bounds));
    const UINT flags = SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS | SWP_NOREDRAW |
                       (visible ? SWP_SHOWWINDOW : SWP_HIDEWINDOW);
    if (defer) {
      defer = DeferWindowPos(defer, item.window, nullptr, x, y, w, h, flags);
    } else {
      SetWindowPos(item.window, nullptr, x, y, w, h, flags);
    }
  }
  if (defer) EndDeferWindowPos(defer);

  RedrawWindow(state.content, nullptr, nullptr,
               RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_UPDATENOW);
}

void LayoutWindow(SettingsState& state) {
  RECT client{};
  GetClientRect(state.window, &client);
  const int width = RectWidth(client), height = RectHeight(client);
  SetWindowPos(state.content, nullptr, Scale(state, kSidebar), Scale(state, kHeader),
               std::max(1, width - Scale(state, kSidebar)),
               std::max(1, height - Scale(state, kHeader + kFooter)),
               SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS);
  for (const auto& item : state.controls) {
    if (item.page >= 0) continue;
    RECT r = item.bounds;
    int x = Scale(state, r.left), y = Scale(state, r.top);
    const int id = GetDlgCtrlID(item.window);
    if (id == IdSave) { x = width - Scale(state, 144); y = height - Scale(state, 54); }
    else if (id == IdCancel) { x = width - Scale(state, 248); y = height - Scale(state, 54); }
    else if (id == IdOpenConfig) y = height - Scale(state, 54);
    SetWindowPos(item.window, nullptr, x, y,
                 Scale(state, RectWidth(r)), Scale(state, RectHeight(r)),
                 SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS);
  }
  LayoutContent(state);
  RedrawWindow(state.window, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE);
}

void ShowPage(HWND window, int page) {
  auto& state = *State(window);
  state.page = page;
  state.scrollX = state.scrollY = 0;
  LayoutContent(state);
  for (int id = IdTabGeneral; id <= IdTabAi; ++id) {
    InvalidateRect(Control(window, id), nullptr, TRUE);
  }
  InvalidateRect(window, nullptr, TRUE);
}

void EnsureVisible(SettingsState& state, HWND control) {
  if (GetParent(control) != state.content) return;
  RECT item{}, client{};
  GetWindowRect(control, &item);
  MapWindowPoints(HWND_DESKTOP, state.content, reinterpret_cast<POINT*>(&item), 2);
  GetClientRect(state.content, &client);
  int dy = 0, dx = 0;
  if (item.top < Scale(state, 12)) dy = item.top - Scale(state, 12);
  else if (item.bottom > client.bottom - Scale(state, 12)) dy = item.bottom - client.bottom + Scale(state, 12);
  if (item.left < Scale(state, 12)) dx = item.left - Scale(state, 12);
  else if (item.right > client.right - Scale(state, 12)) dx = item.right - client.right + Scale(state, 12);
  if (dx || dy) {
    state.scrollY += dy;
    state.scrollX += dx;
    LayoutContent(state);
  }
}

void DrawThemeShape(HDC dc, RECT r, COLORREF fill, COLORREF border, int radius, bool chamfered) {
  HBRUSH brush = CreateSolidBrush(fill);
  HPEN pen = CreatePen(PS_SOLID, 1, border);
  HGDIOBJ oldBrush = SelectObject(dc, brush);
  HGDIOBJ oldPen = SelectObject(dc, pen);
  if (chamfered) {
    const int cut = std::max(2, std::min({radius, RectWidth(r) / 3, RectHeight(r) / 3}));
    const POINT pts[8] = {
      {r.left + cut, r.top}, {r.right - 1 - cut, r.top},
      {r.right - 1, r.top + cut}, {r.right - 1, r.bottom - 1 - cut},
      {r.right - 1 - cut, r.bottom - 1}, {r.left + cut, r.bottom - 1},
      {r.left, r.bottom - 1 - cut}, {r.left, r.top + cut}
    };
    Polygon(dc, pts, 8);
  } else {
    RoundRect(dc, r.left, r.top, r.right, r.bottom, radius, radius);
  }
  SelectObject(dc, oldBrush);
  SelectObject(dc, oldPen);
  DeleteObject(brush);
  DeleteObject(pen);
}

void DrawButton(const DRAWITEMSTRUCT& item, SettingsState& state) {
  const auto& theme = CurrentTheme();
  const bool nav = item.CtlID >= IdTabGeneral && item.CtlID <= IdTabAi;
  const bool selected = nav && static_cast<int>(item.CtlID) - IdTabGeneral == state.page;
  const bool primary = item.CtlID == IdSave;
  RECT r = item.rcItem;
  InflateRect(&r, -1, -1);
  COLORREF bg = nav ? theme.win32Bg : CardColor();
  if (selected) bg = MixColor(theme.win32Bg, theme.win32Accent, 14);
  if (primary) bg = theme.win32Accent;
  if (item.itemState & ODS_SELECTED) bg = MixColor(bg, theme.win32Text, 10);
  const int radius = Scale(state, static_cast<int>(std::round(theme.buttonRadius * 1.4f)));
  DrawThemeShape(item.hDC, r, bg,
      nav || primary ? bg : MixColor(theme.win32Bg, theme.win32Text, 18),
      radius, theme.chamfered);
  if (selected) {
    RECT mark{r.left + Scale(state, 8), r.top + Scale(state, 12),
              r.left + Scale(state, 11), r.bottom - Scale(state, 12)};
    FillRect(item.hDC, &mark, CachedBrush(3, theme.win32Accent));
  }
  SetBkMode(item.hDC, TRANSPARENT);
  SetTextColor(item.hDC, primary ? (IsLightTheme() ? RGB(255, 255, 255) : RGB(12, 24, 30))
      : selected ? theme.win32Accent : theme.win32Text);
  HGDIOBJ oldFont = SelectObject(item.hDC, state.fonts[FontUi]);
  wchar_t label[96]{};
  GetWindowTextW(item.hwndItem, label, _countof(label));
  RECT focusRect = r;
  if (nav) r.left += Scale(state, 24);
  DrawTextW(item.hDC, label, -1, &r, (nav ? DT_LEFT : DT_CENTER) | DT_VCENTER | DT_SINGLELINE);
  if (item.itemState & ODS_FOCUS) {
    if (nav) focusRect.left += Scale(state, 15);
    InflateRect(&focusRect, -Scale(state, 4), -Scale(state, 4));
    DrawFocusRect(item.hDC, &focusRect);
  }
  SelectObject(item.hDC, oldFont);
}

LRESULT CALLBACK ContentProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
  if (message == WM_NCCREATE) {
    SetWindowLongPtrW(window, GWLP_USERDATA,
        reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams));
  }
  auto* state = State(window);
  if (!state) return DefWindowProcW(window, message, wParam, lParam);
  switch (message) {
    case WM_COMMAND:
    case WM_DRAWITEM:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX:
      return SendMessageW(state->window, message, wParam, lParam);
    case WM_ERASEBKGND:
      return 1;
    case WM_PAINT: {
      PAINTSTRUCT paint{};
      HDC target = BeginPaint(window, &paint);
      RECT client{};
      GetClientRect(window, &client);
      const int w = std::max(1, RectWidth(client)), h = std::max(1, RectHeight(client));
      HDC dc = CreateCompatibleDC(target);
      HBITMAP bitmap = CreateCompatibleBitmap(target, w, h);
      HGDIOBJ oldBmp = SelectObject(dc, bitmap);

      const auto& theme = CurrentTheme();
      FillRect(dc, &client, CachedBrush(0, theme.win32Bg));
      const int cardRadius = Scale(*state, static_cast<int>(std::round(theme.panelRadius)));
      const COLORREF cardBorder = theme.chamfered
          ? MixColor(theme.win32Bg, theme.win32Accent, 24)
          : MixColor(theme.win32Bg, theme.win32Text, 10);
      for (const auto& card : state->cards) {
        if (card.page != state->page) continue;
        RECT r{Scale(*state, card.bounds.left) - state->scrollX,
               Scale(*state, card.bounds.top) - state->scrollY,
               Scale(*state, card.bounds.right) - state->scrollX,
               Scale(*state, card.bounds.bottom) - state->scrollY};
        DrawThemeShape(dc, r, CardColor(), cardBorder, cardRadius, theme.chamfered);
      }

      BitBlt(target, 0, 0, w, h, dc, 0, 0, SRCCOPY);
      SelectObject(dc, oldBmp);
      DeleteObject(bitmap);
      DeleteDC(dc);
      EndPaint(window, &paint);
      return 0;
    }
    case WM_MOUSEWHEEL:
    case WM_VSCROLL:
    case WM_HSCROLL: {
      const bool horizontal = message == WM_HSCROLL;
      SCROLLINFO info{sizeof(info), SIF_ALL};
      GetScrollInfo(window, horizontal ? SB_HORZ : SB_VERT, &info);
      int p = info.nPos;
      if (message == WM_MOUSEWHEEL) {
        p -= GET_WHEEL_DELTA_WPARAM(wParam) * Scale(*state, 44) / WHEEL_DELTA;
      } else {
        switch (LOWORD(wParam)) {
          case SB_LINEUP: p -= Scale(*state, 32); break;
          case SB_LINEDOWN: p += Scale(*state, 32); break;
          case SB_PAGEUP: p -= static_cast<int>(info.nPage); break;
          case SB_PAGEDOWN: p += static_cast<int>(info.nPage); break;
          case SB_THUMBTRACK: p = info.nTrackPos; break;
          case SB_TOP: p = info.nMin; break;
          case SB_BOTTOM: p = info.nMax; break;
          default: return 0;
        }
      }
      if (horizontal) state->scrollX = p;
      else state->scrollY = p;
      LayoutContent(*state);
      return 0;
    }
  }
  return DefWindowProcW(window, message, wParam, lParam);
}

std::optional<fs::path> PickFolder(HWND owner, const fs::path& initial) {
  ComPtr<IFileDialog> dialog;
  if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) {
    return std::nullopt;
  }
  DWORD options = 0;
  dialog->GetOptions(&options);
  dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
  dialog->SetTitle(L"选择截图保存文件夹");
  if (!initial.empty()) {
    ComPtr<IShellItem> folder;
    if (SUCCEEDED(SHCreateItemFromParsingName(initial.c_str(), nullptr, IID_PPV_ARGS(&folder)))) {
      dialog->SetFolder(folder.Get());
    }
  }
  if (dialog->Show(owner) != S_OK) return std::nullopt;
  ComPtr<IShellItem> result;
  if (FAILED(dialog->GetResult(&result))) return std::nullopt;
  PWSTR raw = nullptr;
  if (FAILED(result->GetDisplayName(SIGDN_FILESYSPATH, &raw))) return std::nullopt;
  fs::path path(raw);
  CoTaskMemFree(raw);
  return path;
}

void BuildGeneralPage(HWND window, const Config& config) {
  AddCard(window, PageGeneral, 8, 246, L"截图与保存");
  AddLabel(window, PageGeneral, L"完成截图后自动复制图片，可直接粘贴到聊天、文档或画图。", 44, 60, 570, 24, true);
  AddCheck(window, PageGeneral, IdSaveDefault, L"同时保存一份 PNG 到截图文件夹", 44, 98, 560, config.saveByDefault);
  AddLabel(window, PageGeneral, L"截图文件夹", 44, 144, 540);
  AddEdit(window, PageGeneral, IdCaptureFolder, ResolveCaptureDirectory(config.captureDirectory).wstring(), 44, 172, 382);
  AddControl(window, PageGeneral, WC_BUTTONW, L"选择…", BS_OWNERDRAW, 436, 172, 80, 32, IdBrowseFolder);
  AddControl(window, PageGeneral, WC_BUTTONW, L"打开", BS_OWNERDRAW, 526, 172, 90, 32, IdOpenCaptureFolder);
  AddLabel(window, PageGeneral, L"按 Shift 临时切换保存方式；文件路径请在预览中单独复制。", 44, 218, 570, 22, true, FontSmall);

  AddCard(window, PageGeneral, 270, 194, L"风格与启动");
  AddLabel(window, PageGeneral, L"界面风格", 44, 322, 110);
  HWND theme = AddControl(window, PageGeneral, WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_VSCROLL,
                          164, 316, 452, 240, IdTheme);
  const auto& themes = GetAvailableThemes();
  const std::wstring activeThemeId = ResolveThemeId(config.theme);
  const Theme* activeTheme = &themes.front();
  for (size_t i = 0; i < themes.size(); ++i) {
    SendMessageW(theme, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(themes[i].name.c_str()));
    if (themes[i].id == activeThemeId) {
      SendMessageW(theme, CB_SETCURSEL, i, 0);
      activeTheme = &themes[i];
    }
  }
  AddLabel(window, PageGeneral, activeTheme->description.c_str(),
           164, 356, 452, 36, true, FontSmall, IdThemeNote);
  AddCheck(window, PageGeneral, IdAutorun, L"登录 Windows 后自动启动", 44, 412, 550, config.launchAtLogin);

  AddCard(window, PageGeneral, 480, 132, L"本机接口");
  AddCheck(window, PageGeneral, IdLocalApi, L"启用本机 API（127.0.0.1）", 44, 528, 550, config.localApiEnabled);
  AddLabel(window, PageGeneral,
           (L"端口 " + std::to_wstring(config.apiPort) + L" · 调用凭据见配置目录中的 settings.ini").c_str(),
           44, 568, 570, 24, true, FontSmall);
}

void BuildHotkeyPage(HWND window, const Config& config) {
  AddCard(window, PageHotkeys, 8, 408, L"全局快捷键");
  AddLabel(window, PageHotkeys, L"点击输入框，再直接按下需要的组合键。", 44, 59, 570, 24, true);
  struct Row { const wchar_t* title; const wchar_t* hint; int id; const std::wstring* value; };
  const Row rows[] = {
    {L"区域截图", L"框选后立即复制图片", IdHotkeyRegion, &config.hotkeyRegion},
    {L"仅复制图片", L"本次截图不写入文件", IdHotkeyCopy, &config.hotkeyCopy},
    {L"滚动长截图", L"连续捕获可滚动区域", IdHotkeyScroll, &config.hotkeyScroll},
    {L"当前窗口", L"快速截取活动窗口", IdHotkeyWindow, &config.hotkeyWindow},
    {L"截图并贴屏", L"将截图固定在桌面上", IdHotkeyPin, &config.hotkeyPin}
  };
  int y = 106;
  for (const auto& row : rows) {
    AddLabel(window, PageHotkeys, row.title, 44, y, 244);
    AddLabel(window, PageHotkeys, row.hint, 44, y + 23, 244, 20, true, FontSmall);
    HWND edit = AddEdit(window, PageHotkeys, row.id, *row.value, 328, y + 3, 288);
    SetWindowSubclass(edit, HotkeyEditProc, static_cast<UINT_PTR>(row.id), 0);
    y += 58;
  }
}

void BuildScrollPage(HWND window, const Config& config) {
  AddCard(window, PageScroll, 8, 290, L"捕获参数");
  AddLabel(window, PageScroll, L"自动拼接会忽略固定页头与页脚，并在页面到底时停止。", 44, 60, 570, 24, true);
  struct Row { const wchar_t* label; int id; int value; const wchar_t* hint; };
  const Row rows[] = {
    {L"最大捕获帧数", IdScrollPages, config.scrollPages, L"2–500 帧，推荐 50"},
    {L"每帧等待时间", IdScrollDelay, config.scrollDelayMs, L"80–2000 ms；动态网页建议 300+"},
    {L"滚轮步长", IdScrollClicks, config.scrollWheelClicks, L"1–20；拼接不稳时调小"}
  };
  int y = 110;
  for (const auto& row : rows) {
    AddLabel(window, PageScroll, row.label, 44, y + 6, 144);
    AddEdit(window, PageScroll, row.id, std::to_wstring(row.value), 196, y, 100, false, true);
    AddLabel(window, PageScroll, row.hint, 312, y + 7, 300, 22, true, FontSmall);
    y += 54;
  }
  AddCard(window, PageScroll, 314, 164, L"使用提示");
  AddLabel(window, PageScroll,
           L"将鼠标放在可滚动的网页或列表上，按快捷键，再点击高亮区域或手动框选。捕获时按 Esc，可结束并保留已经拼接的内容。",
           44, 364, 570, 55, true);
  AddCheck(window, PageScroll, IdShowCursor, L"普通截图包含鼠标指针（滚动截屏始终隐藏）", 44, 430, 570, config.showCursor);
}

void BuildAiPage(HWND window, const Config& config) {
  auto& state = *State(window);
  AddCard(window, PageAi, 8, 424, L"服务商与模型");
  AddLabel(window, PageAi, L"服务商预设", 44, 64, 126);
  HWND provider = AddControl(window, PageAi, WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_VSCROLL,
                             176, 58, 440, 220, IdProvider);
  const auto& presets = GetAiProviderPresets();
  state.customEndpoint = config.aiEndpoint;
  state.customModel = config.aiModel;
  for (size_t i = 0; i < presets.size(); ++i) {
    SendMessageW(provider, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(presets[i].name.c_str()));
    if (presets[i].id == config.aiProvider) {
      SendMessageW(provider, CB_SETCURSEL, i, 0);
      state.selectedProvider = presets[i].id;
    }
  }
  if (SendMessageW(provider, CB_GETCURSEL, 0, 0) == CB_ERR) SendMessageW(provider, CB_SETCURSEL, 0, 0);

  AddLabel(window, PageAi, L"接口地址", 44, 112, 126);
  AddEdit(window, PageAi, IdEndpoint, config.aiEndpoint, 176, 106, 440);
  AddLabel(window, PageAi, L"模型", 44, 160, 126);
  AddEdit(window, PageAi, IdModel, config.aiModel, 176, 154, 440);
  AddLabel(window, PageAi, L"API Key", 44, 208, 126);
  HWND key = AddEdit(window, PageAi, IdApiKey, L"", 176, 202, 348, true);
  SendMessageW(key, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"留空保留已保存的 Key"));
  AddControl(window, PageAi, WC_BUTTONW, L"显示", BS_OWNERDRAW, 536, 202, 80, 32, IdShowKey);
  AddLabel(window, PageAi,
           L"Key 使用 Windows DPAPI 加密。切换预设仅填写地址和模型；请确认 Key 属于所选服务商。",
           176, 246, 440, 44, true, FontSmall);
  AddLabel(window, PageAi, L"目标语言", 44, 304, 126);
  AddEdit(window, PageAi, IdTarget, config.targetLanguage, 176, 298, 440);

  AddLabel(window, PageAi, L"OCR 语言", 44, 352, 126);
  HWND language = AddControl(window, PageAi, WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_VSCROLL,
                             176, 346, 440, 220, IdOcrLanguage);
  state.ocrOptions = {
    {L"", L"自动识别（推荐 · 支持中英混排等已安装语言）"},
    {L"zh-Hans-CN", L"简体中文 (zh-Hans-CN · 含英文混排)"},
    {L"zh-Hant-TW", L"繁体中文 (zh-Hant-TW)"},
    {L"en-US", L"English (en-US)"},
    {L"ja", L"日本語 (ja)"},
    {L"ko", L"한국어 (ko)"},
  };
  const std::wstring normalizedOcr = NormalizeOcrLanguageTag(config.ocrLanguage);
  if (!normalizedOcr.empty()) {
    const bool known = std::any_of(state.ocrOptions.begin(), state.ocrOptions.end(),
        [&](const OcrLanguageOption& opt) { return _wcsicmp(opt.tag.c_str(), normalizedOcr.c_str()) == 0; });
    if (!known) state.ocrOptions.push_back({normalizedOcr, normalizedOcr});
  }
  int selectedOcr = 0;
  for (size_t i = 0; i < state.ocrOptions.size(); ++i) {
    SendMessageW(language, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(state.ocrOptions[i].label.c_str()));
    if (!normalizedOcr.empty() && _wcsicmp(state.ocrOptions[i].tag.c_str(), normalizedOcr.c_str()) == 0) {
      selectedOcr = static_cast<int>(i);
    }
  }
  SendMessageW(language, CB_SETCURSEL, selectedOcr, 0);
  AddLabel(window, PageAi, L"建议保持“自动识别”；无需填写说明文字。", 176, 384, 440, 24, true, FontSmall);

  AddCard(window, PageAi, 448, 200, L"先识字，再贴屏翻译");
  AddLabel(window, PageAi,
           L"Windows OCR 在本机识别文字位置后发送给 AI，译文会原位排版并直接贴屏在屏幕上（支持右键对比原图或复制译文）；未检出文字且模型支持识图时自动转为直译贴屏。",
           44, 500, 570, 64, true);
  HWND note = AddLabel(window, PageAi,
                       L"只有翻译会访问所选 AI 服务；普通截图、滚动截图和贴图编辑均在本机完成。",
                       44, 574, 570, 48, true, FontSmall, IdProviderNote);
  if (const auto* preset = FindAiProviderPreset(state.selectedProvider)) {
    SetWindowTextW(note, preset->description.c_str());
  }
}

void SelectProvider(HWND window) {
  auto& state = *State(window);
  const auto selected = SendMessageW(Control(window, IdProvider), CB_GETCURSEL, 0, 0);
  const auto& presets = GetAiProviderPresets();
  if (selected < 0 || static_cast<size_t>(selected) >= presets.size()) return;
  const auto& preset = presets[selected];
  if (state.selectedProvider == L"custom") {
    state.customEndpoint = ControlText(window, IdEndpoint);
    state.customModel = ControlText(window, IdModel);
  }
  state.choosingPreset = true;
  state.selectedProvider = preset.id;
  SetWindowTextW(Control(window, IdEndpoint),
                 preset.id == L"custom" ? state.customEndpoint.c_str() : preset.endpoint.c_str());
  SetWindowTextW(Control(window, IdModel),
                 preset.id == L"custom" ? state.customModel.c_str() : preset.model.c_str());
  state.choosingPreset = false;
  SetWindowTextW(Control(window, IdProviderNote), preset.description.c_str());
}

void MarkCustomProvider(HWND window) {
  auto& state = *State(window);
  if (state.building || state.choosingPreset || state.selectedProvider == L"custom") return;
  const auto& presets = GetAiProviderPresets();
  for (size_t i = 0; i < presets.size(); ++i) {
    if (presets[i].id == L"custom") {
      SendMessageW(Control(window, IdProvider), CB_SETCURSEL, i, 0);
      break;
    }
  }
  state.selectedProvider = L"custom";
}

struct ShortcutField { int id; const wchar_t* label; std::wstring* target; };

bool ReadAndValidateShortcuts(HWND window, const std::vector<ShortcutField>& fields) {
  std::vector<Shortcut> parsed;
  for (const auto& field : fields) {
    const auto shortcut = ParseShortcut(ControlText(window, field.id));
    if (!shortcut || std::find(parsed.begin(), parsed.end(), *shortcut) != parsed.end()) {
      ShowPage(window, PageHotkeys);
      MessageBoxW(window,
          (std::wstring(L"请检查“") + field.label + L"”：需要有效且不重复的组合键，例如 Ctrl+Shift+A、Alt+F9 或 PrtSc。").c_str(),
          L"检查快捷键", MB_OK | MB_ICONWARNING);
      SetFocus(Control(window, field.id));
      EnsureVisible(*State(window), Control(window, field.id));
      return false;
    }
    parsed.push_back(*shortcut);
  }
  for (size_t i = 0; i < fields.size(); ++i) *fields[i].target = FormatShortcut(parsed[i]);
  return true;
}

bool ReadInteger(HWND window, int id, const wchar_t* label, int low, int high, int& value) {
  const std::wstring text = Trim(ControlText(window, id));
  wchar_t* end = nullptr;
  errno = 0;
  const long parsed = std::wcstol(text.c_str(), &end, 10);
  if (text.empty() || end == text.c_str() || *end || errno == ERANGE || parsed < low || parsed > high) {
    ShowPage(window, PageScroll);
    MessageBoxW(window,
        (std::wstring(label) + L"请输入 " + std::to_wstring(low) + L"–" + std::to_wstring(high) + L" 之间的整数。").c_str(),
        L"检查捕获参数", MB_OK | MB_ICONWARNING);
    SetFocus(Control(window, id));
    EnsureVisible(*State(window), Control(window, id));
    return false;
  }
  value = static_cast<int>(parsed);
  return true;
}

void SaveSettings(HWND window) {
  auto& state = *State(window);
  Config next = *state.config;
  const std::vector<ShortcutField> fields = {
    {IdHotkeyRegion, L"区域截图", &next.hotkeyRegion},
    {IdHotkeyCopy, L"仅复制图片", &next.hotkeyCopy},
    {IdHotkeyScroll, L"滚动长截图", &next.hotkeyScroll},
    {IdHotkeyWindow, L"当前窗口", &next.hotkeyWindow},
    {IdHotkeyPin, L"截图并贴屏", &next.hotkeyPin}
  };
  if (!ReadAndValidateShortcuts(window, fields) ||
      !ReadInteger(window, IdScrollPages, L"最大捕获帧数", 2, 500, next.scrollPages) ||
      !ReadInteger(window, IdScrollDelay, L"每帧等待时间", 80, 2000, next.scrollDelayMs) ||
      !ReadInteger(window, IdScrollClicks, L"滚轮步长", 1, 20, next.scrollWheelClicks)) return;

  next.theme = ResolveThemeId(state.pendingTheme);
  next.captureDirectory = Trim(ControlText(window, IdCaptureFolder));
  next.aiEndpoint = NormalizeAiEndpoint(Trim(ControlText(window, IdEndpoint)));
  next.aiModel = Trim(ControlText(window, IdModel));
  next.aiProvider = state.selectedProvider;
  next.targetLanguage = Trim(ControlText(window, IdTarget));

  const auto ocrSel = SendMessageW(Control(window, IdOcrLanguage), CB_GETCURSEL, 0, 0);
  if (ocrSel >= 0 && static_cast<size_t>(ocrSel) < state.ocrOptions.size()) {
    next.ocrLanguage = state.ocrOptions[ocrSel].tag;
  } else {
    next.ocrLanguage = L"";
  }

  if (!IsValidAiEndpoint(next.aiEndpoint) || next.aiModel.empty() || next.targetLanguage.empty()) {
    ShowPage(window, PageAi);
    MessageBoxW(window, L"请填写有效的 HTTP(S) 接口地址、模型和目标语言。", L"检查 AI 设置", MB_OK | MB_ICONWARNING);
    return;
  }
  auto checked = [&](int id) { return SendMessageW(Control(window, id), BM_GETCHECK, 0, 0) == BST_CHECKED; };
  next.launchAtLogin = checked(IdAutorun);
  next.saveByDefault = checked(IdSaveDefault);
  next.showCursor = checked(IdShowCursor);
  next.localApiEnabled = checked(IdLocalApi);
  next.preferLocalOcr = true;
  const std::wstring key = Trim(ControlText(window, IdApiKey));
  const auto saveResult = next.SaveWithApiKey(key);
  if (saveResult != ConfigSaveResult::Saved) {
    const wchar_t* message = L"配置文件写入失败，原有设置和 API Key 未更改。请检查配置目录是否可写。";
    if (saveResult == ConfigSaveResult::ApiKeyWriteFailed) {
      ShowPage(window, PageAi);
      message = L"API Key 加密保存失败，原有设置和 API Key 已保留，请重试。";
    } else if (saveResult == ConfigSaveResult::RollbackFailed) {
      message = L"API Key 保存失败，且旧配置恢复失败。旧 API Key 仍保留，但磁盘配置可能已更改。请检查配置目录权限；备份保留在配置目录的 .jiejiejie-*.tmp 文件中，请先完成恢复再重启应用。";
    }
    MessageBoxW(window, message, L"未保存设置", MB_OK | MB_ICONERROR);
    return;
  }
  const bool autorunOk = next.ApplyAutorun(next.launchAtLogin);
  next.RegisterUrlProtocol();
  *state.config = next;
  state.committed = true;
  if (state.saved) state.saved();
  if (!autorunOk) {
    MessageBoxW(window, L"设置已保存，但无法更新 Windows 自动启动项。", L"自动启动未更新", MB_OK | MB_ICONWARNING);
  }
  DestroyWindow(window);
}

LRESULT CALLBACK SettingsProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
  auto* state = State(window);
  if (message == WM_NCCREATE) {
    state = static_cast<SettingsState*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
    state->window = window;
    SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
  }
  if (!state) return DefWindowProcW(window, message, wParam, lParam);
  switch (message) {
    case WM_CREATE: {
      state->dpi = GetDpiForWindow(window);
      UpdateFonts(*state);
      ApplySettingsFrame(window);
      state->content = CreateWindowExW(WS_EX_CONTROLPARENT, kContentClass, L"",
          WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_HSCROLL | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
          0, 0, 0, 0, window, nullptr, GetModuleHandleW(nullptr), state);
      if (!state->content) return -1;
      const wchar_t* names[] = {L"常规", L"快捷键", L"滚动截屏", L"AI 翻译"};
      for (int i = 0; i < PageCount; ++i) {
        AddControl(window, -1, WC_BUTTONW, names[i], BS_OWNERDRAW, 16, 112 + i * 50, 164, 42, IdTabGeneral + i);
      }
      BuildGeneralPage(window, *state->config);
      BuildHotkeyPage(window, *state->config);
      BuildScrollPage(window, *state->config);
      BuildAiPage(window, *state->config);
      AddControl(window, -1, WC_BUTTONW, L"配置目录", BS_OWNERDRAW, 16, 0, 164, 36, IdOpenConfig);
      AddControl(window, -1, WC_BUTTONW, L"取消", BS_OWNERDRAW, 0, 0, 88, 36, IdCancel);
      AddControl(window, -1, WC_BUTTONW, L"保存设置", BS_OWNERDRAW, 0, 0, 120, 36, IdSave);
      state->building = false;
      ShowPage(window, PageGeneral);
      return 0;
    }
    case WM_GETMINMAXINFO: {
      auto* info = reinterpret_cast<MINMAXINFO*>(lParam);
      MONITORINFO monitor{sizeof(monitor)};
      GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor);
      info->ptMinTrackSize = {
        std::min(Scale(*state, 640), RectWidth(monitor.rcWork)),
        std::min(Scale(*state, 430), RectHeight(monitor.rcWork))
      };
      return 0;
    }
    case WM_SIZE:
      if (state->content) LayoutWindow(*state);
      return 0;
    case WM_DPICHANGED: {
      state->dpi = HIWORD(wParam);
      UpdateFonts(*state);
      const RECT r = *reinterpret_cast<RECT*>(lParam);
      MONITORINFO monitor{sizeof(monitor)};
      GetMonitorInfoW(MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST), &monitor);
      const int width = std::min(RectWidth(r), RectWidth(monitor.rcWork));
      const int height = std::min(RectHeight(r), RectHeight(monitor.rcWork));
      const int left = std::clamp(r.left, monitor.rcWork.left, monitor.rcWork.right - width);
      const int top = std::clamp(r.top, monitor.rcWork.top, monitor.rcWork.bottom - height);
      SetWindowPos(window, nullptr, left, top, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
      LayoutWindow(*state);
      return 0;
    }
    case WM_DRAWITEM:
      DrawButton(*reinterpret_cast<DRAWITEMSTRUCT*>(lParam), *state);
      return TRUE;
    case WM_ERASEBKGND:
      return 1;
    case WM_PAINT: {
      PAINTSTRUCT paint{};
      HDC target = BeginPaint(window, &paint);
      RECT client{};
      GetClientRect(window, &client);
      const int w = std::max(1, RectWidth(client)), h = std::max(1, RectHeight(client));
      HDC dc = CreateCompatibleDC(target);
      HBITMAP bitmap = CreateCompatibleBitmap(target, w, h);
      HGDIOBJ oldBmp = SelectObject(dc, bitmap);

      const auto& theme = CurrentTheme();
      FillRect(dc, &client, CachedBrush(0, theme.win32Bg));
      SetBkMode(dc, TRANSPARENT);
      SetTextColor(dc, theme.win32Text);
      HGDIOBJ oldFont = SelectObject(dc, state->fonts[FontBrand]);
      RECT brand{Scale(*state, 26), Scale(*state, 28), Scale(*state, 184), Scale(*state, 60)};
      DrawTextW(dc, L"捷截桀", -1, &brand, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
      SelectObject(dc, state->fonts[FontSmall]);
      SetTextColor(dc, MutedColor());
      RECT slogan{Scale(*state, 27), Scale(*state, 65), Scale(*state, 184), Scale(*state, 88)};
      DrawTextW(dc, L"截图，直接粘贴。", -1, &slogan, DT_LEFT | DT_SINGLELINE);

      const wchar_t* headings[] = {L"常规设置", L"快捷键", L"滚动截屏", L"AI 翻译"};
      const wchar_t* descriptions[] = {
        L"让截图自然融入你的日常工作。",
        L"用顺手的组合键，更快地开始。",
        L"把长页面，完整留在一张图片里。",
        L"选好服务商，让图片里的文字换种语言并贴屏显示。"
      };
      SelectObject(dc, state->fonts[FontHeading]);
      SetTextColor(dc, theme.win32Text);
      RECT title{Scale(*state, kSidebar + 24), Scale(*state, 21), client.right - Scale(*state, 20), Scale(*state, 55)};
      DrawTextW(dc, headings[state->page], -1, &title, DT_SINGLELINE | DT_VCENTER);
      SelectObject(dc, state->fonts[FontUi]);
      SetTextColor(dc, MutedColor());
      RECT subtitle{Scale(*state, kSidebar + 25), Scale(*state, 64), client.right - Scale(*state, 20), Scale(*state, 88)};
      DrawTextW(dc, descriptions[state->page], -1, &subtitle, DT_SINGLELINE | DT_END_ELLIPSIS);
      SelectObject(dc, state->fonts[FontSmall]);
      RECT footer{Scale(*state, kSidebar + 24), client.bottom - Scale(*state, 47), client.right - Scale(*state, 270), client.bottom - Scale(*state, 20)};
      DrawTextW(dc, L"修改在保存后生效", -1, &footer, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);

      HPEN pen = CreatePen(PS_SOLID, 1, MixColor(theme.win32Bg, theme.win32Text, 10));
      HGDIOBJ oldPen = SelectObject(dc, pen);
      MoveToEx(dc, Scale(*state, kSidebar), 0, nullptr);
      LineTo(dc, Scale(*state, kSidebar), client.bottom);
      MoveToEx(dc, Scale(*state, kSidebar), client.bottom - Scale(*state, kFooter), nullptr);
      LineTo(dc, client.right, client.bottom - Scale(*state, kFooter));
      SelectObject(dc, oldPen);
      DeleteObject(pen);
      SelectObject(dc, oldFont);

      BitBlt(target, 0, 0, w, h, dc, 0, 0, SRCCOPY);
      SelectObject(dc, oldBmp);
      DeleteObject(bitmap);
      DeleteDC(dc);
      EndPaint(window, &paint);
      return 0;
    }
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN: {
      HDC dc = reinterpret_cast<HDC>(wParam);
      SetTextColor(dc, GetPropW(reinterpret_cast<HWND>(lParam), kMutedProperty)
          ? MutedColor() : CurrentTheme().win32Text);
      SetBkMode(dc, TRANSPARENT);
      return reinterpret_cast<LRESULT>(CachedBrush(1, CardColor()));
    }
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX: {
      HDC dc = reinterpret_cast<HDC>(wParam);
      SetTextColor(dc, CurrentTheme().win32EditText);
      SetBkColor(dc, CurrentTheme().win32EditBg);
      return reinterpret_cast<LRESULT>(CachedBrush(2, CurrentTheme().win32EditBg));
    }
    case DM_GETDEFID:
      return MAKELRESULT(IdSave, DC_HASDEFID);
    case WM_COMMAND: {
      const int id = LOWORD(wParam), event = HIWORD(wParam);
      if (event == EN_SETFOCUS || event == CBN_SETFOCUS || event == BN_SETFOCUS) {
        EnsureVisible(*state, reinterpret_cast<HWND>(lParam));
      }
      if (id >= IdTabGeneral && id <= IdTabAi && event == BN_CLICKED) {
        ShowPage(window, id - IdTabGeneral);
      } else if (id == IdTheme && event == CBN_SELCHANGE) {
        const auto selection = SendMessageW(Control(window, IdTheme), CB_GETCURSEL, 0, 0);
        const auto& themes = GetAvailableThemes();
        if (selection >= 0 && static_cast<size_t>(selection) < themes.size()) {
          state->pendingTheme = themes[selection].id;
          SetCurrentTheme(state->pendingTheme);
          SetWindowTextW(Control(window, IdThemeNote), themes[selection].description.c_str());
          ApplySettingsFrame(window);
          ApplyChildControlTheme(window);
          RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_ERASE);
        }
      } else if (id == IdProvider && event == CBN_SELCHANGE) {
        SelectProvider(window);
      } else if ((id == IdEndpoint || id == IdModel) && event == EN_CHANGE) {
        MarkCustomProvider(window);
      } else if (id == IdBrowseFolder && event == BN_CLICKED) {
        const auto selected = PickFolder(window, ControlText(window, IdCaptureFolder));
        if (selected) SetWindowTextW(Control(window, IdCaptureFolder), selected->c_str());
      } else if (id == IdOpenCaptureFolder && event == BN_CLICKED) {
        const fs::path folder = ResolveCaptureDirectory(ControlText(window, IdCaptureFolder));
        ShellExecuteW(window, L"open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
      } else if (id == IdOpenConfig && event == BN_CLICKED) {
        ShellExecuteW(window, L"open", Config::DataDirectory().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
      } else if (id == IdShowKey && event == BN_CLICKED) {
        HWND key = Control(window, IdApiKey);
        const bool hidden = SendMessageW(key, EM_GETPASSWORDCHAR, 0, 0) != 0;
        SendMessageW(key, EM_SETPASSWORDCHAR, hidden ? 0 : L'●', 0);
        InvalidateRect(key, nullptr, TRUE);
        SetWindowTextW(Control(window, IdShowKey), hidden ? L"隐藏" : L"显示");
      } else if (id == IdSave && event == BN_CLICKED) {
        SaveSettings(window);
      } else if (id == IdCancel || id == IDCANCEL) {
        SendMessageW(window, WM_CLOSE, 0, 0);
      } else if (id == IDOK) {
        SaveSettings(window);
      }
      return 0;
    }
    case WM_CLOSE:
      DestroyWindow(window);
      return 0;
    case WM_NCDESTROY:
      if (!state->committed) SetCurrentTheme(state->config->theme);
      for (auto font : state->fonts) if (font) DeleteObject(font);
      SetWindowLongPtrW(window, GWLP_USERDATA, 0);
      delete state;
      return DefWindowProcW(window, message, wParam, lParam);
  }
  return DefWindowProcW(window, message, wParam, lParam);
}

bool RegisterWindow(HINSTANCE instance) {
  static HICON icon = CreateBrandIcon(32);
  WNDCLASSEXW content{sizeof(content)};
  content.hInstance = instance;
  content.lpfnWndProc = ContentProc;
  content.lpszClassName = kContentClass;
  content.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  if (!RegisterClassExW(&content) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
  WNDCLASSEXW cls{sizeof(cls)};
  cls.hInstance = instance;
  cls.lpfnWndProc = SettingsProc;
  cls.lpszClassName = kSettingsClass;
  cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  cls.hIcon = icon;
  return RegisterClassExW(&cls) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
}

}  // namespace

bool HandleSettingsMessage(MSG* message) {
  HWND window = FindWindowW(kSettingsClass, nullptr);
  if (!window || !message || (message->hwnd != window && !IsChild(window, message->hwnd))) return false;
  auto* state = State(window);
  if (message->message == WM_MOUSEWHEEL && state && state->content) {
    bool comboDropped = false;
    for (int id : {IdTheme, IdProvider, IdOcrLanguage}) {
      HWND combo = Control(window, id);
      if (combo && SendMessageW(combo, CB_GETDROPPEDSTATE, 0, 0) != 0) {
        comboDropped = true;
        break;
      }
    }
    if (!comboDropped) {
      POINT cursor{GET_X_LPARAM(message->lParam), GET_Y_LPARAM(message->lParam)};
      RECT contentRect{};
      GetWindowRect(state->content, &contentRect);
      if (PtInRect(&contentRect, cursor)) {
        SendMessageW(state->content, WM_MOUSEWHEEL, message->wParam, message->lParam);
        return true;
      }
    }
  }
  const HWND focus = GetFocus();
  if (message->message == WM_KEYDOWN && message->wParam == VK_RETURN && focus && IsChild(window, focus)) {
    wchar_t className[32]{};
    GetClassNameW(focus, className, _countof(className));
    if (_wcsicmp(className, WC_BUTTONW) == 0 && IsWindowEnabled(focus)) {
      SendMessageW(focus, BM_CLICK, 0, 0);
      return true;
    }
  }
  const bool handled = IsDialogMessageW(window, message) != FALSE;
  if (handled && IsWindow(window) && focus != GetFocus()) {
    EnsureVisible(*State(window), GetFocus());
  }
  return handled;
}

void ShowSettingsWindow(HINSTANCE instance, HWND, Config* config, std::function<void()> saved) {
  if (HWND existing = FindWindowW(kSettingsClass, nullptr)) {
    ShowWindow(existing, SW_RESTORE);
    SetWindowPos(existing, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    SetForegroundWindow(existing);
    return;
  }
  if (!RegisterWindow(instance)) {
    const std::wstring error = L"无法注册设置窗口：" + GetLastErrorText();
    MessageBoxW(nullptr, error.c_str(), L"捷截桀", MB_OK | MB_ICONERROR);
    return;
  }
  auto* state = new SettingsState;
  state->config = config;
  state->saved = std::move(saved);
  state->pendingTheme = ResolveThemeId(config->theme);
  POINT cursor{};
  GetCursorPos(&cursor);
  MONITORINFO monitor{sizeof(monitor)};
  GetMonitorInfoW(MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST), &monitor);
  const DWORD style = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
  UINT dpi = EffectiveMonitorDpi(MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST));
  RECT size{0, 0, MulDiv(882, dpi, 96), MulDiv(690, dpi, 96)};
  AdjustWindowRectExForDpi(&size, style, FALSE, WS_EX_CONTROLPARENT, dpi);
  const int width = std::min(RectWidth(size), RectWidth(monitor.rcWork) - 24);
  const int height = std::min(RectHeight(size), RectHeight(monitor.rcWork) - 24);
  const int x = monitor.rcWork.left + (RectWidth(monitor.rcWork) - width) / 2;
  const int y = monitor.rcWork.top + (RectHeight(monitor.rcWork) - height) / 2;
  HWND window = CreateWindowExW(WS_EX_CONTROLPARENT, kSettingsClass, L"捷截桀 · 设置", style,
      x, y, width, height, nullptr, nullptr, instance, state);
  if (!window) {
    const std::wstring error = L"无法创建设置窗口：" + GetLastErrorText();
    MessageBoxW(nullptr, error.c_str(), L"捷截桀", MB_OK | MB_ICONERROR);
    return;
  }
  ShowWindow(window, SW_SHOW);
  SetWindowPos(window, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
  SetForegroundWindow(window);
  SetFocus(Control(window, IdTabGeneral));
}

}  // namespace feather
