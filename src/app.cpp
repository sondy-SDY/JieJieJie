#include "app.h"
#include "glass_ui.h"
#include "pin_window.h"
#include "scroll_capture.h"
#include "settings_window.h"
#include "translation_overlay.h"

namespace feather {
namespace {

enum MenuId : UINT {
  MenuRegion = 1000, MenuTemporary, MenuScroll, MenuTranslate, MenuPin,
  MenuFullscreen, MenuDelay3, MenuOpenFolder, MenuSettings, MenuExit
};
constexpr int HotkeyNormal = 1, HotkeyTemporary = 2;

struct TranslationCompletion {
  TranslationResult result;
  Image source;
  RECT screenRect{};
  bool temporary{};
};

void SaveAs(HWND owner, const Image& image) {
  wchar_t file[MAX_PATH]{};
  const std::wstring suggested = TimestampFileName();
  wcsncpy_s(file, suggested.c_str(), _TRUNCATE);
  OPENFILENAMEW dialog{sizeof(dialog)};
  dialog.hwndOwner = owner;
  dialog.lpstrFilter = L"PNG 图片\0*.png\0\0";
  dialog.lpstrFile = file;
  dialog.nMaxFile = MAX_PATH;
  const fs::path initialDirectory = DefaultCaptureDirectory();
  dialog.lpstrInitialDir = initialDirectory.c_str();
  dialog.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
  dialog.lpstrDefExt = L"png";
  if (GetSaveFileNameW(&dialog)) SavePng(image, file);
}

CaptureMode ModeFromText(std::wstring_view mode) {
  if (mode == L"scroll") return CaptureMode::Scroll;
  if (mode == L"translate") return CaptureMode::Translate;
  if (mode == L"pin") return CaptureMode::Pin;
  if (mode == L"fullscreen") return CaptureMode::Fullscreen;
  if (mode == L"window") return CaptureMode::Window;
  return CaptureMode::Region;
}

}  // namespace

App* App::current_ = nullptr;

App::App(HINSTANCE instance) : instance_(instance), config_(Config::Load()) { current_ = this; }

App::~App() {
  api_.Stop();
  if (keyboardHook_) UnhookWindowsHookEx(keyboardHook_);
  if (fallbackHotkeys_ && window_) {
    UnregisterHotKey(window_, HotkeyNormal);
    UnregisterHotKey(window_, HotkeyTemporary);
  }
  RemoveTrayIcon();
  if (appIcon_) DestroyIcon(appIcon_);
  current_ = nullptr;
}

bool App::Initialize() {
  appIcon_ = CreateBrandIcon(32);
  WNDCLASSEXW cls{sizeof(cls)};
  cls.hInstance = instance_;
  cls.lpfnWndProc = WindowProc;
  cls.lpszClassName = kMainWindowClass;
  cls.hIcon = appIcon_;
  if (!RegisterClassExW(&cls) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
  window_ = CreateWindowExW(0, kMainWindowClass, kAppName, WS_OVERLAPPED,
                            0, 0, 0, 0, nullptr, nullptr, instance_, this);
  if (!window_) return false;

  AddTrayIcon();
  taskbarCreated_ = RegisterWindowMessageW(L"TaskbarCreated");
  keyboardHook_ = SetWindowsHookExW(WH_KEYBOARD_LL, KeyboardProc, instance_, 0);
  if (!keyboardHook_) {
    const bool normal = RegisterHotKey(window_, HotkeyNormal, MOD_NOREPEAT, VK_SNAPSHOT) != FALSE;
    const bool temporary = RegisterHotKey(window_, HotkeyTemporary, MOD_SHIFT | MOD_NOREPEAT, VK_SNAPSHOT) != FALSE;
    fallbackHotkeys_ = normal || temporary;
    if (!normal || !temporary) Notify(L"热键注册不完整", L"PrtSc 被其他截图工具占用，请关闭冲突工具后重启。", NIIF_WARNING);
  }
  config_.ApplyAutorun(config_.launchAtLogin);
  config_.RegisterUrlProtocol();
  RestartLocalApi();
  return true;
}

int App::Run() {
  MSG message{};
  while (GetMessageW(&message, nullptr, 0, 0) > 0) {
    TranslateMessage(&message);
    DispatchMessageW(&message);
  }
  return static_cast<int>(message.wParam);
}

void App::AddTrayIcon() {
  tray_ = {};
  tray_.cbSize = sizeof(tray_);
  tray_.hWnd = window_;
  tray_.uID = kTrayId;
  tray_.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
  tray_.uCallbackMessage = kTrayCallback;
  tray_.hIcon = appIcon_;
  wcscpy_s(tray_.szTip, L"捷截桀 · PrtSc 截图 · Shift 切换仅复制");
  Shell_NotifyIconW(NIM_ADD, &tray_);
  tray_.uVersion = NOTIFYICON_VERSION_4;
  Shell_NotifyIconW(NIM_SETVERSION, &tray_);
}

void App::RemoveTrayIcon() {
  if (tray_.hWnd) {
    Shell_NotifyIconW(NIM_DELETE, &tray_);
    tray_.hWnd = nullptr;
  }
}

void App::Notify(std::wstring_view title, std::wstring_view text, DWORD flags) {
  tray_.uFlags = NIF_INFO;
  wcsncpy_s(tray_.szInfoTitle, std::wstring(title).c_str(), _TRUNCATE);
  wcsncpy_s(tray_.szInfo, std::wstring(text).c_str(), _TRUNCATE);
  tray_.dwInfoFlags = flags;
  Shell_NotifyIconW(NIM_MODIFY, &tray_);
}

void App::ShowTrayMenu(POINT point) {
  std::vector<TrayMenuItem> items = {
    {MenuRegion, L"▣", L"区域截图", L"PrtSc", false, true},
    {MenuTemporary, L"◎", L"仅复制截图", L"Shift+PrtSc"},
    {0, L"", L"", L"", true},
    {MenuScroll, L"↕", L"滚动长截图", L"Ctrl+PrtSc"},
    {MenuTranslate, L"文", L"识图翻译", L""},
    {MenuPin, L"◇", L"截图并贴屏", L""},
    {MenuFullscreen, L"□", L"全屏截图", L""},
    {MenuDelay3, L"◷", L"3 秒延时截图", L""},
    {0, L"", L"", L"", true},
    {MenuOpenFolder, L"▰", L"打开截图目录", L""},
    {MenuSettings, L"⚙", L"设置", L""},
    {0, L"", L"", L"", true},
    {MenuExit, L"×", L"退出捷截桀", L""},
  };
  if (!ShowGlassTrayMenu(instance_, window_, point, std::move(items))) {
    Notify(L"菜单打开失败", L"无法创建托盘菜单。", NIIF_WARNING);
  }
}

void App::HandleTrayCommand(UINT command) {
  switch (command) {
    case MenuRegion: RequestCapture({CaptureMode::Region, false}); break;
    case MenuTemporary: RequestCapture({CaptureMode::Region, true}); break;
    case MenuScroll: RequestCapture({CaptureMode::Scroll, false}); break;
    case MenuTranslate: RequestCapture({CaptureMode::Translate, true}); break;
    case MenuPin: RequestCapture({CaptureMode::Pin, true}); break;
    case MenuFullscreen: RequestCapture({CaptureMode::Fullscreen, false}); break;
    case MenuDelay3:
      delayedCapture_ = CaptureRequest{CaptureMode::Region, false};
      SetTimer(window_, 42, 3000, nullptr);
      Notify(L"延时截图", L"3 秒后开始框选…");
      break;
    case MenuOpenFolder: ShellExecuteW(window_, L"open", DefaultCaptureDirectory().c_str(), nullptr, nullptr, SW_SHOWNORMAL); break;
    case MenuSettings: OpenSettings(); break;
    case MenuExit: DestroyWindow(window_); break;
  }
}

void App::RequestCapture(CaptureRequest request) {
  if (capturing_) return;
  capturing_ = true;
  std::optional<RECT> suggested;
  if (request.mode == CaptureMode::Scroll) {
    POINT cursor{}; GetCursorPos(&cursor);
    suggested = FindScrollableRegionAt(cursor);
  } else if (request.mode == CaptureMode::Window) {
    HWND foreground = GetForegroundWindow();
    RECT rect{};
    if (foreground && GetWindowRect(foreground, &rect)) suggested = rect;
  }
  if (!CaptureOverlay::Start(instance_, request, suggested,
      [this](OverlayResult result) { HandleOverlay(std::move(result)); })) {
    capturing_ = false;
    Notify(L"截图失败", L"无法创建截图选区。", NIIF_ERROR);
  }
}

void App::HandleOverlay(OverlayResult result) {
  capturing_ = false;
  if (result.action == FinishAction::Cancel || result.image.empty()) return;
  if (result.action == FinishAction::Scroll) {
    Image scrolling = CaptureScrolling(result.screenRect, config_);
    if (scrolling.empty()) { Notify(L"滚动截图失败", L"未能匹配连续画面，请减小滚轮步长后重试。", NIIF_WARNING); return; }
    CommitImage(scrolling, result.temporary);
    return;
  }
  if (result.action == FinishAction::Pin) {
    CommitImage(result.image, result.temporary);
    PinWindow::Create(instance_, std::move(result.image), result.screenRect);
    return;
  }
  if (result.action == FinishAction::Translate) {
    StartTranslation(std::move(result.image), result.screenRect, result.temporary);
    return;
  }
  if (result.action == FinishAction::SaveAs) {
    CopyImageToClipboard(window_, result.image);
    SaveAs(window_, result.image);
    return;
  }
  CommitImage(result.image, result.temporary || result.action == FinishAction::CopyOnly);
}

void App::CommitImage(const Image& image, bool temporary, bool forceSave) {
  fs::path saved;
  if ((!temporary && config_.saveByDefault) || forceSave) saved = SaveDefault(image);
  const fs::path bridge = saved.empty() ? SaveClipboardBridge(image) : saved;
  const std::wstring terminalPath = bridge.empty() ? std::wstring{} : WslPathForWindowsPath(bridge);
  const bool copied = CopyImageToClipboard(window_, image, terminalPath);
  if (config_.playSound) MessageBeep(MB_OK);
  std::wstring status;
  if (!saved.empty() && copied) status = L"已保存并复制";
  else if (!saved.empty()) status = L"已保存 · 剪贴板写入失败";
  else if (copied && temporary) status = L"已复制 · WSL 已就绪";
  else if (copied) status = L"已复制 · WSL 已就绪";
  else status = L"截图完成 · 剪贴板写入失败";
  ShowCapturePreview(instance_, image, std::move(status), bridge);
}

void App::StartTranslation(Image image, RECT screenRect, bool temporary) {
  ShowCapturePreview(instance_, image, L"正在识别并翻译…");
  Config config = config_;
  HWND target = window_;
  std::thread([image = std::move(image), screenRect, temporary,
               config = std::move(config), target]() mutable {
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    auto* completion = new TranslationCompletion;
    completion->result = TranslateImage(image, config);
    completion->source = std::move(image);
    completion->screenRect = screenRect;
    completion->temporary = temporary;
    if (!PostMessageW(target, kAiFinishedMessage, 0, reinterpret_cast<LPARAM>(completion))) delete completion;
    if (SUCCEEDED(com)) CoUninitialize();
  }).detach();
}

void App::RestartLocalApi() {
  api_.Stop();
  if (config_.localApiEnabled) api_.Start(window_, config_.apiPort, config_.apiToken);
}

void App::OpenSettings() {
  ShowSettingsWindow(instance_, window_, &config_, [this] { RestartLocalApi(); });
}

void App::HandleExternalUrl(std::wstring_view url) {
  if (url.rfind(L"feathershot://settings", 0) == 0) { OpenSettings(); return; }
  if (url.rfind(L"feathershot://capture", 0) == 0) {
    const auto mode = QueryValue(url, L"mode").value_or(L"region");
    const bool temporary = QueryValue(url, L"temporary").value_or(L"0") == L"1";
    RequestCapture({ModeFromText(mode), temporary});
  }
}

LRESULT CALLBACK App::KeyboardProc(int code, WPARAM wParam, LPARAM lParam) {
  if (code == HC_ACTION && current_) {
    const auto* key = reinterpret_cast<KBDLLHOOKSTRUCT*>(lParam);
    if (key->vkCode == VK_SNAPSHOT) {
      if (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN) {
        const bool shift = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
        const bool control = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
        const bool alt = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
        const CaptureMode mode = control ? CaptureMode::Scroll : alt ? CaptureMode::Window : CaptureMode::Region;
        const WPARAM packed = static_cast<WPARAM>(mode) | (shift ? 0x100 : 0);
        PostMessageW(current_->window_, kStartCaptureMessage, packed, 0);
      }
      return 1;
    }
  }
  return CallNextHookEx(nullptr, code, wParam, lParam);
}

LRESULT CALLBACK App::WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
  App* self = reinterpret_cast<App*>(GetWindowLongPtrW(window, GWLP_USERDATA));
  if (message == WM_NCCREATE) {
    self = static_cast<App*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
    self->window_ = window;
    SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
  }
  return self ? self->Handle(message, wParam, lParam) : DefWindowProcW(window, message, wParam, lParam);
}

LRESULT App::Handle(UINT message, WPARAM wParam, LPARAM lParam) {
  if (message == taskbarCreated_) { AddTrayIcon(); return 0; }
  switch (message) {
    case kTrayCallback:
      if (LOWORD(lParam) == WM_LBUTTONUP) RequestCapture({CaptureMode::Region, false});
      else if (LOWORD(lParam) == WM_RBUTTONUP || LOWORD(lParam) == WM_CONTEXTMENU) {
        POINT point{}; GetCursorPos(&point); ShowTrayMenu(point);
      }
      return 0;
    case kStartCaptureMessage:
      RequestCapture({static_cast<CaptureMode>(wParam & 0xff), (wParam & 0x100) != 0}); return 0;
    case kApiCaptureMessage:
      RequestCapture({static_cast<CaptureMode>(wParam & 0xff), (wParam & 0x100) != 0}); return 0;
    case kTrayCommandMessage:
      HandleTrayCommand(static_cast<UINT>(wParam)); return 0;
    case kAiFinishedMessage: {
      std::unique_ptr<TranslationCompletion> completion(
          reinterpret_cast<TranslationCompletion*>(lParam));
      if (completion->result.ok) {
        Image translated = RenderTranslationOverlay(completion->source, completion->result.blocks);
        CommitImage(translated, completion->temporary);
        PinWindow::Create(instance_, std::move(translated), completion->screenRect);
      } else {
        ShowCapturePreview(instance_, completion->source, L"翻译失败 · 未修改原图");
        MessageBoxW(window_, completion->result.error.c_str(), L"捷截桀 翻译失败",
                    MB_OK | MB_ICONERROR);
      }
      return 0;
    }
    case WM_HOTKEY:
      RequestCapture({CaptureMode::Region, wParam == HotkeyTemporary}); return 0;
    case WM_TIMER:
      if (wParam == 42 && delayedCapture_) {
        KillTimer(window_, 42);
        const CaptureRequest request = *delayedCapture_;
        delayedCapture_.reset();
        RequestCapture(request);
      }
      return 0;
    case WM_COPYDATA: {
      auto* data = reinterpret_cast<COPYDATASTRUCT*>(lParam);
      if (data && data->lpData && data->cbData >= sizeof(wchar_t))
        HandleExternalUrl(std::wstring_view(static_cast<wchar_t*>(data->lpData), data->cbData / sizeof(wchar_t) - 1));
      return TRUE;
    }
    case WM_DESTROY: PostQuitMessage(0); return 0;
  }
  return DefWindowProcW(window_, message, wParam, lParam);
}

}  // namespace feather
