#include "pin_window.h"
#include "config.h"
#include "glass_ui.h"
#include "i18n.h"
#include "image_edit.h"
#include "ocr_ai_sheet.h"
#include "theme.h"

#include <array>
#include <dwmapi.h>

namespace feather {
namespace {

constexpr wchar_t kPinClass[] = L"FeatherShot.PinWindow";
constexpr DWORD kDwmwaUseImmersiveDarkMode = 20;

constexpr UINT_PTR kTimerHoverDelay = 101;
constexpr UINT_PTR kTimerHudFade = 102;
constexpr UINT kMsgPinOcrDone = WM_APP + 140;

constexpr int kCollapsedLogicalSize = 64;

enum PinCommand : UINT {
  CmdCopyImage = 1,
  CmdSaveAs = 2,
  CmdClose = 4,
  CmdToggleOriginal = 5,
  CmdCopyTranslatedText = 6,
  CmdCopySourceText = 7,
  CmdCopyCardText = 8,
  CmdCopyHex = 9,
  CmdCopyRgb = 10,
  CmdCopyHsl = 11,
  CmdOpenQrUrl = 12,

  CmdCopyBase64 = 20,
  CmdCopyPath = 21,
  CmdCopyWsl = 22,
  CmdCopyMarkdown = 23,

  CmdToolSelect = 30,
  CmdToolPen = 31,
  CmdToolHighlighter = 32,
  CmdToolArrow = 33,
  CmdToolLine = 34,
  CmdToolRect = 35,
  CmdToolEllipse = 36,
  CmdToolStep = 37,
  CmdToolMosaic = 38,
  CmdToolBlur = 39,
  CmdToolEraser = 40,
  CmdUndo = 41,
  CmdRedo = 42,
  CmdFinishEdit = 43,
  CmdAutoRedactPii = 44,

  CmdRotateCw = 50,
  CmdFlipH = 51,
  CmdFlipV = 52,
  CmdResetZoom = 53,

  CmdBeautify = 60,
  CmdToggleOcr = 61,
  CmdOpenOcrAiSheet = 62,
  CmdToggleGhost = 63,
  CmdToggleCollapse = 64,
  CmdToggleBorder = 65,
  CmdToggleShadow = 66,

  CmdOpacity100 = 70,
  CmdOpacity80 = 71,
  CmdOpacity60 = 72,
  CmdOpacity40 = 73,

  CmdNewGroup = 100,
  CmdRenameGroup = 101,
  CmdDeleteGroup = 102,
  CmdUngroup = 103,
  CmdToggleGroup = 104,
  CmdTileGroup = 105,
  CmdCascadeGroup = 106,
  CmdCloseGroup = 107,
  CmdTileAll = 108,
  CmdCascadeAll = 109,
  CmdGroupBase = 1000
};

constexpr std::array<COLORREF, 8> kGroupColors = {
  RGB(69, 199, 255), RGB(255, 174, 66), RGB(193, 117, 255), RGB(75, 225, 158),
  RGB(255, 105, 140), RGB(96, 165, 250), RGB(250, 204, 21), RGB(45, 212, 191)
};

struct PinGroupDefinition {
  int id{};
  std::wstring name;
};

struct PinOcrPayload {
  OcrResult ocr;
  QrDecodeResult qr;
};

std::vector<PinGroupDefinition> g_groups;
int g_nextGroupId{1};
PinCallbacks g_callbacks;
std::function<void(std::wstring)> g_legacyGroupsChanged;
bool g_defaultShowHoverBar{true};
bool g_defaultShowShadow{true};
std::wstring g_defaultOcrLanguage;

PinGroupDefinition* FindGroup(int id) {
  const auto found = std::find_if(g_groups.begin(), g_groups.end(),
      [id](const PinGroupDefinition& group) { return group.id == id; });
  return found == g_groups.end() ? nullptr : &*found;
}

std::wstring SerializeGroups() {
  std::wstring result;
  for (const auto& group : g_groups) {
    if (!result.empty()) result.push_back(L'|');
    for (wchar_t value : group.name) {
      if (value == L'|' || value == L'\\') result.push_back(L'\\');
      result.push_back(value);
    }
  }
  return result;
}

std::vector<std::wstring> DeserializeGroups(std::wstring_view serialized) {
  std::vector<std::wstring> result;
  std::wstring current;
  bool escaped = false;
  for (wchar_t value : serialized) {
    if (escaped) { current.push_back(value); escaped = false; }
    else if (value == L'\\') escaped = true;
    else if (value == L'|') {
      if (!current.empty()) result.push_back(std::move(current));
      current.clear();
    } else current.push_back(value);
  }
  if (escaped) current.push_back(L'\\');
  if (!current.empty()) result.push_back(std::move(current));
  return result;
}

void PersistGroups() {
  const std::wstring serialized = SerializeGroups();
  Config::SavePinGroupsAtomic(serialized);
  if (g_callbacks.onGroupsChanged) g_callbacks.onGroupsChanged(serialized);
  if (g_legacyGroupsChanged) g_legacyGroupsChanged(serialized);
}

// ---------------------------------------------------------------------------
// Group Name Modal Dialog (fixed to use theme.isLight & bilingual i18n)
// ---------------------------------------------------------------------------

struct GroupDialogState {
  bool accepted{};
  std::wstring value;
  std::wstring initial;
};

INT_PTR CALLBACK GroupDialogProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
  auto* state = reinterpret_cast<GroupDialogState*>(GetWindowLongPtrW(window, DWLP_USER));
  switch (message) {
    case WM_INITDIALOG: {
      state = reinterpret_cast<GroupDialogState*>(lParam);
      SetWindowLongPtrW(window, DWLP_USER, reinterpret_cast<LONG_PTR>(state));
      HWND edit = GetDlgItem(window, 10);
      SetWindowTextW(edit, state->initial.c_str());
      SendMessageW(edit, EM_SETLIMITTEXT, 40, 0);
      SetFocus(edit);
      SendMessageW(edit, EM_SETSEL, 0, -1);
      const BOOL dark = !CurrentTheme().isLight;
      DwmSetWindowAttribute(window, kDwmwaUseImmersiveDarkMode, &dark, sizeof(dark));
      return FALSE;
    }
    case WM_COMMAND:
      if (state && LOWORD(wParam) == IDOK) {
        wchar_t value[64]{};
        GetWindowTextW(GetDlgItem(window, 10), value, _countof(value));
        std::wstring name(value);
        const auto first = name.find_first_not_of(L" \t\r\n");
        const auto last = name.find_last_not_of(L" \t\r\n");
        if (first == std::wstring::npos) {
          MessageBeep(MB_ICONWARNING);
          SetFocus(GetDlgItem(window, 10));
          return 0;
        }
        state->value = name.substr(first, last - first + 1);
        state->accepted = true;
        EndDialog(window, IDOK);
      } else if (LOWORD(wParam) == IDCANCEL) {
        EndDialog(window, IDCANCEL);
      }
      return TRUE;
    case WM_CLOSE:
      EndDialog(window, IDCANCEL);
      return TRUE;
    case WM_CTLCOLORSTATIC: {
      HDC dc = reinterpret_cast<HDC>(wParam);
      SetBkMode(dc, TRANSPARENT);
      SetTextColor(dc, CurrentTheme().win32Text);
      return reinterpret_cast<LRESULT>(GetStockObject(HOLLOW_BRUSH));
    }
    case WM_CTLCOLOREDIT: {
      HDC dc = reinterpret_cast<HDC>(wParam);
      SetTextColor(dc, CurrentTheme().win32EditText);
      SetBkColor(dc, CurrentTheme().win32EditBg);
      static HBRUSH editBrush = nullptr;
      static COLORREF editColor = 0;
      if (!editBrush || editColor != CurrentTheme().win32EditBg) {
        if (editBrush) DeleteObject(editBrush);
        editColor = CurrentTheme().win32EditBg;
        editBrush = CreateSolidBrush(editColor);
      }
      return reinterpret_cast<LRESULT>(editBrush);
    }
    case WM_CTLCOLORDLG: {
      static HBRUSH brush = nullptr;
      static COLORREF color = 0;
      if (!brush || color != CurrentTheme().win32Bg) {
        if (brush) DeleteObject(brush);
        color = CurrentTheme().win32Bg;
        brush = CreateSolidBrush(color);
      }
      return reinterpret_cast<LRESULT>(brush);
    }
  }
  return FALSE;
}

void AppendWord(std::vector<uint8_t>& bytes, WORD value) {
  const size_t offset = bytes.size();
  bytes.resize(offset + sizeof(value));
  std::memcpy(bytes.data() + offset, &value, sizeof(value));
}

void AppendWide(std::vector<uint8_t>& bytes, std::wstring_view value) {
  const size_t offset = bytes.size();
  bytes.resize(offset + (value.size() + 1) * sizeof(wchar_t));
  std::memcpy(bytes.data() + offset, value.data(), value.size() * sizeof(wchar_t));
  std::memset(bytes.data() + offset + value.size() * sizeof(wchar_t), 0, sizeof(wchar_t));
}

void AlignDword(std::vector<uint8_t>& bytes) {
  bytes.resize((bytes.size() + 3) & ~size_t(3));
}

void AppendDialogItem(std::vector<uint8_t>& bytes, DWORD style, short x, short y,
                      short width, short height, WORD id, WORD classAtom,
                      std::wstring_view title) {
  AlignDword(bytes);
  DLGITEMTEMPLATE item{};
  item.style = style;
  item.x = x;
  item.y = y;
  item.cx = width;
  item.cy = height;
  item.id = id;
  const size_t offset = bytes.size();
  bytes.resize(offset + sizeof(item));
  std::memcpy(bytes.data() + offset, &item, sizeof(item));
  AppendWord(bytes, 0xffff);
  AppendWord(bytes, classAtom);
  AppendWide(bytes, title);
  AppendWord(bytes, 0);
}

std::vector<uint8_t> BuildGroupDialogTemplate(std::wstring_view title) {
  std::vector<uint8_t> bytes;
  DLGTEMPLATE dialog{};
  dialog.style = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER | DS_SETFONT;
  dialog.dwExtendedStyle = WS_EX_TOPMOST | WS_EX_TOOLWINDOW;
  dialog.cdit = 4;
  dialog.cx = 230;
  dialog.cy = 90;
  bytes.resize(sizeof(dialog));
  std::memcpy(bytes.data(), &dialog, sizeof(dialog));
  AppendWord(bytes, 0);
  AppendWord(bytes, 0);
  AppendWide(bytes, title);
  AppendWord(bytes, 9);
  AppendWide(bytes, UiFontFamily());
  AppendDialogItem(bytes, WS_CHILD | WS_VISIBLE | SS_LEFT,
                   12, 10, 120, 12, static_cast<WORD>(-1), 0x0082,
                   TrDual(L"Group Name", L"分组名称"));
  AppendDialogItem(bytes, WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL,
                   12, 27, 206, 16, 10, 0x0081, L"");
  AppendDialogItem(bytes, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                   116, 57, 48, 18, IDCANCEL, 0x0080, Tr(StrId::ActionCancel));
  AppendDialogItem(bytes, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                   170, 57, 48, 18, IDOK, 0x0080, TrDual(L"OK", L"确定"));
  return bytes;
}

std::optional<std::wstring> PromptGroupName(HINSTANCE instance, HWND owner,
                                            std::wstring_view title,
                                            std::wstring initial = {}) {
  GroupDialogState state{};
  state.initial = std::move(initial);
  const std::vector<uint8_t> bytes = BuildGroupDialogTemplate(title);
  DialogBoxIndirectParamW(instance, reinterpret_cast<const DLGTEMPLATE*>(bytes.data()), owner,
                          GroupDialogProc, reinterpret_cast<LPARAM>(&state));
  return state.accepted ? std::optional<std::wstring>(state.value) : std::nullopt;
}

// ---------------------------------------------------------------------------
// Color formatting & Text/Color Card Renderers
// ---------------------------------------------------------------------------

std::wstring FormatRgbColor(COLORREF color) {
  wchar_t buf[48]{};
  swprintf_s(buf, L"rgb(%u, %u, %u)", GetRValue(color), GetGValue(color), GetBValue(color));
  return buf;
}

std::wstring FormatHslColor(COLORREF color) {
  const double r = static_cast<double>(GetRValue(color)) / 255.0;
  const double g = static_cast<double>(GetGValue(color)) / 255.0;
  const double b = static_cast<double>(GetBValue(color)) / 255.0;
  const double mx = std::max({r, g, b});
  const double mn = std::min({r, g, b});
  const double l = (mx + mn) * 0.5;
  double h = 0.0, s = 0.0;
  if (mx != mn) {
    const double d = mx - mn;
    s = l > 0.5 ? d / (2.0 - mx - mn) : d / (mx + mn);
    if (mx == r) h = (g - b) / d + (g < b ? 6.0 : 0.0);
    else if (mx == g) h = (b - r) / d + 2.0;
    else h = (r - g) / d + 4.0;
    h *= 60.0;
  }
  wchar_t buf[48]{};
  swprintf_s(buf, L"hsl(%d, %d%%, %d%%)",
             static_cast<int>(std::lround(h)) % 360,
             static_cast<int>(std::lround(s * 100.0)),
             static_cast<int>(std::lround(l * 100.0)));
  return buf;
}

bool LooksLikeCode(std::wstring_view text) {
  int cues = 0;
  for (wchar_t ch : text) {
    if (ch == L'{' || ch == L'}' || ch == L';' || ch == L'\t') ++cues;
  }
  if (cues >= 3) return true;
  if (text.find(L"  ") != std::wstring_view::npos && text.find(L'\n') != std::wstring_view::npos) {
    if (text.find(L"def ") != std::wstring_view::npos ||
        text.find(L"function ") != std::wstring_view::npos ||
        text.find(L"const ") != std::wstring_view::npos ||
        text.find(L"return ") != std::wstring_view::npos ||
        text.find(L"#include") != std::wstring_view::npos ||
        text.find(L"->") != std::wstring_view::npos) {
      return true;
    }
  }
  return false;
}

Gdiplus::Color OpaqueColor(Gdiplus::Color c) {
  return Gdiplus::Color(255, c.GetR(), c.GetG(), c.GetB());
}

void DrawSimpleLabel(Gdiplus::Graphics& g, std::wstring_view text, const Gdiplus::RectF& rect,
                     float pxSize, Gdiplus::Color color,
                     Gdiplus::FontStyle style = Gdiplus::FontStyleRegular,
                     Gdiplus::StringAlignment align = Gdiplus::StringAlignmentNear,
                     const wchar_t* family = nullptr) {
  Gdiplus::Font font(family ? family : UiFontFamily(), pxSize, style, Gdiplus::UnitPixel);
  Gdiplus::StringFormat fmt;
  fmt.SetAlignment(align);
  fmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);
  fmt.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
  fmt.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
  std::wstring copy(text);
  Gdiplus::SolidBrush brush(color);
  g.DrawString(copy.c_str(), static_cast<INT>(copy.size()), &font, rect, &fmt, &brush);
}

std::wstring_view ToolDisplayName(ToolKind tool) {
  switch (tool) {
    case ToolKind::Select: return Tr(StrId::ToolSelect);
    case ToolKind::Pen: return Tr(StrId::ToolPen);
    case ToolKind::Highlighter: return Tr(StrId::ToolHighlighter);
    case ToolKind::Arrow:
    case ToolKind::DoubleArrow: return Tr(StrId::ToolArrow);
    case ToolKind::Line: return Tr(StrId::ToolLine);
    case ToolKind::Rect:
    case ToolKind::RoundRect: return Tr(StrId::ToolShape);
    case ToolKind::Ellipse: return Tr(StrId::ModeEllipse);
    case ToolKind::StepBadge: return Tr(StrId::ToolStep);
    case ToolKind::Mosaic: return Tr(StrId::ToolPrivacy);
    case ToolKind::GaussianBlur: return TrDual(L"Blur", L"高斯模糊");
    case ToolKind::SolidRedact: return TrDual(L"Redact", L"遮挡");
    case ToolKind::Eraser: return Tr(StrId::ToolEraser);
    default: return Tr(StrId::ActionAnnotate);
  }
}

