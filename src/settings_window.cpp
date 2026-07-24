#include "settings_window.h"
#include "glass_ui.h"
#include <uxtheme.h>

namespace feather {
namespace {

constexpr wchar_t kSettingsClass[] = L"FeatherShot.Settings";
enum : int {
  IdEndpoint = 100, IdModel, IdTarget, IdOcrLanguage, IdApiKey,
  IdAutorun, IdSaveDefault, IdLocalOcr, IdLocalApi, IdSave, IdOpenFolder
};

HFONT UiFont() {
  static HFONT font = CreateFontW(-15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
      DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
      DEFAULT_PITCH, L"Microsoft YaHei UI");
  return font;
}

HBRUSH SurfaceBrush() {
  static HBRUSH brush = CreateSolidBrush(RGB(22, 25, 38));
  return brush;
}

HBRUSH EditBrush() {
  static HBRUSH brush = CreateSolidBrush(RGB(31, 35, 51));
  return brush;
}

HWND AddControl(HWND parent, const wchar_t* cls, const wchar_t* text, DWORD style,
                int x, int y, int w, int h, int id) {
  HWND control = CreateWindowExW(wcscmp(cls, WC_EDITW) == 0 ? WS_EX_CLIENTEDGE : 0, cls, text,
      WS_CHILD | WS_VISIBLE | style, x, y, w, h, parent,
      reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
  SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(UiFont()), TRUE);
  SetWindowTheme(control, L"DarkMode_Explorer", nullptr);
  return control;
}

std::wstring ControlText(HWND window, int id) {
  HWND control = GetDlgItem(window, id);
  int length = GetWindowTextLengthW(control);
  std::wstring result(length, L'\0');
  GetWindowTextW(control, result.data(), length + 1);
  return result;
}

struct SettingsState {
  Config* config{};
  std::function<void()> saved;
};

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
      ApplyGlassEffect(window, 0xE0241D32);
      auto label = [&](const wchar_t* text, int y) { AddControl(window, WC_STATICW, text, 0, 20, y, 108, 24, 0); };
      label(L"AI Endpoint", 22);
      AddControl(window, WC_EDITW, config.aiEndpoint.c_str(), ES_AUTOHSCROLL, 132, 18, 430, 26, IdEndpoint);
      label(L"模型", 58);
      AddControl(window, WC_EDITW, config.aiModel.c_str(), ES_AUTOHSCROLL, 132, 54, 430, 26, IdModel);
      label(L"目标语言", 94);
      AddControl(window, WC_EDITW, config.targetLanguage.c_str(), ES_AUTOHSCROLL, 132, 90, 205, 26, IdTarget);
      AddControl(window, WC_STATICW, L"OCR 语言(可空)", 0, 350, 94, 106, 24, 0);
      AddControl(window, WC_EDITW, config.ocrLanguage.c_str(), ES_AUTOHSCROLL, 458, 90, 104, 26, IdOcrLanguage);
      label(L"API Key", 130);
      HWND key = AddControl(window, WC_EDITW, L"", ES_AUTOHSCROLL | ES_PASSWORD, 132, 126, 430, 26, IdApiKey);
      SendMessageW(key, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"留空表示不修改（使用 DPAPI 加密）"));
      auto check = [&](int id, const wchar_t* text, int x, int y, bool checked) {
        HWND c = AddControl(window, WC_BUTTONW, text, BS_AUTOCHECKBOX, x, y, 250, 24, id);
        SendMessageW(c, BM_SETCHECK, checked ? BST_CHECKED : BST_UNCHECKED, 0);
        if (id == IdLocalOcr) EnableWindow(c, FALSE);
      };
      check(IdAutorun, L"登录 Windows 后自动启动", 20, 174, config.launchAtLogin);
      check(IdSaveDefault, L"普通截图默认保存到图片目录", 300, 174, config.saveByDefault);
      check(IdLocalOcr, L"用 Windows OCR 定位并覆盖原文字", 20, 205, true);
      check(IdLocalApi, L"启用 127.0.0.1 本地调用 API", 300, 205, config.localApiEnabled);
      AddControl(window, WC_STATICW,
        (L"本地 API: http://127.0.0.1:" + std::to_wstring(config.apiPort) +
         L"  · Token: " + config.apiToken).c_str(), 0, 20, 244, 542, 44, 0);
      AddControl(window, WC_BUTTONW, L"打开配置目录", BS_PUSHBUTTON, 20, 300, 128, 32, IdOpenFolder);
      AddControl(window, WC_BUTTONW, L"保存", BS_DEFPUSHBUTTON, 468, 300, 94, 32, IdSave);
      return 0;
    }
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN: {
      HDC dc = reinterpret_cast<HDC>(wParam);
      SetTextColor(dc, RGB(231, 238, 249));
      SetBkMode(dc, TRANSPARENT);
      return reinterpret_cast<LRESULT>(SurfaceBrush());
    }
    case WM_CTLCOLOREDIT: {
      HDC dc = reinterpret_cast<HDC>(wParam);
      SetTextColor(dc, RGB(239, 245, 255));
      SetBkColor(dc, RGB(31, 35, 51));
      return reinterpret_cast<LRESULT>(EditBrush());
    }
    case WM_COMMAND:
      if (LOWORD(wParam) == IdOpenFolder) {
        ShellExecuteW(window, L"open", Config::DataDirectory().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
      } else if (LOWORD(wParam) == IdSave) {
        config.aiEndpoint = ControlText(window, IdEndpoint);
        config.aiModel = ControlText(window, IdModel);
        config.targetLanguage = ControlText(window, IdTarget);
        config.ocrLanguage = ControlText(window, IdOcrLanguage);
        config.launchAtLogin = SendDlgItemMessageW(window, IdAutorun, BM_GETCHECK, 0, 0) == BST_CHECKED;
        config.saveByDefault = SendDlgItemMessageW(window, IdSaveDefault, BM_GETCHECK, 0, 0) == BST_CHECKED;
        config.preferLocalOcr = true;
        config.localApiEnabled = SendDlgItemMessageW(window, IdLocalApi, BM_GETCHECK, 0, 0) == BST_CHECKED;
        const std::wstring key = ControlText(window, IdApiKey);
        if (!key.empty()) config.SaveApiKey(key);
        config.Save();
        config.ApplyAutorun(config.launchAtLogin);
        config.RegisterUrlProtocol();
        if (state->saved) state->saved();
        DestroyWindow(window);
      }
      return 0;
    case WM_CLOSE: DestroyWindow(window); return 0;
    case WM_NCDESTROY:
      SetWindowLongPtrW(window, GWLP_USERDATA, 0);
      delete state;
      return DefWindowProcW(window, message, wParam, lParam);
  }
  return DefWindowProcW(window, message, wParam, lParam);
}

