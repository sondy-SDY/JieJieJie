#include "app.h"
#include "glass_ui.h"
#include "ocr.h"
#include "pin_window.h"
#include "qr.h"
#include "scroll_capture.h"
#include "settings_window.h"
#include "translation_overlay.h"

#include <dwmapi.h>

namespace feather {
namespace {

constexpr UINT kAppHotkeyMessage = WM_APP + 200;
constexpr UINT kApiRepeatCaptureMsg = WM_APP + 201;
constexpr UINT kApiPinClipboardMsg = WM_APP + 202;
constexpr UINT kApiPinsActionMsg = WM_APP + 203;

enum MenuId : UINT {
  MenuRegion = 1000,
  MenuTemporary,
  MenuWindow,
  MenuFullscreen,
  MenuScroll,
  MenuTranslate,
  MenuOcr,
  MenuRecord,
  MenuStopRecording,
  MenuPin,
  MenuRepeatLast,
  MenuDelay3,
  MenuDelay5,
  MenuDelay10,
  MenuHistory,
  MenuPinClipboard,
  MenuQrGenerator,
  MenuColorPicker,
  MenuNextTheme,
  MenuTogglePins,
  MenuRestoreGhostPins,
  MenuTilePins,
  MenuArrangePins,
  MenuCascadePins,
  MenuClosePins,
  MenuLangAuto,
  MenuLangEn,
  MenuLangZh,
  MenuOpenFolder,
  MenuSettings,
  MenuExit
};

enum HotkeyId : int {
  HotkeyRegion = 1,
  HotkeyCopy,
  HotkeyScroll,
  HotkeyWindow,
  HotkeyPin,
  HotkeyRepeatLast,
  HotkeyOcr,
  HotkeyRecord,
  HotkeyPinClipboard,
  HotkeyToggleGhostPins,
  HotkeyHistoryGallery,
  HotkeyColorPicker
};

static_assert(HotkeyColorPicker - HotkeyRegion + 1 == 12, "Expected 12 hotkey slots");

enum ApiPinsAction : WPARAM {
  ApiPinsToggle = 1,
  ApiPinsArrange,
  ApiPinsUnghost,
  ApiPinsClose,
  ApiPinsTile,
  ApiPinsCascade
};

struct TranslationCompletion {
  TranslationResult result;
  Image source;
  RECT screenRect{};
  bool temporary{};
  std::wstring appName;
  std::wstring windowTitle;
};

struct ScrollCompletion {
  Image image;
  bool temporary{};
  bool cancelled{};
  std::wstring appName;
  std::wstring windowTitle;
};

struct RecorderCompletion {
  RecorderResult result;
  std::wstring appName;
};

class ScopedComMta final {
 public:
  ScopedComMta() : hr_(CoInitializeEx(nullptr, COINIT_MULTITHREADED)) {}
  ~ScopedComMta() {
    if (SUCCEEDED(hr_)) CoUninitialize();
  }
  ScopedComMta(const ScopedComMta&) = delete;
  ScopedComMta& operator=(const ScopedComMta&) = delete;