POINT DefaultPinOrigin(int width, int height) {
  POINT cursor{};
  GetCursorPos(&cursor);
  HMONITOR hmon = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
  MONITORINFO mi{sizeof(mi)};
  GetMonitorInfoW(hmon, &mi);
  const int x = std::clamp(static_cast<int>(cursor.x - width / 2),
                           static_cast<int>(mi.rcWork.left + 16),
                           static_cast<int>(mi.rcWork.right - width - 16));
  const int y = std::clamp(static_cast<int>(cursor.y - height / 2),
                           static_cast<int>(mi.rcWork.top + 16),
                           static_cast<int>(mi.rcWork.bottom - height - 16));
  return POINT{x, y};
}

}  // namespace

std::vector<PinWindow*> PinWindow::pins_;

PinWindow::PinWindow(HINSTANCE instance, Image image, RECT screenRect,
                     fs::path captureDirectory, std::optional<PinTranslation> translation,
                     PinMetadata metadata)
    : instance_(instance),
      image_(std::move(image)),
      screenRect_(screenRect),
      captureDirectory_(std::move(captureDirectory)),
      translation_(std::move(translation)),
      metadata_(std::move(metadata)),
      showShadow_(g_defaultShowShadow) {
  editStyle_.color = CurrentTheme().win32Accent;
  editStyle_.fillColor = CurrentTheme().win32Accent;
  editStyle_.strokeWidth = static_cast<float>(
      std::clamp(std::min(image_.width, image_.height) / 140, 3, 10));
  editStyle_.privacyStrength = std::clamp(std::min(image_.width, image_.height) / 45, 8, 22);
}

PinWindow::~PinWindow() {
  alive_->store(false);
  if (bitmap_) DeleteObject(bitmap_);
  std::erase(pins_, this);
  NotifyGhostCountChanged();
}

bool PinWindow::Create(HINSTANCE instance, Image image, const RECT& screenRect,
                       fs::path captureDirectory, std::optional<PinTranslation> translation) {
  if (image.empty()) return false;
  PinMetadata meta;
  meta.kind = PinCardKind::Image;
  auto* pin = new PinWindow(instance, std::move(image), screenRect,
                            std::move(captureDirectory), std::move(translation), std::move(meta));
  if (!pin->Show()) {
    delete pin;
    return false;
  }
  return true;
}

bool PinWindow::CreateTextCard(HINSTANCE instance, std::wstring_view text,
                               std::wstring_view title, std::optional<POINT> screenPos,
                               fs::path captureDirectory) {
  if (text.empty()) return false;
  Image card = PinManager::RenderTextCardImage(text, title, 420);
  if (card.empty()) return false;
  const POINT pos = screenPos ? *screenPos : DefaultPinOrigin(card.width, card.height);
  const RECT rect{pos.x, pos.y, pos.x + card.width, pos.y + card.height};
  PinMetadata meta;
  meta.kind = PinCardKind::TextNote;
  meta.title = std::wstring(title);
  meta.payloadText = std::wstring(text);
  auto* pin = new PinWindow(instance, std::move(card), rect,
                            std::move(captureDirectory), std::nullopt, std::move(meta));
  if (!pin->Show()) {
    delete pin;
    return false;
  }
  return true;
}

bool PinWindow::CreateColorSwatch(HINSTANCE instance, COLORREF color,
                                  std::wstring_view label, std::optional<POINT> screenPos,
                                  fs::path captureDirectory) {
  Image card = PinManager::RenderColorSwatchImage(color, label, 256);
  if (card.empty()) return false;
  const POINT pos = screenPos ? *screenPos : DefaultPinOrigin(card.width, card.height);
  const RECT rect{pos.x, pos.y, pos.x + card.width, pos.y + card.height};
  PinMetadata meta;
  meta.kind = PinCardKind::ColorSwatch;
  meta.title = std::wstring(label);
  meta.payloadText = FormatHexColor(color);
  meta.swatchColor = color;
  auto* pin = new PinWindow(instance, std::move(card), rect,
                            std::move(captureDirectory), std::nullopt, std::move(meta));
  if (!pin->Show()) {
    delete pin;
    return false;
  }
  return true;
}

bool PinWindow::CreateQrCard(HINSTANCE instance, std::wstring_view text,
                             std::optional<POINT> screenPos, fs::path captureDirectory) {
  if (text.empty()) return false;
  Image card = RenderQrCard(text, 340);
  if (card.empty()) return false;
  const POINT pos = screenPos ? *screenPos : DefaultPinOrigin(card.width, card.height);
  const RECT rect{pos.x, pos.y, pos.x + card.width, pos.y + card.height};
  PinMetadata meta;
  meta.kind = PinCardKind::QrCard;
  meta.payloadText = std::wstring(text);
  auto* pin = new PinWindow(instance, std::move(card), rect,
                            std::move(captureDirectory), std::nullopt, std::move(meta));
  if (!pin->Show()) {
    delete pin;
    return false;
  }
  return true;
}

void PinWindow::ConfigureGroups(std::wstring_view serialized,
                                std::function<void(std::wstring)> changed) {
  g_groups.clear();
  g_nextGroupId = 1;
  for (std::wstring& name : DeserializeGroups(serialized)) {
    if (g_groups.size() >= 24) break;
    g_groups.push_back({g_nextGroupId++, std::move(name)});
  }
  for (PinWindow* pin : pins_) pin->group_ = -1;
  g_legacyGroupsChanged = std::move(changed);
}

void PinWindow::SetCallbacks(PinCallbacks callbacks) {
  g_callbacks = std::move(callbacks);
}

void PinWindow::SetDefaults(bool showHoverBar, bool showShadow, std::wstring ocrLanguage) {
  g_defaultShowHoverBar = showHoverBar;
  g_defaultShowShadow = showShadow;
  g_defaultOcrLanguage = std::move(ocrLanguage);
}

size_t PinWindow::Count() { return pins_.size(); }

size_t PinWindow::GhostCount() {
  size_t count = 0;
  for (const PinWindow* pin : pins_) {
    if (pin->ghostMode_) ++count;
  }
  return count;
}

bool PinWindow::ToggleAll() {
  const bool shouldShow = std::none_of(pins_.begin(), pins_.end(), [](PinWindow* pin) {
    return IsWindowVisible(pin->window_) != FALSE;
  });
  for (PinWindow* pin : pins_) ShowWindow(pin->window_, shouldShow ? SW_SHOWNOACTIVATE : SW_HIDE);
  return shouldShow;
}

void PinWindow::UnGhostAll() {
  for (PinWindow* pin : pins_) {
    if (pin->ghostMode_) pin->SetGhostMode(false);
  }
}

bool PinWindow::ToggleGhostAll() {
  if (GhostCount() > 0) {
    UnGhostAll();
    return false;
  }
  for (PinWindow* pin : pins_) pin->SetGhostMode(true);
  return GhostCount() > 0;
}

void PinWindow::TileAll() {
  TileGroup(-2);  // -2 = all pins across groups
}

void PinWindow::CascadeAll() {
  CascadeGroup(-2);
}

void PinWindow::ArrangeAll() {
  TileAll();
}

void PinWindow::CloseAll() {
  const auto copy = pins_;
  for (PinWindow* pin : copy) {
    if (IsWindow(pin->window_)) DestroyWindow(pin->window_);
  }
}

void PinWindow::RefreshThemeAll() {
  for (PinWindow* pin : pins_) {
    if (IsWindow(pin->window_)) {
      pin->SetShadowVisible(pin->showShadow_);
      InvalidateRect(pin->window_, nullptr, FALSE);
    }
  }
}

void PinWindow::NotifyGhostCountChanged() {
  if (g_callbacks.onGhostCountChanged) {
    g_callbacks.onGhostCountChanged(GhostCount());
  }
}

bool PinWindow::Show() {
  WNDCLASSEXW cls{sizeof(cls)};
  cls.style = CS_DBLCLKS;
  cls.hInstance = instance_;
  cls.lpfnWndProc = WindowProc;
  cls.lpszClassName = kPinClass;
  cls.hCursor = LoadCursorW(nullptr, IDC_SIZEALL);
  if (!RegisterClassExW(&cls) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;

  bitmap_ = CreateBitmap(ActiveDisplayImage());
  // Fix #6 audit bug: expand window by +2px so the 1px outer rim sits outside the
  // image area and 100% zoom renders pixel-exact 1:1 with zero cropping.
  const int borderPad = showBorder_ ? 2 : 0;
  const int width = std::max(32, image_.width + borderPad);
  const int height = std::max(32, image_.height + borderPad);
  const int x = screenRect_.left - (showBorder_ ? 1 : 0);
  const int y = screenRect_.top - (showBorder_ ? 1 : 0);

  const std::wstring title = FormatWindowTitle(TrDual(L"Pin", L"贴屏"));
  window_ = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED,
      kPinClass, title.c_str(), WS_POPUP, x, y, width, height,
      nullptr, nullptr, instance_, this);
  if (!window_) return false;

  pins_.push_back(this);
  SetLayeredWindowAttributes(window_, 0, opacity_, LWA_ALPHA);
  SetShadowVisible(showShadow_);
  ShowWindow(window_, SW_SHOWNOACTIVATE);
  UpdateWindow(window_);
  return true;
}

const Image& PinWindow::ActiveDisplayImage() const {
  if (showingOriginal_ && translation_ && !translation_->originalImage.empty()) {
    return translation_->originalImage;
  }
  return image_;
}

Image PinWindow::ComposedImage() const {
  const Image& active = ActiveDisplayImage();
  if (showingOriginal_ || annotations_.Empty()) return active;
  return annotations_.Flatten(active);
}

void PinWindow::RefreshBitmap() {
  if (bitmap_) DeleteObject(bitmap_);
  bitmap_ = CreateBitmap(ActiveDisplayImage());
  InvalidateRect(window_, nullptr, FALSE);
}

void PinWindow::SetShadowVisible(bool visible) {
  showShadow_ = visible;
  if (!window_) return;
  if (collapsed_) {
    ApplyWindowCornerPreference(window_, WindowCornerStyle::Round);
  } else {
    ApplyWindowCornerPreference(window_, showShadow_ ? WindowCornerStyle::RoundSmall
                                                     : WindowCornerStyle::DoNotRound);
  }
  InvalidateRect(window_, nullptr, FALSE);
}

void PinWindow::SetBorderVisible(bool visible) {
  if (showBorder_ == visible) return;
  showBorder_ = visible;
  if (!collapsed_) {
    RECT rc{};
    GetWindowRect(window_, &rc);
    const int delta = showBorder_ ? 2 : -2;
    const int offset = showBorder_ ? -1 : 1;
    SetWindowPos(window_, HWND_TOPMOST, rc.left + offset, rc.top + offset,
                 std::max(32, RectWidth(rc) + delta), std::max(32, RectHeight(rc) + delta),
                 SWP_NOACTIVATE | SWP_NOCOPYBITS);
  }
  InvalidateRect(window_, nullptr, FALSE);
}

void PinWindow::ShowHud(std::wstring text) {
  hudText_ = std::move(text);
  hudAlpha_ = 240;
  hudStartMs_ = GetTickCount64();
  KillTimer(window_, kTimerHudFade);
  SetTimer(window_, kTimerHudFade, 30, nullptr);
  InvalidateRect(window_, nullptr, FALSE);
}

void PinWindow::SyncWindowSize(POINT anchor, bool keepAnchor) {
  RECT window{};
  GetWindowRect(window_, &window);
  const int oldW = RectWidth(window);
  const int oldH = RectHeight(window);
  const int borderPad = showBorder_ ? 2 : 0;
  const int imgW = std::max(40, static_cast<int>(std::lround(image_.width * zoom_)));
  const int imgH = std::max(30, static_cast<int>(std::lround(image_.height * zoom_)));
  const int width = imgW + borderPad;
  const int height = imgH + borderPad;

  int x = window.left;
  int y = window.top;
  if (keepAnchor && oldW > 0 && oldH > 0) {
    const double relX = static_cast<double>(anchor.x - window.left) / oldW;
    const double relY = static_cast<double>(anchor.y - window.top) / oldH;
    x = anchor.x - static_cast<int>(std::lround(relX * width));
    y = anchor.y - static_cast<int>(std::lround(relY * height));
  }
  SetWindowPos(window_, HWND_TOPMOST, x, y, width, height, SWP_NOACTIVATE | SWP_NOCOPYBITS);
  RedrawWindow(window_, nullptr, nullptr,
               RDW_INVALIDATE | RDW_FRAME | RDW_UPDATENOW | RDW_ALLCHILDREN);
}

void PinWindow::ResizeBy(double factor, POINT anchor) {
  if (collapsed_) return;
  zoom_ = std::clamp(zoom_ * factor, 0.15, 8.0);
  SyncWindowSize(anchor, true);
  ShowHud(std::to_wstring(static_cast<int>(std::lround(zoom_ * 100.0))) + L"%");
}

void PinWindow::SetOpacity(BYTE value, bool showHud) {
  opacity_ = std::clamp<BYTE>(value, 51, 255);
  SetLayeredWindowAttributes(window_, 0, opacity_, LWA_ALPHA);
  if (showHud) {
    const int pct = static_cast<int>(std::lround(static_cast<double>(opacity_) * 100.0 / 255.0));
    ShowHud(std::to_wstring(pct) + L"%");
  }
}

void PinWindow::AdjustOpacity(int delta) {
  const int next = std::clamp(static_cast<int>(opacity_) + delta, 51, 255);
  SetOpacity(static_cast<BYTE>(next), true);
}