void RegisterWindow(HINSTANCE instance, const wchar_t* name, WNDPROC proc) {
  static HICON icon = CreateBrandIcon(32);
  WNDCLASSEXW cls{sizeof(cls)};
  cls.hInstance = instance; cls.lpfnWndProc = proc; cls.lpszClassName = name;
  cls.hCursor = LoadCursorW(nullptr, IDC_ARROW); cls.hbrBackground = SurfaceBrush();
  cls.hIcon = icon;
  RegisterClassExW(&cls);
}

}  // namespace

void ShowSettingsWindow(HINSTANCE instance, HWND owner, Config* config,
                        std::function<void()> saved) {
  if (HWND existing = FindWindowW(kSettingsClass, nullptr)) { SetForegroundWindow(existing); return; }
  RegisterWindow(instance, kSettingsClass, SettingsProc);
  auto* state = new SettingsState{config, std::move(saved)};
  HWND window = CreateWindowExW(WS_EX_DLGMODALFRAME, kSettingsClass, L"捷截桀 设置",
      WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU, CW_USEDEFAULT, CW_USEDEFAULT, 600, 390,
      owner, nullptr, instance, state);
  if (!window) { delete state; return; }
  ShowWindow(window, SW_SHOW); SetForegroundWindow(window);
}

}  // namespace feather
