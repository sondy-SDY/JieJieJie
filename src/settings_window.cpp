#include "settings_window.h"
#include "ai.h"
#include "glass_ui.h"
#include "hotkey.h"
#include "theme.h"
#include <array>
#include <dwmapi.h>
#include <uxtheme.h>

namespace feather {
namespace {

constexpr wchar_t kSettingsClass[] = L"FeatherShot.Settings";
constexpr wchar_t kPageProperty[] = L"FeatherShot.SettingsPage";

enum : int {
  IdTabGeneral = 80, IdTabHotkeys, IdTabScroll, IdTabAi,
  IdEndpoint = 100, IdModel, IdTarget, IdOcrLanguage, IdApiKey,
  IdAutorun, IdSaveDefault, IdLocalOcr, IdLocalApi, IdSave, IdOpenConfig,
  IdTheme, IdCaptureFolder, IdBrowseFolder, IdOpenCaptureFolder,
  IdHotkeyRegion, IdHotkeyCopy, IdHotkeyScroll, IdHotkeyWindow, IdHotkeyPin,
  IdScrollPages, IdScrollDelay, IdScrollClicks, IdShowCursor
};

enum SettingsPage : int { PageGeneral, PageHotkeys, PageScroll, PageAi, PageCount };

HFONT UiFont() {
  static HFONT font = CreateFontW(-16, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
      DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
      DEFAULT_PITCH, L"Microsoft YaHei UI");
  return font;
}

HFONT HeaderFont() {
  static HFONT font = CreateFontW(-25, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
      DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
      DEFAULT_PITCH, L"Microsoft YaHei UI");
  return font;
}

HBRUSH ThemedBrush(HBRUSH& cache, COLORREF& cachedColor, COLORREF color) {
  if (!cache || cachedColor != color) {
    if (cache) DeleteObject(cache);
    cache = CreateSolidBrush(color);
    cachedColor = color;
  }
  return cache;
}

HBRUSH SurfaceBrush() {
  static HBRUSH brush = nullptr;
  static COLORREF color = 0;
  return ThemedBrush(brush, color, CurrentTheme().win32Bg);
}

HBRUSH EditBrush() {
  static HBRUSH brush = nullptr;
  static COLORREF color = 0;
  return ThemedBrush(brush, color, CurrentTheme().win32EditBg);
}

bool IsLightTheme() {
  const COLORREF background = CurrentTheme().win32Bg;
  return (GetRValue(background) * 299 + GetGValue(background) * 587 +
          GetBValue(background) * 114) / 1000 >= 160;
}

void ApplySettingsFrame(HWND window) {
  BOOL dark = IsLightTheme() ? FALSE : TRUE;
  DwmSetWindowAttribute(window, 20, &dark, sizeof(dark));
  const int corner = 2;
  DwmSetWindowAttribute(window, 33, &corner, sizeof(corner));
}

void ApplyChildControlTheme(HWND window) {
  EnumChildWindows(window, [](HWND child, LPARAM) -> BOOL {
    SetWindowTheme(child, IsLightTheme() ? L"Explorer" : L"DarkMode_Explorer", nullptr);
    InvalidateRect(child, nullptr, TRUE);
    return TRUE;
  }, 0);
}

HWND AddControl(HWND parent, int page, const wchar_t* cls, const wchar_t* text,
                DWORD style, int x, int y, int w, int h, int id) {
  DWORD exStyle = wcscmp(cls, WC_EDITW) == 0 ? WS_EX_CLIENTEDGE : 0;
  HWND control = CreateWindowExW(exStyle, cls, text, WS_CHILD | WS_VISIBLE | style,
      x, y, w, h, parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
      GetModuleHandleW(nullptr), nullptr);
  SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(UiFont()), TRUE);
  SetWindowTheme(control, IsLightTheme() ? L"Explorer" : L"DarkMode_Explorer", nullptr);
  if (page >= 0) SetPropW(control, kPageProperty,
                         reinterpret_cast<HANDLE>(static_cast<INT_PTR>(page + 1)));
  return control;
}

HWND AddLabel(HWND parent, int page, const wchar_t* text, int x, int y, int w,
              int h = 24) {
  return AddControl(parent, page, WC_STATICW, text, SS_LEFT, x, y, w, h, 0);
}

HWND AddEdit(HWND parent, int page, int id, std::wstring_view text,
             int x, int y, int w, bool password = false) {
  return AddControl(parent, page, WC_EDITW, std::wstring(text).c_str(),
                    ES_AUTOHSCROLL | (password ? ES_PASSWORD : 0), x, y, w, 28, id);
}

LRESULT CALLBACK HotkeyEditProc(HWND control, UINT message, WPARAM wParam, LPARAM lParam,
                                UINT_PTR subclassId, DWORD_PTR) {
  if (message == WM_GETDLGCODE) return DLGC_WANTALLKEYS;
  if (message == WM_KEYDOWN || message == WM_SYSKEYDOWN) {
    const UINT key = static_cast<UINT>(wParam);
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

void AddCheck(HWND parent, int page, int id, const wchar_t* text,
              int x, int y, int w, bool checked) {
  HWND control = AddControl(parent, page, WC_BUTTONW, text, BS_AUTOCHECKBOX,
                            x, y, w, 25, id);
  SendMessageW(control, BM_SETCHECK, checked ? BST_CHECKED : BST_UNCHECKED, 0);
}

std::wstring ControlText(HWND window, int id) {
  HWND control = GetDlgItem(window, id);
  const int length = GetWindowTextLengthW(control);
  std::wstring result(static_cast<size_t>(length) + 1, L'\0');
  GetWindowTextW(control, result.data(), length + 1);
  result.resize(length);
  return result;
}

int ControlInt(HWND window, int id, int fallback) {
  const std::wstring text = ControlText(window, id);
  wchar_t* end = nullptr;
  const long value = std::wcstol(text.c_str(), &end, 10);
  return end && *end == L'\0' ? static_cast<int>(value) : fallback;
}

void ShowPage(HWND window, int page) {
  struct Context { int page; } context{page};
  EnumChildWindows(window, [](HWND child, LPARAM raw) -> BOOL {
    const auto* context = reinterpret_cast<const Context*>(raw);
    const INT_PTR tagged = reinterpret_cast<INT_PTR>(GetPropW(child, kPageProperty));
    if (tagged > 0) ShowWindow(child, tagged == context->page + 1 ? SW_SHOW : SW_HIDE);
    return TRUE;
  }, reinterpret_cast<LPARAM>(&context));
  for (int id = IdTabGeneral; id <= IdTabAi; ++id) {
    InvalidateRect(GetDlgItem(window, id), nullptr, TRUE);
  }
  InvalidateRect(window, nullptr, TRUE);
}

COLORREF MixColor(COLORREF a, COLORREF b, int bPercent) {
  const int aPercent = 100 - bPercent;
  return RGB((GetRValue(a) * aPercent + GetRValue(b) * bPercent) / 100,
             (GetGValue(a) * aPercent + GetGValue(b) * bPercent) / 100,
             (GetBValue(a) * aPercent + GetBValue(b) * bPercent) / 100);
}

void DrawTabButton(const DRAWITEMSTRUCT& item, int selectedPage) {
  const int page = static_cast<int>(item.CtlID) - IdTabGeneral;
  const bool selected = page == selectedPage;
  RECT rect = item.rcItem;
  InflateRect(&rect, -3, -3);
  const COLORREF fill = selected
      ? MixColor(CurrentTheme().win32Bg, CurrentTheme().win32Accent, 22)
      : CurrentTheme().win32Bg;
  const COLORREF border = selected ? CurrentTheme().win32Accent
                                   : MixColor(CurrentTheme().win32Bg, CurrentTheme().win32Text, 18);
  HBRUSH brush = CreateSolidBrush(fill);
  HPEN pen = CreatePen(PS_SOLID, selected ? 2 : 1, border);
  HGDIOBJ oldBrush = SelectObject(item.hDC, brush);
  HGDIOBJ oldPen = SelectObject(item.hDC, pen);
  RoundRect(item.hDC, rect.left, rect.top, rect.right, rect.bottom, 13, 13);
  HGDIOBJ oldFont = SelectObject(item.hDC, UiFont());
  SetBkMode(item.hDC, TRANSPARENT);
  SetTextColor(item.hDC, selected ? CurrentTheme().win32Accent : CurrentTheme().win32Text);
  wchar_t text[64]{};
  GetWindowTextW(item.hwndItem, text, _countof(text));
  DrawTextW(item.hDC, text, -1, &rect, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
  SelectObject(item.hDC, oldFont);
  SelectObject(item.hDC, oldPen);
  SelectObject(item.hDC, oldBrush);
  DeleteObject(pen);
  DeleteObject(brush);
}

std::optional<fs::path> PickFolder(HWND owner, const fs::path& initial) {
  ComPtr<IFileDialog> dialog;
  if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                              IID_PPV_ARGS(&dialog)))) return std::nullopt;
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

struct ShortcutField {
  int id;
  const wchar_t* label;
  std::wstring* target;
};

bool ReadAndValidateShortcuts(HWND window, const std::vector<ShortcutField>& fields) {
  std::vector<Shortcut> parsed;
  for (const auto& field : fields) {
    const auto shortcut = ParseShortcut(ControlText(window, field.id));
    if (!shortcut) {
      MessageBoxW(window, (std::wstring(L"“") + field.label +
          L"”不是有效快捷键。示例：Ctrl+Shift+A、Alt+F9、PrtSc。\n\n"
          L"快捷键必须包含一个主键，修饰键可用 Ctrl / Shift / Alt / Win。").c_str(),
          L"快捷键格式错误", MB_OK | MB_ICONWARNING);
      SetFocus(GetDlgItem(window, field.id));
      return false;
    }
    if (std::find(parsed.begin(), parsed.end(), *shortcut) != parsed.end()) {
      MessageBoxW(window, (std::wstring(L"“") + field.label +
          L"”与另一项使用了相同快捷键，请重新设置。").c_str(),
          L"快捷键冲突", MB_OK | MB_ICONWARNING);
      SetFocus(GetDlgItem(window, field.id));
      return false;
    }
    parsed.push_back(*shortcut);
  }
  for (size_t i = 0; i < fields.size(); ++i) {
    *fields[i].target = FormatShortcut(parsed[i]);
  }
  return true;
}

struct SettingsState {
  Config* config{};
  std::function<void()> saved;
  std::wstring pendingTheme;
  bool committed{false};
  int page{PageGeneral};
};

void BuildGeneralPage(HWND window, const Config& config) {
  AddLabel(window, PageGeneral, L"保存与启动", 26, 128, 630);
  AddLabel(window, PageGeneral, L"截图保存到", 26, 164, 105);
  const fs::path captureFolder = ResolveCaptureDirectory(config.captureDirectory);
  AddEdit(window, PageGeneral, IdCaptureFolder, captureFolder.wstring(), 134, 160, 444);
  AddControl(window, PageGeneral, WC_BUTTONW, L"选择…", BS_PUSHBUTTON, 588, 159, 84, 30, IdBrowseFolder);
  AddControl(window, PageGeneral, WC_BUTTONW, L"打开", BS_PUSHBUTTON, 588, 196, 84, 29, IdOpenCaptureFolder);
  AddCheck(window, PageGeneral, IdSaveDefault, L"普通截图默认保存（Shift 可临时切换为仅复制）",
           134, 201, 420, config.saveByDefault);
  AddCheck(window, PageGeneral, IdAutorun, L"登录 Windows 后自动启动", 134, 237, 280, config.launchAtLogin);

  AddLabel(window, PageGeneral, L"外观", 26, 286, 630);
  AddLabel(window, PageGeneral, L"界面主题", 26, 324, 105);
  HWND theme = AddControl(window, PageGeneral, WC_COMBOBOXW, L"",
                          CBS_DROPDOWNLIST | WS_VSCROLL, 134, 319, 330, 280, IdTheme);
  const auto& themes = GetAvailableThemes();
  const std::wstring current = ResolveThemeId(config.theme);
  for (size_t i = 0; i < themes.size(); ++i) {
    SendMessageW(theme, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(themes[i].name.c_str()));
    if (themes[i].id == current) SendMessageW(theme, CB_SETCURSEL, i, 0);
  }
  AddLabel(window, PageGeneral, L"主题选择会即时预览；关闭窗口可恢复。", 134, 354, 450);

  AddLabel(window, PageGeneral, L"本机接口", 26, 407, 630);
  AddCheck(window, PageGeneral, IdLocalApi, L"启用 127.0.0.1 本地调用 API",
           134, 442, 320, config.localApiEnabled);
  AddLabel(window, PageGeneral,
           (L"端口 " + std::to_wstring(config.apiPort) + L"  ·  Token " + config.apiToken).c_str(),
           134, 475, 510, 42);
}

void BuildHotkeyPage(HWND window, const Config& config) {
  AddLabel(window, PageHotkeys, L"全局快捷键", 26, 128, 630);
  AddLabel(window, PageHotkeys,
           L"点击输入框后直接按下组合键；支持字母、数字、F1–F24、PrtSc 和常用导航键。",
           26, 158, 650, 32);
  struct Row { const wchar_t* label; int id; const std::wstring* value; };
  const Row rows[] = {
    {L"区域截图", IdHotkeyRegion, &config.hotkeyRegion},
    {L"仅复制", IdHotkeyCopy, &config.hotkeyCopy},
    {L"滚动长截图", IdHotkeyScroll, &config.hotkeyScroll},
    {L"当前窗口", IdHotkeyWindow, &config.hotkeyWindow},
    {L"截图并贴屏", IdHotkeyPin, &config.hotkeyPin},
  };
  int y = 207;
  for (const auto& row : rows) {
    AddLabel(window, PageHotkeys, row.label, 92, y + 4, 140);
    HWND edit = AddEdit(window, PageHotkeys, row.id, *row.value, 238, y, 300);
    SetWindowSubclass(edit, HotkeyEditProc, static_cast<UINT_PTR>(row.id), 0);
    y += 52;
  }
  AddLabel(window, PageHotkeys,
           L"提示：若快捷键被其他软件占用，捷截桀会在启动时提示；可在这里换成不冲突的组合。",
           92, 478, 520, 46);
}

void BuildScrollPage(HWND window, const Config& config) {
  AddLabel(window, PageScroll, L"滚动截屏引擎", 26, 128, 630);
  AddLabel(window, PageScroll,
           L"增强拼接会自动忽略固定页头/页脚、容忍轻微横向抖动，并在失败时缩小步长重试。",
           26, 158, 650, 40);
  AddLabel(window, PageScroll, L"最大捕获帧数", 92, 225, 150);
  AddEdit(window, PageScroll, IdScrollPages, std::to_wstring(config.scrollPages), 250, 220, 130);
  AddLabel(window, PageScroll, L"2–500，默认 50，滚到底自动停止", 398, 224, 250);
  AddLabel(window, PageScroll, L"每帧等待时间", 92, 278, 150);
  AddEdit(window, PageScroll, IdScrollDelay, std::to_wstring(config.scrollDelayMs), 250, 273, 130);
  AddLabel(window, PageScroll, L"毫秒（80–2000），动态网页建议 300+", 398, 277, 250);
  AddLabel(window, PageScroll, L"滚轮步长", 92, 331, 150);
  AddEdit(window, PageScroll, IdScrollClicks, std::to_wstring(config.scrollWheelClicks), 250, 326, 130);
  AddLabel(window, PageScroll, L"1–20；匹配失败时优先调小", 398, 330, 240);
  AddCheck(window, PageScroll, IdShowCursor, L"普通截图中包含鼠标指针（滚动截屏不会包含）",
           250, 382, 390, config.showCursor);
  AddLabel(window, PageScroll,
           L"使用方法：把鼠标放在网页、资源管理器或列表的可滚动区域，按滚动截图快捷键，"
           L"点击自动高亮区域或手动框选。捕获期间按 Esc 可提前结束并保留已拼接内容。",
           92, 435, 540, 72);
}

void BuildAiPage(HWND window, const Config& config) {
  AddLabel(window, PageAi, L"识图翻译", 26, 128, 630);
  AddLabel(window, PageAi, L"Endpoint", 26, 171, 105);
  AddEdit(window, PageAi, IdEndpoint, config.aiEndpoint, 134, 166, 538);
  AddLabel(window, PageAi, L"模型", 26, 214, 105);
  AddEdit(window, PageAi, IdModel, config.aiModel, 134, 209, 538);
  AddLabel(window, PageAi, L"目标语言", 26, 257, 105);
  AddEdit(window, PageAi, IdTarget, config.targetLanguage, 134, 252, 220);
  AddLabel(window, PageAi, L"OCR 语言", 375, 257, 95);
  AddEdit(window, PageAi, IdOcrLanguage, config.ocrLanguage, 472, 252, 200);
  AddLabel(window, PageAi, L"API Key", 26, 300, 105);
  HWND key = AddEdit(window, PageAi, IdApiKey, L"", 134, 295, 538, true);
  SendMessageW(key, EM_SETCUEBANNER, TRUE,
               reinterpret_cast<LPARAM>(L"留空表示不修改（使用 DPAPI 加密）"));
  AddCheck(window, PageAi, IdLocalOcr, L"使用 Windows OCR 坐标擦除原文并原位排版",
           134, 345, 430, true);
  EnableWindow(GetDlgItem(window, IdLocalOcr), FALSE);
  AddLabel(window, PageAi,
           L"只有翻译功能会访问配置的 AI 服务；普通截图、滚动截图与贴图编辑均完全离线。",
           134, 393, 510, 52);
}

LRESULT CALLBACK SettingsProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
  auto* state = reinterpret_cast<SettingsState*>(GetWindowLongPtrW(window, GWLP_USERDATA));
  if (message == WM_NCCREATE) {
    state = static_cast<SettingsState*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
    SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
  }
  if (!state) return DefWindowProcW(window, message, wParam, lParam);
  Config& config = *state->config;
  switch (message) {
    case WM_CREATE: {
      ApplySettingsFrame(window);
      const wchar_t* names[] = {L"常规", L"快捷键", L"滚动截屏", L"AI 翻译"};
      for (int i = 0; i < PageCount; ++i) {
        AddControl(window, -1, WC_BUTTONW, names[i], BS_OWNERDRAW,
                   18 + i * 171, 72, 171, 42, IdTabGeneral + i);
      }
      BuildGeneralPage(window, config);
      BuildHotkeyPage(window, config);
      BuildScrollPage(window, config);
      BuildAiPage(window, config);
      AddControl(window, -1, WC_BUTTONW, L"打开配置目录", BS_PUSHBUTTON,
                 18, 550, 132, 34, IdOpenConfig);
      AddControl(window, -1, WC_BUTTONW, L"保存设置", BS_DEFPUSHBUTTON,
                 574, 550, 128, 34, IdSave);
      ShowPage(window, PageGeneral);
      return 0;
    }
    case WM_DRAWITEM:
      if (wParam >= IdTabGeneral && wParam <= IdTabAi) {
        DrawTabButton(*reinterpret_cast<DRAWITEMSTRUCT*>(lParam), state->page);
        return TRUE;
      }
      return 0;
    case WM_ERASEBKGND: {
      RECT client{}; GetClientRect(window, &client);
      FillRect(reinterpret_cast<HDC>(wParam), &client, SurfaceBrush());
      return 1;
    }
    case WM_PAINT: {
      PAINTSTRUCT paint{};
      HDC dc = BeginPaint(window, &paint);
      RECT client{}; GetClientRect(window, &client);
      FillRect(dc, &client, SurfaceBrush());
      HGDIOBJ oldFont = SelectObject(dc, HeaderFont());
      SetBkMode(dc, TRANSPARENT);
      SetTextColor(dc, CurrentTheme().win32Text);
      RECT title{18, 12, 420, 45};
      DrawTextW(dc, L"捷截桀  设置", -1, &title, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
      SelectObject(dc, UiFont());
      SetTextColor(dc, CurrentTheme().win32Accent);
      RECT subtitle{20, 43, 620, 65};
      DrawTextW(dc, L"轻量、原生、把每一次截图留在你的工作流里", -1, &subtitle,
                DT_LEFT | DT_VCENTER | DT_SINGLELINE);
      SelectObject(dc, oldFont);
      HPEN pen = CreatePen(PS_SOLID, 2, CurrentTheme().win32Accent);
      HGDIOBJ oldPen = SelectObject(dc, pen);
      MoveToEx(dc, 18, 64, nullptr); LineTo(dc, 702, 64);
      SelectObject(dc, oldPen); DeleteObject(pen);
      EndPaint(window, &paint);
      return 0;
    }
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN: {
      HDC dc = reinterpret_cast<HDC>(wParam);
      SetTextColor(dc, CurrentTheme().win32Text);
      SetBkMode(dc, TRANSPARENT);
      return reinterpret_cast<LRESULT>(GetStockObject(HOLLOW_BRUSH));
    }
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX: {
      HDC dc = reinterpret_cast<HDC>(wParam);
      SetTextColor(dc, CurrentTheme().win32EditText);
      SetBkColor(dc, CurrentTheme().win32EditBg);
      return reinterpret_cast<LRESULT>(EditBrush());
    }
    case WM_COMMAND:
      if (LOWORD(wParam) >= IdTabGeneral && LOWORD(wParam) <= IdTabAi) {
        state->page = LOWORD(wParam) - IdTabGeneral;
        ShowPage(window, state->page);
      } else if (LOWORD(wParam) == IdTheme && HIWORD(wParam) == CBN_SELCHANGE) {
        const auto selection = SendDlgItemMessageW(window, IdTheme, CB_GETCURSEL, 0, 0);
        const auto& themes = GetAvailableThemes();
        if (selection >= 0 && static_cast<size_t>(selection) < themes.size()) {
          state->pendingTheme = themes[selection].id;
          SetCurrentTheme(state->pendingTheme);
          ApplySettingsFrame(window);
          ApplyChildControlTheme(window);
          InvalidateRect(window, nullptr, TRUE);
        }
      } else if (LOWORD(wParam) == IdBrowseFolder) {
        const auto selected = PickFolder(window, ControlText(window, IdCaptureFolder));
        if (selected) SetWindowTextW(GetDlgItem(window, IdCaptureFolder), selected->c_str());
      } else if (LOWORD(wParam) == IdOpenCaptureFolder) {
        const fs::path folder = ResolveCaptureDirectory(ControlText(window, IdCaptureFolder));
        ShellExecuteW(window, L"open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
      } else if (LOWORD(wParam) == IdOpenConfig) {
        ShellExecuteW(window, L"open", Config::DataDirectory().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
      } else if (LOWORD(wParam) == IdSave) {
        std::vector<ShortcutField> fields = {
          {IdHotkeyRegion, L"区域截图", &config.hotkeyRegion},
          {IdHotkeyCopy, L"仅复制", &config.hotkeyCopy},
          {IdHotkeyScroll, L"滚动长截图", &config.hotkeyScroll},
          {IdHotkeyWindow, L"当前窗口", &config.hotkeyWindow},
          {IdHotkeyPin, L"截图并贴屏", &config.hotkeyPin},
        };
        if (!ReadAndValidateShortcuts(window, fields)) {
          state->page = PageHotkeys;
          ShowPage(window, PageHotkeys);
          return 0;
        }
        config.theme = ResolveThemeId(state->pendingTheme);
        config.captureDirectory = ControlText(window, IdCaptureFolder);
        config.aiEndpoint = NormalizeAiEndpoint(ControlText(window, IdEndpoint));
        config.aiModel = ControlText(window, IdModel);
        config.targetLanguage = ControlText(window, IdTarget);
        config.ocrLanguage = ControlText(window, IdOcrLanguage);
        config.launchAtLogin = SendDlgItemMessageW(window, IdAutorun, BM_GETCHECK, 0, 0) == BST_CHECKED;
        config.saveByDefault = SendDlgItemMessageW(window, IdSaveDefault, BM_GETCHECK, 0, 0) == BST_CHECKED;
        config.showCursor = SendDlgItemMessageW(window, IdShowCursor, BM_GETCHECK, 0, 0) == BST_CHECKED;
        config.localApiEnabled = SendDlgItemMessageW(window, IdLocalApi, BM_GETCHECK, 0, 0) == BST_CHECKED;
        config.preferLocalOcr = true;
        config.scrollPages = std::clamp(ControlInt(window, IdScrollPages, config.scrollPages), 2, 500);
        config.scrollDelayMs = std::clamp(ControlInt(window, IdScrollDelay, config.scrollDelayMs), 80, 2000);
        config.scrollWheelClicks = std::clamp(ControlInt(window, IdScrollClicks, config.scrollWheelClicks), 1, 20);
        const std::wstring key = ControlText(window, IdApiKey);
        if (!key.empty()) config.SaveApiKey(key);
        ResolveCaptureDirectory(config.captureDirectory);
        config.Save();
        config.ApplyAutorun(config.launchAtLogin);
        config.RegisterUrlProtocol();
        state->committed = true;
        if (state->saved) state->saved();
        DestroyWindow(window);
      }
      return 0;
    case WM_CLOSE:
      SetCurrentTheme(config.theme);
      DestroyWindow(window);
      return 0;
    case WM_NCDESTROY:
      if (!state->committed) SetCurrentTheme(config.theme);
      EnumChildWindows(window, [](HWND child, LPARAM) -> BOOL {
        RemovePropW(child, kPageProperty); return TRUE;
      }, 0);
      SetWindowLongPtrW(window, GWLP_USERDATA, 0);
      delete state;
      return DefWindowProcW(window, message, wParam, lParam);
  }
  return DefWindowProcW(window, message, wParam, lParam);
}

bool RegisterWindow(HINSTANCE instance) {
  static HICON icon = CreateBrandIcon(32);
  WNDCLASSEXW cls{sizeof(cls)};
  cls.hInstance = instance; cls.lpfnWndProc = SettingsProc; cls.lpszClassName = kSettingsClass;
  cls.hCursor = LoadCursorW(nullptr, IDC_ARROW); cls.hbrBackground = nullptr; cls.hIcon = icon;
  return RegisterClassExW(&cls) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
}

}  // namespace

void ShowSettingsWindow(HINSTANCE instance, HWND owner, Config* config,
                        std::function<void()> saved) {
  if (HWND existing = FindWindowW(kSettingsClass, nullptr)) {
    ShowWindow(existing, SW_RESTORE); SetForegroundWindow(existing); return;
  }
  if (!RegisterWindow(instance)) return;
  auto* state = new SettingsState{config, std::move(saved), ResolveThemeId(config->theme)};
  HWND window = CreateWindowExW(WS_EX_DLGMODALFRAME, kSettingsClass, L"捷截桀 设置",
      WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
      CW_USEDEFAULT, CW_USEDEFAULT, 738, 635, owner, nullptr, instance, state);
  if (!window) { delete state; return; }
  ShowWindow(window, SW_SHOW); SetForegroundWindow(window);
}

}  // namespace feather