void PinWindow::SetGhostMode(bool enabled) {
  if (ghostMode_ == enabled) return;
  ghostMode_ = enabled;
  LONG_PTR ex = GetWindowLongPtrW(window_, GWL_EXSTYLE);
  if (ghostMode_) {
    preGhostOpacity_ = opacity_;
    if (opacity_ > 215) SetOpacity(205, false);
    hoverBarVisible_ = false;
    editing_ = false;
    ocrActive_ = false;
    SetWindowLongPtrW(window_, GWL_EXSTYLE, ex | WS_EX_TRANSPARENT);
    ShowHud(std::wstring(TrDual(L"Ghost Mode (F3)", L"鼠标穿透已开启")));
  } else {
    SetWindowLongPtrW(window_, GWL_EXSTYLE, ex & ~WS_EX_TRANSPARENT);
    SetOpacity(preGhostOpacity_, false);
    ShowHud(std::wstring(TrDual(L"Interactive", L"已恢复交互")));
  }
  SetWindowPos(window_, HWND_TOPMOST, 0, 0, 0, 0,
               SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
  InvalidateRect(window_, nullptr, FALSE);
  NotifyGhostCountChanged();
}

void PinWindow::ToggleCollapsed() {
  HMONITOR hmon = MonitorFromWindow(window_, MONITOR_DEFAULTTONEAREST);
  const float scale = std::max(1.0f, static_cast<float>(EffectiveMonitorDpi(hmon)) / 96.0f);
  const int tileSize = static_cast<int>(std::lround(kCollapsedLogicalSize * scale));

  if (!collapsed_) {
    GetWindowRect(window_, &restoreRect_);
    restoreZoom_ = zoom_;
    collapsed_ = true;
    editing_ = false;
    ocrActive_ = false;
    hoverBarVisible_ = false;
    SetWindowPos(window_, HWND_TOPMOST, restoreRect_.left, restoreRect_.top, tileSize, tileSize,
                 SWP_NOACTIVATE | SWP_NOCOPYBITS);
    ApplyWindowCornerPreference(window_, WindowCornerStyle::Round);
  } else {
    collapsed_ = false;
    zoom_ = restoreZoom_;
    const int w = std::max(40, RectWidth(restoreRect_));
    const int h = std::max(32, RectHeight(restoreRect_));
    SetWindowPos(window_, HWND_TOPMOST, restoreRect_.left, restoreRect_.top, w, h,
                 SWP_NOACTIVATE | SWP_NOCOPYBITS);
    SetShadowVisible(showShadow_);
  }
  InvalidateRect(window_, nullptr, FALSE);
}

void PinWindow::EnterEditMode(ToolKind tool) {
  if (collapsed_) ToggleCollapsed();
  if (showingOriginal_) {
    showingOriginal_ = false;
    RefreshBitmap();
  }
  ocrActive_ = false;
  editing_ = true;
  editTool_ = tool;
  editStyle_.color = CurrentTheme().win32Accent;
  editStyle_.fillColor = CurrentTheme().win32Accent;
  ShowHud(std::wstring(ToolDisplayName(tool)));
  InvalidateRect(window_, nullptr, FALSE);
}

void PinWindow::ExitEditMode() {
  editing_ = false;
  editDragging_ = false;
  activeDragId_ = 0;
  activeDragHandle_ = -1;
  annotations_.ClearSelection();
  ReleaseCapture();
  InvalidateRect(window_, nullptr, FALSE);
}

void PinWindow::RotateClockwise() {
  if (!annotations_.Empty()) {
    image_ = annotations_.Flatten(image_);
    annotations_.Clear();
  }
  image_ = RotateImageClockwise(image_);
  ocrResult_ = {};
  qrResult_ = {};
  ocrActive_ = false;
  RefreshBitmap();
  RECT rc{};
  GetWindowRect(window_, &rc);
  SyncWindowSize(POINT{rc.left, rc.top}, false);
}

void PinWindow::FlipHorizontal() {
  if (!annotations_.Empty()) {
    image_ = annotations_.Flatten(image_);
    annotations_.Clear();
  }
  image_ = FlipImageHorizontal(image_);
  ocrResult_ = {};
  qrResult_ = {};
  ocrActive_ = false;
  RefreshBitmap();
}

void PinWindow::FlipVertical() {
  if (!annotations_.Empty()) {
    image_ = annotations_.Flatten(image_);
    annotations_.Clear();
  }
  image_ = FlipImageVertical(image_);
  ocrResult_ = {};
  qrResult_ = {};
  ocrActive_ = false;
  RefreshBitmap();
}

void PinWindow::ToggleOcrOverlay() {
  if (collapsed_) ToggleCollapsed();
  if (ocrActive_) {
    ocrActive_ = false;
    ocrSelecting_ = false;
    InvalidateRect(window_, nullptr, FALSE);
    return;
  }
  editing_ = false;
  ocrActive_ = true;
  ocrSelStart_ = ocrSelEnd_ = {};
  if (!ocrResult_.ok && !ocrScanning_) {
    StartOcrScan();
  }
  InvalidateRect(window_, nullptr, FALSE);
}

void PinWindow::StartOcrScan() {
  if (ocrScanning_) return;
  ocrScanning_ = true;
  ShowHud(std::wstring(TrDual(L"OCR Scanning...", L"正在识别文字…")));

  Image img = ComposedImage();
  std::wstring lang = g_defaultOcrLanguage;
  HWND target = window_;
  auto aliveFlag = alive_;

  std::thread([img = std::move(img), lang = std::move(lang), target, aliveFlag]() {
    auto* payload = new PinOcrPayload;
    payload->ocr = RunOcr(img, lang);
    payload->qr = DecodeQr(img);
    if (!aliveFlag->load() || !IsWindow(target) ||
        !PostMessageW(target, kMsgPinOcrDone, 0, reinterpret_cast<LPARAM>(payload))) {
      delete payload;
    }
  }).detach();
}

RECT PinWindow::ImageRectToClient(const RECT& imgRect) const {
  RECT client{};
  GetClientRect(window_, &client);
  const int inset = showBorder_ ? 1 : 0;
  const int cw = std::max(1, RectWidth(client) - inset * 2);
  const int ch = std::max(1, RectHeight(client) - inset * 2);
  const Image& active = ActiveDisplayImage();
  if (active.empty()) return {};
  return RECT{
    inset + static_cast<LONG>(std::lround(static_cast<double>(imgRect.left) * cw / active.width)),
    inset + static_cast<LONG>(std::lround(static_cast<double>(imgRect.top) * ch / active.height)),
    inset + static_cast<LONG>(std::lround(static_cast<double>(imgRect.right) * cw / active.width)),
    inset + static_cast<LONG>(std::lround(static_cast<double>(imgRect.bottom) * ch / active.height))
  };
}

POINT PinWindow::ClientToImagePoint(POINT clientPt) const {
  RECT client{};
  GetClientRect(window_, &client);
  const int inset = showBorder_ ? 1 : 0;
  const int cw = std::max(1, RectWidth(client) - inset * 2);
  const int ch = std::max(1, RectHeight(client) - inset * 2);
  const Image& active = ActiveDisplayImage();
  if (active.empty()) return {0, 0};
  return POINT{
    std::clamp(static_cast<LONG>(std::lround(static_cast<double>(clientPt.x - inset) * active.width / cw)),
               0L, static_cast<LONG>(std::max(0, active.width - 1))),
    std::clamp(static_cast<LONG>(std::lround(static_cast<double>(clientPt.y - inset) * active.height / ch)),
               0L, static_cast<LONG>(std::max(0, active.height - 1)))
  };
}

std::wstring PinWindow::CollectSelectedOcrText() const {
  if (!ocrResult_.ok) return {};
  const RECT sel = NormalizeRect(ocrSelStart_, ocrSelEnd_);
  if (RectWidth(sel) < 3 && RectHeight(sel) < 3) return {};

  std::wstring out;
  for (const auto& line : ocrResult_.lines) {
    std::wstring linePiece;
    for (const auto& word : line.words) {
      const RECT wr = ImageRectToClient(word.bounds);
      RECT inter{};
      if (IntersectRect(&inter, &sel, &wr)) {
        if (!linePiece.empty()) linePiece.push_back(L' ');
        linePiece += word.text;
      }
    }
    if (!linePiece.empty()) {
      if (!out.empty()) out.push_back(L'\n');
      out += linePiece;
    }
  }
  return out;
}

void PinWindow::UpdateHoverToolbarLayout(int width) {
  toolbarButtons_.clear();
  toolbarRect_ = {};
  if (collapsed_ || ghostMode_ || !g_defaultShowHoverBar) return;

  static constexpr std::array<UINT, 7> kCmds = {
    CmdToolPen, CmdBeautify, CmdToggleOcr, CmdToggleGhost,
    CmdToggleCollapse, CmdCopyImage, CmdClose
  };
  const int btnSize = 26;
  const int gap = 2;
  const int padX = 5;
  const int barW = padX * 2 + static_cast<int>(kCmds.size()) * btnSize +
                   static_cast<int>(kCmds.size() - 1) * gap;
  const int barH = 32;
  if (width < barW + 12) return;

  const int left = width - barW - 8;
  const int top = 8;
  toolbarRect_ = RECT{left, top, left + barW, top + barH};
  int x = left + padX;
  for (UINT cmd : kCmds) {
    toolbarButtons_.push_back(ToolbarButton{cmd, RECT{x, top + 3, x + btnSize, top + 3 + btnSize}});
    x += btnSize + gap;
  }
}

void PinWindow::PaintCollapsed(Gdiplus::Graphics& g, int width, int height) {
  const Theme& theme = CurrentTheme();
  const Image& active = ActiveDisplayImage();
  Gdiplus::Bitmap src(bitmap_, nullptr);

  // Center-crop square thumbnail
  const int side = std::min(active.width, active.height);
  const int sx = (active.width - side) / 2;
  const int sy = (active.height - side) / 2;
  g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
  g.DrawImage(&src, Gdiplus::Rect(1, 1, width - 2, height - 2),
              sx, sy, side, side, Gdiplus::UnitPixel);

  // Subtle corner pill indicating collapsed thumbnail
  const float badge = 18.0f;
  Gdiplus::RectF br(static_cast<float>(width) - badge - 4.0f,
                    static_cast<float>(height) - badge - 4.0f, badge, badge);
  auto bp = CreateThemePath(br, 6.0f, theme.chamfered);
  Gdiplus::SolidBrush fill(Gdiplus::Color(210, theme.bgGradientStart.GetR(),
                                          theme.bgGradientStart.GetG(),
                                          theme.bgGradientStart.GetB()));
  g.FillPath(&fill, bp.get());
  DrawUiIcon(g, UiIcon::Collapse,
             Gdiplus::RectF(br.X + 3.0f, br.Y + 3.0f, 12.0f, 12.0f),
             theme.textAccent, 1.4f);

  Gdiplus::Pen rim(theme.accentBorder, 1.5f);
  g.DrawRectangle(&rim, 0.75f, 0.75f, static_cast<float>(width - 2), static_cast<float>(height - 2));
}

void PinWindow::PaintHoverToolbar(Gdiplus::Graphics& g, int width, int) {
  UpdateHoverToolbarLayout(width);
  if (!hoverBarVisible_ || toolbarButtons_.empty()) return;

  const Theme& theme = CurrentTheme();
  Gdiplus::RectF bar(static_cast<float>(toolbarRect_.left), static_cast<float>(toolbarRect_.top),
                     static_cast<float>(RectWidth(toolbarRect_)),
                     static_cast<float>(RectHeight(toolbarRect_)));
  auto path = CreateThemePath(bar, 9.0f, theme.chamfered);
  Gdiplus::LinearGradientBrush bg(
      Gdiplus::PointF(bar.X, bar.Y), Gdiplus::PointF(bar.GetRight(), bar.GetBottom()),
      Gdiplus::Color(228, theme.bgGradientStart.GetR(), theme.bgGradientStart.GetG(), theme.bgGradientStart.GetB()),
      Gdiplus::Color(235, theme.bgGradientEnd.GetR(), theme.bgGradientEnd.GetG(), theme.bgGradientEnd.GetB()));
  g.FillPath(&bg, path.get());
  Gdiplus::Pen border(theme.borderColor, 1.0f);
  g.DrawPath(&border, path.get());

  static constexpr std::array<UiIcon, 7> kIcons = {
    UiIcon::EditStage, UiIcon::Beautify, UiIcon::Ocr, UiIcon::Ghost,
    UiIcon::Collapse, UiIcon::Copy, UiIcon::Close
  };

  for (size_t i = 0; i < toolbarButtons_.size() && i < kIcons.size(); ++i) {
    const RECT& r = toolbarButtons_[i].rect;
    const UINT cmd = toolbarButtons_[i].command;
    const bool hovered = hoverBtnIndex_ == static_cast<int>(i);
    const bool active = (cmd == CmdToolPen && editing_) || (cmd == CmdToggleOcr && ocrActive_);
    const bool isClose = (cmd == CmdClose);

    Gdiplus::RectF rf(static_cast<float>(r.left), static_cast<float>(r.top),
                      static_cast<float>(RectWidth(r)), static_cast<float>(RectHeight(r)));
    if (hovered || active) {
      auto bp = CreateThemePath(rf, 6.0f, theme.chamfered);
      Gdiplus::Color fill = active ? theme.accentPrimary
          : (isClose ? theme.semanticDanger : theme.surfaceHover);
      Gdiplus::SolidBrush sb(fill);
      g.FillPath(&sb, bp.get());
    }
    const Gdiplus::Color iconColor = (active || (hovered && isClose))
        ? theme.textOnAccent : (hovered ? theme.textAccent : theme.textPrimary);
    DrawUiIcon(g, kIcons[i], Gdiplus::RectF(rf.X + 5.5f, rf.Y + 5.5f, 15.0f, 15.0f), iconColor, 1.4f);
  }
}

void PinWindow::PaintOcrOverlay(Gdiplus::Graphics& g, int width, int height) {
  if (!ocrActive_) return;
  const Theme& theme = CurrentTheme();
  const RECT sel = NormalizeRect(ocrSelStart_, ocrSelEnd_);
  const bool hasSel = RectWidth(sel) >= 3 || RectHeight(sel) >= 3;

  // Draw highlight boxes over every detected OCR word
  if (ocrResult_.ok) {
    for (const auto& line : ocrResult_.lines) {
      for (const auto& word : line.words) {
        const RECT wr = ImageRectToClient(word.bounds);
        RECT inter{};
        const bool selected = hasSel && IntersectRect(&inter, &sel, &wr);
        Gdiplus::Color fill = selected
            ? Gdiplus::Color(115, theme.accentPrimary.GetR(), theme.accentPrimary.GetG(), theme.accentPrimary.GetB())
            : Gdiplus::Color(44, theme.accentPrimary.GetR(), theme.accentPrimary.GetG(), theme.accentPrimary.GetB());
        Gdiplus::SolidBrush sb(fill);
        g.FillRectangle(&sb, wr.left, wr.top, RectWidth(wr), RectHeight(wr));
        Gdiplus::Pen rim(selected ? theme.accentPrimary : Gdiplus::Color(120, theme.accentPrimary.GetR(),
                                                                          theme.accentPrimary.GetG(),
                                                                          theme.accentPrimary.GetB()), 1.0f);
        g.DrawRectangle(&rim, wr.left, wr.top, RectWidth(wr), RectHeight(wr));
      }
    }
  }

  // Draw drag-selection rubberband
  if (ocrSelecting_ && hasSel) {
    Gdiplus::SolidBrush dragFill(Gdiplus::Color(45, theme.accentSecondary.GetR(),
                                                theme.accentSecondary.GetG(),
                                                theme.accentSecondary.GetB()));
    g.FillRectangle(&dragFill, sel.left, sel.top, RectWidth(sel), RectHeight(sel));
    Gdiplus::Pen dragRim(theme.accentPrimary, 1.25f);
    g.DrawRectangle(&dragRim, sel.left, sel.top, RectWidth(sel), RectHeight(sel));
  }

  // Auto-detected QR banner if QR found inside pin
  qrBannerRect_ = qrCopyBtnRect_ = qrOpenBtnRect_ = {};
  int bottomReserve = 42;
  if (qrResult_.ok && width >= 200) {
    const int bh = 28;
    const int by = std::max(8, height - bottomReserve - bh - 6);
    qrBannerRect_ = RECT{8, by, width - 8, by + bh};
    Gdiplus::RectF br(static_cast<float>(qrBannerRect_.left), static_cast<float>(qrBannerRect_.top),
                      static_cast<float>(RectWidth(qrBannerRect_)), static_cast<float>(bh));
    auto bp = CreateThemePath(br, 7.0f, theme.chamfered);
    Gdiplus::SolidBrush fill(Gdiplus::Color(232, theme.bgGradientStart.GetR(),
                                            theme.bgGradientStart.GetG(),
                                            theme.bgGradientStart.GetB()));
    g.FillPath(&fill, bp.get());
    Gdiplus::Pen rim(theme.accentBorder, 1.0f);
    g.DrawPath(&rim, bp.get());
    DrawUiIcon(g, UiIcon::QrCode, Gdiplus::RectF(br.X + 7.0f, br.Y + 7.0f, 14.0f, 14.0f),
               theme.textAccent, 1.4f);

    int rx = qrBannerRect_.right - 5;
    if (qrResult_.isUrl) {
      qrOpenBtnRect_ = RECT{rx - 54, by + 4, rx, by + bh - 4};
      rx -= 58;
    }
    qrCopyBtnRect_ = RECT{rx - 48, by + 4, rx, by + bh - 4};
    DrawSimpleLabel(g, qrResult_.text,
                    Gdiplus::RectF(br.X + 26.0f, br.Y,
                                   static_cast<float>(std::max(16, static_cast<int>(qrCopyBtnRect_.left - (br.X + 30.0f)))),
                                   static_cast<float>(bh)),
                    10.5f, theme.textPrimary, Gdiplus::FontStyleRegular,
                    Gdiplus::StringAlignmentNear, MonoFontFamily());

    const auto drawMiniBtn = [&](const RECT& r, std::wstring_view lbl, bool accent) {
      Gdiplus::RectF rf(static_cast<float>(r.left), static_cast<float>(r.top),
                        static_cast<float>(RectWidth(r)), static_cast<float>(RectHeight(r)));
      auto p = CreateThemePath(rf, 5.0f, theme.chamfered);
      Gdiplus::SolidBrush sb(accent ? theme.accentPrimary : theme.surfaceElevated);
      g.FillPath(&sb, p.get());
      DrawSimpleLabel(g, lbl, rf, 10.0f, accent ? theme.textOnAccent : theme.textPrimary,
                      Gdiplus::FontStyleBold, Gdiplus::StringAlignmentCenter);
    };
    drawMiniBtn(qrCopyBtnRect_, Tr(StrId::ActionCopy), false);
    if (qrResult_.isUrl) drawMiniBtn(qrOpenBtnRect_, TrDual(L"Open", L"打开"), true);
  }

  // Bottom floating OCR action mini-bar: Copy Selected/All | TSV | Studio | Done
  ocrMiniBarRect_ = ocrBtnCopyRect_ = ocrBtnTsvRect_ = ocrBtnStudioRect_ = ocrBtnDoneRect_ = {};
  if (width >= 180) {
    const int barW = std::min(width - 16, 286);
    const int barH = 30;
    const int bx = (width - barW) / 2;
    const int by = std::max(8, height - barH - 8);
    ocrMiniBarRect_ = RECT{bx, by, bx + barW, by + barH};
    Gdiplus::RectF br(static_cast<float>(bx), static_cast<float>(by),
                      static_cast<float>(barW), static_cast<float>(barH));
    auto bp = CreateThemePath(br, 9.0f, theme.chamfered);
    Gdiplus::SolidBrush bg(Gdiplus::Color(232, theme.bgGradientEnd.GetR(),
                                          theme.bgGradientEnd.GetG(),
                                          theme.bgGradientEnd.GetB()));
    g.FillPath(&bg, bp.get());
    Gdiplus::Pen rim(theme.accentBorder, 1.0f);
    g.DrawPath(&rim, bp.get());

    const int gap = 4;
    const int cellW = (barW - 10 - gap * 3) / 4;
    int cx = bx + 5;
    ocrBtnCopyRect_ = RECT{cx, by + 4, cx + cellW, by + barH - 4}; cx += cellW + gap;
    ocrBtnTsvRect_ = RECT{cx, by + 4, cx + cellW, by + barH - 4}; cx += cellW + gap;
    ocrBtnStudioRect_ = RECT{cx, by + 4, cx + cellW, by + barH - 4}; cx += cellW + gap;
    ocrBtnDoneRect_ = RECT{cx, by + 4, bx + barW - 5, by + barH - 4};

    const bool hasSelection = !CollectSelectedOcrText().empty();
    const auto drawBarBtn = [&](const RECT& r, std::wstring_view lbl, bool primary) {
      Gdiplus::RectF rf(static_cast<float>(r.left), static_cast<float>(r.top),
                        static_cast<float>(RectWidth(r)), static_cast<float>(RectHeight(r)));
      auto p = CreateThemePath(rf, 6.0f, theme.chamfered);
      Gdiplus::SolidBrush fill(primary ? theme.accentPrimary : theme.surfaceElevated);
      g.FillPath(&fill, p.get());
      DrawSimpleLabel(g, lbl, rf, 10.5f, primary ? theme.textOnAccent : theme.textPrimary,
                      primary ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular,
                      Gdiplus::StringAlignmentCenter);
    };
    drawBarBtn(ocrBtnCopyRect_,
               hasSelection ? TrDual(L"Copy Sel", L"复制选中") : TrDual(L"Copy All", L"复制全部"), true);
    drawBarBtn(ocrBtnTsvRect_, L"TSV", false);
    drawBarBtn(ocrBtnStudioRect_, TrDual(L"Studio", L"面板"), false);
    drawBarBtn(ocrBtnDoneRect_, TrDual(L"Done", L"完成"), false);
  }
}

void PinWindow::PaintHudPill(Gdiplus::Graphics& g, int width, int height) {
  if (hudAlpha_ == 0 || hudText_.empty()) return;
  const Theme& theme = CurrentTheme();
  const int pillW = std::clamp(static_cast<int>(hudText_.size()) * 9 + 28, 64, std::max(64, width - 20));
  const int pillH = 28;
  const float x = static_cast<float>(width - pillW) * 0.5f;
  const float y = static_cast<float>(height - pillH) * 0.5f;
  Gdiplus::RectF rf(x, y, static_cast<float>(pillW), static_cast<float>(pillH));
  auto path = CreateThemePath(rf, 14.0f, theme.chamfered);
  const BYTE bgA = static_cast<BYTE>(static_cast<unsigned>(hudAlpha_) * 215u / 255u);
  Gdiplus::SolidBrush fill(Gdiplus::Color(bgA, 12, 16, 26));
  g.FillPath(&fill, path.get());
  Gdiplus::Pen rim(Gdiplus::Color(hudAlpha_, theme.accentPrimary.GetR(),
                                  theme.accentPrimary.GetG(), theme.accentPrimary.GetB()), 1.0f);
  g.DrawPath(&rim, path.get());
  DrawSimpleLabel(g, hudText_, rf, 12.0f, Gdiplus::Color(hudAlpha_, 246, 249, 255),
                  Gdiplus::FontStyleBold, Gdiplus::StringAlignmentCenter, MonoFontFamily());
}

void PinWindow::Paint() {
  PAINTSTRUCT paint{};
  HDC target = BeginPaint(window_, &paint);
  RECT client{};
  GetClientRect(window_, &client);
  const int width = RectWidth(client);
  const int height = RectHeight(client);
  if (width <= 0 || height <= 0) {
    EndPaint(window_, &paint);
    return;
  }

  HDC buffer = CreateCompatibleDC(target);
  HBITMAP bufferBitmap = CreateCompatibleBitmap(target, width, height);
  HGDIOBJ oldBuffer = SelectObject(buffer, bufferBitmap);

  {
    Gdiplus::Graphics graphics(buffer);
    graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    graphics.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);

    if (collapsed_) {
      PaintCollapsed(graphics, width, height);
    } else {
      const int inset = showBorder_ ? 1 : 0;
      const int destW = std::max(1, width - inset * 2);
      const int destH = std::max(1, height - inset * 2);
      const Image& active = ActiveDisplayImage();

      if (!showingOriginal_ && !annotations_.Empty()) {
        annotations_.Render(graphics, active,
                            Gdiplus::RectF(static_cast<float>(inset), static_cast<float>(inset),
                                           static_cast<float>(destW), static_cast<float>(destH)),
                            editing_);
      } else {
        HDC source = CreateCompatibleDC(target);
        HGDIOBJ old = SelectObject(source, bitmap_);
        if (destW == active.width && destH == active.height) {
          // Pixel-exact 1:1 blit!
          BitBlt(buffer, inset, inset, destW, destH, source, 0, 0, SRCCOPY);
        } else {
          SetStretchBltMode(buffer, HALFTONE);
          SetBrushOrgEx(buffer, 0, 0, nullptr);
          StretchBlt(buffer, inset, inset, destW, destH,
                     source, 0, 0, active.width, active.height, SRCCOPY);
        }
        SelectObject(source, old);
        DeleteDC(source);
      }

      // Outer 1px rim (or dashed accent rim in Ghost Mode)
      const Theme& theme = CurrentTheme();
      if (ghostMode_) {
        Gdiplus::Pen ghostPen(theme.accentPrimary, 2.0f);
        ghostPen.SetDashStyle(Gdiplus::DashStyleDash);
        graphics.DrawRectangle(&ghostPen, 1.0f, 1.0f,
                               static_cast<float>(width - 2), static_cast<float>(height - 2));
      } else if (showBorder_) {
        COLORREF borderColor = theme.pinBorder;
        if (const PinGroupDefinition* group = FindGroup(group_)) {
          const size_t index = static_cast<size_t>(group->id - 1) % kGroupColors.size();
          borderColor = kGroupColors[index];
        }
        HBRUSH border = CreateSolidBrush(borderColor);
        FrameRect(buffer, &client, border);
        DeleteObject(border);
      }

      // Annotation editing banner
      if (editing_) {
        const int barW = std::min(width - 16, 286);
        if (barW >= 120) {
          Gdiplus::RectF br(8.0f, 8.0f, static_cast<float>(barW), 30.0f);
          auto bp = CreateThemePath(br, 8.0f, theme.chamfered);
          Gdiplus::SolidBrush shadow(Gdiplus::Color(220, theme.bgGradientEnd.GetR(),
                                                    theme.bgGradientEnd.GetG(),
                                                    theme.bgGradientEnd.GetB()));
          graphics.FillPath(&shadow, bp.get());
          Gdiplus::Pen accent(theme.accentPrimary, 1.25f);
          graphics.DrawPath(&accent, bp.get());
          std::wstring status = std::wstring(ToolDisplayName(editTool_)) +
                                std::wstring(TrDual(L" · Ctrl+Z/Y · Enter",
                                                    L" · Ctrl+Z/Y · Enter 完成"));
          DrawSimpleLabel(graphics, status,
                          Gdiplus::RectF(br.X + 10.0f, br.Y, br.Width - 20.0f, br.Height),
                          11.5f, theme.textPrimary);
        }
      }

      PaintOcrOverlay(graphics, width, height);
      PaintHoverToolbar(graphics, width, height);
      PaintHudPill(graphics, width, height);
    }
  }

  BitBlt(target, 0, 0, width, height, buffer, 0, 0, SRCCOPY);
  SelectObject(buffer, oldBuffer);
  DeleteObject(bufferBitmap);
  DeleteDC(buffer);
  EndPaint(window_, &paint);
}

