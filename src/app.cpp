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
  MenuFullscreen, MenuDelay3, MenuOpenFolder, MenuSettings, MenuExit,
  MenuNextTheme, MenuTogglePins, MenuArrangePins, MenuClosePins
};
enum HotkeyId : int {
  HotkeyRegion = 1, HotkeyCopy, HotkeyScroll, HotkeyWindow, HotkeyPin
};

struct TranslationCompletion {
  TranslationResult result;
  Image source;
  RECT screenRect{};
  bool temporary{};
};

struct ScrollCompletion {
  Image image;
  bool temporary{};
  bool cancelled{};
};

void SaveAs(HWND owner, const Image& image, const fs::path& initialDirectory) {
  wchar_t file[MAX_PATH]{};
  const std::wstring suggested = TimestampFileName();
  wcsncpy_s(file, suggested.c_str(), _TRUNCATE);
  OPENFILENAMEW dialog{sizeof(dialog)};
  dialog.hwndOwner = owner;
  dialog.lpstrFilter = L"PNG 图片\0*.png\0\0";
  dialog.lpstrFile = file;
  dialog.nMaxFile = MAX_PATH;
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

App::App(HINSTANCE instance) : instance_(instance), config_(Config::Load()) {
  current_ = this;
  PinWindow::ConfigureGroups(config_.pinGroups, [this](std::wstring serialized) {
    config_.pinGroups = std::move(serialized);
    config_.Save();
  });
}

App::~App() {
  if (scrollCancel_) scrollCancel_->store(true);
  PinWindow::CloseAll();
  PinWindow::ConfigureGroups(config_.pinGroups);
  api_.Stop();
  if (keyboardHook_) UnhookWindowsHookEx(keyboardHook_);
  if (fallbackHotkeys_ && window_) {
    for (int id = HotkeyRegion; id <= HotkeyPin; ++id) UnregisterHotKey(window_, id);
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
  RefreshGlobalShortcuts();
  keyboardHook_ = SetWindowsHookExW(WH_KEYBOARD_LL, KeyboardProc, instance_, 0);
  if (!keyboardHook_) {
    int registered = 0;
    for (int id = HotkeyRegion; id <= HotkeyPin; ++id) {
      const Shortcut& shortcut = shortcuts_[id - HotkeyRegion];
      if (RegisterHotKey(window_, id, shortcut.modifiers | MOD_NOREPEAT,
                         shortcut.virtualKey)) ++registered;
    }
    fallbackHotkeys_ = registered > 0;
    if (registered != static_cast<int>(shortcuts_.size())) {
      Notify(L"热键注册不完整", L"部分自定义快捷键已被其他程序占用，请在设置中更换。", NIIF_WARNING);
    }
  }
  config_.ApplyAutorun(config_.launchAtLogin);
  config_.RegisterUrlProtocol();
  RestartLocalApi();
  return true;
}

int App::Run() {
  MSG message{};
  while (GetMessageW(&message, nullptr, 0, 0) > 0) {
    if (HandleSettingsMessage(&message)) continue;
    if (HandleCapturePreviewMessage(&message)) continue;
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
  const std::wstring tip = L"捷截桀 · " + config_.hotkeyRegion + L" 截图 · " +
                           config_.hotkeyScroll + L" 滚动长图";
  wcsncpy_s(tray_.szTip, tip.c_str(), _TRUNCATE);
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
    {MenuRegion, UiIcon::Region, L"区域截图", config_.hotkeyRegion, false, true},
    {MenuTemporary, UiIcon::Copy, L"仅复制截图", config_.hotkeyCopy},
    {0, UiIcon::Region, L"", L"", true},
    {MenuScroll, UiIcon::Scroll, L"滚动长截图", config_.hotkeyScroll},
    {MenuTranslate, UiIcon::Translate, L"识图翻译", L""},
    {MenuPin, UiIcon::Pin, L"截图并贴屏", config_.hotkeyPin},
    {MenuFullscreen, UiIcon::Fullscreen, L"全屏截图", L""},
    {MenuDelay3, UiIcon::Delay, L"3 秒延时截图", L""},
    {0, UiIcon::Region, L"", L"", true},
  };

  const Theme& theme = GetTheme(config_.theme);
  items.push_back({MenuNextTheme, UiIcon::Theme, L"切换风格",
                   theme.shortName.empty() ? theme.name : theme.shortName});

  if (PinWindow::Count() > 0) {
    items.push_back({0, UiIcon::Region, L"", L"", true});
    items.push_back({MenuTogglePins, UiIcon::TogglePins, L"显示/隐藏全部贴图",
                     std::to_wstring(PinWindow::Count()) + L" 张"});
    items.push_back({MenuArrangePins, UiIcon::ArrangePins, L"按分组整理贴图", L""});
    items.push_back({MenuClosePins, UiIcon::ClosePins, L"关闭全部贴图", L""});
  }

  items.push_back({0, UiIcon::Region, L"", L"", true});
  items.push_back({MenuOpenFolder, UiIcon::Folder, L"打开截图目录", L""});
  items.push_back({MenuSettings, UiIcon::Settings, L"设置", L""});
  items.push_back({0, UiIcon::Region, L"", L"", true});
  items.push_back({MenuExit, UiIcon::Close, L"退出捷截桀", L""});

  if (!ShowGlassTrayMenu(instance_, window_, point, std::move(items))) {
    Notify(L"菜单打开失败", L"无法创建托盘菜单。", NIIF_WARNING);
  }
}

void App::ApplyTheme(std::wstring_view id) {
  const std::wstring resolved = ResolveThemeId(id);
  config_.theme = resolved;
  SetCurrentTheme(resolved);
  config_.Save();
  HICON nextIcon = CreateBrandIcon(32);
  if (nextIcon) {
    tray_.uFlags = NIF_ICON;
    tray_.hIcon = nextIcon;
    Shell_NotifyIconW(NIM_MODIFY, &tray_);
    if (appIcon_) DestroyIcon(appIcon_);
    appIcon_ = nextIcon;
  }
  const Theme& theme = GetTheme(resolved);
  Notify(L"主题风格已切换 · " + theme.shortName, theme.releaseEffect);
}

void App::HandleTrayCommand(UINT command) {
  switch (command) {
    case MenuNextTheme: ApplyTheme(NextThemeId(config_.theme)); break;
    case MenuTogglePins: PinWindow::ToggleAll(); break;
    case MenuArrangePins: PinWindow::ArrangeAll(); break;
    case MenuClosePins: PinWindow::CloseAll(); break;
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
    case MenuOpenFolder: ShellExecuteW(window_, L"open", CaptureDirectory().c_str(), nullptr, nullptr, SW_SHOWNORMAL); break;
    case MenuSettings: OpenSettings(); break;
    case MenuExit: DestroyWindow(window_); break;
  }
}

void App::RequestCapture(CaptureRequest request) {
  if (capturing_) return;
  // Resolve the default once so the live Shift toggle always reflects the
  // actual outcome, including when automatic saving is disabled in settings.
  request.temporary = request.temporary || !config_.saveByDefault;
  if (!DismissCapturePreview()) return;
  capturing_ = true;
  if (!request.activationSource) request.activationSource = GetForegroundWindow();
  std::optional<RECT> suggested;
  if (request.mode == CaptureMode::Scroll) {
    POINT cursor{}; GetCursorPos(&cursor);
    suggested = FindScrollableRegionAt(cursor);
  } else if (request.mode == CaptureMode::Window) {
    RECT rect{};
    if (request.activationSource && GetWindowRect(request.activationSource, &rect)) suggested = rect;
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
    StartScrolling(result.screenRect, result.temporary);
    return;
  }
  if (result.action == FinishAction::Pin) {
    CommitImage(result.image, result.temporary);
    PinWindow::Create(instance_, std::move(result.image), result.screenRect, CaptureDirectory());
    return;
  }
  if (result.action == FinishAction::Translate) {
    StartTranslation(std::move(result.image), result.screenRect, result.temporary);
    return;
  }
  if (result.action == FinishAction::SaveAs) {
    CopyImageToClipboard(window_, result.image);
    SaveAs(window_, result.image, CaptureDirectory());
    return;
  }
  CommitImage(result.image, result.temporary || result.action == FinishAction::CopyOnly);
}

void App::CommitImage(const Image& image, bool temporary, bool forceSave) {
  if (image.empty()) return;
  // Publish pixels first. A slow or unavailable save directory must not prevent
  // an otherwise valid screenshot from being pasted into another application.
  const bool copied = CopyImageToClipboard(window_, image);
  const bool shouldSave = !temporary || forceSave;
  fs::path saved;
  if (shouldSave) saved = SaveDefault(image, CaptureDirectory());
  if (config_.playSound && copied) MessageBeep(MB_OK);
  std::wstring status;
  if (!saved.empty() && copied) status = L"图片已复制 · 已保存";
  else if (!saved.empty()) status = L"已保存 · 剪贴板写入失败";
  else if (copied && shouldSave) status = L"图片已复制 · 保存失败，可重试";
  else if (copied) status = L"图片已复制 · 可直接粘贴";
  else status = L"复制失败 · 点击下方按钮重试";
  ShowCapturePreview(instance_, image, std::move(status), saved);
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

void App::StartScrolling(RECT screenRect, bool temporary) {
  capturing_ = true;
  scrollCancel_ = std::make_shared<std::atomic_bool>(false);
  const auto cancel = scrollCancel_;
  const Config config = config_;
  const HWND target = window_;
  Notify(L"滚动截屏进行中", L"正在自动滚动并拼接，按 Esc 可提前结束。第 1 帧已捕获。");
  std::thread([screenRect, temporary, cancel, config, target]() mutable {
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    auto* completion = new ScrollCompletion;
    completion->temporary = temporary;
    completion->image = CaptureScrolling(screenRect, config,
        [target](int frame, int maximum) {
          PostMessageW(target, kScrollProgressMessage,
                       static_cast<WPARAM>(frame), static_cast<LPARAM>(maximum));
        },
        [cancel] { return cancel->load(); });
    completion->cancelled = cancel->load();
    if (!PostMessageW(target, kScrollFinishedMessage, 0,
                      reinterpret_cast<LPARAM>(completion))) delete completion;
    if (SUCCEEDED(com)) CoUninitialize();
  }).detach();
}

void App::RestartLocalApi() {
  api_.Stop();
  if (config_.localApiEnabled) api_.Start(window_, config_.apiPort, config_.apiToken);
}

fs::path App::CaptureDirectory() const {
  return ResolveCaptureDirectory(config_.captureDirectory);
}

CaptureRequest App::RequestForHotkey(int id) const {
  switch (id) {
    case HotkeyCopy: return {CaptureMode::Region, true};
    case HotkeyScroll: return {CaptureMode::Scroll, false};
    case HotkeyWindow: return {CaptureMode::Window, false};
    case HotkeyPin: return {CaptureMode::Pin, true};
    default: return {CaptureMode::Region, false};
  }
}

void App::RefreshGlobalShortcuts() {
  const std::wstring values[] = {
    config_.hotkeyRegion, config_.hotkeyCopy, config_.hotkeyScroll,
    config_.hotkeyWindow, config_.hotkeyPin
  };
  shortcuts_.clear();
  for (const auto& value : values) {
    shortcuts_.push_back(ParseShortcut(value).value_or(Shortcut{VK_SNAPSHOT, 0}));
  }
  if (fallbackHotkeys_ && window_) {
    for (int id = HotkeyRegion; id <= HotkeyPin; ++id) UnregisterHotKey(window_, id);
    for (int id = HotkeyRegion; id <= HotkeyPin; ++id) {
      const Shortcut& shortcut = shortcuts_[id - HotkeyRegion];
      RegisterHotKey(window_, id, shortcut.modifiers | MOD_NOREPEAT, shortcut.virtualKey);
    }
  }
}

void App::OpenSettings() {
  ShowSettingsWindow(instance_, window_, &config_, [this] {
    RefreshGlobalShortcuts();
    RestartLocalApi();
    HICON nextIcon = CreateBrandIcon(32);
    if (nextIcon) {
      tray_.uFlags = NIF_ICON | NIF_TIP | NIF_SHOWTIP;
      tray_.hIcon = nextIcon;
      const std::wstring tip = L"捷截桀 · " + config_.hotkeyRegion + L" 截图 · " +
                               config_.hotkeyScroll + L" 滚动长图";
      wcsncpy_s(tray_.szTip, tip.c_str(), _TRUNCATE);
      Shell_NotifyIconW(NIM_MODIFY, &tray_);
      if (appIcon_) DestroyIcon(appIcon_);
      appIcon_ = nextIcon;
    }
  });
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
    if (wParam == WM_KEYUP || wParam == WM_SYSKEYUP) {
      if (key->vkCode == current_->heldCaptureKey_) {
        current_->heldCaptureKey_ = 0;
        return 1;
      }
    }
    if (key->vkCode == VK_ESCAPE && current_->capturing_) {
      if (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN) {
        PostMessageW(current_->window_, kCancelCaptureMessage, 0, 0);
      }
      return 1;
    }
    if (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN) {
      HWND foreground = GetForegroundWindow();
      wchar_t foregroundClass[96]{};
      if (foreground) GetClassNameW(foreground, foregroundClass, _countof(foregroundClass));
      if (std::wstring_view(foregroundClass) == L"FeatherShot.Settings") {
        return CallNextHookEx(nullptr, code, wParam, lParam);
      }
      UINT modifiers = 0;
      if (GetAsyncKeyState(VK_CONTROL) & 0x8000) modifiers |= MOD_CONTROL;
      if (GetAsyncKeyState(VK_SHIFT) & 0x8000) modifiers |= MOD_SHIFT;
      if (GetAsyncKeyState(VK_MENU) & 0x8000) modifiers |= MOD_ALT;
      if ((GetAsyncKeyState(VK_LWIN) | GetAsyncKeyState(VK_RWIN)) & 0x8000) modifiers |= MOD_WIN;
      for (int id = HotkeyRegion; id <= HotkeyPin; ++id) {
        if (!ShortcutMatches(current_->shortcuts_[id - HotkeyRegion], key->vkCode, modifiers)) continue;
        if (current_->heldCaptureKey_ == key->vkCode) return 1;
        current_->heldCaptureKey_ = key->vkCode;
        CaptureRequest request = current_->RequestForHotkey(id);
        const WPARAM packed = static_cast<WPARAM>(request.mode) | (request.temporary ? 0x100 : 0);
        PostMessageW(current_->window_, kStartCaptureMessage, packed,
                     reinterpret_cast<LPARAM>(GetForegroundWindow()));
        return 1;
      }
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
      RequestCapture({static_cast<CaptureMode>(wParam & 0xff), (wParam & 0x100) != 0,
                      reinterpret_cast<HWND>(lParam)}); return 0;
    case kShowSettingsMessage:
      OpenSettings(); return 0;
    case kCancelCaptureMessage:
      if (!CaptureOverlay::CancelActive() && scrollCancel_) scrollCancel_->store(true);
      return 0;
    case kScrollProgressMessage: {
      tray_.uFlags = NIF_TIP | NIF_SHOWTIP;
      const std::wstring tip = L"捷截桀 · 正在拼接第 " + std::to_wstring(wParam) +
                               L" / " + std::to_wstring(lParam) + L" 帧 · Esc 停止";
      wcsncpy_s(tray_.szTip, tip.c_str(), _TRUNCATE);
      Shell_NotifyIconW(NIM_MODIFY, &tray_);
      return 0;
    }
    case kScrollFinishedMessage: {
      std::unique_ptr<ScrollCompletion> completion(reinterpret_cast<ScrollCompletion*>(lParam));
      capturing_ = false;
      scrollCancel_.reset();
      wcsncpy_s(tray_.szTip, L"捷截桀 · 截图与贴屏工具", _TRUNCATE);
      tray_.uFlags = NIF_TIP | NIF_SHOWTIP;
      Shell_NotifyIconW(NIM_MODIFY, &tray_);
      if (!completion->image.empty()) {
        CommitImage(completion->image, completion->temporary);
      } else if (completion->cancelled) {
        Notify(L"滚动截屏已取消", L"尚未产生可拼接的新画面。");
      } else {
        Notify(L"滚动截图失败", L"未能匹配连续画面；可减小滚轮步长或增加每帧等待时间。",
               NIIF_WARNING);
      }
      return 0;
    }
    case kApiCaptureMessage:
      RequestCapture({static_cast<CaptureMode>(wParam & 0xff), (wParam & 0x100) != 0}); return 0;
    case kTrayCommandMessage:
      HandleTrayCommand(static_cast<UINT>(wParam)); return 0;
    case kAiFinishedMessage: {
      std::unique_ptr<TranslationCompletion> completion(
          reinterpret_cast<TranslationCompletion*>(lParam));
      if (completion->result.ok) {
        DismissCapturePreview();
        Image translated = !completion->result.blocks.empty()
            ? RenderTranslationOverlay(completion->source, completion->result.blocks)
            : RenderVisionTranslationOverlay(completion->source, completion->result.text);
        CopyImageToClipboard(window_, translated);
        if (!completion->temporary) SaveDefault(translated, CaptureDirectory());
        PinTranslation pinInfo;
        pinInfo.originalImage = std::move(completion->source);
        pinInfo.sourceText = std::move(completion->result.recognizedText);
        pinInfo.translatedText = std::move(completion->result.text);
        PinWindow::Create(instance_, std::move(translated), completion->screenRect,
                          CaptureDirectory(), std::move(pinInfo));
      } else {
        ShowCapturePreview(instance_, completion->source, L"翻译失败 · 未修改原图");
        MessageBoxW(window_, completion->result.error.c_str(), L"捷截桀 翻译失败",
                    MB_OK | MB_ICONERROR);
      }
      return 0;
    }
    case WM_HOTKEY:
      RequestCapture(RequestForHotkey(static_cast<int>(wParam))); return 0;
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