 private:
  HRESULT hr_{E_FAIL};
};

std::wstring ToLowerWide(std::wstring_view value) {
  std::wstring out;
  out.reserve(value.size());
  for (wchar_t ch : value) out.push_back(static_cast<wchar_t>(std::towlower(ch)));
  return out;
}

bool StartsWithInsensitive(std::wstring_view text, std::wstring_view prefix) {
  if (text.size() < prefix.size()) return false;
  return _wcsnicmp(text.data(), prefix.data(), prefix.size()) == 0;
}

RecordFormat ParseRecordFormat(std::wstring_view text) {
  return ToLowerWide(text) == L"mp4" ? RecordFormat::Mp4 : RecordFormat::Gif;
}

std::wstring ModeSlug(CaptureMode mode) {
  switch (mode) {
    case CaptureMode::Window:     return L"window";
    case CaptureMode::Fullscreen: return L"fullscreen";
    case CaptureMode::Scroll:     return L"scroll";
    case CaptureMode::Pin:        return L"pin";
    case CaptureMode::Translate:  return L"translate";
    case CaptureMode::Ocr:        return L"ocr";
    case CaptureMode::Record:     return L"record";
    case CaptureMode::Freehand:   return L"freehand";
    case CaptureMode::Ellipse:    return L"ellipse";
    case CaptureMode::Region:
    default:                      return L"region";
  }
}

std::optional<CaptureMode> ModeFromTextStrict(std::wstring_view raw) {
  const std::wstring mode = ToLowerWide(raw);
  if (mode == L"region") return CaptureMode::Region;
  if (mode == L"window") return CaptureMode::Window;
  if (mode == L"fullscreen" || mode == L"full") return CaptureMode::Fullscreen;
  if (mode == L"scroll") return CaptureMode::Scroll;
  if (mode == L"pin") return CaptureMode::Pin;
  if (mode == L"translate") return CaptureMode::Translate;
  if (mode == L"ocr") return CaptureMode::Ocr;
  if (mode == L"record") return CaptureMode::Record;
  if (mode == L"freehand") return CaptureMode::Freehand;
  if (mode == L"ellipse") return CaptureMode::Ellipse;
  return std::nullopt;
}

CaptureMode ModeFromText(std::wstring_view mode) {
  return ModeFromTextStrict(mode).value_or(CaptureMode::Region);
}

bool ParseBoolParam(std::wstring_view raw) {
  const std::wstring v = ToLowerWide(raw);
  return v == L"1" || v == L"true" || v == L"yes";
}

std::optional<int> ParseClampedInt(std::wstring_view raw, int minVal, int maxVal) {
  if (raw.empty() || raw.size() > 10) return std::nullopt;
  int value = 0;
  for (wchar_t ch : raw) {
    if (ch < L'0' || ch > L'9') return std::nullopt;
    value = value * 10 + (ch - L'0');
    if (value > maxVal) {
      value = maxVal;
      break;
    }
  }
  return std::clamp(value, minVal, maxVal);
}

bool IsSafeHttpUrl(std::wstring_view url) {
  if (!StartsWithInsensitive(url, L"http://") && !StartsWithInsensitive(url, L"https://")) {
    return false;
  }
  const size_t schemeEnd = url.find(L"://");
  if (schemeEnd == std::wstring_view::npos || schemeEnd + 3 >= url.size()) return false;
  for (wchar_t ch : url) {
    if (ch < 0x20 || ch == 0x7F) return false;
  }
  const std::wstring_view afterScheme = url.substr(schemeEnd + 3);
  return !afterScheme.empty() && afterScheme.front() != L'/' && !std::iswspace(afterScheme.front());
}

fs::path MakeRecordingPath(const fs::path& dir, RecordFormat format) {
  std::error_code ec;
  fs::create_directories(dir, ec);
  SYSTEMTIME st{};
  GetLocalTime(&st);
  wchar_t base[96]{};
  swprintf_s(base, L"JJJ_rec_%04u-%02u-%02u_%02u-%02u-%02u",
             st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
  const std::wstring ext = format == RecordFormat::Mp4 ? L".mp4" : L".gif";
  fs::path candidate = dir / (std::wstring(base) + ext);
  if (fs::exists(candidate, ec)) {
    for (int suffix = 2; suffix <= 999; ++suffix) {
      candidate = dir / (std::wstring(base) + L"_" + std::to_wstring(suffix) + ext);
      if (!fs::exists(candidate, ec)) break;
    }
  }
  return candidate;
}

Image LoadHistoryEntryImage(const HistoryEntry& entry) {
  if (!entry.isVideo && !entry.imagePath.empty()) {
    Image img = LoadImageFile(entry.imagePath);
    if (!img.empty()) return img;
  }
  if (!entry.thumbnailPath.empty()) {
    return LoadImageFile(entry.thumbnailPath);
  }
  return {};
}

std::string SerializeOcrJson(const OcrResult& ocr, std::string_view sourceName) {
  std::ostringstream os;
  if (!ocr.ok) {
    os << "{\"ok\":false,\"source\":\"" << JsonEscapeUtf8(sourceName)
       << "\",\"error\":\"" << JsonEscape(ocr.error.empty() ? L"ocr_failed" : ocr.error) << "\"}";
    return os.str();
  }
  os << "{\"ok\":true,\"source\":\"" << JsonEscapeUtf8(sourceName)
     << "\",\"used_winrt\":" << (ocr.usedWinRt ? "true" : "false")
     << ",\"language\":\"" << JsonEscape(ocr.language)
     << "\",\"text\":\"" << JsonEscape(ocr.text)
     << "\",\"line_count\":" << ocr.lines.size()
     << ",\"lines\":[";
  for (size_t i = 0; i < ocr.lines.size(); ++i) {
    if (i > 0) os << ',';
    const auto& line = ocr.lines[i];
    os << "{\"text\":\"" << JsonEscape(line.text)
       << "\",\"bounds\":{\"left\":" << line.bounds.left
       << ",\"top\":" << line.bounds.top
       << ",\"right\":" << line.bounds.right
       << ",\"bottom\":" << line.bounds.bottom << "}}";
  }
  os << "]}";
  return os.str();
}

GlassMenuItem MakeSeparator() {
  GlassMenuItem item;
  item.separator = true;
  item.hasIcon = false;
  return item;
}

GlassMenuItem MakeActionItem(UINT cmd, UiIcon icon, std::wstring_view label,
                             std::wstring shortcut = {}, bool emphasized = false,
                             bool enabled = true, bool checked = false) {
  GlassMenuItem item;
  item.command = cmd;
  item.icon = icon;
  item.hasIcon = true;
  item.label = std::wstring(label);
  item.shortcut = std::move(shortcut);
  item.emphasized = emphasized;
  item.enabled = enabled;
  item.checked = checked;
  return item;
}

GlassMenuItem MakeSubmenuItem(UiIcon icon, std::wstring_view label,
                              std::vector<GlassMenuItem> children,
                              std::wstring badge = {}, bool enabled = true) {
  GlassMenuItem item;
  item.command = 0;
  item.icon = icon;
  item.hasIcon = true;
  item.label = std::wstring(label);
  item.shortcut = std::move(badge);
  item.enabled = enabled;
  item.children = std::move(children);
  return item;
}

}  // namespace

App* App::current_ = nullptr;

App::App(HINSTANCE instance) : instance_(instance), config_(Config::Load()) {
  current_ = this;
}

App::~App() {
  if (HWND settingsWnd = FindWindowW(L"FeatherShot.Settings", nullptr)) {
    DestroyWindow(settingsWnd);
  }
  DismissGlassContextMenu();
  DismissCapturePreview();
  CaptureOverlay::CancelActive();
  if (scrollCancel_) scrollCancel_->store(true);
  if (recorder_.IsRecording()) recorder_.Cancel();
  api_.Stop();

  if (config_.pinRestoreSession) {
    PinManager::SaveSession(Config::DataDirectory());
  }
  PinManager::CloseAll();
  PinManager::SetCallbacks({});
  PinManager::ConfigureGroups(config_.pinGroups);

  CloseBeautifierWindow();
  OcrAiSheet::CloseAll();
  CloseHistoryWindow();
  SetAiOcrProvider({});

  if (keyboardHook_) {
    UnhookWindowsHookEx(keyboardHook_);
    keyboardHook_ = nullptr;
  }
  if (fallbackHotkeys_ && window_) {
    for (int id = HotkeyRegion; id <= HotkeyColorPicker; ++id) {
      UnregisterHotKey(window_, id);
    }
  }
  RemoveTrayIcon();
  if (appIcon_) {
    DestroyIcon(appIcon_);
    appIcon_ = nullptr;
  }
  current_ = nullptr;
}

bool App::Initialize() {
  SetLanguage(ParseLangCode(config_.language));
  SetCurrentTheme(config_.EffectiveThemeId());

  appIcon_ = CreateBrandIcon(32, CurrentTheme());
  WNDCLASSEXW cls{sizeof(cls)};
  cls.hInstance = instance_;
  cls.lpfnWndProc = WindowProc;
  cls.lpszClassName = kMainWindowClass;
  cls.hIcon = appIcon_;
  if (!RegisterClassExW(&cls) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;

  window_ = CreateWindowExW(0, kMainWindowClass, kAppName, WS_OVERLAPPED,
                            0, 0, 0, 0, nullptr, nullptr, instance_, this);
  if (!window_) return false;

  history_.Load();
  history_.Prune(config_.historyMaxItems, config_.historyRetentionDays);

  // Wire fast in-process WinRT OCR (+ automatic script fallback) into ai.cpp.
  SetAiOcrProvider([](const Image& img, const Config& cfg, std::wstring& err)
                       -> std::vector<TranslationBlock> {
    const OcrResult ocr = RunOcr(img, cfg.ocrLanguage);
    if (!ocr.ok) {
      if (!ocr.error.empty()) err = ocr.error;
      return {};
    }
    std::vector<TranslationBlock> blocks;
    blocks.reserve(ocr.lines.size());
    for (const auto& line : ocr.lines) {
      if (line.text.empty()) continue;
      TranslationBlock block;
      block.bounds = line.bounds;
      block.sourceText = line.text;
      blocks.push_back(std::move(block));
    }
    return blocks;
  });

  // Configure Pinboard v2 defaults, atomic groups persistence, and callbacks.
  PinManager::SetDefaults(config_.pinShowHoverBar, config_.pinDefaultShadow, config_.ocrLanguage);
  syncedPinGroups_ = config_.pinGroups;
  PinManager::ConfigureGroups(config_.pinGroups, {});
  PinCallbacks pinCallbacks;
  pinCallbacks.onBeautify = [this](const Image& img, RECT screenRect) {
    OpenBeautifier(img, screenRect);
  };
  pinCallbacks.onOpenOcrAiSheet = [this](const Image& img, std::optional<OcrResult> ocr,
                                         std::optional<QrDecodeResult> qr) {
    OpenOcrAiSheet(img, OcrAiTab::OcrText, std::move(ocr), std::move(qr));
  };
  pinCallbacks.onGroupsChanged = [this](std::wstring serialized) {
    config_.pinGroups = serialized;
    syncedPinGroups_ = std::move(serialized);
  };
  pinCallbacks.onGhostCountChanged = [this](size_t count) {
    ghostPinCount_.store(count);
    UpdateTrayVisuals();
  };
  pinCallbacks.onOpenUrl = [this](std::wstring_view url) {
    OpenSafeHttpUrl(url);
  };
  PinManager::SetCallbacks(std::move(pinCallbacks));

  if (config_.pinRestoreSession) {
    PinManager::RestoreSession(instance_, Config::DataDirectory(), CaptureDirectory());
    ghostPinCount_.store(PinManager::GhostCount());
  }

  AddTrayIcon();
  taskbarCreated_ = RegisterWindowMessageW(L"TaskbarCreated");

  RefreshGlobalShortcuts();
  keyboardHook_ = SetWindowsHookExW(WH_KEYBOARD_LL, KeyboardProc, instance_, 0);
  if (!keyboardHook_) {
    int configured = 0;
    int registered = 0;
    for (int id = HotkeyRegion; id <= HotkeyColorPicker; ++id) {
      const auto& sc = shortcuts_[static_cast<size_t>(id - HotkeyRegion)];
      if (!sc || !sc->valid()) continue;
      ++configured;
      if (RegisterHotKey(window_, id, sc->modifiers | MOD_NOREPEAT, sc->virtualKey)) {
        ++registered;
      }
    }
    fallbackHotkeys_ = true;
    if (registered < configured) {
      Notify(TrDual(L"Some Hotkeys Unavailable", L"热键注册不完整"),
             TrDual(L"Some shortcuts are used by other apps. Change them in Settings.",
                    L"部分自定义快捷键已被其他程序占用，请在设置中更换。"),
             NIIF_WARNING);
    }
  }

  config_.ApplyAutorun(config_.launchAtLogin);
  config_.RegisterUrlProtocol();
  SyncApiStateCache();
  RestartLocalApi();
  return true;
}

int App::Run() {
  MSG message{};
  while (GetMessageW(&message, nullptr, 0, 0) > 0) {
    if (HandleSettingsMessage(&message)) continue;
    if (HandleCapturePreviewMessage(&message)) continue;
    if (HandleBeautifierMessage(&message)) continue;
    if (OcrAiSheet::HandleMessage(&message)) continue;
    if (HandleHistoryWindowMessage(&message)) continue;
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
  Shell_NotifyIconW(NIM_ADD, &tray_);
  tray_.uVersion = NOTIFYICON_VERSION_4;
  Shell_NotifyIconW(NIM_SETVERSION, &tray_);
  UpdateTrayVisuals();
}

void App::RemoveTrayIcon() {
  if (tray_.hWnd) {
    Shell_NotifyIconW(NIM_DELETE, &tray_);
    tray_.hWnd = nullptr;
  }
}

void App::UpdateTrayVisuals() {
  if (!tray_.hWnd) return;
  const Theme& theme = CurrentTheme();
  const bool recording = recorder_.IsRecording();
  const size_t ghosts = ghostPinCount_.load();

  Gdiplus::Color dot(0, 0, 0, 0);
  if (recording) dot = theme.semanticDanger;
  else if (ghosts > 0) dot = theme.accentSecondary;

  HICON nextIcon = CreateBrandIcon(32, theme, dot);
  std::wstring tip;
  if (recording) {
    tip = std::wstring(BrandCompactName()) + L" · " + std::wstring(Tr(StrId::RecordingStatus)) +
          std::wstring(TrDual(L" · Press Esc to stop", L" · 按 Esc 停止"));
  } else {
    tip = std::wstring(BrandName());
    if (!config_.hotkeyRegion.empty()) {
      tip += L" · " + config_.hotkeyRegion +
             std::wstring(TrDual(L" Capture", L" 截图"));
    }
    if (ghosts > 0) {
      tip += L" · " + std::to_wstring(ghosts) +
             std::wstring(TrDual(L" Ghost", L" 穿透"));
    }
  }

  tray_.uFlags = NIF_TIP | NIF_SHOWTIP;
  wcsncpy_s(tray_.szTip, tip.c_str(), _TRUNCATE);
  if (nextIcon) {
    tray_.uFlags |= NIF_ICON;
    tray_.hIcon = nextIcon;
  }
  Shell_NotifyIconW(NIM_MODIFY, &tray_);
  if (nextIcon) {
    if (appIcon_) DestroyIcon(appIcon_);
    appIcon_ = nextIcon;
  }
}

void App::Notify(std::wstring_view title, std::wstring_view text, DWORD flags) {
  if (!tray_.hWnd) return;
  tray_.uFlags = NIF_INFO;
  wcsncpy_s(tray_.szInfoTitle, std::wstring(title).c_str(), _TRUNCATE);
  wcsncpy_s(tray_.szInfo, std::wstring(text).c_str(), _TRUNCATE);
  tray_.dwInfoFlags = flags;
  Shell_NotifyIconW(NIM_MODIFY, &tray_);
}

void App::ShowTrayMenu(POINT point) {
  std::vector<GlassMenuItem> items;

  if (recorder_.IsRecording()) {
    items.push_back(MakeActionItem(MenuStopRecording, UiIcon::Stop,
                                   TrDual(L"Stop Recording", L"停止录屏"), L"Esc", true));
    items.push_back(MakeSeparator());
  }

  items.push_back(MakeActionItem(MenuRegion, UiIcon::Region,
                                 TrDual(L"Region Capture", L"区域截图"),
                                 config_.hotkeyRegion, !recorder_.IsRecording()));
  items.push_back(MakeActionItem(MenuTemporary, UiIcon::Copy,
                                 TrDual(L"Copy Only", L"仅复制截图"),
                                 config_.hotkeyCopy));
  items.push_back(MakeActionItem(MenuWindow, UiIcon::Window,
                                 TrDual(L"Window Capture", L"窗口截图"),
                                 config_.hotkeyWindow));
  items.push_back(MakeActionItem(MenuFullscreen, UiIcon::Fullscreen,
                                 TrDual(L"Fullscreen Capture", L"全屏截图")));
  items.push_back(MakeSeparator());

  items.push_back(MakeActionItem(MenuScroll, UiIcon::Scroll,
                                 TrDual(L"Scroll Capture", L"滚动长截图"),
                                 config_.hotkeyScroll));
  items.push_back(MakeActionItem(MenuTranslate, UiIcon::Translate,
                                 TrDual(L"Visual Translate", L"识图翻译")));
  items.push_back(MakeActionItem(MenuOcr, UiIcon::Ocr,
                                 TrDual(L"OCR Extract Text", L"屏幕取字 OCR"),
                                 config_.hotkeyOcr));
  items.push_back(MakeActionItem(MenuRecord, UiIcon::Record,
                                 TrDual(L"Record (GIF / MP4)", L"区域录屏 (GIF/MP4)"),
                                 config_.hotkeyRecord));
  items.push_back(MakeActionItem(MenuPin, UiIcon::Pin,
                                 TrDual(L"Capture & Pin", L"截图并贴屏"),
                                 config_.hotkeyPin));
  items.push_back(MakeActionItem(MenuRepeatLast, UiIcon::Repeat,
                                 Tr(StrId::RepeatLast),
                                 config_.hotkeyRepeatLast, false, lastCaptureRect_.has_value()));

  std::vector<GlassMenuItem> delayChildren = {
      MakeActionItem(MenuDelay3, UiIcon::Delay, TrDual(L"3 Seconds", L"3 秒延时")),
      MakeActionItem(MenuDelay5, UiIcon::Delay, TrDual(L"5 Seconds", L"5 秒延时")),
      MakeActionItem(MenuDelay10, UiIcon::Delay, TrDual(L"10 Seconds", L"10 秒延时")),
  };
  items.push_back(MakeSubmenuItem(UiIcon::Delay, Tr(StrId::DelayCapture),
                                  std::move(delayChildren)));

  items.push_back(MakeSeparator());
  items.push_back(MakeActionItem(MenuHistory, UiIcon::History,
                                 Tr(StrId::HistoryTitle),
                                 config_.hotkeyHistoryGallery));

  const Theme& theme = CurrentTheme();
  std::vector<GlassMenuItem> toolsChildren = {
      MakeActionItem(MenuPinClipboard, UiIcon::Pin, Tr(StrId::PinClipboard),
                     config_.hotkeyPinClipboard),
      MakeActionItem(MenuQrGenerator, UiIcon::QrCode,
                     TrDual(L"QR Code Generator", L"二维码生成器")),
      MakeActionItem(MenuColorPicker, UiIcon::Eyedropper,
                     TrDual(L"Color Picker", L"屏幕取色器"), config_.hotkeyColorPicker),
      MakeSeparator(),
      MakeActionItem(MenuNextTheme, UiIcon::Theme, Tr(StrId::TraySwitchTheme),
                     std::wstring(theme.LocalizedShortName())),
  };
  items.push_back(MakeSubmenuItem(UiIcon::Sliders, Tr(StrId::TrayTools),
                                  std::move(toolsChildren)));

  const size_t pinCount = PinManager::Count();
  const size_t ghostCount = PinManager::GhostCount();
  std::vector<GlassMenuItem> pinChildren;
  pinChildren.push_back(MakeActionItem(MenuTogglePins, UiIcon::TogglePins,
                                       Tr(StrId::PinToggleAll),
                                       pinCount > 0 ? std::to_wstring(pinCount) : L"",
                                       false, pinCount > 0));
  if (ghostCount > 0) {
    pinChildren.push_back(MakeActionItem(MenuRestoreGhostPins, UiIcon::Ghost,
                                         Tr(StrId::PinRestoreGhost),
                                         std::to_wstring(ghostCount), true, true));
  }
  pinChildren.push_back(MakeActionItem(MenuTilePins, UiIcon::ArrangePins,
                                       TrDual(L"Tile Pins", L"平铺贴图"),
                                       L"", false, pinCount > 0));
  pinChildren.push_back(MakeActionItem(MenuArrangePins, UiIcon::ArrangePins,
                                       Tr(StrId::PinArrangeAll),
                                       L"", false, pinCount > 0));
  pinChildren.push_back(MakeActionItem(MenuCascadePins, UiIcon::ArrangePins,
                                       TrDual(L"Cascade Pins", L"层叠贴图"),
                                       L"", false, pinCount > 0));
  pinChildren.push_back(MakeSeparator());
  pinChildren.push_back(MakeActionItem(MenuClosePins, UiIcon::ClosePins,
                                       Tr(StrId::PinCloseAll),
                                       L"", false, pinCount > 0));
  const std::wstring pinBadge = pinCount > 0 ? std::to_wstring(pinCount) : L"";
  items.push_back(MakeSubmenuItem(UiIcon::TogglePins, Tr(StrId::CatPinboard),
                                  std::move(pinChildren), pinBadge));

  const Lang cfgLang = ConfiguredLanguage();
  std::vector<GlassMenuItem> langChildren = {
      MakeActionItem(MenuLangAuto, UiIcon::Monitor,
                     TrDual(L"Auto (System)", L"跟随系统"),
                     L"", false, true, cfgLang == Lang::Auto),
      MakeActionItem(MenuLangEn, UiIcon::Translate, L"English",
                     L"", false, true, cfgLang == Lang::En),
      MakeActionItem(MenuLangZh, UiIcon::Translate, L"简体中文",
                     L"", false, true, cfgLang == Lang::ZhCn),
  };
  items.push_back(MakeSubmenuItem(UiIcon::Translate, TrDual(L"Language", L"界面语言"),
                                  std::move(langChildren)));

  items.push_back(MakeSeparator());
  items.push_back(MakeActionItem(MenuOpenFolder, UiIcon::Folder, Tr(StrId::TrayOpenFolder)));
  items.push_back(MakeActionItem(MenuSettings, UiIcon::Settings, Tr(StrId::TraySettings)));
  items.push_back(MakeSeparator());
  items.push_back(MakeActionItem(MenuExit, UiIcon::Close, Tr(StrId::TrayExit)));

  GlassMenuOptions opts;
  opts.showHeader = true;
  opts.showLiveDot = true;
  opts.headerTitle = std::wstring(BrandName());
  opts.headerSubtitle = recorder_.IsRecording()
      ? std::wstring(Tr(StrId::RecordingStatus))
      : std::wstring(BrandTagline());
  opts.minWidth = 316;
  opts.commandMessage = kTrayCommandMessage;
  opts.alignBottomRight = true;

  if (!ShowGlassContextMenu(instance_, window_, point, std::move(items), std::move(opts))) {
    Notify(TrDual(L"Menu Error", L"菜单打开失败"),
           TrDual(L"Could not create tray menu.", L"无法创建托盘菜单。"), NIIF_WARNING);
  }
}

void App::RefreshAllThemes() {
  UpdateTrayVisuals();
  PinManager::RefreshThemeAll();
  RefreshBeautifierTheme();
  ApplyHistoryWindowTheme();
  if (HWND settingsWnd = FindWindowW(L"FeatherShot.Settings", nullptr)) {
    PostMessageW(settingsWnd, kThemeChangedMessage, 0, 0);
  }
}

void App::ApplyTheme(std::wstring_view id, bool notifyUser) {
  if (ToLowerWide(id) == L"system_auto") {
    config_.themeFollowSystem = true;
    config_.theme = L"system_auto";
  } else {
    config_.themeFollowSystem = false;
    config_.theme = ResolveThemeId(id);
  }
  SetCurrentTheme(config_.EffectiveThemeId());
  config_.Save();
  SyncApiStateCache();
  RefreshAllThemes();
  if (notifyUser) {
    const Theme& theme = CurrentTheme();
    Notify(std::wstring(TrDual(L"Theme Switched · ", L"主题风格已切换 · ")) +
               std::wstring(theme.LocalizedShortName()),
           theme.LocalizedReleaseEffect());
  }
}

void App::ApplyLanguage(Lang lang, bool save) {
  config_.language = FormatLangCode(lang);
  SetLanguage(lang);
  if (save) config_.Save();
  SyncApiStateCache();
  RefreshAllThemes();
  if (HWND settingsWnd = FindWindowW(L"FeatherShot.Settings", nullptr)) {
    PostMessageW(settingsWnd, kLanguageChangedMessage, 0, 0);
  }
}

void App::HandleTrayCommand(UINT command) {
  switch (command) {
    case MenuStopRecording:
      if (recorder_.IsRecording()) recorder_.Stop();
      break;
    case MenuRegion:
      RequestCapture({CaptureMode::Region, false});
      break;
    case MenuTemporary:
      RequestCapture({CaptureMode::Region, true});
      break;
    case MenuWindow:
      RequestCapture({CaptureMode::Window, false});
      break;
    case MenuFullscreen:
      RequestCapture({CaptureMode::Fullscreen, false});
      break;
    case MenuScroll:
      RequestCapture({CaptureMode::Scroll, false});
      break;
    case MenuTranslate:
      RequestCapture({CaptureMode::Translate, true});
      break;
    case MenuOcr:
      RequestCapture({CaptureMode::Ocr, true});
      break;
    case MenuRecord:
      RequestCapture({CaptureMode::Record, false});
      break;
    case MenuPin:
      RequestCapture({CaptureMode::Pin, true});
      break;
    case MenuRepeatLast:
      RepeatLastCapture();
      break;
    case MenuDelay3:
      RequestCapture({CaptureMode::Region, false, nullptr, false, 3});
      break;
    case MenuDelay5:
      RequestCapture({CaptureMode::Region, false, nullptr, false, 5});
      break;
    case MenuDelay10:
      RequestCapture({CaptureMode::Region, false, nullptr, false, 10});
      break;
    case MenuHistory:
      OpenHistory();
      break;
    case MenuPinClipboard:
      PinClipboardNow();
      break;
    case MenuQrGenerator:
      OpenQrGenerator();
      break;
    case MenuColorPicker:
      StartColorPicker();
      break;
    case MenuNextTheme:
      ApplyTheme(NextThemeId(config_.EffectiveThemeId()), true);
      break;
    case MenuTogglePins:
      PinManager::ToggleAll();
      break;
    case MenuRestoreGhostPins:
      PinManager::UnGhostAll();
      ghostPinCount_.store(PinManager::GhostCount());
      UpdateTrayVisuals();
      break;
    case MenuTilePins:
      PinManager::TileAll();
      break;
    case MenuArrangePins:
      PinManager::ArrangeAll();
      break;
    case MenuCascadePins:
      PinManager::CascadeAll();
      break;
    case MenuClosePins:
      PinManager::CloseAll();
      ghostPinCount_.store(0);
      UpdateTrayVisuals();
      break;
    case MenuLangAuto:
      ApplyLanguage(Lang::Auto, true);
      break;
    case MenuLangEn:
      ApplyLanguage(Lang::En, true);
      break;
    case MenuLangZh:
      ApplyLanguage(Lang::ZhCn, true);
      break;
    case MenuOpenFolder:
      ShellExecuteW(window_, L"open", CaptureDirectory().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
      break;
    case MenuSettings:
      OpenSettings();
      break;
    case MenuExit:
      DestroyWindow(window_);
      break;
    default:
      break;
  }
}

OverlayHooks App::MakeOverlayHooks() {
  OverlayHooks hooks;
  const std::wstring ocrLang = config_.ocrLanguage;
  hooks.ocrProvider = [ocrLang](const Image& img) {
    return RunOcr(img, ocrLang);
  };
  hooks.onColorPicked = [this](COLORREF color, const std::wstring&) {
    config_.AddColorToHistory(color);
    config_.Save();
  };
  hooks.lastCaptureRect = lastCaptureRect_;
  hooks.colorHistory = config_.colorHistory;
  hooks.showCursor = config_.showCursor;
  hooks.reducedMotion = config_.EffectiveReducedMotion();
  hooks.defaultEditStage = config_.defaultEditStage;
  hooks.startWithLoupe = startWithLoupe_;
  startWithLoupe_ = false;
  hooks.defaultRecordFormat = ParseRecordFormat(config_.recordFormat);
  hooks.defaultRecordFps = config_.recordFps;
  return hooks;
}

void App::RequestCapture(CaptureRequest request) {
  if (recorder_.IsRecording()) {
    if (request.mode == CaptureMode::Record) {
      recorder_.Stop();
    }
    return;
  }
  if (capturing_) return;

  request.temporary = request.temporary || !config_.saveByDefault;
  if (!DismissCapturePreview()) return;
  capturing_ = true;

  if (!request.activationSource) request.activationSource = GetForegroundWindow();
  pendingCaptureApp_ = ActiveWindowProcessName(request.activationSource);
  pendingCaptureTitle_ = ActiveWindowTitle(request.activationSource);

  std::optional<RECT> suggested;
  if (request.delaySeconds <= 0) {
    if (request.mode == CaptureMode::Scroll) {
      POINT cursor{};
      GetCursorPos(&cursor);
      suggested = FindScrollableRegionAt(cursor);
    } else if (request.mode == CaptureMode::Window) {
      RECT rect{};
      if (request.activationSource &&
          ((SUCCEEDED(DwmGetWindowAttribute(request.activationSource, DWMWA_EXTENDED_FRAME_BOUNDS,
                                            &rect, sizeof(rect))) &&
            IsUsefulRect(rect)) ||
           (GetWindowRect(request.activationSource, &rect) && IsUsefulRect(rect)))) {
        suggested = rect;
      }
    }
  }

  if (!CaptureOverlay::Start(
          instance_, request, suggested,
          [this](OverlayResult result) { HandleOverlay(std::move(result)); },
          MakeOverlayHooks())) {
    capturing_ = false;
    Notify(TrDual(L"Capture Failed", L"截图失败"),
           TrDual(L"Could not create capture selection overlay.", L"无法创建截图选区。"),
           NIIF_ERROR);
  }
}

void App::RepeatLastCapture(HWND activationSource) {
  if (!lastCaptureRect_ || !IsUsefulRect(*lastCaptureRect_)) {
    Notify(Tr(StrId::RepeatLast),
           TrDual(L"No previous capture region yet.", L"尚无上次截图区域。"), NIIF_INFO);
    return;
  }
  CaptureRequest req;
  req.mode = CaptureMode::Region;
  req.temporary = false;
  req.activationSource = activationSource;
  req.repeatRect = *lastCaptureRect_;
  RequestCapture(req);
}

void App::StartColorPicker(HWND activationSource) {
  CaptureRequest req;
  req.mode = CaptureMode::Region;
  req.temporary = true;
  req.editStage = false;
  req.activationSource = activationSource;
  startWithLoupe_ = true;
  RequestCapture(req);
}

void App::HandleOverlay(OverlayResult result) {
  capturing_ = false;
  if (result.action == FinishAction::Cancel || result.image.empty()) return;

  if (IsUsefulRect(result.screenRect)) {
    lastCaptureRect_ = result.screenRect;
    hasLastRect_.store(true);
  }

  switch (result.action) {
    case FinishAction::Scroll:
      StartScrolling(result.screenRect, result.temporary);
      return;
    case FinishAction::Record:
      StartRecording(result.screenRect, result.recordFormat, result.recordFps);
      return;
    case FinishAction::Pin:
      CommitImage(result.image, result.temporary, false, result.mode,
                  result.hadAnnotations, /*showPreview=*/false);
      PinManager::PinImage(instance_, std::move(result.image), result.screenRect,
                           CaptureDirectory());
      return;
    case FinishAction::Translate:
      StartTranslation(std::move(result.image), result.screenRect, result.temporary);
      return;
    case FinishAction::Ocr: {
      const QrDecodeResult qr = DecodeQr(result.image);
      auto entry = RecordHistoryCapture(history_, config_, result.image, CaptureMode::Ocr,
                                        {}, ParseImageFormat(config_.exportFormat),
                                        pendingCaptureApp_, pendingCaptureTitle_,
                                        result.hadAnnotations, false,
                                        qr.ok ? std::wstring_view(qr.text) : std::wstring_view{});
      if (entry && IsHistoryWindowOpen()) RefreshHistoryWindow();
      OpenOcrAiSheet(result.image, OcrAiTab::OcrText, std::nullopt,
                     qr.ok ? std::optional<QrDecodeResult>(qr) : std::nullopt);
      return;
    }
    case FinishAction::Beautify:
      OpenBeautifier(result.image, result.screenRect);
      return;
    case FinishAction::SaveAs:
      CopyImageToClipboard(window_, result.image);
      SaveAsAndRecord(result.image, result.mode, result.hadAnnotations);
      return;
    case FinishAction::Commit:
    case FinishAction::CopyOnly:
    default:
      CommitImage(result.image, result.temporary || result.action == FinishAction::CopyOnly,
                  false, result.mode, result.hadAnnotations, true);
      return;
  }
}

void App::CommitImage(const Image& image, bool temporary, bool forceSave,
                      CaptureMode mode, bool annotated, bool showPreview) {
  if (image.empty()) return;

  // Publish 3-format pixels to clipboard first so slow storage never blocks pasting.
  const bool copied = CopyImageToClipboard(window_, image);
  const bool shouldSave = !temporary || forceSave;
  const ImageFormat fmt = ParseImageFormat(config_.exportFormat);

  fs::path saved;
  if (shouldSave) {
    FilenameContext fnCtx;
    fnCtx.mode = ModeSlug(mode);
    fnCtx.app = pendingCaptureApp_;
    fnCtx.title = pendingCaptureTitle_;
    fnCtx.width = image.width;
    fnCtx.height = image.height;
    fnCtx.format = fmt;
    saved = SaveDefault(image, CaptureDirectory(), fmt, config_.jpegQuality,
                        config_.filenameTemplate, &fnCtx);
  }

  // Fast offline QR scan (~5ms) for instant preview QR pill & History tag indexing.
  const QrDecodeResult qr = DecodeQr(image);
  const std::wstring qrPayload = qr.ok ? qr.text : L"";

  auto entry = RecordHistoryCapture(history_, config_, image, mode, saved, fmt,
                                    pendingCaptureApp_, pendingCaptureTitle_,
                                    annotated, false, qrPayload);
  if (entry && IsHistoryWindowOpen()) RefreshHistoryWindow();

  if (config_.playSound && copied) MessageBeep(MB_OK);
  if (!showPreview) return;

  CapturePreviewOptions opts;
  if (!saved.empty() && copied) {
    opts.status = std::wstring(Tr(StrId::PreviewCopiedSaved));
  } else if (!saved.empty()) {
    opts.status = std::wstring(TrDual(L"Saved · Clipboard busy", L"已保存 · 剪贴板写入失败"));
  } else if (copied && shouldSave) {
    opts.status = std::wstring(TrDual(L"Copied · Save failed", L"图片已复制 · 保存失败，可重试"));
  } else if (copied) {
    opts.status = std::wstring(Tr(StrId::PreviewCopiedOnly));
  } else {
    opts.status = std::wstring(Tr(StrId::PreviewClipboardBusy));
  }
  opts.savedPath = saved;
  opts.format = fmt;
  opts.qrPayload = qrPayload;
  opts.autoDismissMs = 10000;
  opts.showQuickStudioRow = true;
  if (!saved.empty()) {
    std::error_code ec;
    opts.fileSizeBytes = fs::file_size(saved, ec);
  }

  const std::optional<RECT> rectHint = lastCaptureRect_;
  CapturePreviewCallbacks cbs;
  cbs.onAnnotate = [this, rectHint](const Image& img) {
    OpenPinForImage(img, rectHint);
  };
  cbs.onBeautify = [this, rectHint](const Image& img) {
    OpenBeautifier(img, rectHint.value_or(RECT{}));
  };
  cbs.onPin = [this, rectHint](const Image& img) {
    OpenPinForImage(img, rectHint);
  };
  cbs.onOcr = [this, qr](const Image& img) {
    OpenOcrAiSheet(img, OcrAiTab::OcrText, std::nullopt,
                   qr.ok ? std::optional<QrDecodeResult>(qr) : std::nullopt);
  };
  cbs.onAiVision = [this, qr](const Image& img) {
    OpenOcrAiSheet(img, OcrAiTab::AiVision, std::nullopt,
                   qr.ok ? std::optional<QrDecodeResult>(qr) : std::nullopt);
  };
  cbs.onOpenHistory = [this]() { OpenHistory(); };
  cbs.onOpenQr = [this](const std::wstring& payload) { OpenSafeHttpUrl(payload); };

  ShowCapturePreviewV2(instance_, image, std::move(opts), std::move(cbs));
}

fs::path App::SaveAsAndRecord(const Image& image, CaptureMode mode, bool annotated) {
  if (image.empty()) return {};
  const ImageFormat defaultFmt = ParseImageFormat(config_.exportFormat);
  const fs::path initialDir = CaptureDirectory();

  FilenameContext fnCtx;
  fnCtx.mode = ModeSlug(mode);
  fnCtx.app = pendingCaptureApp_;
  fnCtx.title = pendingCaptureTitle_;
  fnCtx.width = image.width;
  fnCtx.height = image.height;
  fnCtx.format = defaultFmt;

  wchar_t file[32768]{};
  const std::wstring suggested = config_.filenameTemplate.empty()
      ? TimestampFileName(defaultFmt)
      : FormatCaptureFilename(config_.filenameTemplate, fnCtx);
  wcsncpy_s(file, suggested.c_str(), _TRUNCATE);

  OPENFILENAMEW dialog{sizeof(dialog)};
  dialog.hwndOwner = window_;
  dialog.lpstrFilter =
      L"PNG (*.png)\0*.png\0JPEG (*.jpg;*.jpeg)\0*.jpg;*.jpeg\0"
      L"BMP (*.bmp)\0*.bmp\0TIFF (*.tif;*.tiff)\0*.tif;*.tiff\0\0";
  dialog.nFilterIndex = defaultFmt == ImageFormat::Jpeg ? 2
      : (defaultFmt == ImageFormat::Bmp ? 3
      : (defaultFmt == ImageFormat::Tiff ? 4 : 1));
  dialog.lpstrFile = file;
  dialog.nMaxFile = _countof(file);
  dialog.lpstrInitialDir = initialDir.c_str();
  dialog.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
  dialog.lpstrDefExt = defaultFmt == ImageFormat::Jpeg ? L"jpg"
      : (defaultFmt == ImageFormat::Bmp ? L"bmp"
      : (defaultFmt == ImageFormat::Tiff ? L"tif" : L"png"));

  if (!GetSaveFileNameW(&dialog)) return {};

  ImageFormat chosenFmt = ImageFormat::Png;
  if (dialog.nFilterIndex == 2) chosenFmt = ImageFormat::Jpeg;
  else if (dialog.nFilterIndex == 3) chosenFmt = ImageFormat::Bmp;
  else if (dialog.nFilterIndex == 4) chosenFmt = ImageFormat::Tiff;
  else chosenFmt = ParseImageFormat(fs::path(file).extension().wstring());

  const fs::path target(file);
  if (!SaveImage(image, target, chosenFmt, config_.jpegQuality)) {
    Notify(TrDual(L"Save Failed", L"保存失败"),
           Tr(StrId::PreviewSaveFailed), NIIF_ERROR);
    return {};
  }

  const QrDecodeResult qr = DecodeQr(image);
  auto entry = RecordHistoryCapture(history_, config_, image, mode, target, chosenFmt,
                                    pendingCaptureApp_, pendingCaptureTitle_,
                                    annotated, false,
                                    qr.ok ? std::wstring_view(qr.text) : std::wstring_view{});
  if (entry && IsHistoryWindowOpen()) RefreshHistoryWindow();
  if (config_.playSound) MessageBeep(MB_OK);
  return target;
}

void App::StartTranslation(Image image, RECT screenRect, bool temporary) {
  ShowCapturePreview(instance_, image,
                     std::wstring(TrDual(L"Recognizing & translating…", L"正在识别并翻译…")));
  Config config = config_;
  HWND target = window_;
  std::wstring appName = pendingCaptureApp_;
  std::wstring winTitle = pendingCaptureTitle_;
  std::thread([image = std::move(image), screenRect, temporary,
               config = std::move(config), target,
               appName = std::move(appName), winTitle = std::move(winTitle)]() mutable {
    ScopedComMta com;
    auto* completion = new TranslationCompletion;
    completion->result = TranslateImage(image, config);
    completion->source = std::move(image);
    completion->screenRect = screenRect;
    completion->temporary = temporary;
    completion->appName = std::move(appName);
    completion->windowTitle = std::move(winTitle);
    if (!PostMessageW(target, kAiFinishedMessage, 0, reinterpret_cast<LPARAM>(completion))) {
      delete completion;
    }
  }).detach();
}

void App::StartScrolling(RECT screenRect, bool temporary) {
  capturing_ = true;
  scrollCancel_ = std::make_shared<std::atomic_bool>(false);
  const auto cancel = scrollCancel_;
  const Config config = config_;
  const HWND target = window_;
  const HINSTANCE inst = instance_;
  std::wstring appName = pendingCaptureApp_;
  std::wstring winTitle = pendingCaptureTitle_;

  Notify(TrDual(L"Scrolling Capture Active", L"滚动截屏进行中"),
         TrDual(L"Auto-scrolling & stitching. Press Esc to stop early.",
                L"正在自动滚动并拼接，按 Esc 可提前结束。"));

  std::thread([screenRect, temporary, cancel, config, target, inst,
               appName = std::move(appName), winTitle = std::move(winTitle)]() mutable {
    ScopedComMta com;
    ScrollCaptureOptions opts;
    opts.instance = inst;
    opts.owner = target;
    opts.showHud = true;
    opts.includeCursor = config.showCursor;
    opts.shouldCancel = [cancel] { return cancel->load(); };
    opts.progress = [target](int frame, int maximum, int, bool) {
      PostMessageW(target, kScrollProgressMessage,
                   static_cast<WPARAM>(frame), static_cast<LPARAM>(maximum));
    };

    auto* completion = new ScrollCompletion;
    completion->temporary = temporary;
    completion->appName = std::move(appName);
    completion->windowTitle = std::move(winTitle);
    completion->image = CaptureScrollingV2(screenRect, config, opts);
    completion->cancelled = cancel->load();
    if (!PostMessageW(target, kScrollFinishedMessage, 0,
                      reinterpret_cast<LPARAM>(completion))) {
      delete completion;
    }
  }).detach();
}

void App::StartRecording(RECT screenRect, RecordFormat format, int fps) {
  if (recorder_.IsRecording()) return;

  RecorderOptions opts;
  opts.screenRect = screenRect;
  opts.format = format;
  opts.fps = fps > 0 ? fps : config_.recordFps;
  opts.includeCursor = config_.recordIncludeCursor;
  opts.maxSeconds = config_.recordMaxSeconds;
  opts.outputPath = MakeRecordingPath(CaptureDirectory(), format);

  const HWND target = window_;
  std::wstring appName = pendingCaptureApp_;
  if (!recorder_.Start(instance_, window_, std::move(opts),
                       [target, appName = std::move(appName)](RecorderResult result) mutable {
                         auto* payload = new RecorderCompletion{std::move(result), std::move(appName)};
                         if (!PostMessageW(target, kRecorderFinishedMessage, 0,
                                           reinterpret_cast<LPARAM>(payload))) {
                           delete payload;
                         }
                       })) {
    Notify(TrDual(L"Recording Failed", L"录屏启动失败"),
           TrDual(L"Could not start region recorder.", L"无法启动区域录屏。"), NIIF_ERROR);
    return;
  }
  UpdateTrayVisuals();
}

void App::OpenBeautifier(const Image& image, const RECT& screenRect) {
  if (image.empty()) return;
  BeautifySettings settings = BeautifySettingsFromConfig(config_);
  BeautifierCallbacks cbs;
  cbs.onCopy = [this](const Image& rendered) {
    CopyImageToClipboard(window_, rendered);
    auto entry = RecordHistoryCapture(history_, config_, rendered, CaptureMode::Region,
                                      {}, ParseImageFormat(config_.exportFormat),
                                      pendingCaptureApp_, pendingCaptureTitle_,
                                      true, false);
    if (entry && IsHistoryWindowOpen()) RefreshHistoryWindow();
    if (config_.playSound) MessageBeep(MB_OK);
  };
  cbs.onSaveAs = [this](const Image& rendered) {
    SaveAsAndRecord(rendered, CaptureMode::Region, true);
  };
  cbs.onPin = [this, screenRect](const Image& rendered) {
    const std::optional<RECT> hint = IsUsefulRect(screenRect)
        ? std::optional<RECT>(screenRect) : std::nullopt;
    OpenPinForImage(rendered, hint);
  };
  cbs.onSaveDefault = [this](const BeautifySettings& updated) {
    ApplyBeautifySettingsToConfig(updated, config_);
    config_.Save();
  };
  ShowBeautifierWindow(instance_, window_, image, settings, std::move(cbs));
}

void App::OpenOcrAiSheet(const Image& image, OcrAiTab initialTab,
                         std::optional<OcrResult> precomputedOcr,
                         std::optional<QrDecodeResult> precomputedQr) {
  OcrAiSheetOptions opts;
  opts.initialTab = initialTab;
  opts.ocrLanguage = config_.ocrLanguage;
  opts.precomputedOcr = std::move(precomputedOcr);
  opts.precomputedQr = std::move(precomputedQr);
  opts.visionPresets = GetAiVisionPresets();
  if (!config_.aiVisionPromptCustom.empty()) {
    AiVisionPreset custom;
    custom.id = L"custom";
    custom.nameEn = L"Custom Prompt";
    custom.nameZh = L"自定义提示";
    custom.promptEn = config_.aiVisionPromptCustom;
    custom.promptZh = config_.aiVisionPromptCustom;
    opts.visionPresets.push_back(std::move(custom));
  }
  opts.saveDirectory = CaptureDirectory();

  const Config configSnapshot = config_;
  OcrAiSheetCallbacks cbs;
  cbs.onRunAiPrompt = [configSnapshot](const Image& img, std::wstring_view prompt,
                                       std::wstring_view ocrContext) {
    return RunAiVisionPrompt(img, prompt, configSnapshot, ocrContext);
  };
  cbs.onPinText = [this](std::wstring_view text, std::wstring_view title) {
    PinManager::PinTextCard(instance_, text, title, std::nullopt, CaptureDirectory());
  };
  cbs.onPinImage = [this](const Image& img, std::wstring_view) {
    OpenPinForImage(img, std::nullopt);
  };
  cbs.onOpenUrl = [this](std::wstring_view url) {
    OpenSafeHttpUrl(url);
  };

  OcrAiSheet::Show(instance_, window_, image, std::move(opts), std::move(cbs));
}

void App::OpenQrGenerator(std::wstring initialText) {
  if (initialText.empty()) {
    if (auto clip = ReadClipboardText(window_); clip && !clip->empty() && clip->size() <= 1024) {
      initialText = *clip;
    }
  }
  OcrAiSheetCallbacks cbs;
  cbs.onPinText = [this](std::wstring_view text, std::wstring_view title) {
    PinManager::PinTextCard(instance_, text, title, std::nullopt, CaptureDirectory());
  };
  cbs.onPinImage = [this](const Image& img, std::wstring_view) {
    OpenPinForImage(img, std::nullopt);
  };
  cbs.onOpenUrl = [this](std::wstring_view url) {
    OpenSafeHttpUrl(url);
  };
  OcrAiSheet::ShowQrGenerator(instance_, window_, std::move(initialText),
                              CaptureDirectory(), std::move(cbs));
}

void App::OpenHistory() {
  HistoryWindowCallbacks cbs;
  cbs.onCopyImage = [this](const HistoryEntry& entry) {
    if (entry.isVideo) {
      if (!entry.imagePath.empty()) CopyTextToClipboard(window_, entry.imagePath.wstring());
      return;
    }
    const Image img = LoadHistoryEntryImage(entry);
    if (!img.empty()) CopyImageToClipboard(window_, img);
  };
  cbs.onReEdit = [this](const HistoryEntry& entry) {
    const Image img = LoadHistoryEntryImage(entry);
    if (!img.empty()) OpenPinForImage(img, std::nullopt);
  };
  cbs.onBeautify = [this](const HistoryEntry& entry) {
    const Image img = LoadHistoryEntryImage(entry);
    if (!img.empty()) OpenBeautifier(img, RECT{});
  };
  cbs.onRePin = [this](const HistoryEntry& entry) {
    const Image img = LoadHistoryEntryImage(entry);
    if (!img.empty()) OpenPinForImage(img, std::nullopt);
  };
  cbs.onRunOcr = [this](const HistoryEntry& entry) {
    const Image img = LoadHistoryEntryImage(entry);
    if (!img.empty()) OpenOcrAiSheet(img, OcrAiTab::OcrText);
  };
  cbs.onRunAi = [this](const HistoryEntry& entry) {
    const Image img = LoadHistoryEntryImage(entry);
    if (!img.empty()) OpenOcrAiSheet(img, OcrAiTab::AiVision);
  };
  cbs.onCopyAs = [this](const HistoryEntry& entry, HistoryCopyAsFormat fmt) {
    const std::wstring text = FormatHistoryCopyAs(entry, fmt);
    if (!text.empty()) CopyTextToClipboard(window_, text);
  };
  cbs.onRevealInExplorer = [this](const HistoryEntry& entry) {
    if (!entry.imagePath.empty()) {
      const std::wstring args = L"/select," + QuoteArg(entry.imagePath.wstring());
      ShellExecuteW(window_, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
    }
  };
  cbs.onOpenFolder = [this]() {
    ShellExecuteW(window_, L"open", CaptureDirectory().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
  };

  ShowHistoryWindow(instance_, window_, &history_, std::move(cbs), CaptureDirectory());
}

void App::OpenPinForImage(const Image& image, std::optional<RECT> preferredRect) {
  if (image.empty()) return;
  RECT rect{};
  if (preferredRect && IsUsefulRect(*preferredRect) &&
      RectWidth(*preferredRect) == image.width && RectHeight(*preferredRect) == image.height) {
    rect = *preferredRect;
  } else {
    POINT cursor{};
    GetCursorPos(&cursor);
    HMONITOR hmon = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(hmon, &mi);
    const int w = std::min(image.width, std::max(120, RectWidth(mi.rcWork) - 48));
    const int h = std::min(image.height, std::max(120, RectHeight(mi.rcWork) - 48));
    const int x = mi.rcWork.left + (RectWidth(mi.rcWork) - w) / 2;
    const int y = mi.rcWork.top + (RectHeight(mi.rcWork) - h) / 2;
    rect = RECT{x, y, x + w, y + h};
  }
  PinManager::PinImage(instance_, image, rect, CaptureDirectory());
}

void App::PinClipboardNow() {
  if (!PinManager::PinClipboard(instance_, window_, std::nullopt, CaptureDirectory())) {
    Notify(Tr(StrId::PinClipboard),
           TrDual(L"Clipboard has no image, text, or hex color to pin.",
                  L"剪贴板中没有可贴屏的图片、文本或颜色值。"),
           NIIF_INFO);
  }
}

void App::ToggleGhostPinsNow() {
  if (PinManager::GhostCount() > 0) {
    PinManager::UnGhostAll();
  } else {
    PinManager::ToggleGhostAll();
  }
  ghostPinCount_.store(PinManager::GhostCount());
  UpdateTrayVisuals();
}

void App::OpenSafeHttpUrl(std::wstring_view url) {
  if (!IsSafeHttpUrl(url)) return;
  const std::wstring safe(url);
  ShellExecuteW(window_, L"open", safe.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void App::SyncApiStateCache() {
  std::scoped_lock lock(apiStateMutex_);
  apiOcrLanguage_ = config_.ocrLanguage;
  apiThemeId_ = CurrentTheme().id;
  apiLanguageCode_ = FormatLangCode(CurrentLanguage());
}

void App::RestartLocalApi() {
  api_.Stop();
  if (!config_.localApiEnabled || !window_) return;

  const HWND target = window_;
  LocalApiHandlers handlers;

  // CRITICAL Thread-Safety: All UI-touching actions marshal asynchronously via PostMessageW
  // (never blocking SendMessageW) so api_.Stop() can never deadlock during shutdown.
  handlers.capture = [target](const LocalApiCaptureParams& params) -> bool {
    const WPARAM packed = static_cast<WPARAM>(params.mode) |
                          (params.temporary ? 0x100 : 0) |
                          (params.editStage ? 0x200 : 0);
    return PostMessageW(target, kApiCaptureMessage, packed,
                        static_cast<LPARAM>(std::clamp(params.delaySeconds, 0, 30))) != FALSE;
  };

  handlers.repeatCapture = [this, target]() -> bool {
    if (!hasLastRect_.load()) return false;
    return PostMessageW(target, kApiRepeatCaptureMsg, 0, 0) != FALSE;
  };

  handlers.pinClipboard = [target]() -> bool {
    const UINT pngFmt = RegisterClipboardFormatW(L"PNG");
    const bool hasContent = IsClipboardFormatAvailable(pngFmt) ||
                            IsClipboardFormatAvailable(CF_DIBV5) ||
                            IsClipboardFormatAvailable(CF_DIB) ||
                            IsClipboardFormatAvailable(CF_UNICODETEXT);
    if (!hasContent) return false;
    return PostMessageW(target, kApiPinClipboardMsg, 0, 0) != FALSE;
  };

  handlers.pinsAction = [target](std::wstring_view action) -> bool {
    const std::wstring lower = ToLowerWide(action);
    ApiPinsAction cmd{};
    if (lower == L"toggle") cmd = ApiPinsToggle;
    else if (lower == L"arrange") cmd = ApiPinsArrange;
    else if (lower == L"unghost") cmd = ApiPinsUnghost;
    else if (lower == L"close") cmd = ApiPinsClose;
    else if (lower == L"tile") cmd = ApiPinsTile;
    else if (lower == L"cascade") cmd = ApiPinsCascade;
    else return false;
    return PostMessageW(target, kApiPinsActionMsg, static_cast<WPARAM>(cmd), 0) != FALSE;
  };

  handlers.getHistoryJson = [this](const LocalApiHistoryQuery& q) -> std::string {
    HistoryFilter filter;
    filter.searchQuery = q.query;
    filter.maxResults = static_cast<size_t>(std::clamp(q.limit, 1, 500));
    if (!q.mode.empty()) {
      const std::wstring lowerMode = ToLowerWide(q.mode);
      if (lowerMode == L"favorites" || lowerMode == L"favorite") {
        filter.favoritesOnly = true;
      } else if (lowerMode == L"annotated") {
        filter.annotatedOnly = true;
      } else if (lowerMode == L"translated") {
        filter.translatedOnly = true;
      } else if (lowerMode == L"videos" || lowerMode == L"recordings") {
        filter.videosOnly = true;
      } else if (auto parsedMode = ModeFromTextStrict(lowerMode)) {
        filter.mode = *parsedMode;
      }
    }
    std::string json = ExportHistoryJson(history_, filter);
    if (!json.empty() && json.front() == '{') {
      json.insert(1, "\"ok\":true,");
    }
    return json;
  };

  handlers.runOcrJson = [this, target](std::wstring_view source) -> std::string {
    const std::wstring srcLower = ToLowerWide(source);
    if (srcLower.empty() || srcLower == L"region") {
      const WPARAM packed = static_cast<WPARAM>(CaptureMode::Ocr) | 0x100;
      const bool posted = PostMessageW(target, kApiCaptureMessage, packed, 0) != FALSE;
      return posted ? "{\"ok\":true,\"status\":\"ocr_started\",\"source\":\"region\"}"
                    : "{\"ok\":false,\"error\":\"ocr_dispatch_failed\"}";
    }

    std::wstring ocrLang;
    {
      std::scoped_lock lock(apiStateMutex_);
      ocrLang = apiOcrLanguage_;
    }

    ScopedComMta com;
    if (srcLower == L"clipboard") {
      auto img = ReadClipboardImage(nullptr);
      if (!img || img->empty()) {
        return "{\"ok\":false,\"source\":\"clipboard\",\"error\":\"no_clipboard_image\"}";
      }
      const OcrResult ocr = RunOcr(*img, ocrLang);
      return SerializeOcrJson(ocr, "clipboard");
    }

    if (srcLower == L"last" || srcLower == L"latest") {
      HistoryFilter filter;
      filter.maxResults = 25;
      const auto recent = history_.Query(filter);
      for (const auto& entry : recent) {
        if (entry.isVideo) continue;
        const Image img = LoadHistoryEntryImage(entry);
        if (img.empty()) continue;
        const OcrResult ocr = RunOcr(img, ocrLang);
        if (ocr.ok && !ocr.text.empty()) {
          history_.UpdateOcrText(entry.id, ocr.text);
        }
        return SerializeOcrJson(ocr, "last");
      }
      return "{\"ok\":false,\"source\":\"last\",\"error\":\"no_history_image\"}";
    }

    return "{\"ok\":false,\"error\":\"invalid_source\"}";
  };

  handlers.getStatusExtra = [this]() -> std::string {
    const HistoryStats stats = history_.Stats();
    std::wstring themeId;
    std::wstring langCode;
    {
      std::scoped_lock lock(apiStateMutex_);
      themeId = apiThemeId_;
      langCode = apiLanguageCode_;
    }
    std::ostringstream os;
    os << "{\"history_count\":" << stats.totalItems
       << ",\"history_favorites\":" << stats.favoriteCount
       << ",\"recording\":" << (recorder_.IsRecording() ? "true" : "false")
       << ",\"has_last_rect\":" << (hasLastRect_.load() ? "true" : "false")
       << ",\"ghost_pins\":" << ghostPinCount_.load()
       << ",\"theme\":\"" << JsonEscape(themeId)
       << "\",\"language\":\"" << JsonEscape(langCode) << "\"}";
    return os.str();
  };

  api_.Start(window_, config_.apiPort, config_.apiToken, std::move(handlers));
}

fs::path App::CaptureDirectory() const {
  return ResolveCaptureDirectory(config_.captureDirectory);
}

void App::RefreshGlobalShortcuts() {
  const std::array<std::wstring, 12> values = {
      config_.hotkeyRegion,
      config_.hotkeyCopy,
      config_.hotkeyScroll,
      config_.hotkeyWindow,
      config_.hotkeyPin,
      config_.hotkeyRepeatLast,
      config_.hotkeyOcr,
      config_.hotkeyRecord,
      config_.hotkeyPinClipboard,
      config_.hotkeyToggleGhostPins,
      config_.hotkeyHistoryGallery,
      config_.hotkeyColorPicker
  };

  for (size_t i = 0; i < values.size(); ++i) {
    // Cleanly skip blank/unassigned slots (especially optional slots 7-12) without
    // falling back to VK_SNAPSHOT.
    if (values[i].empty()) {
      shortcuts_[i].reset();
    } else {
      shortcuts_[i] = ParseShortcut(values[i]);
    }
  }

  if (fallbackHotkeys_ && window_) {
    for (int id = HotkeyRegion; id <= HotkeyColorPicker; ++id) {
      UnregisterHotKey(window_, id);
    }
    for (int id = HotkeyRegion; id <= HotkeyColorPicker; ++id) {
      const auto& sc = shortcuts_[static_cast<size_t>(id - HotkeyRegion)];
      if (sc && sc->valid()) {
        RegisterHotKey(window_, id, sc->modifiers | MOD_NOREPEAT, sc->virtualKey);
      }
    }
  }
}

void App::HandleHotkey(int id, HWND activationSource) {
  switch (id) {
    case HotkeyRegion:
      RequestCapture({CaptureMode::Region, false, activationSource});
      break;
    case HotkeyCopy:
      RequestCapture({CaptureMode::Region, true, activationSource});
      break;
    case HotkeyScroll:
      RequestCapture({CaptureMode::Scroll, false, activationSource});
      break;
    case HotkeyWindow:
      RequestCapture({CaptureMode::Window, false, activationSource});
      break;
    case HotkeyPin:
      RequestCapture({CaptureMode::Pin, true, activationSource});
      break;
    case HotkeyRepeatLast:
      RepeatLastCapture(activationSource);
      break;
    case HotkeyOcr:
      RequestCapture({CaptureMode::Ocr, true, activationSource});
      break;
    case HotkeyRecord:
      if (recorder_.IsRecording()) recorder_.Stop();
      else RequestCapture({CaptureMode::Record, false, activationSource});
      break;
    case HotkeyPinClipboard:
      PinClipboardNow();
      break;
    case HotkeyToggleGhostPins:
      ToggleGhostPinsNow();
      break;
    case HotkeyHistoryGallery:
      OpenHistory();
      break;
    case HotkeyColorPicker:
      StartColorPicker(activationSource);
      break;
    default:
      break;
  }
}

void App::OpenSettings() {
  ShowSettingsWindow(instance_, window_, &config_, [this] {
    SetLanguage(ParseLangCode(config_.language));
    SetCurrentTheme(config_.EffectiveThemeId());
    config_.ApplyAutorun(config_.launchAtLogin);
    PinManager::SetDefaults(config_.pinShowHoverBar, config_.pinDefaultShadow, config_.ocrLanguage);
    if (config_.pinGroups != syncedPinGroups_) {
      syncedPinGroups_ = config_.pinGroups;
      PinManager::ConfigureGroups(config_.pinGroups, {});
    }
    history_.Prune(config_.historyMaxItems, config_.historyRetentionDays);
    RefreshGlobalShortcuts();
    SyncApiStateCache();
    RestartLocalApi();
    RefreshAllThemes();
    if (IsHistoryWindowOpen()) RefreshHistoryWindow();
  });
}

void App::HandleExternalUrl(std::wstring_view url) {
  std::wstring_view body;
  if (StartsWithInsensitive(url, L"jjj://")) {
    body = url.substr(6);
  } else if (StartsWithInsensitive(url, L"feathershot://")) {
    body = url.substr(14);
  } else {
    return;
  }

  const size_t qPos = body.find(L'?');
  const std::wstring_view pathPart = qPos == std::wstring_view::npos ? body : body.substr(0, qPos);
  const size_t slashPos = pathPart.find(L'/');
  const std::wstring action = ToLowerWide(
      slashPos == std::wstring_view::npos ? pathPart : pathPart.substr(0, slashPos));
  const std::wstring subPath = slashPos == std::wstring_view::npos
      ? L"" : UrlDecode(pathPart.substr(slashPos + 1));

  if (action == L"ping") {
    if (!tray_.hWnd) AddTrayIcon();
    else UpdateTrayVisuals();
    const std::wstring key = config_.hotkeyRegion.empty() ? L"PrtSc" : config_.hotkeyRegion;
    Notify(BrandName(),
           IsChinese() ? (L"已在系统托盘运行 · 按 " + key + L" 开始截图（右键托盘图标打开菜单）")
                       : (L"Already running in system tray · Press " + key + L" to capture"));
    return;
  }
  if (action == L"settings") {
    OpenSettings();
    return;
  }
  if (action == L"history") {
    OpenHistory();
    return;
  }
  if (action == L"repeat" || action == L"repeat-last" || action == L"repeat_last") {
    RepeatLastCapture();
    return;
  }
  if (action == L"pin-clipboard" || action == L"pin_clipboard") {
    PinClipboardNow();
    return;
  }
  if (action == L"color-picker" || action == L"color_picker") {
    StartColorPicker();
    return;
  }
  if (action == L"qr") {
    OpenQrGenerator(QueryValue(url, L"text").value_or(subPath));
    return;
  }
  if (action == L"lang" || action == L"language") {
    const std::wstring val = QueryValue(url, L"value")
        .value_or(QueryValue(url, L"code").value_or(subPath));
    if (!val.empty()) ApplyLanguage(ParseLangCode(val), true);
    return;
  }
  if (action == L"theme") {
    const std::wstring val = QueryValue(url, L"id")
        .value_or(QueryValue(url, L"value").value_or(subPath));
    if (!val.empty()) ApplyTheme(val, true);
    return;
  }
  if (action == L"ocr") {
    if (auto src = QueryValue(url, L"source"); src && ToLowerWide(*src) == L"clipboard") {
      if (auto img = ReadClipboardImage(window_); img && !img->empty()) {
        OpenOcrAiSheet(*img, OcrAiTab::OcrText);
      } else {
        Notify(Tr(StrId::ActionOcr),
               TrDual(L"No image in clipboard for OCR.", L"剪贴板中没有可用于取字的图片。"),
               NIIF_INFO);
      }
      return;
    }
    CaptureRequest req;
    req.mode = CaptureMode::Ocr;
    req.temporary = true;
    req.delaySeconds = ParseClampedInt(QueryValue(url, L"delay").value_or(L"0"), 0, 30).value_or(0);
    RequestCapture(req);
    return;
  }
  if (action == L"capture") {
    const std::wstring modeStr = QueryValue(url, L"mode")
        .value_or(subPath.empty() ? L"region" : subPath);
    const CaptureMode mode = ModeFromText(modeStr);
    const bool temporary = ParseBoolParam(
        QueryValue(url, L"temporary").value_or(QueryValue(url, L"copy-only").value_or(L"0")));
    const bool editStage = ParseBoolParam(QueryValue(url, L"edit").value_or(L"0"));
    const int delaySec = ParseClampedInt(QueryValue(url, L"delay").value_or(L"0"), 0, 30).value_or(0);

    CaptureRequest req;
    req.mode = mode;
    req.temporary = temporary;
    req.editStage = editStage;
    req.delaySeconds = delaySec;
    if (mode == CaptureMode::Freehand) req.shape = CaptureShape::Freehand;
    else if (mode == CaptureMode::Ellipse) req.shape = CaptureShape::Ellipse;
    RequestCapture(req);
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
    if (key->vkCode == VK_ESCAPE &&
        (current_->capturing_ || current_->recorder_.IsRecording())) {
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

      for (int id = HotkeyRegion; id <= HotkeyColorPicker; ++id) {
        const auto& sc = current_->shortcuts_[static_cast<size_t>(id - HotkeyRegion)];
        if (!sc || !ShortcutMatches(*sc, key->vkCode, modifiers)) continue;
        if (current_->heldCaptureKey_ == key->vkCode) return 1;
        current_->heldCaptureKey_ = key->vkCode;
        PostMessageW(current_->window_, kAppHotkeyMessage,
                     static_cast<WPARAM>(id), reinterpret_cast<LPARAM>(foreground));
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
  if (taskbarCreated_ != 0 && message == taskbarCreated_) {
    AddTrayIcon();
    return 0;
  }

  switch (message) {
    case kTrayCallback:
      if (LOWORD(lParam) == WM_LBUTTONUP) {
        if (recorder_.IsRecording()) recorder_.Stop();
        else RequestCapture({CaptureMode::Region, false});
      } else if (LOWORD(lParam) == WM_RBUTTONUP || LOWORD(lParam) == WM_CONTEXTMENU) {
        POINT point{};
        GetCursorPos(&point);
        ShowTrayMenu(point);
      }
      return 0;

    case kStartCaptureMessage:
      RequestCapture({static_cast<CaptureMode>(wParam & 0xff), (wParam & 0x100) != 0,
                      reinterpret_cast<HWND>(lParam)});
      return 0;

    case kAppHotkeyMessage:
      HandleHotkey(static_cast<int>(wParam), reinterpret_cast<HWND>(lParam));
      return 0;

    case kShowSettingsMessage:
      OpenSettings();
      return 0;

    case kCancelCaptureMessage:
      if (CaptureOverlay::CancelActive()) return 0;
      if (scrollCancel_) {
        scrollCancel_->store(true);
        return 0;
      }
      if (recorder_.IsRecording()) {
        recorder_.Stop();
      }
      return 0;

    case kScrollProgressMessage: {
      tray_.uFlags = NIF_TIP | NIF_SHOWTIP;
      const std::wstring tip = std::wstring(BrandCompactName()) +
          std::wstring(TrDual(L" · Stitching frame ", L" · 正在拼接第 ")) +
          std::to_wstring(wParam) + L" / " + std::to_wstring(lParam) +
          std::wstring(TrDual(L" · Esc to stop", L" 帧 · Esc 停止"));
      wcsncpy_s(tray_.szTip, tip.c_str(), _TRUNCATE);
      Shell_NotifyIconW(NIM_MODIFY, &tray_);
      return 0;
    }

    case kScrollFinishedMessage: {
      std::unique_ptr<ScrollCompletion> completion(reinterpret_cast<ScrollCompletion*>(lParam));
      capturing_ = false;
      scrollCancel_.reset();
      UpdateTrayVisuals();
      if (completion && !completion->image.empty()) {
        pendingCaptureApp_ = completion->appName;
        pendingCaptureTitle_ = completion->windowTitle;
        CommitImage(completion->image, completion->temporary, false, CaptureMode::Scroll,
                    false, true);
      } else if (completion && completion->cancelled) {
        Notify(TrDual(L"Scroll Capture Cancelled", L"滚动截屏已取消"),
               TrDual(L"No stitched frame was produced.", L"尚未产生可拼接的新画面。"));
      } else {
        Notify(TrDual(L"Scroll Capture Failed", L"滚动截图失败"),
               TrDual(L"Could not match consecutive frames; try reducing wheel step or increasing delay.",
                      L"未能匹配连续画面；可减小滚轮步长或增加每帧等待时间。"),
               NIIF_WARNING);
      }
      return 0;
    }

    case kRecorderFinishedMessage: {
      std::unique_ptr<RecorderCompletion> completion(
          reinterpret_cast<RecorderCompletion*>(lParam));
      UpdateTrayVisuals();
      if (!completion) return 0;
      const auto& res = completion->result;
      if (!res.ok) {
        if (!res.cancelled) {
          Notify(TrDual(L"Recording Failed", L"录屏失败"),
                 res.error.empty() ? TrDual(L"Recording failed.", L"录制编码失败。")
                                   : std::wstring_view(res.error),
                 NIIF_ERROR);
        }
        return 0;
      }

      CopyTextToClipboard(window_, res.outputPath.wstring());
      auto entry = RecordHistoryRecording(history_, config_, res.outputPath,
                                          res.previewFrame, res.format, completion->appName);
      if (entry && IsHistoryWindowOpen()) RefreshHistoryWindow();
      if (config_.playSound) MessageBeep(MB_OK);

      const std::wstring fmtLabel = res.format == RecordFormat::Mp4 ? L"MP4" : L"GIF";
      const std::wstring status = fmtLabel +
          std::wstring(TrDual(L" Saved · Path Copied", L" 已保存 · 路径已复制"));
      if (!res.previewFrame.empty()) {
        CapturePreviewOptions opts;
        opts.status = status;
        opts.savedPath = res.outputPath;
        opts.fileSizeBytes = res.fileSizeBytes;
        opts.autoDismissMs = 10000;
        opts.showQuickStudioRow = false;
        CapturePreviewCallbacks cbs;
        cbs.onOpenHistory = [this]() { OpenHistory(); };
        ShowCapturePreviewV2(instance_, res.previewFrame, std::move(opts), std::move(cbs));
      } else {
        Notify(status, res.outputPath.filename().wstring());
      }
      return 0;
    }

    case kApiCaptureMessage: {
      CaptureRequest req;
      req.mode = static_cast<CaptureMode>(wParam & 0xff);
      req.temporary = (wParam & 0x100) != 0;
      req.editStage = (wParam & 0x200) != 0;
      req.delaySeconds = std::clamp(static_cast<int>(lParam), 0, 30);
      if (req.mode == CaptureMode::Freehand) req.shape = CaptureShape::Freehand;
      else if (req.mode == CaptureMode::Ellipse) req.shape = CaptureShape::Ellipse;
      RequestCapture(req);
      return 0;
    }

    case kApiRepeatCaptureMsg:
      RepeatLastCapture();
      return 0;

    case kApiPinClipboardMsg:
      PinClipboardNow();
      return 0;

    case kApiPinsActionMsg:
      switch (wParam) {
        case ApiPinsToggle:  PinManager::ToggleAll(); break;
        case ApiPinsArrange: PinManager::ArrangeAll(); break;
        case ApiPinsUnghost:
          PinManager::UnGhostAll();
          ghostPinCount_.store(PinManager::GhostCount());
          UpdateTrayVisuals();
          break;
        case ApiPinsClose:
          PinManager::CloseAll();
          ghostPinCount_.store(0);
          UpdateTrayVisuals();
          break;
        case ApiPinsTile:    PinManager::TileAll(); break;
        case ApiPinsCascade: PinManager::CascadeAll(); break;
        default: break;
      }
      return 0;

    case kTrayCommandMessage:
    case kGlassMenuCommandMessage:
      HandleTrayCommand(static_cast<UINT>(wParam));
      return 0;

    case kAiFinishedMessage: {
      std::unique_ptr<TranslationCompletion> completion(
          reinterpret_cast<TranslationCompletion*>(lParam));
      if (!completion) return 0;
      if (completion->result.ok) {
        DismissCapturePreview();
        Image translated = !completion->result.blocks.empty()
            ? RenderTranslationOverlay(completion->source, completion->result.blocks)
            : RenderVisionTranslationOverlay(completion->source, completion->result.text);
        CopyImageToClipboard(window_, translated);
        const ImageFormat fmt = ParseImageFormat(config_.exportFormat);
        fs::path saved;
        if (!completion->temporary) {
          FilenameContext fnCtx;
          fnCtx.mode = L"translate";
          fnCtx.app = completion->appName;
          fnCtx.title = completion->windowTitle;
          fnCtx.width = translated.width;
          fnCtx.height = translated.height;
          fnCtx.format = fmt;
          saved = SaveDefault(translated, CaptureDirectory(), fmt, config_.jpegQuality,
                              config_.filenameTemplate, &fnCtx);
        }
        auto entry = RecordHistoryCapture(history_, config_, translated, CaptureMode::Translate,
                                          saved, fmt, completion->appName, completion->windowTitle,
                                          false, true);
        if (entry && !completion->result.recognizedText.empty()) {
          history_.UpdateOcrText(entry->id, completion->result.recognizedText);
        }
        if (entry && IsHistoryWindowOpen()) RefreshHistoryWindow();
        if (config_.playSound) MessageBeep(MB_OK);

        PinTranslation pinInfo;
        pinInfo.originalImage = std::move(completion->source);
        pinInfo.sourceText = std::move(completion->result.recognizedText);
        pinInfo.translatedText = std::move(completion->result.text);
        PinManager::PinImage(instance_, std::move(translated), completion->screenRect,
                             CaptureDirectory(), std::move(pinInfo));
      } else {
        ShowCapturePreview(instance_, completion->source,
                           std::wstring(TrDual(L"Translation failed · Original preserved",
                                               L"翻译失败 · 未修改原图")));
        const std::wstring title = FormatWindowTitle(TrDual(L"Translation Failed", L"翻译失败"));
        MessageBoxW(window_, completion->result.error.c_str(), title.c_str(), MB_OK | MB_ICONERROR);
      }
      return 0;
    }

    case WM_SETTINGCHANGE: {
      const auto* section = reinterpret_cast<const wchar_t*>(lParam);
      if (config_.themeFollowSystem &&
          (!section || _wcsicmp(section, L"ImmersiveColorSet") == 0)) {
        const std::wstring nextId = config_.EffectiveThemeId();
        if (CurrentTheme().id != nextId) {
          SetCurrentTheme(nextId);
          SyncApiStateCache();
          RefreshAllThemes();
        }
      }
      return 0;
    }

    case WM_HOTKEY:
      HandleHotkey(static_cast<int>(wParam), GetForegroundWindow());
      return 0;

    case WM_COPYDATA: {
      auto* data = reinterpret_cast<COPYDATASTRUCT*>(lParam);
      if (data && data->lpData && data->cbData >= sizeof(wchar_t)) {
        const size_t wcharCount = data->cbData / sizeof(wchar_t);
        const auto* raw = static_cast<const wchar_t*>(data->lpData);
        const size_t len = wcsnlen(raw, wcharCount);
        if (len > 0) HandleExternalUrl(std::wstring_view(raw, len));
      }
      return TRUE;
    }

    case WM_DESTROY:
      PostQuitMessage(0);
      return 0;
  }
  return DefWindowProcW(window_, message, wParam, lParam);
}

}  // namespace feather