void PinWindow::OpenUrlSafe(std::wstring_view url) {
  if (!IsQrUrl(url)) return;
  if (g_callbacks.onOpenUrl) {
    g_callbacks.onOpenUrl(url);
  } else {
    std::wstring copy(url);
    ShellExecuteW(window_, L"open", copy.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
  }
}

void PinWindow::SetGroup(int group) {
  group_ = (group < 0 || FindGroup(group)) ? group : -1;
  InvalidateRect(window_, nullptr, FALSE);
}

void PinWindow::ToggleGroup(int group) {
  bool anyVisible = false;
  for (PinWindow* pin : pins_) {
    if (pin->group_ == group && IsWindowVisible(pin->window_)) anyVisible = true;
  }
  for (PinWindow* pin : pins_) {
    if (pin->group_ == group) {
      ShowWindow(pin->window_, anyVisible ? SW_HIDE : SW_SHOWNOACTIVATE);
    }
  }
}

void PinWindow::TileGroup(int group) {
  std::vector<PinWindow*> target;
  for (PinWindow* pin : pins_) {
    if (group == -2 || pin->group_ == group) target.push_back(pin);
  }
  if (target.empty()) return;

  RECT first{};
  GetWindowRect(target.front()->window_, &first);
  MONITORINFO mi{sizeof(mi)};
  GetMonitorInfoW(MonitorFromRect(&first, MONITOR_DEFAULTTONEAREST), &mi);

  const int margin = 16;
  const int gap = 14;
  const int workW = std::max(200, RectWidth(mi.rcWork) - margin * 2);
  const int workH = std::max(200, RectHeight(mi.rcWork) - margin * 2);

  const int count = static_cast<int>(target.size());
  const int cols = std::max(1, static_cast<int>(std::ceil(std::sqrt(static_cast<double>(count)))));
  const int rows = std::max(1, (count + cols - 1) / cols);
  const int cellW = std::max(80, (workW - gap * (cols - 1)) / cols);
  const int cellH = std::max(80, (workH - gap * (rows - 1)) / rows);

  for (int i = 0; i < count; ++i) {
    PinWindow* pin = target[static_cast<size_t>(i)];
    const int r = i / cols;
    const int c = i % cols;
    RECT cur{};
    GetWindowRect(pin->window_, &cur);
    int w = RectWidth(cur);
    int h = RectHeight(cur);
    if (!pin->collapsed_ && (w > cellW || h > cellH)) {
      const double s = std::min(static_cast<double>(cellW) / w, static_cast<double>(cellH) / h);
      pin->zoom_ = std::clamp(pin->zoom_ * s, 0.15, 8.0);
      const int borderPad = pin->showBorder_ ? 2 : 0;
      w = std::max(40, static_cast<int>(std::lround(pin->image_.width * pin->zoom_))) + borderPad;
      h = std::max(30, static_cast<int>(std::lround(pin->image_.height * pin->zoom_))) + borderPad;
    }
    const int x = mi.rcWork.left + margin + c * (cellW + gap) + std::max(0, (cellW - w) / 2);
    const int y = mi.rcWork.top + margin + r * (cellH + gap) + std::max(0, (cellH - h) / 2);
    SetWindowPos(pin->window_, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
  }
}

void PinWindow::CascadeGroup(int group) {
  std::vector<PinWindow*> target;
  for (PinWindow* pin : pins_) {
    if (group == -2 || pin->group_ == group) target.push_back(pin);
  }
  if (target.empty()) return;

  RECT first{};
  GetWindowRect(target.front()->window_, &first);
  MONITORINFO mi{sizeof(mi)};
  GetMonitorInfoW(MonitorFromRect(&first, MONITOR_DEFAULTTONEAREST), &mi);

  int x = mi.rcWork.left + 24;
  int y = mi.rcWork.top + 24;
  for (PinWindow* pin : target) {
    RECT rc{};
    GetWindowRect(pin->window_, &rc);
    const int w = RectWidth(rc);
    const int h = RectHeight(rc);
    if (x + w > mi.rcWork.right - 16) x = mi.rcWork.left + 24;
    if (y + h > mi.rcWork.bottom - 16) y = mi.rcWork.top + 24;
    SetWindowPos(pin->window_, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    x += 32;
    y += 32;
  }
}

void PinWindow::CloseGroup(int group) {
  const auto copy = pins_;
  for (PinWindow* pin : copy) {
    if (pin->group_ == group && IsWindow(pin->window_)) DestroyWindow(pin->window_);
  }
}

void PinWindow::ShowMenu(POINT screen) {
  std::vector<GlassMenuItem> items;

  auto sep = []() {
    GlassMenuItem s;
    s.separator = true;
    return s;
  };
  auto item = [](UINT cmd, UiIcon icon, std::wstring_view label,
                 std::wstring_view shortcut = {}, bool checked = false, bool enabled = true) {
    GlassMenuItem m;
    m.command = cmd;
    m.icon = icon;
    m.label = std::wstring(label);
    m.shortcut = std::wstring(shortcut);
    m.checked = checked;
    m.enabled = enabled;
    return m;
  };

  if (translation_) {
    if (!translation_->originalImage.empty()) {
      items.push_back(item(CmdToggleOriginal, UiIcon::Translate,
                           showingOriginal_ ? TrDual(L"Show Translated", L"显示译文画面")
                                            : TrDual(L"Compare Original", L"对比原图画面")));
    }
    if (!translation_->translatedText.empty()) {
      items.push_back(item(CmdCopyTranslatedText, UiIcon::Copy,
                           TrDual(L"Copy Translated Text", L"复制译文文本")));
    }
    if (!translation_->sourceText.empty()) {
      items.push_back(item(CmdCopySourceText, UiIcon::Copy,
                           TrDual(L"Copy Source Text", L"复制原文文本")));
    }
    items.push_back(sep());
  }

  if (metadata_.kind == PinCardKind::TextNote && !metadata_.payloadText.empty()) {
    items.push_back(item(CmdCopyCardText, UiIcon::Text, TrDual(L"Copy Note Text", L"复制笔记文本")));
    items.push_back(sep());
  } else if (metadata_.kind == PinCardKind::ColorSwatch) {
    items.push_back(item(CmdCopyHex, UiIcon::Palette, L"Copy " + FormatHexColor(metadata_.swatchColor)));
    items.push_back(item(CmdCopyRgb, UiIcon::Palette, L"Copy " + FormatRgbColor(metadata_.swatchColor)));
    items.push_back(item(CmdCopyHsl, UiIcon::Palette, L"Copy " + FormatHslColor(metadata_.swatchColor)));
    items.push_back(sep());
  } else if (metadata_.kind == PinCardKind::QrCard && !metadata_.payloadText.empty()) {
    items.push_back(item(CmdCopyCardText, UiIcon::QrCode, TrDual(L"Copy QR Payload", L"复制二维码内容")));
    if (IsQrUrl(metadata_.payloadText)) {
      items.push_back(item(CmdOpenQrUrl, UiIcon::QrCode, Tr(StrId::PreviewOpenUrl)));
    }
    items.push_back(sep());
  }

  items.push_back(item(CmdCopyImage, UiIcon::Copy, Tr(StrId::ActionCopyImage), L"Ctrl+C"));

  // Copy As submenu
  GlassMenuItem copyAs = item(0, UiIcon::CopyAs, Tr(StrId::ActionCopyAs));
  copyAs.children = {
    item(CmdCopyBase64, UiIcon::CopyAs, Tr(StrId::ActionCopyBase64)),
    item(CmdCopyPath, UiIcon::Folder, Tr(StrId::ActionCopyPath)),
    item(CmdCopyWsl, UiIcon::Monitor, Tr(StrId::ActionCopyWslPath)),
    item(CmdCopyMarkdown, UiIcon::Text, Tr(StrId::ActionCopyMarkdown)),
  };
  items.push_back(std::move(copyAs));
  items.push_back(item(CmdSaveAs, UiIcon::Save, Tr(StrId::ActionSaveAs), L"Ctrl+S"));
  items.push_back(sep());

  // Annotate submenu (Non-destructive AnnotationDocument)
  GlassMenuItem annotate = item(0, UiIcon::EditStage, Tr(StrId::ActionAnnotate));
  annotate.children = {
    item(CmdToolSelect, UiIcon::Select, Tr(StrId::ToolSelect), L"V", editing_ && editTool_ == ToolKind::Select),
    item(CmdToolPen, UiIcon::Pen, Tr(StrId::ToolPen), L"P", editing_ && editTool_ == ToolKind::Pen),
    item(CmdToolHighlighter, UiIcon::Highlighter, Tr(StrId::ToolHighlighter), L"H", editing_ && editTool_ == ToolKind::Highlighter),
    item(CmdToolArrow, UiIcon::Arrow, Tr(StrId::ToolArrow), L"A", editing_ && editTool_ == ToolKind::Arrow),
    item(CmdToolLine, UiIcon::Line, Tr(StrId::ToolLine), L"L", editing_ && editTool_ == ToolKind::Line),
    item(CmdToolRect, UiIcon::ShapeRect, Tr(StrId::ToolShape), L"R", editing_ && editTool_ == ToolKind::Rect),
    item(CmdToolEllipse, UiIcon::Ellipse, Tr(StrId::ModeEllipse), L"", editing_ && editTool_ == ToolKind::Ellipse),
    item(CmdToolStep, UiIcon::StepBadge, Tr(StrId::ToolStep), L"N", editing_ && editTool_ == ToolKind::StepBadge),
    item(CmdToolMosaic, UiIcon::Mosaic, Tr(StrId::ToolPrivacy), L"M", editing_ && editTool_ == ToolKind::Mosaic),
    item(CmdToolBlur, UiIcon::Blur, TrDual(L"Gaussian Blur", L"高斯模糊"), L"", editing_ && editTool_ == ToolKind::GaussianBlur),
    item(CmdToolEraser, UiIcon::Eraser, Tr(StrId::ToolEraser), L"X", editing_ && editTool_ == ToolKind::Eraser),
    sep(),
    item(CmdAutoRedactPii, UiIcon::Redact, Tr(StrId::ToolAutoRedactPii)),
    item(CmdUndo, UiIcon::Undo, Tr(StrId::ActionUndo), L"Ctrl+Z", false, annotations_.CanUndo()),
    item(CmdRedo, UiIcon::Redo, Tr(StrId::ActionRedo), L"Ctrl+Y", false, annotations_.CanRedo()),
  };
  if (editing_) {
    annotate.children.push_back(item(CmdFinishEdit, UiIcon::Check, TrDual(L"Finish Annotating", L"完成标注"), L"Enter"));
  }
  items.push_back(std::move(annotate));

  // Transform submenu
  GlassMenuItem transform = item(0, UiIcon::Repeat, TrDual(L"Transform", L"变换"));
  transform.children = {
    item(CmdRotateCw, UiIcon::Repeat, TrDual(L"Rotate 90° CW", L"顺时针旋转 90°")),
    item(CmdFlipH, UiIcon::Sliders, TrDual(L"Flip Horizontal", L"水平翻转")),
    item(CmdFlipV, UiIcon::Sliders, TrDual(L"Flip Vertical", L"垂直翻转")),
    sep(),
    item(CmdResetZoom, UiIcon::Region, TrDual(L"Reset Zoom (100%)", L"重置缩放 (100%)"), L"0"),
  };
  items.push_back(std::move(transform));

  items.push_back(item(CmdBeautify, UiIcon::Beautify, Tr(StrId::ActionBeautify), L"B"));
  items.push_back(item(CmdToggleOcr, UiIcon::Ocr, TrDual(L"Live OCR Selection", L"贴图划词 OCR"), L"O", ocrActive_));
  items.push_back(item(CmdOpenOcrAiSheet, UiIcon::Sparkles, TrDual(L"OCR / AI Vision / QR Studio…", L"打开 OCR / AI 视觉 / 二维码…")));
  items.push_back(sep());

  // Appearance & Window Modes submenu
  GlassMenuItem appearance = item(0, UiIcon::Opacity, TrDual(L"Display & Mode", L"显示与模式"));
  const int curPct = static_cast<int>(std::lround(opacity_ * 100.0 / 255.0));
  appearance.children = {
    item(CmdToggleGhost, UiIcon::Ghost, Tr(StrId::PinGhostMode), L"F3", ghostMode_),
    item(CmdToggleCollapse, UiIcon::Collapse,
         collapsed_ ? Tr(StrId::PinExpand) : Tr(StrId::PinCollapse), L"DblClick", collapsed_),
    sep(),
    item(CmdToggleBorder, UiIcon::ShapeRect, TrDual(L"Show Border", L"显示边框"), L"", showBorder_),
    item(CmdToggleShadow, UiIcon::Sparkles, TrDual(L"Window Shadow", L"窗口阴影"), L"", showShadow_),
    sep(),
    item(CmdOpacity100, UiIcon::Opacity, TrDual(L"Opacity 100%", L"不透明度 100%"), L"", curPct >= 95),
    item(CmdOpacity80, UiIcon::Opacity, TrDual(L"Opacity 80%", L"不透明度 80%"), L"", curPct >= 75 && curPct < 95),
    item(CmdOpacity60, UiIcon::Opacity, TrDual(L"Opacity 60%", L"不透明度 60%"), L"", curPct >= 50 && curPct < 75),
    item(CmdOpacity40, UiIcon::Opacity, TrDual(L"Opacity 40%", L"不透明度 40%"), L"", curPct < 50),
  };
  items.push_back(std::move(appearance));

  // Pin Groups submenu
  GlassMenuItem groupsMenu = item(0, UiIcon::ArrangePins, TrDual(L"Pin Groups & Layout", L"贴图分组与排列"));
  groupsMenu.children.push_back(item(CmdUngroup, UiIcon::Pin, TrDual(L"Ungrouped", L"未分组"), L"", group_ < 0));
  for (size_t i = 0; i < g_groups.size(); ++i) {
    GlassMenuItem gi = item(CmdGroupBase + static_cast<UINT>(i), UiIcon::Pin,
                            g_groups[i].name, L"", g_groups[i].id == group_);
    const COLORREF gc = kGroupColors[static_cast<size_t>(g_groups[i].id - 1) % kGroupColors.size()];
    gi.swatchColor = Gdiplus::Color(255, GetRValue(gc), GetGValue(gc), GetBValue(gc));
    groupsMenu.children.push_back(std::move(gi));
  }
  groupsMenu.children.push_back(sep());
  groupsMenu.children.push_back(item(CmdNewGroup, UiIcon::Pin, TrDual(L"New Group…", L"新建分组…"),
                                     L"", false, g_groups.size() < 24));
  groupsMenu.children.push_back(item(CmdRenameGroup, UiIcon::Text, TrDual(L"Rename Current Group…", L"重命名当前分组…"),
                                     L"", false, group_ >= 0));
  groupsMenu.children.push_back(item(CmdDeleteGroup, UiIcon::Trash, TrDual(L"Delete Current Group", L"删除当前分组"),
                                     L"", false, group_ >= 0));
  groupsMenu.children.push_back(sep());
  groupsMenu.children.push_back(item(CmdToggleGroup, UiIcon::TogglePins, TrDual(L"Hide/Show Group", L"隐藏/显示本组"),
                                     L"", false, group_ >= 0));
  groupsMenu.children.push_back(item(CmdTileGroup, UiIcon::ArrangePins, TrDual(L"Tile Group Grid", L"网格平铺本组"),
                                     L"", false, group_ >= 0));
  groupsMenu.children.push_back(item(CmdCascadeGroup, UiIcon::ArrangePins, TrDual(L"Cascade Group", L"层叠排列本组"),
                                     L"", false, group_ >= 0));
  groupsMenu.children.push_back(item(CmdCloseGroup, UiIcon::ClosePins, TrDual(L"Close Group Pins", L"关闭本组贴图"),
                                     L"", false, group_ >= 0));
  groupsMenu.children.push_back(sep());
  groupsMenu.children.push_back(item(CmdTileAll, UiIcon::ArrangePins, TrDual(L"Tile All Pins", L"平铺全部贴图")));
  groupsMenu.children.push_back(item(CmdCascadeAll, UiIcon::ArrangePins, TrDual(L"Cascade All Pins", L"层叠全部贴图")));
  items.push_back(std::move(groupsMenu));

  items.push_back(sep());
  items.push_back(item(CmdClose, UiIcon::Close, TrDual(L"Close Pin", L"关闭贴图"), L"Esc"));

  GlassMenuOptions opts;
  opts.minWidth = 248;
  opts.onCommand = [hwnd = window_](UINT cmd) {
    if (IsWindow(hwnd)) {
      if (auto* self = reinterpret_cast<PinWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA))) {
        self->ExecuteMenuCommand(cmd);
      }
    }
  };
  ShowGlassContextMenu(instance_, window_, screen, std::move(items), std::move(opts));
}

void PinWindow::CopyAsCommand(UINT command) {
  const Image composed = ComposedImage();
  if (command == CmdCopyBase64) {
    const std::wstring uri = EncodePngDataUri(composed);
    if (!uri.empty() && CopyTextToClipboard(window_, uri)) {
      ShowHud(std::wstring(Tr(StrId::PreviewBase64Copied)));
    }
    return;
  }
  const fs::path path = SaveClipboardBridge(composed);
  if (path.empty()) {
    ShowHud(std::wstring(Tr(StrId::PreviewTempFailed)));
    return;
  }
  std::wstring out;
  StrId okId = StrId::PreviewPathCopied;
  if (command == CmdCopyWsl) {
    out = WslPathForWindowsPath(path);
    okId = StrId::PreviewWslCopied;
  } else if (command == CmdCopyMarkdown) {
    std::wstring fwd = path.wstring();
    std::replace(fwd.begin(), fwd.end(), L'\\', L'/');
    out = L"![JJJ](" + fwd + L")";
    okId = StrId::PreviewMarkdownCopied;
  } else {
    out = path.wstring();
  }
  if (!out.empty() && CopyTextToClipboard(window_, out)) {
    ShowHud(std::wstring(Tr(okId)));
  }
}

void PinWindow::SaveAsDialog() {
  const Image composed = ComposedImage();
  FilenameContext ctx;
  ctx.mode = L"pin";
  ctx.width = composed.width;
  ctx.height = composed.height;
  ctx.format = ImageFormat::Png;
  // Fix #6 audit bug: timestamped filename via FormatCaptureFilename + multi-format support
  const std::wstring suggested = FormatCaptureFilename(L"JJJ_{yyyy}-{MM}-{dd}_{HH}-{mm}-{ss}", ctx);

  wchar_t file[MAX_PATH]{};
  wcsncpy_s(file, suggested.c_str(), _TRUNCATE);
  OPENFILENAMEW dialog{sizeof(dialog)};
  dialog.hwndOwner = window_;
  dialog.lpstrFilter =
      L"PNG (*.png)\0*.png\0JPEG (*.jpg)\0*.jpg;*.jpeg\0BMP (*.bmp)\0*.bmp\0TIFF (*.tif)\0*.tif;*.tiff\0\0";
  dialog.nFilterIndex = 1;
  dialog.lpstrFile = file;
  dialog.nMaxFile = _countof(file);
  const fs::path initialDir = captureDirectory_.empty() ? DefaultCaptureDirectory() : captureDirectory_;
  dialog.lpstrInitialDir = initialDir.c_str();
  dialog.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
  dialog.lpstrDefExt = L"png";

  if (GetSaveFileNameW(&dialog)) {
    ImageFormat fmt = ImageFormat::Png;
    if (dialog.nFilterIndex == 2) fmt = ImageFormat::Jpeg;
    else if (dialog.nFilterIndex == 3) fmt = ImageFormat::Bmp;
    else if (dialog.nFilterIndex == 4) fmt = ImageFormat::Tiff;
    else fmt = ParseImageFormat(fs::path(file).extension().wstring());
    if (SaveImage(composed, file, fmt, 92)) {
      ShowHud(std::wstring(TrDual(L"Saved", L"已保存")));
    }
  }
}

void PinWindow::ExecuteMenuCommand(UINT command) {
  switch (command) {
    case CmdToggleOriginal:
      if (translation_ && !translation_->originalImage.empty()) {
        showingOriginal_ = !showingOriginal_;
        RefreshBitmap();
      }
      break;
    case CmdCopyTranslatedText:
      if (translation_ && !translation_->translatedText.empty() &&
          CopyTextToClipboard(window_, translation_->translatedText)) {
        ShowHud(std::wstring(Tr(StrId::CopiedToast)));
      }
      break;
    case CmdCopySourceText:
      if (translation_ && !translation_->sourceText.empty() &&
          CopyTextToClipboard(window_, translation_->sourceText)) {
        ShowHud(std::wstring(Tr(StrId::CopiedToast)));
      }
      break;
    case CmdCopyCardText:
      if (!metadata_.payloadText.empty() && CopyTextToClipboard(window_, metadata_.payloadText)) {
        ShowHud(std::wstring(Tr(StrId::CopiedToast)));
      }
      break;
    case CmdCopyHex:
      if (CopyTextToClipboard(window_, FormatHexColor(metadata_.swatchColor))) {
        ShowHud(FormatHexColor(metadata_.swatchColor));
      }
      break;
    case CmdCopyRgb:
      if (CopyTextToClipboard(window_, FormatRgbColor(metadata_.swatchColor))) {
        ShowHud(std::wstring(Tr(StrId::CopiedToast)));
      }
      break;
    case CmdCopyHsl:
      if (CopyTextToClipboard(window_, FormatHslColor(metadata_.swatchColor))) {
        ShowHud(std::wstring(Tr(StrId::CopiedToast)));
      }
      break;
    case CmdOpenQrUrl:
      OpenUrlSafe(metadata_.payloadText);
      break;
    case CmdCopyImage:
      if (CopyImageToClipboard(window_, ComposedImage())) {
        ShowHud(std::wstring(Tr(StrId::PreviewImageCopied)));
      } else {
        ShowHud(std::wstring(Tr(StrId::PreviewClipboardBusy)));
      }
      break;
    case CmdCopyBase64:
    case CmdCopyPath:
    case CmdCopyWsl:
    case CmdCopyMarkdown:
      CopyAsCommand(command);
      break;
    case CmdSaveAs:
      SaveAsDialog();
      break;
    case CmdToolSelect: EnterEditMode(ToolKind::Select); break;
    case CmdToolPen: EnterEditMode(ToolKind::Pen); break;
    case CmdToolHighlighter: EnterEditMode(ToolKind::Highlighter); break;
    case CmdToolArrow: EnterEditMode(ToolKind::Arrow); break;
    case CmdToolLine: EnterEditMode(ToolKind::Line); break;
    case CmdToolRect: EnterEditMode(ToolKind::Rect); break;
    case CmdToolEllipse: EnterEditMode(ToolKind::Ellipse); break;
    case CmdToolStep: EnterEditMode(ToolKind::StepBadge); break;
    case CmdToolMosaic: EnterEditMode(ToolKind::Mosaic); break;
    case CmdToolBlur: EnterEditMode(ToolKind::GaussianBlur); break;
    case CmdToolEraser: EnterEditMode(ToolKind::Eraser); break;
    case CmdUndo:
      if (annotations_.Undo()) InvalidateRect(window_, nullptr, FALSE);
      break;
    case CmdRedo:
      if (annotations_.Redo()) InvalidateRect(window_, nullptr, FALSE);
      break;
    case CmdFinishEdit:
      ExitEditMode();
      break;
    case CmdAutoRedactPii: {
      OcrResult res = ocrResult_.ok ? ocrResult_ : RunOcr(ComposedImage(), g_defaultOcrLanguage);
      if (res.ok) {
        ocrResult_ = res;
        const size_t n = annotations_.AutoRedactPii(res.lines, ToolKind::Mosaic,
                                                    editStyle_.privacyStrength);
        ShowHud(n > 0 ? (std::to_wstring(n) + std::wstring(TrDual(L" PII Redacted", L" 处敏感信息已打码")))
                      : std::wstring(TrDual(L"No PII Found", L"未发现敏感信息")));
        InvalidateRect(window_, nullptr, FALSE);
      }
      break;
    }
    case CmdRotateCw: RotateClockwise(); break;
    case CmdFlipH: FlipHorizontal(); break;
    case CmdFlipV: FlipVertical(); break;
    case CmdResetZoom: {
      zoom_ = 1.0;
      RECT rc{};
      GetWindowRect(window_, &rc);
      SyncWindowSize(POINT{(rc.left + rc.right) / 2, (rc.top + rc.bottom) / 2}, true);
      ShowHud(L"100%");
      break;
    }
    case CmdBeautify:
      if (g_callbacks.onBeautify) {
        RECT rc{};
        GetWindowRect(window_, &rc);
        g_callbacks.onBeautify(ComposedImage(), rc);
      }
      break;
    case CmdToggleOcr:
      ToggleOcrOverlay();
      break;
    case CmdOpenOcrAiSheet: {
      const Image composed = ComposedImage();
      const auto optOcr = ocrResult_.ok ? std::optional<OcrResult>(ocrResult_) : std::nullopt;
      const auto optQr = qrResult_.ok ? std::optional<QrDecodeResult>(qrResult_) : std::nullopt;
      if (g_callbacks.onOpenOcrAiSheet) {
        g_callbacks.onOpenOcrAiSheet(composed, optOcr, optQr);
      } else {
        OcrAiSheetOptions opts;
        opts.ocrLanguage = g_defaultOcrLanguage;
        opts.precomputedOcr = optOcr;
        opts.precomputedQr = optQr;
        opts.saveDirectory = captureDirectory_;
        OcrAiSheetCallbacks sheetCbs;
        sheetCbs.onPinText = [inst = instance_, dir = captureDirectory_](
            std::wstring_view text, std::wstring_view title) {
          PinWindow::CreateTextCard(inst, text, title, std::nullopt, dir);
        };
        sheetCbs.onPinImage = [inst = instance_, dir = captureDirectory_](
            const Image& img, std::wstring_view) {
          const POINT origin = DefaultPinOrigin(img.width, img.height);
          PinWindow::Create(inst, img, RECT{origin.x, origin.y, origin.x + img.width, origin.y + img.height}, dir);
        };
        sheetCbs.onOpenUrl = g_callbacks.onOpenUrl;
        OcrAiSheet::Show(instance_, window_, composed, std::move(opts), std::move(sheetCbs));
      }
      break;
    }
    case CmdToggleGhost: SetGhostMode(!ghostMode_); break;
    case CmdToggleCollapse: ToggleCollapsed(); break;
    case CmdToggleBorder: SetBorderVisible(!showBorder_); break;
    case CmdToggleShadow: SetShadowVisible(!showShadow_); break;
    case CmdOpacity100: SetOpacity(255, true); break;
    case CmdOpacity80: SetOpacity(204, true); break;
    case CmdOpacity60: SetOpacity(153, true); break;
    case CmdOpacity40: SetOpacity(102, true); break;
    case CmdUngroup: SetGroup(-1); break;
    case CmdNewGroup:
      if (auto name = PromptGroupName(instance_, window_, TrDual(L"New Pin Group", L"新建贴图分组"))) {
        const bool duplicate = std::any_of(g_groups.begin(), g_groups.end(),
            [&](const PinGroupDefinition& g) { return _wcsicmp(g.name.c_str(), name->c_str()) == 0; });
        if (duplicate) {
          MessageBoxW(window_, std::wstring(TrDual(L"A group with this name already exists.",
                                                   L"已经存在同名分组。")).c_str(),
                      std::wstring(BrandName()).c_str(), MB_OK | MB_ICONWARNING);
        } else {
          const int id = g_nextGroupId++;
          g_groups.push_back({id, std::move(*name)});
          SetGroup(id);
          PersistGroups();
        }
      }
      break;
    case CmdRenameGroup:
      if (PinGroupDefinition* group = FindGroup(group_)) {
        const int groupId = group->id;
        if (auto name = PromptGroupName(instance_, window_,
                                        TrDual(L"Rename Pin Group", L"重命名贴图分组"), group->name)) {
          const bool duplicate = std::any_of(g_groups.begin(), g_groups.end(),
              [&](const PinGroupDefinition& value) {
                return value.id != groupId && _wcsicmp(value.name.c_str(), name->c_str()) == 0;
              });
          if (duplicate) {
            MessageBoxW(window_, std::wstring(TrDual(L"A group with this name already exists.",
                                                     L"已经存在同名分组。")).c_str(),
                        std::wstring(BrandName()).c_str(), MB_OK | MB_ICONWARNING);
          } else if (PinGroupDefinition* current = FindGroup(groupId)) {
            current->name = std::move(*name);
            PersistGroups();
          }
        }
      }
      break;
    case CmdDeleteGroup:
      if (PinGroupDefinition* group = FindGroup(group_)) {
        const int id = group->id;
        const std::wstring prompt = IsChinese()
            ? (L"删除分组“" + group->name + L"”？\n组内贴图会保留并变为未分组。")
            : (L"Delete group \"" + group->name + L"\"?\nPins will remain open and become ungrouped.");
        if (MessageBoxW(window_, prompt.c_str(), std::wstring(BrandName()).c_str(),
                        MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES) {
          for (PinWindow* pin : pins_) {
            if (pin->group_ == id) {
              pin->group_ = -1;
              InvalidateRect(pin->window_, nullptr, FALSE);
            }
          }
          std::erase_if(g_groups, [id](const PinGroupDefinition& value) { return value.id == id; });
          PersistGroups();
        }
      }
      break;
    case CmdToggleGroup: ToggleGroup(group_); break;
    case CmdTileGroup: TileGroup(group_); break;
    case CmdCascadeGroup: CascadeGroup(group_); break;
    case CmdCloseGroup: CloseGroup(group_); break;
    case CmdTileAll: TileAll(); break;
    case CmdCascadeAll: CascadeAll(); break;
    case CmdClose: DestroyWindow(window_); break;
    default:
      if (command >= CmdGroupBase &&
          command < CmdGroupBase + static_cast<UINT>(g_groups.size())) {
        SetGroup(g_groups[command - CmdGroupBase].id);
      }
      break;
  }
}

LRESULT CALLBACK PinWindow::WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
  auto* self = reinterpret_cast<PinWindow*>(GetWindowLongPtrW(window, GWLP_USERDATA));
  if (message == WM_NCCREATE) {
    self = static_cast<PinWindow*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
    self->window_ = window;
    SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
  }
  if (!self) return DefWindowProcW(window, message, wParam, lParam);
  LRESULT result = self->Handle(message, wParam, lParam);
  if (message == WM_NCDESTROY) {
    SetWindowLongPtrW(window, GWLP_USERDATA, 0);
    delete self;
  }
  return result;
}

LRESULT PinWindow::Handle(UINT message, WPARAM wParam, LPARAM lParam) {
  switch (message) {
    case WM_PAINT:
      Paint();
      return 0;
    case WM_ERASEBKGND:
      return 1;
    case WM_COMMAND:
      ExecuteMenuCommand(LOWORD(wParam));
      return 0;
    case WM_NCHITTEST: {
      if (editing_ || ocrActive_) return HTCLIENT;
      POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
      ScreenToClient(window_, &pt);
      if (hoverBarVisible_ && PtInRect(&toolbarRect_, pt)) return HTCLIENT;
      return HTCAPTION;
    }
    case WM_NCMOUSEMOVE: {
      if (!mouseInside_) {
        mouseInside_ = true;
        if (!collapsed_ && !ghostMode_ && g_defaultShowHoverBar) {
          SetTimer(window_, kTimerHoverDelay, 120, nullptr);
        }
      }
      TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE | TME_NONCLIENT, window_, 0};
      TrackMouseEvent(&tme);
      return DefWindowProcW(window_, message, wParam, lParam);
    }
    case WM_NCMOUSELEAVE: {
      POINT cursor{};
      GetCursorPos(&cursor);
      RECT winRect{};
      GetWindowRect(window_, &winRect);
      if (!PtInRect(&winRect, cursor)) {
        mouseInside_ = false;
        hoverBarVisible_ = false;
        hoverBtnIndex_ = -1;
        KillTimer(window_, kTimerHoverDelay);
        InvalidateRect(window_, nullptr, FALSE);
      }
      return 0;
    }
    case WM_MOUSELEAVE: {
      POINT cursor{};
      GetCursorPos(&cursor);
      RECT winRect{};
      GetWindowRect(window_, &winRect);
      if (!PtInRect(&winRect, cursor)) {
        mouseInside_ = false;
        hoverBarVisible_ = false;
        hoverBtnIndex_ = -1;
        KillTimer(window_, kTimerHoverDelay);
        InvalidateRect(window_, nullptr, FALSE);
      }
      return 0;
    }
    case WM_TIMER:
      if (wParam == kTimerHoverDelay) {
        KillTimer(window_, kTimerHoverDelay);
        if (mouseInside_ && !collapsed_ && !ghostMode_ && g_defaultShowHoverBar) {
          hoverBarVisible_ = true;
          InvalidateRect(window_, nullptr, FALSE);
        }
      } else if (wParam == kTimerHudFade) {
        const ULONGLONG elapsed = GetTickCount64() - hudStartMs_;
        if (elapsed >= 950) {
          hudAlpha_ = 0;
          KillTimer(window_, kTimerHudFade);
        } else if (elapsed > 550) {
          const double t = 1.0 - static_cast<double>(elapsed - 550) / 400.0;
          hudAlpha_ = static_cast<BYTE>(std::clamp(std::lround(240.0 * t), 0L, 240L));
        }
        InvalidateRect(window_, nullptr, FALSE);
      }
      return 0;
    case kMsgPinOcrDone: {
      std::unique_ptr<PinOcrPayload> payload(reinterpret_cast<PinOcrPayload*>(lParam));
      ocrScanning_ = false;
      if (payload) {
        ocrResult_ = std::move(payload->ocr);
        qrResult_ = std::move(payload->qr);
        if (ocrResult_.ok && !ocrResult_.lines.empty()) {
          ShowHud(std::to_wstring(ocrResult_.lines.size()) +
                  std::wstring(TrDual(L" lines", L" 行文字")));
        } else if (qrResult_.ok) {
          ShowHud(std::wstring(Tr(StrId::PreviewQrDetected)));
        } else {
          ShowHud(std::wstring(TrDual(L"No text found", L"未检测到文字")));
        }
      }
      InvalidateRect(window_, nullptr, FALSE);
      return 0;
    }
    case WM_MOUSEWHEEL: {
      const int delta = GET_WHEEL_DELTA_WPARAM(wParam);
      if (GetKeyState(VK_CONTROL) & 0x8000) {
        AdjustOpacity(delta > 0 ? 13 : -13);
      } else {
        POINT anchor{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        ResizeBy(delta > 0 ? 1.1 : (1.0 / 1.1), anchor);
      }
      return 0;
    }
    case WM_LBUTTONDOWN: {
      POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
      SetFocus(window_);

      // Hover toolbar buttons take precedence
      if (hoverBarVisible_ && PtInRect(&toolbarRect_, pt)) {
        for (const auto& btn : toolbarButtons_) {
          if (PtInRect(&btn.rect, pt)) {
            ExecuteMenuCommand(btn.command);
            return 0;
          }
        }
      }

      // Live OCR overlay clicks & drag selection
      if (ocrActive_) {
        if (qrResult_.ok) {
          if (qrResult_.isUrl && PtInRect(&qrOpenBtnRect_, pt)) {
            OpenUrlSafe(qrResult_.text);
            return 0;
          }
          if (PtInRect(&qrCopyBtnRect_, pt)) {
            if (CopyTextToClipboard(window_, qrResult_.text)) ShowHud(std::wstring(Tr(StrId::PreviewQrCopied)));
            return 0;
          }
        }
        if (PtInRect(&ocrMiniBarRect_, pt)) {
          if (PtInRect(&ocrBtnCopyRect_, pt)) {
            std::wstring text = CollectSelectedOcrText();
            if (text.empty()) text = FormatOcrPlain(ocrResult_);
            if (!text.empty() && CopyTextToClipboard(window_, text)) {
              ShowHud(std::wstring(Tr(StrId::CopiedToast)));
            }
          } else if (PtInRect(&ocrBtnTsvRect_, pt)) {
            const std::wstring tsv = FormatOcrTableTsv(ocrResult_);
            if (!tsv.empty() && CopyTextToClipboard(window_, tsv)) {
              ShowHud(std::wstring(TrDual(L"TSV copied", L"已复制表格 TSV")));
            }
          } else if (PtInRect(&ocrBtnStudioRect_, pt)) {
            ExecuteMenuCommand(CmdOpenOcrAiSheet);
          } else if (PtInRect(&ocrBtnDoneRect_, pt)) {
            ocrActive_ = false;
            InvalidateRect(window_, nullptr, FALSE);
          }
          return 0;
        }
        ocrSelecting_ = true;
        ocrSelStart_ = ocrSelEnd_ = pt;
        SetCapture(window_);
        InvalidateRect(window_, nullptr, FALSE);
        return 0;
      }

      // Non-destructive inline vector annotation
      if (editing_) {
        const POINT imgPt = ClientToImagePoint(pt);
        editStartImg_ = editLastImg_ = imgPt;
        if (editTool_ == ToolKind::Eraser) {
          if (uint64_t hit = annotations_.HitTest(imgPt, 10)) {
            annotations_.Remove(hit);
            InvalidateRect(window_, nullptr, FALSE);
          }
          editDragging_ = true;
          SetCapture(window_);
          return 0;
        }
        if (editTool_ == ToolKind::Select) {
          const uint64_t selId = annotations_.SelectedId();
          if (selId != 0) {
            const int hIdx = annotations_.HitTestHandle(selId, imgPt, 10);
            if (hIdx >= 0) {
              activeDragId_ = selId;
              activeDragHandle_ = hIdx;
              editDragging_ = true;
              annotations_.BeginTransaction();
              SetCapture(window_);
              return 0;
            }
          }
          const uint64_t hit = annotations_.HitTest(imgPt, 10);
          annotations_.Select(hit);
          if (hit != 0) {
            activeDragId_ = hit;
            activeDragHandle_ = -1;
            editDragging_ = true;
            annotations_.BeginTransaction();
            SetCapture(window_);
          }
          InvalidateRect(window_, nullptr, FALSE);
          return 0;
        }
        if (editTool_ == ToolKind::StepBadge) {
          AnnotationObject obj;
          obj.kind = ToolKind::StepBadge;
          obj.style = editStyle_;
          obj.stepNumber = annotations_.NextStepNumber();
          obj.bounds = RECT{imgPt.x - 16, imgPt.y - 16, imgPt.x + 16, imgPt.y + 16};
          obj.points = {imgPt};
          annotations_.Add(std::move(obj));
          InvalidateRect(window_, nullptr, FALSE);
          return 0;
        }

        AnnotationObject obj;
        obj.kind = editTool_;
        obj.style = editStyle_;
        if (editTool_ == ToolKind::Highlighter) {
          obj.style.opacity = 110;
          obj.style.strokeWidth = std::max(14.0f, editStyle_.strokeWidth * 3.0f);
        }
        obj.points = {imgPt, imgPt};
        obj.bounds = RECT{imgPt.x, imgPt.y, imgPt.x + 1, imgPt.y + 1};
        annotations_.BeginTransaction();
        activeDragId_ = annotations_.Add(std::move(obj));
        editDragging_ = true;
        SetCapture(window_);
        InvalidateRect(window_, nullptr, FALSE);
        return 0;
      }
      return 0;
    }
    case WM_MOUSEMOVE: {
      POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
      if (!mouseInside_) {
        mouseInside_ = true;
        if (!collapsed_ && !ghostMode_ && g_defaultShowHoverBar) {
          SetTimer(window_, kTimerHoverDelay, 120, nullptr);
        }
      }
      TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, window_, 0};
      TrackMouseEvent(&tme);

      // Track hover toolbar button highlight
      if (hoverBarVisible_) {
        int nextBtn = -1;
        for (size_t i = 0; i < toolbarButtons_.size(); ++i) {
          if (PtInRect(&toolbarButtons_[i].rect, pt)) {
            nextBtn = static_cast<int>(i);
            break;
          }
        }
        if (nextBtn != hoverBtnIndex_) {
          hoverBtnIndex_ = nextBtn;
          InvalidateRect(window_, nullptr, FALSE);
        }
      }

      if (ocrActive_ && ocrSelecting_) {
        ocrSelEnd_ = pt;
        InvalidateRect(window_, nullptr, FALSE);
        return 0;
      }

      if (editing_ && editDragging_) {
        const POINT imgPt = ClientToImagePoint(pt);
        if (editTool_ == ToolKind::Eraser) {
          if (uint64_t hit = annotations_.HitTest(imgPt, 10)) {
            annotations_.Remove(hit);
            InvalidateRect(window_, nullptr, FALSE);
          }
        } else if (editTool_ == ToolKind::Select && activeDragId_ != 0) {
          if (activeDragHandle_ >= 0) {
            if (const AnnotationObject* existing = annotations_.Find(activeDragId_)) {
              RECT b = existing->bounds;
              if (activeDragHandle_ == 0 || activeDragHandle_ == 6 || activeDragHandle_ == 7) b.left = imgPt.x;
              if (activeDragHandle_ == 2 || activeDragHandle_ == 3 || activeDragHandle_ == 4) b.right = imgPt.x;
              if (activeDragHandle_ == 0 || activeDragHandle_ == 1 || activeDragHandle_ == 2) b.top = imgPt.y;
              if (activeDragHandle_ == 4 || activeDragHandle_ == 5 || activeDragHandle_ == 6) b.bottom = imgPt.y;
              annotations_.Resize(activeDragId_, NormalizeRect(POINT{b.left, b.top}, POINT{b.right, b.bottom}));
            }
          } else {
            annotations_.Move(activeDragId_, imgPt.x - editLastImg_.x, imgPt.y - editLastImg_.y);
          }
          editLastImg_ = imgPt;
          InvalidateRect(window_, nullptr, FALSE);
        } else if (activeDragId_ != 0) {
          if (const AnnotationObject* cur = annotations_.Find(activeDragId_)) {
            AnnotationObject updated = *cur;
            if (editTool_ == ToolKind::Pen || editTool_ == ToolKind::Highlighter) {
              updated.points.push_back(imgPt);
            } else if (editTool_ == ToolKind::Arrow || editTool_ == ToolKind::DoubleArrow ||
                       editTool_ == ToolKind::Line) {
              updated.points = {editStartImg_, imgPt};
            }
            updated.bounds = NormalizeRect(editStartImg_, imgPt);
            annotations_.Update(activeDragId_, updated);
            InvalidateRect(window_, nullptr, FALSE);
          }
        }
      }
      return 0;
    }
    case WM_LBUTTONUP:
      if (ocrActive_ && ocrSelecting_) {
        ocrSelecting_ = false;
        ReleaseCapture();
        InvalidateRect(window_, nullptr, FALSE);
        return 0;
      }
      if (editing_ && editDragging_) {
        editDragging_ = false;
        if (editTool_ != ToolKind::Eraser) annotations_.CommitTransaction();
        activeDragId_ = 0;
        activeDragHandle_ = -1;
        ReleaseCapture();
        InvalidateRect(window_, nullptr, FALSE);
      }
      return 0;
    case WM_RBUTTONUP: {
      POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
      ClientToScreen(window_, &pt);
      ShowMenu(pt);
      return 0;
    }
    case WM_NCRBUTTONUP: {
      POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
      ShowMenu(pt);
      return 0;
    }
    case WM_LBUTTONDBLCLK:
    case WM_NCLBUTTONDBLCLK:
      if (!editing_ && !ocrActive_) ToggleCollapsed();
      return 0;
    case WM_KEYDOWN: {
      const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
      if (wParam == VK_F3) {
        SetGhostMode(!ghostMode_);
        return 0;
      }
      if (ctrl && wParam == 'C') {
        if (ocrActive_) {
          std::wstring text = CollectSelectedOcrText();
          if (text.empty()) text = FormatOcrPlain(ocrResult_);
          if (!text.empty() && CopyTextToClipboard(window_, text)) {
            ShowHud(std::wstring(Tr(StrId::CopiedToast)));
          }
        } else {
          ExecuteMenuCommand(CmdCopyImage);
        }
        return 0;
      }
      if (ctrl && wParam == 'S') {
        SaveAsDialog();
        return 0;
      }
      if (ctrl && wParam == 'Z' && annotations_.CanUndo()) {
        annotations_.Undo();
        InvalidateRect(window_, nullptr, FALSE);
        return 0;
      }
      if (ctrl && wParam == 'Y' && annotations_.CanRedo()) {
        annotations_.Redo();
        InvalidateRect(window_, nullptr, FALSE);
        return 0;
      }
      if (editing_) {
        if (wParam == VK_DELETE || wParam == VK_BACK) {
          if (uint64_t selId = annotations_.SelectedId()) {
            annotations_.Remove(selId);
            InvalidateRect(window_, nullptr, FALSE);
          }
        } else if (wParam == 'V') EnterEditMode(ToolKind::Select);
        else if (wParam == 'P' || wParam == '1') EnterEditMode(ToolKind::Pen);
        else if (wParam == 'R' || wParam == '2') EnterEditMode(ToolKind::Rect);
        else if (wParam == 'A' || wParam == '3') EnterEditMode(ToolKind::Arrow);
        else if (wParam == 'M' || wParam == '4') EnterEditMode(ToolKind::Mosaic);
        else if (wParam == 'H') EnterEditMode(ToolKind::Highlighter);
        else if (wParam == 'L') EnterEditMode(ToolKind::Line);
        else if (wParam == 'N') EnterEditMode(ToolKind::StepBadge);
        else if (wParam == 'X') EnterEditMode(ToolKind::Eraser);
        else if (wParam == VK_RETURN || wParam == VK_ESCAPE) ExitEditMode();
        return 0;
      }
      if (ocrActive_ && wParam == VK_ESCAPE) {
        ocrActive_ = false;
        InvalidateRect(window_, nullptr, FALSE);
        return 0;
      }
      if (wParam == 'O') { ToggleOcrOverlay(); return 0; }
      if (wParam == 'B') { ExecuteMenuCommand(CmdBeautify); return 0; }
      if (wParam == '0') { ExecuteMenuCommand(CmdResetZoom); return 0; }
      if (wParam == VK_ESCAPE) { DestroyWindow(window_); return 0; }
      return 0;
    }
    case WM_SETCURSOR:
      if (LOWORD(lParam) == HTCLIENT) {
        POINT pt{};
        GetCursorPos(&pt);
        ScreenToClient(window_, &pt);
        if (hoverBarVisible_ && PtInRect(&toolbarRect_, pt)) {
          SetCursor(LoadCursorW(nullptr, IDC_HAND));
          return TRUE;
        }
        if (ocrActive_) {
          if (PtInRect(&ocrMiniBarRect_, pt) || (qrResult_.ok && PtInRect(&qrBannerRect_, pt))) {
            SetCursor(LoadCursorW(nullptr, IDC_HAND));
          } else {
            SetCursor(LoadCursorW(nullptr, IDC_IBEAM));
          }
          return TRUE;
        }
        if (editing_) {
          SetCursor(LoadCursorW(nullptr, editTool_ == ToolKind::Select ? IDC_ARROW : IDC_CROSS));
          return TRUE;
        }
      }
      break;
    case WM_NCDESTROY:
      return DefWindowProcW(window_, message, wParam, lParam);
  }
  return DefWindowProcW(window_, message, wParam, lParam);
}

// ---------------------------------------------------------------------------
// Session Save & Restore (Atomic manifest + PNG files)
// ---------------------------------------------------------------------------

bool PinWindow::SaveSession(const fs::path& directory) {
  std::error_code ec;
  fs::create_directories(directory, ec);
  if (ec) return false;

  // Remove old pin_*.png files before writing fresh snapshot
  for (const auto& entry : fs::directory_iterator(directory, ec)) {
    const std::wstring name = entry.path().filename().wstring();
    if (name.rfind(L"pin_", 0) == 0 && entry.path().extension() == L".png") {
      fs::remove(entry.path(), ec);
    }
  }

  const fs::path manifest = directory / L"pin_session.ini";
  const fs::path staged = directory / L"pin_session.tmp";
  {
    HANDLE file = CreateFileW(staged.c_str(), GENERIC_WRITE, 0, nullptr,
                              CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    const BYTE bom[2] = {0xFF, 0xFE};
    DWORD written = 0;
    WriteFile(file, bom, sizeof(bom), &written, nullptr);
    CloseHandle(file);
  }

  auto writeInt = [&](const wchar_t* sec, const wchar_t* key, int val) {
    WritePrivateProfileStringW(sec, key, std::to_wstring(val).c_str(), staged.c_str());
  };

  int savedCount = 0;
  for (PinWindow* pin : pins_) {
    const Image composed = pin->ComposedImage();
    if (composed.empty()) continue;
    const std::wstring imgName = L"pin_" + std::to_wstring(savedCount) + L".png";
    if (!SavePng(composed, directory / imgName)) continue;

    RECT rc{};
    GetWindowRect(pin->window_, &rc);
    const std::wstring sec = L"pin_" + std::to_wstring(savedCount);
    WritePrivateProfileStringW(sec.c_str(), L"image", imgName.c_str(), staged.c_str());
    writeInt(sec.c_str(), L"left", rc.left);
    writeInt(sec.c_str(), L"top", rc.top);
    writeInt(sec.c_str(), L"right", rc.right);
    writeInt(sec.c_str(), L"bottom", rc.bottom);
    writeInt(sec.c_str(), L"restoreLeft", pin->restoreRect_.left);
    writeInt(sec.c_str(), L"restoreTop", pin->restoreRect_.top);
    writeInt(sec.c_str(), L"restoreRight", pin->restoreRect_.right);
    writeInt(sec.c_str(), L"restoreBottom", pin->restoreRect_.bottom);
    writeInt(sec.c_str(), L"zoomPermille", static_cast<int>(std::lround(pin->zoom_ * 1000.0)));
    writeInt(sec.c_str(), L"opacity", pin->opacity_);
    writeInt(sec.c_str(), L"group", pin->group_);
    writeInt(sec.c_str(), L"collapsed", pin->collapsed_ ? 1 : 0);
    writeInt(sec.c_str(), L"border", pin->showBorder_ ? 1 : 0);
    writeInt(sec.c_str(), L"shadow", pin->showShadow_ ? 1 : 0);
    writeInt(sec.c_str(), L"kind", static_cast<int>(pin->metadata_.kind));
    writeInt(sec.c_str(), L"color", static_cast<int>(pin->metadata_.swatchColor));
    WritePrivateProfileStringW(sec.c_str(), L"title", pin->metadata_.title.c_str(), staged.c_str());
    ++savedCount;
  }

  writeInt(L"session", L"count", savedCount);
  WritePrivateProfileStringW(nullptr, nullptr, nullptr, staged.c_str());
  return MoveFileExW(staged.c_str(), manifest.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE;
}

size_t PinWindow::RestoreSession(HINSTANCE instance, const fs::path& directory,
                                 fs::path captureDirectory) {
  const fs::path manifest = directory / L"pin_session.ini";
  std::error_code ec;
  if (!fs::exists(manifest, ec)) return 0;

  const int count = GetPrivateProfileIntW(L"session", L"count", 0, manifest.c_str());
  size_t restored = 0;
  for (int i = 0; i < count && i < 64; ++i) {
    const std::wstring sec = L"pin_" + std::to_wstring(i);
    wchar_t imgBuf[MAX_PATH]{};
    GetPrivateProfileStringW(sec.c_str(), L"image", L"", imgBuf, _countof(imgBuf), manifest.c_str());
    if (imgBuf[0] == L'\0') continue;

    Image img = LoadImageFile(directory / imgBuf);
    if (img.empty()) continue;

    const RECT rc{
      static_cast<LONG>(GetPrivateProfileIntW(sec.c_str(), L"left", 100, manifest.c_str())),
      static_cast<LONG>(GetPrivateProfileIntW(sec.c_str(), L"top", 100, manifest.c_str())),
      static_cast<LONG>(GetPrivateProfileIntW(sec.c_str(), L"right", 100 + img.width, manifest.c_str())),
      static_cast<LONG>(GetPrivateProfileIntW(sec.c_str(), L"bottom", 100 + img.height, manifest.c_str()))
    };
    PinMetadata meta;
    meta.kind = static_cast<PinCardKind>(GetPrivateProfileIntW(sec.c_str(), L"kind", 0, manifest.c_str()));
    meta.swatchColor = static_cast<COLORREF>(GetPrivateProfileIntW(sec.c_str(), L"color", 0, manifest.c_str()));
    wchar_t titleBuf[256]{};
    GetPrivateProfileStringW(sec.c_str(), L"title", L"", titleBuf, _countof(titleBuf), manifest.c_str());
    meta.title = titleBuf;

    auto* pin = new PinWindow(instance, std::move(img), rc, captureDirectory, std::nullopt, std::move(meta));
    pin->zoom_ = std::clamp(GetPrivateProfileIntW(sec.c_str(), L"zoomPermille", 1000, manifest.c_str()) / 1000.0,
                            0.15, 8.0);
    pin->opacity_ = static_cast<BYTE>(std::clamp(
        static_cast<int>(GetPrivateProfileIntW(sec.c_str(), L"opacity", 255, manifest.c_str())), 51, 255));
    pin->showBorder_ = GetPrivateProfileIntW(sec.c_str(), L"border", 1, manifest.c_str()) != 0;
    pin->showShadow_ = GetPrivateProfileIntW(sec.c_str(), L"shadow", 1, manifest.c_str()) != 0;
    pin->group_ = GetPrivateProfileIntW(sec.c_str(), L"group", -1, manifest.c_str());
    if (pin->group_ >= 0 && !FindGroup(pin->group_)) pin->group_ = -1;

    if (!pin->Show()) {
      delete pin;
      continue;
    }

    SetWindowPos(pin->window_, HWND_TOPMOST, rc.left, rc.top,
                 std::max(32, RectWidth(rc)), std::max(32, RectHeight(rc)),
                 SWP_NOACTIVATE | SWP_NOCOPYBITS);
    if (GetPrivateProfileIntW(sec.c_str(), L"collapsed", 0, manifest.c_str()) != 0) {
      pin->restoreRect_ = RECT{
        static_cast<LONG>(GetPrivateProfileIntW(sec.c_str(), L"restoreLeft", rc.left, manifest.c_str())),
        static_cast<LONG>(GetPrivateProfileIntW(sec.c_str(), L"restoreTop", rc.top, manifest.c_str())),
        static_cast<LONG>(GetPrivateProfileIntW(sec.c_str(), L"restoreRight", rc.left + pin->image_.width, manifest.c_str())),
        static_cast<LONG>(GetPrivateProfileIntW(sec.c_str(), L"restoreBottom", rc.top + pin->image_.height, manifest.c_str()))
      };
      pin->restoreZoom_ = pin->zoom_;
      pin->collapsed_ = true;
      ApplyWindowCornerPreference(pin->window_, WindowCornerStyle::Round);
      InvalidateRect(pin->window_, nullptr, FALSE);
    }
    ++restored;
  }
  return restored;
}

// ---------------------------------------------------------------------------
// PinManager Facade & Rich Card Renderers (Text/Code Card & Color Swatch Card)
// ---------------------------------------------------------------------------

Image PinManager::RenderTextCardImage(std::wstring_view text, std::wstring_view title, int targetWidth) {
  if (text.empty()) return {};
  const bool isCode = LooksLikeCode(text);
  const int width = std::clamp(targetWidth, 260, 760);
  const int padX = 20;
  const int padTop = 16;
  const int headerH = 28;
  const int padBottom = 18;
  const float bodyW = static_cast<float>(width - padX * 2);

  std::wstring body(text);
  if (body.size() > 2400) {
    body.resize(2397);
    body += L"...";
  }

  // Measure wrapped text height via scratch bitmap
  Gdiplus::Bitmap probe(16, 16, PixelFormat32bppARGB);
  Gdiplus::Graphics measureG(&probe);
  Gdiplus::Font bodyFont(isCode ? MonoFontFamily() : UiFontFamily(),
                         isCode ? 12.5f : 13.5f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
  Gdiplus::StringFormat wrapFmt;
  wrapFmt.SetAlignment(Gdiplus::StringAlignmentNear);
  wrapFmt.SetLineAlignment(Gdiplus::StringAlignmentNear);
  wrapFmt.SetTrimming(Gdiplus::StringTrimmingEllipsisWord);
  Gdiplus::RectF measured{};
  measureG.MeasureString(body.c_str(), static_cast<INT>(body.size()), &bodyFont,
                         Gdiplus::RectF(0.0f, 0.0f, bodyW, 560.0f), &wrapFmt, &measured);
  const int bodyH = std::clamp(static_cast<int>(std::ceil(measured.Height)) + 8, 44, 560);
  const int height = padTop + headerH + 10 + bodyH + padBottom;

  Image card;
  card.width = width;
  card.height = height;
  card.pixels.assign(static_cast<size_t>(width) * static_cast<size_t>(height) * 4, 0u);

  Gdiplus::Bitmap canvas(width, height, card.stride(), PixelFormat32bppARGB, card.pixels.data());
  if (canvas.GetLastStatus() != Gdiplus::Ok) return {};

  Gdiplus::Graphics g(&canvas);
  g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
  g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);

  const Theme& theme = CurrentTheme();
  Gdiplus::LinearGradientBrush bg(
      Gdiplus::PointF(0.0f, 0.0f),
      Gdiplus::PointF(static_cast<float>(width), static_cast<float>(height)),
      OpaqueColor(theme.bgGradientStart), OpaqueColor(theme.bgGradientEnd));
  g.FillRectangle(&bg, 0, 0, width, height);

  // Subtle top accent hairline
  Gdiplus::SolidBrush topAccent(theme.accentPrimary);
  g.FillRectangle(&topAccent, 0, 0, width, 3);

  // Header
  DrawBrandMark(g, Gdiplus::RectF(static_cast<float>(padX), static_cast<float>(padTop + 3), 18.0f, 18.0f), theme);
  const std::wstring heading = !title.empty() ? std::wstring(title)
      : std::wstring(isCode ? TrDual(L"Code Snippet", L"代码贴片") : TrDual(L"Pinned Note", L"文本便签"));
  DrawSimpleLabel(g, heading,
                  Gdiplus::RectF(static_cast<float>(padX + 26), static_cast<float>(padTop),
                                 bodyW - 76.0f, static_cast<float>(headerH)),
                  12.5f, theme.textPrimary, Gdiplus::FontStyleBold);

  const std::wstring badge = isCode ? L"CODE" : L"NOTE";
  Gdiplus::RectF badgeR(static_cast<float>(width - padX - 46), static_cast<float>(padTop + 4), 46.0f, 18.0f);
  auto bp = CreateThemePath(badgeR, 5.0f, theme.chamfered);
  Gdiplus::SolidBrush badgeBg(theme.surfaceHover);
  g.FillPath(&badgeBg, bp.get());
  DrawSimpleLabel(g, badge, badgeR, 9.5f, theme.textAccent,
                  Gdiplus::FontStyleBold, Gdiplus::StringAlignmentCenter, MonoFontFamily());

  Gdiplus::Pen sep(theme.borderSubtle, 1.0f);
  g.DrawLine(&sep, static_cast<float>(padX), static_cast<float>(padTop + headerH + 2),
             static_cast<float>(width - padX), static_cast<float>(padTop + headerH + 2));

  // Code card inset panel
  const float bodyY = static_cast<float>(padTop + headerH + 10);
  if (isCode) {
    Gdiplus::RectF codeBox(static_cast<float>(padX - 6), bodyY - 4.0f,
                           bodyW + 12.0f, static_cast<float>(bodyH + 8));
    auto cp = CreateThemePath(codeBox, 8.0f, theme.chamfered);
    Gdiplus::SolidBrush codeBg(theme.surfaceInput);
    g.FillPath(&codeBg, cp.get());
  }

  Gdiplus::SolidBrush textBrush(theme.textPrimary);
  g.DrawString(body.c_str(), static_cast<INT>(body.size()), &bodyFont,
               Gdiplus::RectF(static_cast<float>(padX), bodyY, bodyW, static_cast<float>(bodyH)),
               &wrapFmt, &textBrush);
  return card;
}

Image PinManager::RenderColorSwatchImage(COLORREF color, std::wstring_view label, int targetWidth) {
  const int width = std::clamp(targetWidth, 220, 420);
  const int swatchH = 104;
  const int infoH = 92;
  const int height = swatchH + infoH;

  Image card;
  card.width = width;
  card.height = height;
  card.pixels.assign(static_cast<size_t>(width) * static_cast<size_t>(height) * 4, 0u);

  Gdiplus::Bitmap canvas(width, height, card.stride(), PixelFormat32bppARGB, card.pixels.data());
  if (canvas.GetLastStatus() != Gdiplus::Ok) return {};

  Gdiplus::Graphics g(&canvas);
  g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
  g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);

  const Theme& theme = CurrentTheme();
  const Gdiplus::Color swatchCol(255, GetRValue(color), GetGValue(color), GetBValue(color));
  Gdiplus::SolidBrush swatchBrush(swatchCol);
  g.FillRectangle(&swatchBrush, 0, 0, width, swatchH);

  // Pick high-contrast overlay text on swatch via WCAG luminance
  const Gdiplus::Color white(255, 255, 255, 255);
  const Gdiplus::Color dark(255, 14, 18, 26);
  const Gdiplus::Color onSwatch = ContrastRatio(white, swatchCol) >= ContrastRatio(dark, swatchCol)
      ? white : dark;

  const std::wstring hex = FormatHexColor(color);
  DrawSimpleLabel(g, hex, Gdiplus::RectF(16.0f, 14.0f, static_cast<float>(width - 32), 28.0f),
                  20.0f, onSwatch, Gdiplus::FontStyleBold,
                  Gdiplus::StringAlignmentNear, MonoFontFamily());
  if (!label.empty()) {
    DrawSimpleLabel(g, label, Gdiplus::RectF(16.0f, 44.0f, static_cast<float>(width - 32), 18.0f),
                    11.5f, onSwatch);
  }

  // Lower themed info panel showing HEX / RGB / HSL
  Gdiplus::LinearGradientBrush infoBg(
      Gdiplus::PointF(0.0f, static_cast<float>(swatchH)),
      Gdiplus::PointF(static_cast<float>(width), static_cast<float>(height)),
      OpaqueColor(theme.bgGradientStart), OpaqueColor(theme.bgGradientEnd));
  g.FillRectangle(&infoBg, 0, swatchH, width, infoH);

  const auto drawRow = [&](int rowIdx, std::wstring_view tag, std::wstring_view val) {
    const float y = static_cast<float>(swatchH + 10 + rowIdx * 24);
    DrawSimpleLabel(g, tag, Gdiplus::RectF(16.0f, y, 42.0f, 20.0f),
                    10.5f, theme.textMuted, Gdiplus::FontStyleBold,
                    Gdiplus::StringAlignmentNear, MonoFontFamily());
    DrawSimpleLabel(g, val, Gdiplus::RectF(60.0f, y, static_cast<float>(width - 76), 20.0f),
                    11.5f, theme.textPrimary, Gdiplus::FontStyleRegular,
                    Gdiplus::StringAlignmentNear, MonoFontFamily());
  };
  drawRow(0, L"HEX", hex);
  drawRow(1, L"RGB", FormatRgbColor(color));
  drawRow(2, L"HSL", FormatHslColor(color));
  return card;
}

void PinManager::SetCallbacks(PinCallbacks callbacks) { PinWindow::SetCallbacks(std::move(callbacks)); }
void PinManager::SetDefaults(bool showHoverBar, bool showShadow, std::wstring ocrLanguage) {
  PinWindow::SetDefaults(showHoverBar, showShadow, std::move(ocrLanguage));
}
void PinManager::ConfigureGroups(std::wstring_view serialized, std::function<void(std::wstring)> changed) {
  PinWindow::ConfigureGroups(serialized, std::move(changed));
}
bool PinManager::PinImage(HINSTANCE instance, Image image, const RECT& screenRect,
                          fs::path captureDirectory, std::optional<PinTranslation> translation) {
  return PinWindow::Create(instance, std::move(image), screenRect,
                           std::move(captureDirectory), std::move(translation));
}
bool PinManager::PinTextCard(HINSTANCE instance, std::wstring_view text, std::wstring_view title,
                             std::optional<POINT> screenPos, fs::path captureDirectory) {
  return PinWindow::CreateTextCard(instance, text, title, screenPos, std::move(captureDirectory));
}
bool PinManager::PinColorSwatch(HINSTANCE instance, COLORREF color, std::wstring_view label,
                                std::optional<POINT> screenPos, fs::path captureDirectory) {
  return PinWindow::CreateColorSwatch(instance, color, label, screenPos, std::move(captureDirectory));
}
bool PinManager::PinQrCard(HINSTANCE instance, std::wstring_view text,
                           std::optional<POINT> screenPos, fs::path captureDirectory) {
  return PinWindow::CreateQrCard(instance, text, screenPos, std::move(captureDirectory));
}

bool PinManager::PinClipboard(HINSTANCE instance, HWND owner,
                              std::optional<POINT> screenPos, fs::path captureDirectory) {
  if (auto img = ReadClipboardImage(owner); img && !img->empty()) {
    const POINT origin = screenPos ? *screenPos : DefaultPinOrigin(img->width, img->height);
    return PinWindow::Create(instance, std::move(*img),
                             RECT{origin.x, origin.y, origin.x + img->width, origin.y + img->height},
                             std::move(captureDirectory));
  }
  if (auto text = ReadClipboardText(owner); text && !text->empty()) {
    if (auto color = TryParseHexColor(*text)) {
      return PinWindow::CreateColorSwatch(instance, *color, {}, screenPos, std::move(captureDirectory));
    }
    return PinWindow::CreateTextCard(instance, *text, {}, screenPos, std::move(captureDirectory));
  }
  return false;
}

size_t PinManager::Count() { return PinWindow::Count(); }
size_t PinManager::GhostCount() { return PinWindow::GhostCount(); }
bool PinManager::ToggleAll() { return PinWindow::ToggleAll(); }
void PinManager::UnGhostAll() { PinWindow::UnGhostAll(); }
bool PinManager::ToggleGhostAll() { return PinWindow::ToggleGhostAll(); }
void PinManager::TileAll() { PinWindow::TileAll(); }
void PinManager::CascadeAll() { PinWindow::CascadeAll(); }
void PinManager::ArrangeAll() { PinWindow::ArrangeAll(); }
void PinManager::CloseAll() { PinWindow::CloseAll(); }
void PinManager::RefreshThemeAll() { PinWindow::RefreshThemeAll(); }
bool PinManager::SaveSession(const fs::path& directory) { return PinWindow::SaveSession(directory); }
size_t PinManager::RestoreSession(HINSTANCE instance, const fs::path& directory, fs::path captureDirectory) {
  return PinWindow::RestoreSession(instance, directory, std::move(captureDirectory));
}

}  // namespace feather
