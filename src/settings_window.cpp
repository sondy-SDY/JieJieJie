#include "settings_window.h"
#include "ai.h"
#include "beautifier.h"
#include "glass_ui.h"
#include "hotkey.h"
#include "i18n.h"
#include "image.h"
#include "ocr.h"
#include "pin_window.h"
#include "theme.h"

#include <array>
#include <cerrno>
#include <cmath>
#include <dwmapi.h>
#include <iomanip>
#include <random>
#include <sstream>
#include <unordered_map>
#include <uxtheme.h>

#define JJJ_WIDEN2(x) L##x
#define JJJ_WIDEN(x) JJJ_WIDEN2(x)

namespace feather {
namespace {

constexpr wchar_t kSettingsClass[] = L"FeatherShot.Settings";
constexpr wchar_t kContentClass[] = L"FeatherShot.SettingsContent";
constexpr wchar_t kSliderClass[] = L"FeatherShot.SettingsSlider";

constexpr wchar_t kPropTextRole[] = L"JJJ.SettingsTextRole";
constexpr wchar_t kPropButtonHover[] = L"JJJ.SettingsBtnHover";
constexpr wchar_t kPropHotkeyOptional[] = L"JJJ.SettingsHotkeyOpt";

constexpr UINT kMsgAiTestDone = WM_APP + 210;
constexpr UINT kMsgSliderChanged = WM_APP + 211;
constexpr UINT_PTR kTimerTransientStatus = 401;

constexpr int kWindowLogicalW = 960;
constexpr int kWindowLogicalH = 700;
constexpr int kMinLogicalW = 760;
constexpr int kMinLogicalH = 520;
constexpr int kSidebarW = 216;
constexpr int kHeaderH = 78;
constexpr int kFooterH = 62;
constexpr int kContentW = 720;
constexpr int kCardLeft = 24;
constexpr int kCardRight = 696;
constexpr int kInnerLeft = 44;
constexpr int kInnerWidth = 632;

constexpr int kHotkeySlotCount = 12;
constexpr int kRequiredHotkeyCount = 6;
constexpr int kOptionalHotkeyCount = kHotkeySlotCount - kRequiredHotkeyCount;

enum SettingsPage : int {
  PageGeneral = 0,
  PageCapture,
  PageHotkeys,
  PageAnnotation,
  PageRecording,
  PagePinboard,
  PageAiOcr,
  PageHistory,
  PageThemes,
  PageAutomation,
  PageCount
};

enum FontKind : int {
  FontUi = 0,
  FontUiBold,
  FontSmall,
  FontSection,
  FontHeading,
  FontBrand,
  FontMono,
  FontMonoSmall,
  FontCount
};

enum TextRole : INT_PTR {
  RoleNormal = 0,
  RoleMuted = 1,
  RoleAccent = 2,
  RoleSuccess = 3,
  RoleDanger = 4,
  RoleWarning = 5
};

enum class ButtonKind : uint8_t {
  Nav,
  Primary,
  Secondary,
  Danger,
  Toggle,
  Segment,
  ThemeCard,
  BackdropTile
};

enum ControlId : int {
  // Sidebar navigation (10 categories)
  IdTabBase = 80,

  // Footer
  IdOpenConfig = 95,
  IdCancel = 96,
  IdSave = 97,

  // Page 1: General & Language
  IdLanguage = 101,
  IdAutorun = 102,
  IdReducedMotion = 103,
  IdPlaySound = 104,
  IdOpenConfigPage = 105,
  IdReducedMotionNote = 106,
  IdConfigDirDisplay = 107,

  // Page 2: Capture & Modes
  IdSaveDefault = 120,
  IdStageQuick = 121,
  IdStageEdit = 122,
  IdShowCursor = 123,
  IdDelaySlider = 124,
  IdCaptureFolder = 125,
  IdBrowseFolder = 126,
  IdOpenCaptureFolder = 127,

  // Page 3: Hotkeys (12 slots + 6 Clear buttons)
  IdHotkeyBase = 140,       // 140..151
  IdHotkeyClearBase = 160,  // 160..165 (for optional slots 7..12)
  IdHotkeyConflictNote = 168,
  IdHotkeyResetDefaults = 169,

  // Page 4: Annotation & Beautifier
  IdBackdropBase = 180,     // 180..191 (12 curated presets)
  IdBackdropName = 195,
  IdPadSlider = 196,
  IdRadiusSlider = 197,
  IdInsetSlider = 198,
  IdShadowSlider = 199,
  IdBeautifyChrome = 200,
  IdBeautifyAspect = 201,
  IdWatermarkEnabled = 202,
  IdWatermarkText = 203,
  IdWatermarkCorner = 204,
  IdWatermarkOpacity = 205,
  IdClearPalette = 206,
  IdPaletteStatus = 207,

  // Page 5: Scroll & Recording
  IdScrollPages = 220,
  IdScrollDelay = 221,
  IdScrollClicks = 222,
  IdRecFormatGif = 223,
  IdRecFormatMp4 = 224,
  IdRecFpsSlider = 225,
  IdRecMaxSeconds = 226,
  IdRecCursor = 227,

  // Page 6: Pinboard
  IdPinHoverBar = 240,
  IdPinShadow = 241,
  IdPinRestore = 242,
  IdPinSummary = 243,
  IdPinGroupsList = 244,
  IdResetPinGroups = 245,

  // Page 7: AI & OCR
  IdProvider = 260,
  IdEndpoint = 261,
  IdModel = 262,
  IdApiKey = 263,
  IdShowKey = 264,
  IdProviderNote = 265,
  IdTestAi = 266,
  IdTestAiStatus = 267,
  IdTarget = 268,
  IdOcrLanguage = 269,
  IdOcrEngineNote = 270,
  IdVisionPrompt = 271,

  // Page 8: History & Export
  IdHistoryEnabled = 280,
  IdHistoryIncognito = 281,
  IdHistoryMaxItems = 282,
  IdHistoryRetention = 283,
  IdFmtPng = 284,
  IdFmtJpeg = 285,
  IdFmtBmp = 286,
  IdFmtTiff = 287,
  IdJpegQuality = 288,
  IdFilenameTemplate = 289,
  IdFilenamePreview = 290,

  // Page 9: Themes & Appearance
  IdFollowSystem = 300,
  IdActiveThemeDesc = 301,
  IdThemeCardBase = 310,    // 310..320 (11 classic themes)

  // Page 10: Automation, API & About JJJ
  IdLocalApi = 340,
  IdApiPort = 341,
  IdApiToken = 342,
  IdCopyToken = 343,
  IdRegenToken = 344,
  IdTokenFeedback = 345,
  IdCopyApiUrl = 346,
  IdOpenConfigAbout = 347,
  IdOpenCaptureAbout = 348
};

struct PageSpec {
  StrId titleId;
  UiIcon icon;
  const wchar_t* descEn;
  const wchar_t* descZh;
  int contentHeight;
};

constexpr std::array<PageSpec, PageCount> kPageSpecs = {{
    {StrId::CatGeneral, UiIcon::Settings,
     L"Interface language, startup behavior, motion, and sound feedback.",
     L"界面语言、开机自启、动效偏好与截图提示音效。", 510},
    {StrId::CatCapture, UiIcon::Region,
     L"Default capture workflow, quick vs. edit stage, delay countdown, and output folder.",
     L"默认截图保存策略、极速/编辑阶段、延时倒计时与保存目录。", 550},
    {StrId::CatHotkeys, UiIcon::Keyboard,
     L"Click any field and press a key combination. Slots 7–12 are optional and can be cleared.",
     L"点击输入框后直接按下组合键；后 6 项为可选扩展快捷键，留空即禁用。", 956},
    {StrId::CatAnnotation, UiIcon::Beautify,
     L"Default Beautifier Studio backdrop, frame geometry, watermark, and recent annotation colors.",
     L"美化工作室默认背景、圆角阴影与窗口边框、水印参数及标注近期色板。", 962},
    {StrId::CatRecording, UiIcon::Record,
     L"Long scrolling capture tuning and region recorder defaults (GIF / H.264 MP4).",
     L"滚动长截图拼接参数与区域录屏默认设置（GIF / H.264 MP4）。", 616},
    {StrId::CatPinboard, UiIcon::Pin,
     L"Floating pin window hover toolbar, shadows, startup session restore, and saved pin groups.",
     L"贴屏窗口悬停工具条、投影效果、启动自动恢复与贴图分组管理。", 480},
    {StrId::CatAiOcr, UiIcon::Sparkles,
     L"Configure 8 AI providers, DPAPI-encrypted credentials, local WinRT OCR, and Vision prompt.",
     L"配置 8 大 AI 服务商预设、DPAPI 加密密钥、本机 WinRT OCR 与 AI 识图提示词。", 776},
    {StrId::CatHistory, UiIcon::History,
     L"Searchable capture history retention, default image format, JPEG quality, and filename tokens.",
     L"截图历史库保留策略、默认导出格式、JPEG 压缩质量与实时文件名模板。", 638},
    {StrId::CatThemes, UiIcon::Theme,
     L"Follow Windows Light/Dark or pick from all 11 studio themes with instant live preview.",
     L"跟随 Windows 浅色/深色，或在 11 款经典主题中即时预览并切换。", 690},
    {StrId::CatAutomation, UiIcon::Info,
     L"Local 127.0.0.1 HTTP API v2, jjj:// URL protocol reference, and JJJ v1.0.0 info.",
     L"本机 127.0.0.1 HTTP API v2、jjj:// 协议速查与 JJJ v1.0.0 版本信息。", 764}
}};

struct Placement {
  HWND window{};
  int page{-1};
  RECT bounds{};
  FontKind font{FontUi};
};

struct CardSpec {
  int page{};
  RECT bounds{};
  const wchar_t* titleEn{};
  const wchar_t* titleZh{};
};

struct LocalizedControl {
  HWND hwnd{};
  const wchar_t* en{};
  const wchar_t* zh{};
};

struct ButtonMeta {
  ButtonKind kind{ButtonKind::Secondary};
  UiIcon icon{UiIcon::Settings};
  bool hasIcon{false};
  int auxIndex{0};
};

struct OcrLanguageOption {
  std::wstring tag;
  std::wstring labelEn;
  std::wstring labelZh;
};

struct SliderState {
  HWND hwnd{};
  HWND owner{};
  int id{};
  int minVal{0};
  int maxVal{100};
  int step{1};
  int value{0};
  std::wstring suffix;
  bool hovered{false};
  bool dragging{false};
  bool focused{false};
  UINT dpi{96};
};

struct AiTestBridge {
  std::mutex mutex;
  HWND window{};
};

struct AiTestResultPayload {
  uint64_t generation{};
  AiResult result;
};

struct HotkeySlotInfo {
  int editId{};
  int clearId{};
  bool optional{};
  const wchar_t* titleEn{};
  const wchar_t* titleZh{};
  const wchar_t* hintEn{};
  const wchar_t* hintZh{};
  const wchar_t* defaultBinding{};
  std::wstring Config::* member{};
};

constexpr std::array<HotkeySlotInfo, kHotkeySlotCount> kHotkeySlots = {{
    {IdHotkeyBase + 0, 0, false, L"Region Capture", L"区域截图",
     L"Select a region and copy / save", L"框选区域后立即复制或保存",
     L"PrtSc", &Config::hotkeyRegion},
    {IdHotkeyBase + 1, 0, false, L"Copy Only", L"仅复制图片",
     L"Copy to clipboard without writing a file", L"本次截图仅复制，不写入磁盘",
     L"Shift+PrtSc", &Config::hotkeyCopy},
    {IdHotkeyBase + 2, 0, false, L"Active Window", L"当前窗口",
     L"Snap the focused window cleanly", L"快速截取当前活动窗口",
     L"Alt+PrtSc", &Config::hotkeyWindow},
    {IdHotkeyBase + 3, 0, false, L"Scrolling Capture", L"滚动长截图",
     L"Capture and stitch long scrollable pages", L"连续滚动并自动拼接长页面",
     L"Ctrl+PrtSc", &Config::hotkeyScroll},
    {IdHotkeyBase + 4, 0, false, L"Capture & Pin", L"截图并贴屏",
     L"Pin capture floating above all windows", L"将截图置顶贴在桌面上",
     L"Ctrl+Shift+PrtSc", &Config::hotkeyPin},
    {IdHotkeyBase + 5, 0, false, L"Repeat Last Region", L"重复上次区域",
     L"Re-capture the previous screen rectangle", L"按上一次框选范围快速重截",
     L"Ctrl+Alt+PrtSc", &Config::hotkeyRepeatLast},
    {IdHotkeyBase + 6, IdHotkeyClearBase + 0, true, L"Quick OCR", L"快捷取字 (OCR)",
     L"Select area and extract text / table", L"框选区域直接进行本机 OCR 取字",
     L"", &Config::hotkeyOcr},
    {IdHotkeyBase + 7, IdHotkeyClearBase + 1, true, L"Region Recorder", L"区域录屏",
     L"Record screen region as GIF or MP4", L"框选区域录制 GIF 或 MP4 视频",
     L"", &Config::hotkeyRecord},
    {IdHotkeyBase + 8, IdHotkeyClearBase + 2, true, L"Pin Clipboard", L"贴出剪贴板",
     L"Pin clipboard image, text, or HEX color", L"将剪贴板图片、文本或色值贴屏",
     L"", &Config::hotkeyPinClipboard},
    {IdHotkeyBase + 9, IdHotkeyClearBase + 3, true, L"Toggle Ghost Pins", L"切换幽灵穿透贴图",
     L"Restore or toggle click-through pins", L"一键恢复或切换全部穿透贴图",
     L"", &Config::hotkeyToggleGhostPins},
    {IdHotkeyBase + 10, IdHotkeyClearBase + 4, true, L"Capture History", L"截图历史库",
     L"Open searchable Capture History Gallery", L"打开可搜索的截图历史画廊",
     L"", &Config::hotkeyHistoryGallery},
    {IdHotkeyBase + 11, IdHotkeyClearBase + 5, true, L"Color Picker", L"屏幕取色器",
     L"Inspect and copy HEX / RGB / HSL pixel color", L"打开放大镜并复制 HEX / RGB / HSL",
     L"", &Config::hotkeyColorPicker}
}};

struct SettingsState {
  Config* config{};
  std::function<void()> saved;
  bool* ncCreateFlag{};
  bool committed{false};
  bool building{true};
  bool choosingPreset{false};

  // Cancel invariant snapshots
  std::wstring originalEffectiveTheme;
  Lang originalLanguage{Lang::Auto};

  // Pending state (mutated during session, committed only on Save)
  Lang pendingLanguage{Lang::Auto};
  std::wstring pendingTheme{L"aurora_purple"};
  bool pendingFollowSystem{false};
  bool pendingDefaultEditStage{false};
  std::wstring pendingBeautifyBg{L"aurora_mesh"};
  std::wstring pendingRecordFormat{L"gif"};
  std::wstring pendingExportFormat{L"png"};
  std::wstring pendingPinGroups;
  std::vector<COLORREF> pendingColorHistory;
  std::wstring pendingApiToken;
  std::wstring selectedProvider{L"custom"};
  std::wstring customEndpoint;
  std::wstring customModel;

  // Window handles & resources
  int page{PageGeneral};
  UINT dpi{96};
  HWND window{};
  HWND content{};
  HFONT fonts[FontCount]{};
  HICON bigIcon{};
  HICON smallIcon{};
  HBRUSH cachedBrushes[4]{};
  COLORREF cachedBrushColors[4]{CLR_INVALID, CLR_INVALID, CLR_INVALID, CLR_INVALID};

  // Controls & metadata
  std::vector<Placement> controls;
  std::vector<CardSpec> cards;
  std::vector<LocalizedControl> localizedControls;
  std::unordered_map<int, ButtonMeta> buttonMeta;
  std::unordered_map<int, bool> toggleStates;
  std::unordered_map<int, HWND> sliders;
  std::vector<OcrLanguageOption> ocrOptions;
  int scrollX{0};
  int scrollY{0};

  // Async AI test & feedback
  std::shared_ptr<AiTestBridge> aiBridge{std::make_shared<AiTestBridge>()};
  uint64_t aiTestGeneration{0};
  bool aiTestRunning{false};
  bool aiTestHasResult{false};
  bool aiTestOk{false};
  std::wstring aiTestMessage;
  bool passwordVisible{false};
  std::wstring transientStatus;
  bool transientIsError{false};
};

// ---------------------------------------------------------------------------
// Helpers: Math, Colors, Strings, Token Generation
// ---------------------------------------------------------------------------

SettingsState* GetState(HWND window) {
  return reinterpret_cast<SettingsState*>(GetWindowLongPtrW(window, GWLP_USERDATA));
}

int ScalePx(UINT dpi, int logical) {
  return MulDiv(logical, static_cast<int>(dpi), 96);
}

int Scale(const SettingsState& state, int logical) {
  return ScalePx(state.dpi, logical);
}

float ScaleF(const SettingsState& state, float logical) {
  return logical * (static_cast<float>(state.dpi) / 96.0f);
}

COLORREF ToColorRef(Gdiplus::Color c) {
  return RGB(c.GetR(), c.GetG(), c.GetB());
}

Gdiplus::Color FromColorRef(COLORREF c, BYTE alpha = 255) {
  return Gdiplus::Color(alpha, GetRValue(c), GetGValue(c), GetBValue(c));
}

Gdiplus::Color BlendGdiColor(Gdiplus::Color a, Gdiplus::Color b, float t, BYTE alpha = 255) {
  auto mix = [t](BYTE x, BYTE y) -> BYTE {
    return static_cast<BYTE>(std::clamp(
        static_cast<int>(std::lround(x + (static_cast<float>(y) - x) * t)), 0, 255));
  };
  return Gdiplus::Color(alpha, mix(a.GetR(), b.GetR()),
                        mix(a.GetG(), b.GetG()), mix(a.GetB(), b.GetB()));
}

Gdiplus::Color OpaqueBg(const Theme& theme) {
  return FromColorRef(theme.win32Bg);
}

Gdiplus::Color CardFillColor(const Theme& theme) {
  return AlphaCompositeOver(theme.surfaceCard, OpaqueBg(theme));
}

Gdiplus::Color ElevatedFillColor(const Theme& theme) {
  return AlphaCompositeOver(theme.surfaceElevated, OpaqueBg(theme));
}

Gdiplus::Color SidebarFillColor(const Theme& theme) {
  if (theme.isLight) {
    return BlendGdiColor(OpaqueBg(theme), Gdiplus::Color(255, 255, 255, 255), 0.42f);
  }
  return BlendGdiColor(OpaqueBg(theme), Gdiplus::Color(255, theme.bgGradientEnd.GetR(),
                                                       theme.bgGradientEnd.GetG(),
                                                       theme.bgGradientEnd.GetB()), 0.50f);
}

COLORREF CardColorRef(const Theme& theme) {
  return ToColorRef(CardFillColor(theme));
}

COLORREF MutedColorRef(const Theme& theme) {
  return ToColorRef(AlphaCompositeOver(theme.textMuted, CardFillColor(theme)));
}

HBRUSH GetCachedBrush(SettingsState& state, int slot, COLORREF color) {
  if (!state.cachedBrushes[slot] || state.cachedBrushColors[slot] != color) {
    if (state.cachedBrushes[slot]) DeleteObject(state.cachedBrushes[slot]);
    state.cachedBrushes[slot] = CreateSolidBrush(color);
    state.cachedBrushColors[slot] = color;
  }
  return state.cachedBrushes[slot];
}

std::wstring TrimStr(std::wstring value) {
  const size_t start = value.find_first_not_of(L" \t\r\n");
  if (start == std::wstring::npos) return {};
  const size_t end = value.find_last_not_of(L" \t\r\n");
  return value.substr(start, end - start + 1);
}

std::wstring GenerateApiToken() {
  std::random_device rd;
  std::wostringstream oss;
  for (int i = 0; i < 4; ++i) {
    oss << std::hex << std::setw(8) << std::setfill(L'0') << rd();
  }
  return oss.str();
}

std::vector<std::wstring> ParsePinGroups(std::wstring_view serialized) {
  std::vector<std::wstring> result;
  std::wstring current;
  bool escaped = false;
  for (wchar_t ch : serialized) {
    if (escaped) {
      current.push_back(ch);
      escaped = false;
    } else if (ch == L'\\') {
      escaped = true;
    } else if (ch == L'|') {
      if (!current.empty()) result.push_back(std::move(current));
      current.clear();
    } else {
      current.push_back(ch);
    }
  }
  if (escaped) current.push_back(L'\\');
  if (!current.empty()) result.push_back(std::move(current));
  return result;
}

std::wstring_view StyleBadgeName(ThemeStyle style) {
  switch (style) {
    case ThemeStyle::RippleGlass:  return L"RippleGlass";
    case ThemeStyle::StudioMono:   return L"StudioMono";
    case ThemeStyle::CyberHud:     return L"CyberHud";
    case ThemeStyle::FrostedPaper: return L"FrostedPaper";
    default:                       return L"RippleGlass";
  }
}

void DrawGdiText(Gdiplus::Graphics& g, std::wstring_view text, const Gdiplus::RectF& rect,
                 float pxSize, Gdiplus::Color color,
                 Gdiplus::FontStyle style = Gdiplus::FontStyleRegular,
                 Gdiplus::StringAlignment align = Gdiplus::StringAlignmentNear,
                 const wchar_t* fontFamily = nullptr, bool noWrap = true) {
  Gdiplus::Font font(fontFamily ? fontFamily : UiFontFamily(), pxSize, style, Gdiplus::UnitPixel);
  Gdiplus::StringFormat fmt;
  fmt.SetAlignment(align);
  fmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);
  fmt.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
  if (noWrap) fmt.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
  std::wstring copy(text);
  Gdiplus::SolidBrush brush(color);
  g.DrawString(copy.c_str(), static_cast<INT>(copy.size()), &font, rect, &fmt, &brush);
}

void DrawCheckerboard(Gdiplus::Graphics& g, const Gdiplus::RectF& rect, float cellSize, bool light) {
  const Gdiplus::Color c1 = light ? Gdiplus::Color(255, 226, 232, 240)
                                  : Gdiplus::Color(255, 36, 42, 56);
  const Gdiplus::Color c2 = light ? Gdiplus::Color(255, 248, 250, 252)
                                  : Gdiplus::Color(255, 50, 58, 76);
  Gdiplus::SolidBrush b1(c1);
  Gdiplus::SolidBrush b2(c2);
  const Gdiplus::GraphicsState saved = g.Save();
  g.SetClip(rect, Gdiplus::CombineModeIntersect);
  g.FillRectangle(&b1, rect);
  const int cols = static_cast<int>(std::ceil(rect.Width / cellSize));
  const int rows = static_cast<int>(std::ceil(rect.Height / cellSize));
  for (int r = 0; r < rows; ++r) {
    for (int c = (r & 1); c < cols; c += 2) {
      g.FillRectangle(&b2, rect.X + static_cast<float>(c) * cellSize,
                      rect.Y + static_cast<float>(r) * cellSize, cellSize, cellSize);
    }
  }
  g.Restore(saved);
}

HWND Control(HWND window, int id) {
  auto* state = GetState(window);
  HWND result = GetDlgItem(window, id);
  return result ? result : (state && state->content ? GetDlgItem(state->content, id) : nullptr);
}

std::wstring ControlText(HWND window, int id) {
  HWND ctrl = Control(window, id);
  if (!ctrl) return {};
  const int length = GetWindowTextLengthW(ctrl);
  if (length <= 0) return {};
  std::wstring result(static_cast<size_t>(length) + 1, L'\0');
  GetWindowTextW(ctrl, result.data(), length + 1);
  result.resize(static_cast<size_t>(length));
  return result;
}

void SetTextRole(HWND ctrl, TextRole role) {
  if (ctrl) SetPropW(ctrl, kPropTextRole, reinterpret_cast<HANDLE>(role));
}

bool GetToggleValue(const SettingsState& state, int id) {
  const auto it = state.toggleStates.find(id);
  return it != state.toggleStates.end() && it->second;
}

void SetToggleValue(SettingsState& state, int id, bool checked) {
  state.toggleStates[id] = checked;
  if (HWND ctrl = Control(state.window, id)) InvalidateRect(ctrl, nullptr, FALSE);
}

int GetSliderValue(const SettingsState& state, int id, int fallback = 0) {
  const auto it = state.sliders.find(id);
  if (it == state.sliders.end() || !IsWindow(it->second)) return fallback;
  auto* slider = reinterpret_cast<SliderState*>(GetWindowLongPtrW(it->second, GWLP_USERDATA));
  return slider ? slider->value : fallback;
}

// ---------------------------------------------------------------------------
// Hover Subclass for Owner-Drawn Buttons
// ---------------------------------------------------------------------------

LRESULT CALLBACK HoverButtonProc(HWND control, UINT message, WPARAM wParam, LPARAM lParam,
                                 UINT_PTR subclassId, DWORD_PTR) {
  switch (message) {
    case WM_MOUSEMOVE: {
      if (!GetPropW(control, kPropButtonHover)) {
        SetPropW(control, kPropButtonHover, reinterpret_cast<HANDLE>(1));
        TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, control, 0};
        TrackMouseEvent(&tme);
        InvalidateRect(control, nullptr, FALSE);
      }
      break;
    }
    case WM_MOUSELEAVE:
      RemovePropW(control, kPropButtonHover);
      InvalidateRect(control, nullptr, FALSE);
      break;
    case WM_NCDESTROY:
      RemovePropW(control, kPropButtonHover);
      RemoveWindowSubclass(control, HoverButtonProc, subclassId);
      break;
    default:
      break;
  }
  return DefSubclassProc(control, message, wParam, lParam);
}

// ---------------------------------------------------------------------------
// Accessible Fluent Slider Child Window (Full Keyboard + Mouse + DPI)
// ---------------------------------------------------------------------------

void UpdateSliderFromX(SliderState& s, int clientX) {
  RECT rc{};
  GetClientRect(s.hwnd, &rc);
  const float scale = static_cast<float>(s.dpi) / 96.0f;
  const float leftPad = 10.0f * scale;
  const float badgeW = 62.0f * scale;
  const float rightPad = 10.0f * scale;
  const float trackW = std::max(12.0f, static_cast<float>(RectWidth(rc)) - leftPad - badgeW - rightPad);
  const float t = std::clamp((static_cast<float>(clientX) - leftPad) / trackW, 0.0f, 1.0f);
  const int span = std::max(1, s.maxVal - s.minVal);
  int next = s.minVal + static_cast<int>(std::lround(t * static_cast<float>(span)));
  if (s.step > 1) {
    next = s.minVal + ((next - s.minVal + s.step / 2) / s.step) * s.step;
  }
  next = std::clamp(next, s.minVal, s.maxVal);
  if (next != s.value) {
    s.value = next;
    InvalidateRect(s.hwnd, nullptr, FALSE);
    if (s.owner) SendMessageW(s.owner, kMsgSliderChanged, static_cast<WPARAM>(s.id), static_cast<LPARAM>(s.value));
  }
}

void PaintSlider(SliderState& s) {
  PAINTSTRUCT ps{};
  HDC target = BeginPaint(s.hwnd, &ps);
  RECT rc{};
  GetClientRect(s.hwnd, &rc);
  const int w = std::max(1, RectWidth(rc));
  const int h = std::max(1, RectHeight(rc));

  HDC mem = CreateCompatibleDC(target);
  HBITMAP bmp = CreateCompatibleBitmap(target, w, h);
  HGDIOBJ oldBmp = SelectObject(mem, bmp);

  {
    const auto& theme = CurrentTheme();
    const float scale = static_cast<float>(s.dpi) / 96.0f;
    const bool enabled = IsWindowEnabled(s.hwnd) != FALSE;

    Gdiplus::Graphics g(mem);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);
    g.Clear(CardFillColor(theme));

    const float fw = static_cast<float>(w);
    const float fh = static_cast<float>(h);
    const float cy = fh * 0.5f;
    const float leftPad = 10.0f * scale;
    const float badgeW = 58.0f * scale;
    const float badgeGap = 10.0f * scale;
    const float trackX = leftPad;
    const float trackW = std::max(16.0f, fw - leftPad - badgeW - badgeGap - 2.0f * scale);
    const float trackH = 4.5f * scale;
    const float ratio = (s.maxVal > s.minVal)
        ? std::clamp(static_cast<float>(s.value - s.minVal) / static_cast<float>(s.maxVal - s.minVal), 0.0f, 1.0f)
        : 0.0f;
    const float fillW = trackW * ratio;

    // Inactive track
    auto trackPath = CreateThemePath(Gdiplus::RectF(trackX, cy - trackH * 0.5f, trackW, trackH),
                                     trackH * 0.5f, false);
    Gdiplus::SolidBrush trackBrush(theme.isLight ? Gdiplus::Color(255, 203, 213, 225)
                                                 : Gdiplus::Color(92, 255, 255, 255));
    g.FillPath(&trackBrush, trackPath.get());

    // Active filled track
    if (fillW > 1.0f) {
      auto fillPath = CreateThemePath(Gdiplus::RectF(trackX, cy - trackH * 0.5f, fillW, trackH),
                                      trackH * 0.5f, false);
      Gdiplus::Color fillCol = enabled ? theme.accentPrimary : theme.textMuted;
      Gdiplus::SolidBrush activeBrush(fillCol);
      g.FillPath(&activeBrush, fillPath.get());
    }

    // Thumb circle
    const float thumbX = trackX + fillW;
    const float thumbR = (s.dragging ? 8.5f : (s.hovered || s.focused ? 8.0f : 7.0f)) * scale;
    Gdiplus::SolidBrush outerThumb(enabled ? theme.accentPrimary : theme.textMuted);
    g.FillEllipse(&outerThumb, thumbX - thumbR, cy - thumbR, thumbR * 2.0f, thumbR * 2.0f);
    const float innerR = (s.dragging ? 4.2f : 3.2f) * scale;
    Gdiplus::SolidBrush innerDot(theme.textOnAccent);
    g.FillEllipse(&innerDot, thumbX - innerR, cy - innerR, innerR * 2.0f, innerR * 2.0f);

    if (s.focused) {
      Gdiplus::Pen focusPen(theme.borderStrong, 1.4f * scale);
      g.DrawEllipse(&focusPen, thumbX - thumbR - 2.5f * scale, cy - thumbR - 2.5f * scale,
                    (thumbR + 2.5f * scale) * 2.0f, (thumbR + 2.5f * scale) * 2.0f);
    }

    // Monospace numeric badge
    const Gdiplus::RectF badgeRect(fw - badgeW - 1.0f * scale, cy - 11.5f * scale,
                                   badgeW, 23.0f * scale);
    auto badgePath = CreateThemePath(badgeRect, std::min(6.0f * scale, theme.buttonRadius * scale),
                                     theme.chamfered);
    Gdiplus::SolidBrush badgeBg(ElevatedFillColor(theme));
    g.FillPath(&badgeBg, badgePath.get());
    Gdiplus::Pen badgeBorder(s.focused ? theme.accentPrimary : theme.borderSubtle, 1.0f);
    g.DrawPath(&badgeBorder, badgePath.get());

    const std::wstring valText = std::to_wstring(s.value) + s.suffix;
    DrawGdiText(g, valText, badgeRect, 11.5f * scale,
                enabled ? theme.textPrimary : theme.textMuted,
                Gdiplus::FontStyleRegular, Gdiplus::StringAlignmentCenter, MonoFontFamily());
  }

  BitBlt(target, 0, 0, w, h, mem, 0, 0, SRCCOPY);
  SelectObject(mem, oldBmp);
  DeleteObject(bmp);
  DeleteDC(mem);
  EndPaint(s.hwnd, &ps);
}

LRESULT CALLBACK SliderProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
  auto* s = reinterpret_cast<SliderState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  if (msg == WM_NCCREATE) {
    s = static_cast<SliderState*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
    s->hwnd = hwnd;
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(s));
  }
  if (!s) return DefWindowProcW(hwnd, msg, wParam, lParam);

  switch (msg) {
    case WM_GETDLGCODE:
      return DLGC_WANTARROWS;
    case WM_ERASEBKGND:
      return 1;
    case WM_PAINT:
      PaintSlider(*s);
      return 0;
    case WM_LBUTTONDOWN:
      SetFocus(hwnd);
      SetCapture(hwnd);
      s->dragging = true;
      UpdateSliderFromX(*s, GET_X_LPARAM(lParam));
      InvalidateRect(hwnd, nullptr, FALSE);
      return 0;
    case WM_MOUSEMOVE:
      if (s->dragging) {
        UpdateSliderFromX(*s, GET_X_LPARAM(lParam));
      } else if (!s->hovered) {
        s->hovered = true;
        TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
        TrackMouseEvent(&tme);
        InvalidateRect(hwnd, nullptr, FALSE);
      }
      return 0;
    case WM_LBUTTONUP:
      if (s->dragging) {
        s->dragging = false;
        if (GetCapture() == hwnd) ReleaseCapture();
        InvalidateRect(hwnd, nullptr, FALSE);
      }
      return 0;
    case WM_CAPTURECHANGED:
      if (s->dragging) {
        s->dragging = false;
        InvalidateRect(hwnd, nullptr, FALSE);
      }
      return 0;
    case WM_MOUSELEAVE:
      s->hovered = false;
      InvalidateRect(hwnd, nullptr, FALSE);
      return 0;
    case WM_SETFOCUS:
      s->focused = true;
      InvalidateRect(hwnd, nullptr, FALSE);
      if (s->owner) SendMessageW(s->owner, WM_COMMAND, MAKEWPARAM(s->id, BN_SETFOCUS), reinterpret_cast<LPARAM>(hwnd));
      return 0;
    case WM_KILLFOCUS:
      s->focused = false;
      InvalidateRect(hwnd, nullptr, FALSE);
      return 0;
    case WM_KEYDOWN: {
      int next = s->value;
      const int bigStep = std::max(s->step, (s->maxVal - s->minVal) / 10);
      switch (wParam) {
        case VK_LEFT:
        case VK_DOWN:  next -= s->step; break;
        case VK_RIGHT:
        case VK_UP:    next += s->step; break;
        case VK_PRIOR: next += bigStep; break;
        case VK_NEXT:  next -= bigStep; break;
        case VK_HOME:  next = s->minVal; break;
        case VK_END:   next = s->maxVal; break;
        default: return DefWindowProcW(hwnd, msg, wParam, lParam);
      }
      next = std::clamp(next, s->minVal, s->maxVal);
      if (next != s->value) {
        s->value = next;
        InvalidateRect(hwnd, nullptr, FALSE);
        if (s->owner) SendMessageW(s->owner, kMsgSliderChanged, static_cast<WPARAM>(s->id), static_cast<LPARAM>(s->value));
      }
      return 0;
    }
    case WM_NCDESTROY:
      SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
      delete s;
      return DefWindowProcW(hwnd, msg, wParam, lParam);
    default:
      break;
  }
  return DefWindowProcW(hwnd, msg, wParam, lParam);
}

// ---------------------------------------------------------------------------
// Interactive Hotkey Input Subclass
// ---------------------------------------------------------------------------

LRESULT CALLBACK HotkeyEditProc(HWND control, UINT message, WPARAM wParam, LPARAM lParam,
                                UINT_PTR subclassId, DWORD_PTR) {
  if (message == WM_GETDLGCODE) {
    const auto* key = reinterpret_cast<MSG*>(lParam);
    if (key && (key->wParam == VK_TAB || key->wParam == VK_ESCAPE || key->wParam == VK_RETURN)) return 0;
    return DLGC_WANTALLKEYS;
  }
  if (message == WM_KEYDOWN || message == WM_SYSKEYDOWN) {
    const UINT key = static_cast<UINT>(wParam);
    if (key == VK_TAB || key == VK_ESCAPE || key == VK_RETURN) {
      return DefSubclassProc(control, message, wParam, lParam);
    }
    if (key == VK_CONTROL || key == VK_LCONTROL || key == VK_RCONTROL ||
        key == VK_SHIFT || key == VK_LSHIFT || key == VK_RSHIFT ||
        key == VK_MENU || key == VK_LMENU || key == VK_RMENU ||
        key == VK_LWIN || key == VK_RWIN) {
      return 0;
    }
    UINT modifiers = 0;
    if (GetKeyState(VK_CONTROL) & 0x8000) modifiers |= MOD_CONTROL;
    if (GetKeyState(VK_SHIFT) & 0x8000) modifiers |= MOD_SHIFT;
    if (GetKeyState(VK_MENU) & 0x8000) modifiers |= MOD_ALT;
    if ((GetKeyState(VK_LWIN) | GetKeyState(VK_RWIN)) & 0x8000) modifiers |= MOD_WIN;

    // Allow bare Backspace/Delete without modifiers to clear optional slots 7-12.
    if (modifiers == 0 && (key == VK_BACK || key == VK_DELETE) && GetPropW(control, kPropHotkeyOptional)) {
      SetWindowTextW(control, L"");
      return 0;
    }

    const std::wstring formatted = FormatShortcut(Shortcut{key, modifiers});
    if (!formatted.empty()) {
      SetWindowTextW(control, formatted.c_str());
      SendMessageW(control, EM_SETSEL, static_cast<WPARAM>(formatted.size()),
                   static_cast<LPARAM>(formatted.size()));
    }
    return 0;
  }
  if (message == WM_CHAR || message == WM_SYSCHAR) return 0;
  if (message == WM_NCDESTROY) {
    RemovePropW(control, kPropHotkeyOptional);
    RemoveWindowSubclass(control, HotkeyEditProc, subclassId);
  }
  return DefSubclassProc(control, message, wParam, lParam);
}

// ---------------------------------------------------------------------------
// Theme, Frame, Fonts, Icons & Layout Helpers
// ---------------------------------------------------------------------------

void ApplySettingsFrame(SettingsState& state) {
  const auto& theme = CurrentTheme();
  ApplyWindowBackdrop(state.window, WindowBackdrop::Mica, !theme.isLight);
  ApplyWindowCornerPreference(state.window,
                              theme.panelRadius <= 8.0f ? WindowCornerStyle::RoundSmall
                                                        : WindowCornerStyle::Round);
  if (state.bigIcon) DestroyIcon(state.bigIcon);
  if (state.smallIcon) DestroyIcon(state.smallIcon);
  state.bigIcon = CreateBrandIcon(32, theme);
  state.smallIcon = CreateBrandIcon(16, theme);
  SendMessageW(state.window, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(state.bigIcon));
  SendMessageW(state.window, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(state.smallIcon));
}

void UpdateFonts(SettingsState& state) {
  struct FontDef { int px; int weight; bool mono; };
  constexpr FontDef kDefs[FontCount] = {
      {13, FW_NORMAL, false},    // FontUi
      {13, FW_SEMIBOLD, false},  // FontUiBold
      {11, FW_NORMAL, false},    // FontSmall
      {14, FW_SEMIBOLD, false},  // FontSection
      {21, FW_SEMIBOLD, false},  // FontHeading
      {17, FW_BOLD, false},      // FontBrand
      {12, FW_NORMAL, true},     // FontMono
      {11, FW_NORMAL, true},     // FontMonoSmall
  };
  const wchar_t* uiFamily = UiFontFamily();
  const wchar_t* monoFamily = MonoFontFamily();
  for (int i = 0; i < FontCount; ++i) {
    if (state.fonts[i]) DeleteObject(state.fonts[i]);
    state.fonts[i] = CreateFontW(
        -Scale(state, kDefs[i].px), 0, 0, 0, kDefs[i].weight,
        FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
        CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH,
        kDefs[i].mono ? monoFamily : uiFamily);
  }
  for (const auto& item : state.controls) {
    SendMessageW(item.window, WM_SETFONT, reinterpret_cast<WPARAM>(state.fonts[item.font]), TRUE);
    wchar_t clsName[32]{};
    if (GetClassNameW(item.window, clsName, _countof(clsName)) > 0 &&
        _wcsicmp(clsName, WC_EDITW) == 0) {
      SendMessageW(item.window, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN,
                   MAKELPARAM(Scale(state, 8), Scale(state, 8)));
    }
  }
  for (auto& [id, sliderHwnd] : state.sliders) {
    (void)id;
    if (auto* s = reinterpret_cast<SliderState*>(GetWindowLongPtrW(sliderHwnd, GWLP_USERDATA))) {
      s->dpi = state.dpi;
      InvalidateRect(sliderHwnd, nullptr, FALSE);
    }
  }
}

void ApplyChildControlTheme(HWND window) {
  const wchar_t* themeName = CurrentTheme().isLight ? L"Explorer" : L"DarkMode_Explorer";
  EnumChildWindows(window, [](HWND child, LPARAM param) -> BOOL {
    SetWindowTheme(child, reinterpret_cast<const wchar_t*>(param), nullptr);
    InvalidateRect(child, nullptr, TRUE);
    return TRUE;
  }, reinterpret_cast<LPARAM>(themeName));
  if (auto* state = GetState(window); state && state->content) {
    SetWindowTheme(state->content, themeName, nullptr);
  }
}

void LayoutContent(SettingsState& state) {
  RECT client{};
  GetClientRect(state.content, &client);
  const int totalH = Scale(state, kPageSpecs[static_cast<size_t>(state.page)].contentHeight);
  const int totalW = Scale(state, kContentW);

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

  // Re-read client rect in case scrollbar visibility changed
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
  for (const auto& item : state.controls) {
    if (item.page >= 0) ++pageCount;
  }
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
  const int width = RectWidth(client);
  const int height = RectHeight(client);
  const int sidebarPx = Scale(state, kSidebarW);
  const int headerPx = Scale(state, kHeaderH);
  const int footerPx = Scale(state, kFooterH);

  SetWindowPos(state.content, nullptr, sidebarPx, headerPx,
               std::max(1, width - sidebarPx),
               std::max(1, height - headerPx - footerPx),
               SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS);

  // Dynamically fit all 10 sidebar tabs comfortably from 520px to 700px+ height
  const int navTopPx = Scale(state, 82);
  const int navBottomLimit = height - footerPx - Scale(state, 8);
  const int availNavH = std::max(PageCount * Scale(state, 28), navBottomLimit - navTopPx);
  const int tabPitch = std::clamp(availNavH / PageCount, Scale(state, 30), Scale(state, 46));
  const int tabH = std::max(Scale(state, 28), tabPitch - Scale(state, 4));

  for (const auto& item : state.controls) {
    if (item.page >= 0) continue;
    const int id = GetDlgCtrlID(item.window);
    if (id >= static_cast<int>(IdTabBase) &&
        id < static_cast<int>(IdTabBase) + static_cast<int>(PageCount)) {
      const int idx = id - static_cast<int>(IdTabBase);
      const int x = Scale(state, 12);
      const int y = navTopPx + idx * tabPitch;
      const int w = sidebarPx - Scale(state, 24);
      SetWindowPos(item.window, nullptr, x, y, w, tabH,
                   SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS);
      continue;
    }

    const int btnH = Scale(state, 36);
    const int btnY = height - (footerPx + btnH) / 2;
    if (id == IdOpenConfig) {
      SetWindowPos(item.window, nullptr, Scale(state, 12), btnY,
                   sidebarPx - Scale(state, 24), btnH,
                   SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS);
    } else if (id == IdSave) {
      const int w = Scale(state, 118);
      SetWindowPos(item.window, nullptr, width - Scale(state, 24) - w, btnY, w, btnH,
                   SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS);
    } else if (id == IdCancel) {
      const int saveW = Scale(state, 118);
      const int w = Scale(state, 92);
      SetWindowPos(item.window, nullptr, width - Scale(state, 24) - saveW - Scale(state, 10) - w,
                   btnY, w, btnH, SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS);
    }
  }

  LayoutContent(state);
  RedrawWindow(state.window, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE);
}

void UpdatePinSummary(HWND window);

void ShowPage(HWND window, int page) {
  auto& state = *GetState(window);
  state.page = std::clamp(page, 0, static_cast<int>(PageCount) - 1);
  state.scrollX = 0;
  state.scrollY = 0;
  if (state.page == PagePinboard) UpdatePinSummary(window);
  LayoutContent(state);
  for (int i = 0; i < static_cast<int>(PageCount); ++i) {
    if (HWND tab = Control(window, static_cast<int>(IdTabBase) + i)) InvalidateRect(tab, nullptr, FALSE);
  }
  InvalidateRect(window, nullptr, FALSE);
}

void EnsureVisible(SettingsState& state, HWND control) {
  if (!control || GetParent(control) != state.content) return;
  RECT item{}, client{};
  GetWindowRect(control, &item);
  MapWindowPoints(HWND_DESKTOP, state.content, reinterpret_cast<POINT*>(&item), 2);
  GetClientRect(state.content, &client);
  const int margin = Scale(state, 14);
  int dy = 0, dx = 0;
  if (item.top < margin) dy = item.top - margin;
  else if (item.bottom > client.bottom - margin) dy = item.bottom - client.bottom + margin;
  if (item.left < margin) dx = item.left - margin;
  else if (item.right > client.right - margin) dx = item.right - client.right + margin;
  if (dx != 0 || dy != 0) {
    state.scrollY += dy;
    state.scrollX += dx;
    LayoutContent(state);
  }
}

void SetTransientStatus(HWND window, std::wstring text, bool isError = false) {
  auto& state = *GetState(window);
  state.transientStatus = std::move(text);
  state.transientIsError = isError;
  SetTimer(window, kTimerTransientStatus, 3600, nullptr);
  InvalidateRect(window, nullptr, FALSE);
}

// ---------------------------------------------------------------------------
// Control Builder Helpers
// ---------------------------------------------------------------------------

HWND AddRawControl(HWND window, int page, const wchar_t* cls, std::wstring_view text, DWORD style,
                   int x, int y, int w, int h, int id, FontKind font = FontUi, bool tabStop = true) {
  auto& state = *GetState(window);
  const bool isEdit = wcscmp(cls, WC_EDITW) == 0;
  const bool isStatic = wcscmp(cls, WC_STATICW) == 0;
  const bool isButton = wcscmp(cls, WC_BUTTONW) == 0;
  if (isButton) style |= BS_NOTIFY;
  std::wstring copy(text);
  HWND ctrl = CreateWindowExW(
      0, cls, copy.c_str(),
      WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | style |
          (!isStatic && tabStop ? WS_TABSTOP : 0) | (isEdit ? WS_BORDER : 0),
      0, 0, 0, 0, page < 0 ? window : state.content,
      reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
  SendMessageW(ctrl, WM_SETFONT, reinterpret_cast<WPARAM>(state.fonts[font]), TRUE);
  SetWindowTheme(ctrl, CurrentTheme().isLight ? L"Explorer" : L"DarkMode_Explorer", nullptr);
  if (isEdit) {
    SendMessageW(ctrl, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN,
                 MAKELPARAM(Scale(state, 8), Scale(state, 8)));
  }
  state.controls.push_back({ctrl, page, {x, y, x + w, y + h}, font});
  return ctrl;
}

HWND AddLabel(HWND window, int page, const wchar_t* en, const wchar_t* zh,
              int x, int y, int w, int h = 20, TextRole role = RoleNormal,
              FontKind font = FontUi, int id = 0) {
  auto& state = *GetState(window);
  HWND ctrl = AddRawControl(window, page, WC_STATICW, TrDual(en, zh), SS_LEFT | SS_NOPREFIX,
                            x, y, w, h, id, font, false);
  SetTextRole(ctrl, role);
  if (en && zh) state.localizedControls.push_back({ctrl, en, zh});
  return ctrl;
}

HWND AddDynamicLabel(HWND window, int page, std::wstring_view initial,
                     int x, int y, int w, int h, TextRole role, FontKind font, int id) {
  HWND ctrl = AddRawControl(window, page, WC_STATICW, initial, SS_LEFT | SS_NOPREFIX,
                            x, y, w, h, id, font, false);
  SetTextRole(ctrl, role);
  return ctrl;
}

HWND AddEdit(HWND window, int page, int id, std::wstring_view text, int x, int y, int w,
             int h = 30, bool password = false, bool numeric = false, bool readOnly = false,
             bool multiline = false, FontKind font = FontUi) {
  DWORD style = multiline
      ? (ES_MULTILINE | ES_AUTOVSCROLL | WS_VSCROLL | ES_WANTRETURN)
      : ES_AUTOHSCROLL;
  if (password) style |= ES_PASSWORD;
  if (numeric) style |= ES_NUMBER;
  if (readOnly) style |= ES_READONLY;
  return AddRawControl(window, page, WC_EDITW, text, style, x, y, w, h, id, font, true);
}

HWND AddCombo(HWND window, int page, int id, int x, int y, int w, int dropH = 240) {
  return AddRawControl(window, page, WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_VSCROLL,
                       x, y, w, dropH, id, FontUi, true);
}

HWND AddOwnerButton(HWND window, int page, int id, const wchar_t* en, const wchar_t* zh,
                    ButtonKind kind, int x, int y, int w, int h,
                    bool hasIcon = false, UiIcon icon = UiIcon::Settings, int auxIndex = 0,
                    FontKind font = FontUi) {
  auto& state = *GetState(window);
  const std::wstring_view text = (en && zh) ? TrDual(en, zh) : std::wstring_view{};
  HWND ctrl = AddRawControl(window, page, WC_BUTTONW, text, BS_OWNERDRAW, x, y, w, h, id, font, true);
  state.buttonMeta[id] = ButtonMeta{kind, icon, hasIcon, auxIndex};
  SetWindowSubclass(ctrl, HoverButtonProc, static_cast<UINT_PTR>(id) + 10000u, 0);
  if (en && zh) state.localizedControls.push_back({ctrl, en, zh});
  return ctrl;
}

HWND AddToggle(HWND window, int page, int id, const wchar_t* en, const wchar_t* zh,
               int x, int y, int w, bool checked) {
  auto& state = *GetState(window);
  state.toggleStates[id] = checked;
  return AddOwnerButton(window, page, id, en, zh, ButtonKind::Toggle, x, y, w, 32);
}

HWND AddSlider(HWND window, int page, int id, int minVal, int maxVal, int step, int value,
               std::wstring suffix, int x, int y, int w) {
  auto& state = *GetState(window);
  auto* s = new SliderState;
  s->owner = window;
  s->id = id;
  s->minVal = minVal;
  s->maxVal = maxVal;
  s->step = std::max(1, step);
  s->value = std::clamp(value, minVal, maxVal);
  s->suffix = std::move(suffix);
  s->dpi = state.dpi;
  HWND ctrl = CreateWindowExW(
      0, kSliderClass, L"", WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | WS_TABSTOP,
      0, 0, 0, 0, state.content, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
      GetModuleHandleW(nullptr), s);
  state.controls.push_back({ctrl, page, {x, y, x + w, y + 30}, FontUi});
  state.sliders[id] = ctrl;
  return ctrl;
}

void AddCard(HWND window, int page, int y, int h, const wchar_t* titleEn, const wchar_t* titleZh) {
  GetState(window)->cards.push_back(CardSpec{page, {kCardLeft, y, kCardRight, y + h}, titleEn, titleZh});
}

void RefillComboPreserveSelection(HWND combo, const std::vector<std::wstring>& items, int fallbackIndex = 0) {
  if (!combo) return;
  int sel = static_cast<int>(SendMessageW(combo, CB_GETCURSEL, 0, 0));
  if (sel < 0 || sel >= static_cast<int>(items.size())) sel = fallbackIndex;
  SendMessageW(combo, CB_RESETCONTENT, 0, 0);
  for (const auto& item : items) {
    SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(item.c_str()));
  }
  if (!items.empty()) {
    SendMessageW(combo, CB_SETCURSEL, static_cast<WPARAM>(std::clamp(sel, 0, static_cast<int>(items.size()) - 1)), 0);
  }
}

// ---------------------------------------------------------------------------
// Dynamic Status & Live Preview Updaters
// ---------------------------------------------------------------------------

void UpdateFilenamePreview(HWND window) {
  auto& state = *GetState(window);
  HWND preview = Control(window, IdFilenamePreview);
  if (!preview) return;
  FilenameContext ctx;
  ctx.mode = L"region";
  ctx.app = L"Code";
  ctx.title = L"JJJ";
  ctx.width = 1920;
  ctx.height = 1080;
  ctx.format = ParseImageFormat(state.pendingExportFormat);
  const std::wstring tmpl = TrimStr(ControlText(window, IdFilenameTemplate));
  const std::wstring formatted = FormatCaptureFilename(tmpl, ctx);
  const std::wstring text = std::wstring(TrDual(L"Preview:  ", L"实时预览： ")) + formatted;
  SetWindowTextW(preview, text.c_str());
}

void UpdateHotkeyConflictStatus(HWND window) {
  HWND label = Control(window, IdHotkeyConflictNote);
  if (!label) return;
  std::vector<std::wstring> bindings;
  bindings.reserve(kHotkeySlotCount);
  int invalidSlot = -1;
  for (int i = 0; i < kHotkeySlotCount; ++i) {
    const std::wstring raw = TrimStr(ControlText(window, kHotkeySlots[static_cast<size_t>(i)].editId));
    if (raw.empty()) {
      bindings.emplace_back();
    } else if (auto parsed = ParseShortcut(raw)) {
      bindings.push_back(FormatShortcut(*parsed));
    } else {
      if (invalidSlot < 0) invalidSlot = i;
      bindings.emplace_back();
    }
  }
  const auto conflicts = FindHotkeyConflicts(bindings);
  if (!conflicts.empty()) {
    const auto& c = conflicts.front();
    const auto& s1 = kHotkeySlots[c.firstIndex];
    const auto& s2 = kHotkeySlots[c.secondIndex];
    const std::wstring msg = std::wstring(TrDual(L"Conflict: ", L"快捷键冲突：")) +
        c.normalized + L" (" + std::wstring(TrDual(s1.titleEn, s1.titleZh)) + L" / " +
        std::wstring(TrDual(s2.titleEn, s2.titleZh)) + L")";
    SetTextRole(label, RoleDanger);
    SetWindowTextW(label, msg.c_str());
  } else if (invalidSlot >= 0) {
    const auto& s = kHotkeySlots[static_cast<size_t>(invalidSlot)];
    const std::wstring msg = std::wstring(TrDual(L"Invalid shortcut in: ", L"无效快捷键：")) +
        std::wstring(TrDual(s.titleEn, s.titleZh));
    SetTextRole(label, RoleWarning);
    SetWindowTextW(label, msg.c_str());
  } else {
    SetTextRole(label, RoleSuccess);
    SetWindowTextW(label, TrDual(L"All assigned hotkeys are valid and conflict-free.",
                                 L"当前所有已绑定快捷键均有效且无冲突。").data());
  }
  InvalidateRect(label, nullptr, TRUE);
}

void UpdateBackdropLabel(HWND window) {
  auto& state = *GetState(window);
  HWND label = Control(window, IdBackdropName);
  if (!label) return;
  const BeautifyPreset* preset = FindBeautifyBackground(state.pendingBeautifyBg);
  if (!preset && !GetBeautifyBackgrounds().empty()) preset = &GetBeautifyBackgrounds().front();
  if (preset) {
    const std::wstring text = std::wstring(TrDual(L"Selected Backdrop: ", L"当前默认背景：")) +
        (IsChinese() ? preset->nameZh : preset->nameEn);
    SetWindowTextW(label, text.c_str());
  }
}

void UpdatePaletteLabel(HWND window) {
  auto& state = *GetState(window);
  HWND label = Control(window, IdPaletteStatus);
  if (!label) return;
  const size_t count = state.pendingColorHistory.size();
  std::wstring msg;
  if (count == 0) {
    msg = std::wstring(TrDual(L"No saved colors yet (up to 16 recent swatches).",
                              L"暂无已保存色值（最多记录 16 个近期颜色）。"));
  } else {
    msg = IsChinese()
        ? (L"已记录 " + std::to_wstring(count) + L" / 16 个近期颜色，清空后需保存生效。")
        : (std::to_wstring(count) + L" / 16 recent colors stored. Clear and click Save to apply.");
  }
  SetWindowTextW(label, msg.c_str());
}

void UpdatePinSummary(HWND window) {
  auto& state = *GetState(window);
  const size_t activePins = PinManager::Count();
  const size_t ghostPins = PinManager::GhostCount();
  const auto groups = ParsePinGroups(state.pendingPinGroups);

  if (HWND summary = Control(window, IdPinSummary)) {
    std::wstring line = IsChinese()
        ? (L"当前贴屏：" + std::to_wstring(activePins) + L" 个活跃贴图 · " +
           std::to_wstring(ghostPins) + L" 个幽灵穿透 · " +
           std::to_wstring(groups.size()) + L" 个已保存分组")
        : (L"Live Session: " + std::to_wstring(activePins) + L" active pin(s) · " +
           std::to_wstring(ghostPins) + L" ghost · " +
           std::to_wstring(groups.size()) + L" saved group(s)");
    SetWindowTextW(summary, line.c_str());
  }
  if (HWND list = Control(window, IdPinGroupsList)) {
    std::wstring detail;
    if (groups.empty()) {
      detail = std::wstring(TrDual(L"Saved groups: None (create groups from any pin's context menu).",
                                   L"已保存分组：暂无（可在任意贴图右键菜单中新建分组）。"));
    } else {
      detail = std::wstring(TrDual(L"Saved groups: ", L"已保存分组："));
      for (size_t i = 0; i < groups.size(); ++i) {
        if (i > 0) detail += L"  ·  ";
        detail += groups[i];
      }
    }
    SetWindowTextW(list, detail.c_str());
  }
}

void UpdateProviderHint(HWND window) {
  auto& state = *GetState(window);
  const auto* preset = FindAiProviderPreset(state.selectedProvider);
  const std::wstring endpoint = TrimStr(ControlText(window, IdEndpoint));
  const bool loopback = (preset && !preset->requiresApiKey) || IsLoopbackEndpoint(endpoint);

  if (HWND keyEdit = Control(window, IdApiKey)) {
    const std::wstring cue = loopback
        ? std::wstring(TrDual(L"Optional for localhost / Ollama / LM Studio",
                              L"本机 Ollama / LM Studio 可留空"))
        : std::wstring(TrDual(L"Leave blank to keep saved DPAPI key",
                              L"留空保留已加密保存的 API Key"));
    SendMessageW(keyEdit, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(cue.c_str()));
  }

  if (HWND note = Control(window, IdProviderNote)) {
    std::wstring text;
    if (preset && !preset->description.empty()) {
      text = preset->description + L"\n";
    }
    if (loopback) {
      text += std::wstring(TrDual(
          L"Local loopback endpoint detected — API key is optional. Remote keys are encrypted with Windows DPAPI.",
          L"检测到本机回环服务（Ollama / LM Studio）— API Key 为可选项；远程密钥使用 Windows DPAPI 加密保存。"));
    } else {
      text += std::wstring(TrDual(
          L"API keys are encrypted with Windows DPAPI. Switching presets updates URL/model while keeping custom edits.",
          L"API Key 通过 Windows DPAPI 本机加密；切换预设仅填充地址与模型，切回自定义可保留原值。"));
    }
    SetWindowTextW(note, text.c_str());
  }
}

void UpdateAiTestStatusLabel(HWND window) {
  auto& state = *GetState(window);
  HWND label = Control(window, IdTestAiStatus);
  if (!label) return;
  if (state.aiTestRunning) {
    SetTextRole(label, RoleAccent);
    SetWindowTextW(label, TrDual(L"Testing AI endpoint connection…", L"正在测试 AI 接口连接…").data());
  } else if (state.aiTestHasResult) {
    SetTextRole(label, state.aiTestOk ? RoleSuccess : RoleDanger);
    SetWindowTextW(label, state.aiTestMessage.c_str());
  } else {
    SetTextRole(label, RoleMuted);
    SetWindowTextW(label, TrDual(L"Verify endpoint, model, and key without blocking UI.",
                                 L"异步验证接口、模型与密钥连通性，不阻塞设置界面。").data());
  }
  InvalidateRect(label, nullptr, TRUE);
}

void UpdateOcrEngineLabel(HWND window) {
  HWND label = Control(window, IdOcrEngineNote);
  if (!label) return;
  const bool winrt = IsWinRtOcrAvailable();
  SetTextRole(label, winrt ? RoleSuccess : RoleMuted);
  SetWindowTextW(label, winrt
      ? TrDual(L"In-process WinRT OCR active (~30–80 ms, offline).",
               L"本机进程内 WinRT OCR 已就绪（约 30–80 ms，完全离线）。").data()
      : TrDual(L"Using Windows PowerShell OCR fallback.",
               L"当前使用 Windows PowerShell OCR 回退引擎。").data());
  InvalidateRect(label, nullptr, TRUE);
}

void UpdateActiveThemeDescription(HWND window) {
  auto& state = *GetState(window);
  HWND label = Control(window, IdActiveThemeDesc);
  if (!label) return;
  const auto& t = CurrentTheme();
  std::wstring text = std::wstring(t.LocalizedName()) + L"  ·  " +
      std::wstring(StyleBadgeName(t.style)) + L"  ·  " +
      std::wstring(t.LocalizedReleaseEffect()) + L"\n" +
      std::wstring(t.LocalizedDescription());
  if (state.pendingFollowSystem) {
    text = std::wstring(TrDual(L"[System Sync Active] ", L"[已开启跟随系统] ")) + text;
  }
  SetWindowTextW(label, text.c_str());
}

void UpdateReducedMotionNote(HWND window) {
  HWND label = Control(window, IdReducedMotionNote);
  if (!label) return;
  if (IsSystemReducedMotionEnabled()) {
    SetWindowTextW(label, TrDual(
        L"Windows Accessibility currently has animations disabled; reduced motion is active automatically.",
        L"检测到 Windows 系统已关闭界面动画，减弱动态效果将自动生效。").data());
  } else {
    SetWindowTextW(label, TrDual(
        L"Disables release ripples, glow transitions, and smooth fade animations across overlays.",
        L"关闭截图松手水波涟漪、光晕过渡与淡入淡出动画。").data());
  }
}

void RefreshLocalizedTexts(HWND window) {
  auto& state = *GetState(window);
  SetWindowTextW(window, FormatWindowTitle(Tr(StrId::SettingsTitle)).c_str());

  // Sidebar tabs
  for (int i = 0; i < PageCount; ++i) {
    if (HWND tab = Control(window, IdTabBase + i)) {
      const std::wstring title(Tr(kPageSpecs[static_cast<size_t>(i)].titleId));
      SetWindowTextW(tab, title.c_str());
    }
  }

  // Registered bilingual controls
  for (const auto& item : state.localizedControls) {
    if (IsWindow(item.hwnd)) {
      const std::wstring text(TrDual(item.en, item.zh));
      SetWindowTextW(item.hwnd, text.c_str());
    }
  }

  // Footer & dynamic show-key label
  if (HWND showKey = Control(window, IdShowKey)) {
    SetWindowTextW(showKey, state.passwordVisible
        ? TrDual(L"Hide", L"隐藏").data()
        : TrDual(L"Show", L"显示").data());
  }

  // Comboboxes with localized entries (preserving selection)
  RefillComboPreserveSelection(Control(window, IdLanguage), {
      std::wstring(TrDual(L"Auto (Follow Windows)", L"自动（跟随系统语言）")),
      std::wstring(TrDual(L"English", L"English（英文）")),
      std::wstring(TrDual(L"简体中文 (Chinese)", L"简体中文"))
  });
  RefillComboPreserveSelection(Control(window, IdBeautifyChrome), {
      std::wstring(TrDual(L"None", L"无边框")),
      L"macOS",
      L"Win11",
      std::wstring(TrDual(L"Glass Bezel", L"磨砂玻璃框"))
  });
  RefillComboPreserveSelection(Control(window, IdBeautifyAspect), {
      std::wstring(TrDual(L"Auto (Fit Screenshot)", L"自动（适配截图）")),
      L"16:9", L"4:3", L"1:1", L"3:2", L"9:16"
  });
  RefillComboPreserveSelection(Control(window, IdWatermarkCorner), {
      std::wstring(TrDual(L"Top Left", L"左上角")),
      std::wstring(TrDual(L"Top Right", L"右上角")),
      std::wstring(TrDual(L"Bottom Left", L"左下角")),
      std::wstring(TrDual(L"Bottom Right", L"右下角"))
  });

  if (HWND ocrCombo = Control(window, IdOcrLanguage)) {
    std::vector<std::wstring> ocrLabels;
    ocrLabels.reserve(state.ocrOptions.size());
    for (const auto& opt : state.ocrOptions) {
      ocrLabels.push_back(IsChinese() ? opt.labelZh : opt.labelEn);
    }
    RefillComboPreserveSelection(ocrCombo, ocrLabels);
  }

  // Cue banners
  const std::wstring optionalCue(TrDual(L"Unassigned (optional)", L"未绑定（可选）"));
  for (int i = kRequiredHotkeyCount; i < kHotkeySlotCount; ++i) {
    if (HWND edit = Control(window, kHotkeySlots[static_cast<size_t>(i)].editId)) {
      SendMessageW(edit, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(optionalCue.c_str()));
    }
  }
  if (HWND prompt = Control(window, IdVisionPrompt)) {
    const std::wstring cue(TrDual(
        L"Optional default custom prompt for AI Vision Studio (supports {target_language})…",
        L"可选：自定义 AI 识图默认提示词（支持 {target_language} 占位符）…"));
    SendMessageW(prompt, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(cue.c_str()));
  }

  UpdateReducedMotionNote(window);
  UpdateHotkeyConflictStatus(window);
  UpdateBackdropLabel(window);
  UpdatePaletteLabel(window);
  UpdatePinSummary(window);
  UpdateProviderHint(window);
  UpdateAiTestStatusLabel(window);
  UpdateOcrEngineLabel(window);
  UpdateFilenamePreview(window);
  UpdateActiveThemeDescription(window);

  UpdateFonts(state);
  RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_ERASE);
}

void ApplyLiveThemeRefresh(HWND window) {
  auto& state = *GetState(window);
  ApplySettingsFrame(state);
  ApplyChildControlTheme(window);
  UpdateActiveThemeDescription(window);
  for (auto& [id, sliderHwnd] : state.sliders) {
    (void)id;
    InvalidateRect(sliderHwnd, nullptr, FALSE);
  }
  RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_ERASE);
}

// ---------------------------------------------------------------------------
// Owner-Drawn GDI+ Renderers (Sidebar, Toggles, Segments, Swatches, Tiles)
// ---------------------------------------------------------------------------

void DrawThemeSwatchCard(Gdiplus::Graphics& g, const Gdiplus::RectF& bounds,
                         const Theme& cardTheme, bool selected, bool hovered, bool focused,
                         float scale) {
  const auto& uiTheme = CurrentTheme();
  const Gdiplus::RectF card(bounds.X + 2.0f * scale, bounds.Y + 2.0f * scale,
                            bounds.Width - 4.0f * scale, bounds.Height - 4.0f * scale);
  const float radius = std::max(4.0f, cardTheme.panelRadius * 0.65f) * scale;
  auto path = CreateThemePath(card, radius, cardTheme.chamfered);

  // Fill card with the theme's authentic gradient
  Gdiplus::LinearGradientBrush bg(
      Gdiplus::PointF(card.X, card.Y), Gdiplus::PointF(card.GetRight(), card.GetBottom()),
      Gdiplus::Color(255, cardTheme.bgGradientStart.GetR(), cardTheme.bgGradientStart.GetG(),
                     cardTheme.bgGradientStart.GetB()),
      Gdiplus::Color(255, cardTheme.bgGradientEnd.GetR(), cardTheme.bgGradientEnd.GetG(),
                     cardTheme.bgGradientEnd.GetB()));
  g.FillPath(&bg, path.get());

  // Mini glass preview bar inside top half
  const float pad = 9.0f * scale;
  const Gdiplus::RectF miniBar(card.X + pad, card.Y + pad,
                               card.Width - pad * 2.0f, 34.0f * scale);
  auto miniPath = CreateThemePath(miniBar, std::max(3.0f, cardTheme.buttonRadius * 0.7f) * scale,
                                  cardTheme.chamfered);
  Gdiplus::SolidBrush miniFill(cardTheme.surfaceElevated);
  g.FillPath(&miniFill, miniPath.get());
  Gdiplus::Pen miniBorder(cardTheme.borderSubtle, 1.0f);
  g.DrawPath(&miniBorder, miniPath.get());

  // Accent pill & secondary dot inside mini preview
  const Gdiplus::RectF accentPill(miniBar.X + 7.0f * scale, miniBar.Y + 9.0f * scale,
                                  42.0f * scale, 16.0f * scale);
  auto pillPath = CreateThemePath(accentPill, 4.0f * scale, cardTheme.chamfered);
  Gdiplus::LinearGradientBrush pillGrad(
      Gdiplus::PointF(accentPill.X, accentPill.Y),
      Gdiplus::PointF(accentPill.GetRight(), accentPill.GetBottom()),
      Gdiplus::Color(255, cardTheme.accentPrimary.GetR(), cardTheme.accentPrimary.GetG(),
                     cardTheme.accentPrimary.GetB()),
      Gdiplus::Color(255, cardTheme.accentSecondary.GetR(), cardTheme.accentSecondary.GetG(),
                     cardTheme.accentSecondary.GetB()));
  g.FillPath(&pillGrad, pillPath.get());

  // Accent dots
  Gdiplus::SolidBrush dot1(cardTheme.accentPrimary);
  Gdiplus::SolidBrush dot2(cardTheme.accentSecondary);
  const float dotSz = 7.0f * scale;
  g.FillEllipse(&dot1, accentPill.GetRight() + 7.0f * scale, miniBar.Y + 13.5f * scale, dotSz, dotSz);
  g.FillEllipse(&dot2, accentPill.GetRight() + 17.0f * scale, miniBar.Y + 13.5f * scale, dotSz, dotSz);

  // Light / Dark micro-badge at top-right of mini preview
  const std::wstring_view modeText = cardTheme.isLight
      ? TrDual(L"Light", L"浅色") : TrDual(L"Dark", L"深色");
  const float badgeW = 36.0f * scale;
  const Gdiplus::RectF modeBadge(miniBar.GetRight() - badgeW - 5.0f * scale,
                                 miniBar.Y + 8.0f * scale, badgeW, 18.0f * scale);
  auto modePath = CreateThemePath(modeBadge, 4.0f * scale, false);
  Gdiplus::SolidBrush modeBg(cardTheme.isLight ? Gdiplus::Color(220, 226, 232, 240)
                                               : Gdiplus::Color(150, 0, 0, 0));
  g.FillPath(&modeBg, modePath.get());
  DrawGdiText(g, modeText, modeBadge, 9.5f * scale, cardTheme.textSecondary,
              Gdiplus::FontStyleBold, Gdiplus::StringAlignmentCenter);

  // Theme localized name
  const Gdiplus::RectF nameRect(card.X + pad, miniBar.GetBottom() + 7.0f * scale,
                                card.Width - pad * 2.0f, 20.0f * scale);
  DrawGdiText(g, cardTheme.LocalizedShortName(), nameRect, 12.5f * scale,
              cardTheme.textPrimary, Gdiplus::FontStyleBold);

  // Style engine badge pill (RippleGlass / StudioMono / CyberHud / FrostedPaper)
  const std::wstring_view styleText = StyleBadgeName(cardTheme.style);
  const Gdiplus::RectF styleBadge(card.X + pad, nameRect.GetBottom() + 3.0f * scale,
                                  84.0f * scale, 18.0f * scale);
  auto stylePath = CreateThemePath(styleBadge, 4.0f * scale, cardTheme.chamfered);
  Gdiplus::SolidBrush styleBg(cardTheme.surfaceHover);
  g.FillPath(&styleBg, stylePath.get());
  DrawGdiText(g, styleText, styleBadge, 9.5f * scale, cardTheme.textAccent,
              Gdiplus::FontStyleBold, Gdiplus::StringAlignmentCenter, MonoFontFamily());

  // Card rim & active selection ring
  if (selected) {
    Gdiplus::Pen selPen(uiTheme.accentPrimary, 2.2f * scale);
    g.DrawPath(&selPen, path.get());
    const float checkSz = 18.0f * scale;
    const Gdiplus::RectF checkRect(card.GetRight() - checkSz - 7.0f * scale,
                                   card.GetBottom() - checkSz - 7.0f * scale, checkSz, checkSz);
    Gdiplus::SolidBrush checkBg(uiTheme.accentPrimary);
    g.FillEllipse(&checkBg, checkRect);
    DrawUiIcon(g, UiIcon::Check,
               Gdiplus::RectF(checkRect.X + 3.0f * scale, checkRect.Y + 3.0f * scale,
                              checkSz - 6.0f * scale, checkSz - 6.0f * scale),
               uiTheme.textOnAccent, 1.6f);
  } else {
    Gdiplus::Pen borderPen((hovered || focused) ? uiTheme.borderStrong : cardTheme.borderColor,
                           (hovered || focused) ? 1.5f * scale : 1.0f);
    g.DrawPath(&borderPen, path.get());
  }
}

void DrawBackdropTile(Gdiplus::Graphics& g, const Gdiplus::RectF& bounds,
                      const BeautifyPreset& preset, bool selected, bool hovered, bool focused,
                      float scale) {
  const auto& theme = CurrentTheme();
  const Gdiplus::RectF tile(bounds.X + 2.0f * scale, bounds.Y + 2.0f * scale,
                            bounds.Width - 4.0f * scale, bounds.Height - 4.0f * scale);
  auto path = CreateThemePath(tile, 7.0f * scale, false);
  const Gdiplus::GraphicsState saved = g.Save();
  g.SetClip(path.get(), Gdiplus::CombineModeIntersect);

  if (preset.kind == BeautifyBackdropKind::Transparent) {
    DrawCheckerboard(g, tile, 6.0f * scale, theme.isLight);
  } else if (preset.kind == BeautifyBackdropKind::Solid) {
    Gdiplus::SolidBrush fill(preset.colorA);
    g.FillRectangle(&fill, tile);
    if (preset.id == L"custom_solid") {
      const Gdiplus::Color iconInk = RelativeLuminance(preset.colorA) > 0.45
          ? Gdiplus::Color(220, 20, 26, 38) : Gdiplus::Color(235, 248, 251, 255);
      DrawUiIcon(g, UiIcon::Palette,
                 Gdiplus::RectF(tile.X + tile.Width * 0.5f - 8.0f * scale,
                                tile.Y + tile.Height * 0.5f - 8.0f * scale,
                                16.0f * scale, 16.0f * scale),
                 iconInk, 1.4f);
    }
  } else {
    Gdiplus::LinearGradientBrush grad(
        Gdiplus::PointF(tile.X, tile.Y), Gdiplus::PointF(tile.GetRight(), tile.GetBottom()),
        preset.colorA, preset.colorC);
    Gdiplus::Color cols[3] = {preset.colorA, preset.colorB, preset.colorC};
    Gdiplus::REAL pos[3] = {0.0f, 0.5f, 1.0f};
    grad.SetInterpolationColors(cols, pos, 3);
    g.FillRectangle(&grad, tile);
    if (preset.kind == BeautifyBackdropKind::Mesh) {
      Gdiplus::GraphicsPath orb;
      orb.AddEllipse(tile.X - tile.Width * 0.1f, tile.Y - tile.Height * 0.1f,
                     tile.Width * 0.7f, tile.Height * 0.8f);
      Gdiplus::PathGradientBrush pgb(&orb);
      pgb.SetCenterColor(Gdiplus::Color(150, preset.colorA.GetR(), preset.colorA.GetG(),
                                        preset.colorA.GetB()));
      Gdiplus::Color surr(0, preset.colorA.GetR(), preset.colorA.GetG(), preset.colorA.GetB());
      INT cnt = 1;
      pgb.SetSurroundColors(&surr, &cnt);
      g.FillPath(&pgb, &orb);
    }
  }
  g.Restore(saved);

  const Gdiplus::Color rim = selected ? theme.accentPrimary
      : ((hovered || focused) ? theme.borderStrong : theme.borderSubtle);
  Gdiplus::Pen border(rim, selected ? 2.2f * scale : 1.0f);
  g.DrawPath(&border, path.get());

  if (selected) {
    const float sz = 14.0f * scale;
    const Gdiplus::RectF badge(tile.GetRight() - sz - 4.0f * scale, tile.Y + 4.0f * scale, sz, sz);
    Gdiplus::SolidBrush bb(theme.accentPrimary);
    g.FillEllipse(&bb, badge);
    DrawUiIcon(g, UiIcon::Check,
               Gdiplus::RectF(badge.X + 2.5f * scale, badge.Y + 2.5f * scale,
                              sz - 5.0f * scale, sz - 5.0f * scale),
               theme.textOnAccent, 1.6f);
  }
}

void DrawOwnerButton(const DRAWITEMSTRUCT& item, SettingsState& state) {
  const auto& theme = CurrentTheme();
  const int id = static_cast<int>(item.CtlID);
  const auto metaIt = state.buttonMeta.find(id);
  const ButtonMeta meta = metaIt != state.buttonMeta.end() ? metaIt->second : ButtonMeta{};
  const float scale = static_cast<float>(state.dpi) / 96.0f;
  const int w = std::max(1, RectWidth(item.rcItem));
  const int h = std::max(1, RectHeight(item.rcItem));

  const bool pressed = (item.itemState & ODS_SELECTED) != 0;
  const bool focused = (item.itemState & ODS_FOCUS) != 0;
  const bool disabled = (item.itemState & ODS_DISABLED) != 0;
  const bool hovered = GetPropW(item.hwndItem, kPropButtonHover) != nullptr;

  HDC mem = CreateCompatibleDC(item.hDC);
  HBITMAP bmp = CreateCompatibleBitmap(item.hDC, w, h);
  HGDIOBJ oldBmp = SelectObject(mem, bmp);

  {
    Gdiplus::Graphics g(mem);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);

    const bool onMainWindow = GetParent(item.hwndItem) == state.window;
    const Gdiplus::Color clearBg = onMainWindow
        ? (meta.kind == ButtonKind::Nav || id == IdOpenConfig ? SidebarFillColor(theme) : OpaqueBg(theme))
        : CardFillColor(theme);
    g.Clear(clearBg);

    const Gdiplus::RectF full(0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h));

    if (meta.kind == ButtonKind::ThemeCard) {
      const auto& themes = GetAvailableThemes();
      if (meta.auxIndex >= 0 && static_cast<size_t>(meta.auxIndex) < themes.size()) {
        const auto& cardTheme = themes[static_cast<size_t>(meta.auxIndex)];
        const bool selected = (cardTheme.id == CurrentTheme().id);
        DrawThemeSwatchCard(g, full, cardTheme, selected, hovered, focused, scale);
      }
    } else if (meta.kind == ButtonKind::BackdropTile) {
      const auto& bgs = GetBeautifyBackgrounds();
      if (meta.auxIndex >= 0 && static_cast<size_t>(meta.auxIndex) < bgs.size()) {
        const auto& preset = bgs[static_cast<size_t>(meta.auxIndex)];
        const bool selected = (_wcsicmp(preset.id.c_str(), state.pendingBeautifyBg.c_str()) == 0);
        DrawBackdropTile(g, full, preset, selected, hovered, focused, scale);
      }
    } else if (meta.kind == ButtonKind::Toggle) {
      const bool checked = GetToggleValue(state, id);
      const Gdiplus::RectF row(1.0f, 1.0f, full.Width - 2.0f, full.Height - 2.0f);
      if (hovered || focused) {
        auto rowPath = CreateThemePath(row, 6.0f * scale, theme.chamfered);
        Gdiplus::SolidBrush rowBg(hovered ? theme.surfaceHover
                                          : Gdiplus::Color(24, theme.accentPrimary.GetR(),
                                                           theme.accentPrimary.GetG(),
                                                           theme.accentPrimary.GetB()));
        g.FillPath(&rowBg, rowPath.get());
        if (focused) {
          Gdiplus::Pen fpen(theme.borderStrong, 1.0f);
          g.DrawPath(&fpen, rowPath.get());
        }
      }

      wchar_t label[256]{};
      GetWindowTextW(item.hwndItem, label, _countof(label));
      const float pillW = 40.0f * scale;
      const float pillH = 22.0f * scale;
      const float pillX = full.Width - pillW - 6.0f * scale;
      const float pillY = (full.Height - pillH) * 0.5f;

      const Gdiplus::RectF textRect(6.0f * scale, 0.0f,
                                    std::max(10.0f, pillX - 16.0f * scale), full.Height);
      DrawGdiText(g, label, textRect, 13.0f * scale,
                  disabled ? theme.textMuted : theme.textPrimary, Gdiplus::FontStyleRegular);

      // Fluent pill switch track
      auto pillPath = CreateThemePath(Gdiplus::RectF(pillX, pillY, pillW, pillH), pillH * 0.5f, false);
      if (checked) {
        Gdiplus::SolidBrush onBrush(pressed ? theme.accentSecondary : theme.accentPrimary);
        g.FillPath(&onBrush, pillPath.get());
      } else {
        Gdiplus::SolidBrush offBrush(ElevatedFillColor(theme));
        g.FillPath(&offBrush, pillPath.get());
        Gdiplus::Pen offBorder(hovered ? theme.borderStrong : theme.borderSubtle, 1.2f * scale);
        g.DrawPath(&offBorder, pillPath.get());
      }

      // Sliding circular knob
      const float knobSz = 14.0f * scale;
      const float knobPad = 4.0f * scale;
      const float knobX = checked ? (pillX + pillW - knobSz - knobPad) : (pillX + knobPad);
      const float knobY = pillY + (pillH - knobSz) * 0.5f;
      Gdiplus::SolidBrush knobBrush(checked ? theme.textOnAccent : theme.textSecondary);
      g.FillEllipse(&knobBrush, knobX, knobY, knobSz, knobSz);
    } else if (meta.kind == ButtonKind::Nav) {
      const bool selected = (id - IdTabBase) == state.page;
      const Gdiplus::RectF pill(1.0f, 1.0f, full.Width - 2.0f, full.Height - 2.0f);
      const float rad = std::min(theme.buttonRadius, 8.0f) * scale;
      auto pillPath = CreateThemePath(pill, rad, theme.chamfered);

      if (selected) {
        Gdiplus::SolidBrush bg(theme.surfaceActive);
        g.FillPath(&bg, pillPath.get());
        // Active left accent bar
        const float barH = std::max(14.0f * scale, pill.Height * 0.52f);
        auto bar = CreateThemePath(
            Gdiplus::RectF(pill.X + 4.0f * scale, pill.Y + (pill.Height - barH) * 0.5f,
                           3.0f * scale, barH),
            1.5f * scale, false);
        Gdiplus::SolidBrush accent(theme.accentPrimary);
        g.FillPath(&accent, bar.get());
      } else if (hovered || pressed) {
        Gdiplus::SolidBrush bg(theme.surfaceHover);
        g.FillPath(&bg, pillPath.get());
      }
      if (focused) {
        Gdiplus::Pen fpen(theme.borderStrong, 1.1f * scale);
        g.DrawPath(&fpen, pillPath.get());
      }

      const float iconSz = 15.0f * scale;
      const Gdiplus::RectF iconBox(pill.X + 14.0f * scale,
                                   pill.Y + (pill.Height - iconSz) * 0.5f, iconSz, iconSz);
      DrawUiIcon(g, meta.icon, iconBox,
                 selected ? theme.textAccent : (hovered ? theme.textPrimary : theme.textSecondary),
                 1.45f);

      wchar_t label[96]{};
      GetWindowTextW(item.hwndItem, label, _countof(label));
      const Gdiplus::RectF textRect(iconBox.GetRight() + 10.0f * scale, pill.Y,
                                    pill.GetRight() - iconBox.GetRight() - 16.0f * scale, pill.Height);
      DrawGdiText(g, label, textRect, 12.5f * scale,
                  selected ? theme.textAccent : (hovered ? theme.textPrimary : theme.textSecondary),
                  selected ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular);
    } else {
      // Primary / Secondary / Danger / Segment buttons
      bool segActive = false;
      if (meta.kind == ButtonKind::Segment) {
        if (id == IdStageQuick) segActive = !state.pendingDefaultEditStage;
        else if (id == IdStageEdit) segActive = state.pendingDefaultEditStage;
        else if (id == IdRecFormatGif) segActive = (state.pendingRecordFormat != L"mp4");
        else if (id == IdRecFormatMp4) segActive = (state.pendingRecordFormat == L"mp4");
        else if (id == IdFmtPng) segActive = (state.pendingExportFormat == L"png");
        else if (id == IdFmtJpeg) segActive = (state.pendingExportFormat == L"jpg");
        else if (id == IdFmtBmp) segActive = (state.pendingExportFormat == L"bmp");
        else if (id == IdFmtTiff) segActive = (state.pendingExportFormat == L"tiff");
      }

      const bool isPrimary = (meta.kind == ButtonKind::Primary) || segActive;
      const Gdiplus::RectF box(1.0f, 1.0f, full.Width - 2.0f, full.Height - 2.0f);
      const float rad = std::min(theme.buttonRadius, 8.0f) * scale;
      auto boxPath = CreateThemePath(box, rad, theme.chamfered);

      if (isPrimary) {
        Gdiplus::Color fillCol = disabled ? theme.borderSubtle
            : (pressed ? theme.accentSecondary : theme.accentPrimary);
        Gdiplus::SolidBrush bg(fillCol);
        g.FillPath(&bg, boxPath.get());
        Gdiplus::Pen rim(focused ? theme.borderStrong : theme.accentBorder, focused ? 1.5f * scale : 1.0f);
        g.DrawPath(&rim, boxPath.get());
      } else {
        Gdiplus::Color fillCol = pressed ? theme.surfaceActive
            : (hovered ? AlphaCompositeOver(theme.surfaceHover, ElevatedFillColor(theme))
                       : ElevatedFillColor(theme));
        Gdiplus::SolidBrush bg(fillCol);
        g.FillPath(&bg, boxPath.get());
        Gdiplus::Color rimCol = (meta.kind == ButtonKind::Danger && hovered)
            ? theme.semanticDanger
            : (focused || hovered ? theme.borderStrong : theme.borderSubtle);
        Gdiplus::Pen rim(rimCol, (focused ? 1.4f : 1.0f) * scale);
        g.DrawPath(&rim, boxPath.get());
      }

      wchar_t label[128]{};
      GetWindowTextW(item.hwndItem, label, _countof(label));
      const Gdiplus::Color textCol = disabled ? theme.textMuted
          : (isPrimary ? theme.textOnAccent
                       : (meta.kind == ButtonKind::Danger && hovered ? theme.semanticDanger : theme.textPrimary));

      if (meta.hasIcon) {
        const float iconSz = 14.0f * scale;
        const float leftPad = 12.0f * scale;
        const Gdiplus::RectF iconBox(box.X + leftPad, box.Y + (box.Height - iconSz) * 0.5f,
                                     iconSz, iconSz);
        DrawUiIcon(g, meta.icon, iconBox, textCol, 1.45f);
        const Gdiplus::RectF textRect(iconBox.GetRight() + 7.0f * scale, box.Y,
                                      box.GetRight() - iconBox.GetRight() - 14.0f * scale, box.Height);
        DrawGdiText(g, label, textRect, 12.5f * scale, textCol,
                    isPrimary ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular,
                    Gdiplus::StringAlignmentNear);
      } else {
        DrawGdiText(g, label, box, 12.5f * scale, textCol,
                    isPrimary ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular,
                    Gdiplus::StringAlignmentCenter);
      }
    }
  }

  BitBlt(item.hDC, 0, 0, w, h, mem, 0, 0, SRCCOPY);
  SelectObject(mem, oldBmp);
  DeleteObject(bmp);
  DeleteDC(mem);
}

// ---------------------------------------------------------------------------
// Content Pane Custom Painting (Cards, Palette Swatches, API Ref, About Card)
// ---------------------------------------------------------------------------

void PaintContentPane(SettingsState& state, HWND window) {
  PAINTSTRUCT ps{};
  HDC target = BeginPaint(window, &ps);
  RECT client{};
  GetClientRect(window, &client);
  const int w = std::max(1, RectWidth(client));
  const int h = std::max(1, RectHeight(client));

  HDC mem = CreateCompatibleDC(target);
  HBITMAP bmp = CreateCompatibleBitmap(target, w, h);
  HGDIOBJ oldBmp = SelectObject(mem, bmp);

  {
    const auto& theme = CurrentTheme();
    const float scale = static_cast<float>(state.dpi) / 96.0f;
    const float sx = static_cast<float>(state.scrollX);
    const float sy = static_cast<float>(state.scrollY);
    auto toRectF = [&](int l, int t, int r, int b) {
      return Gdiplus::RectF(ScaleF(state, static_cast<float>(l)) - sx,
                            ScaleF(state, static_cast<float>(t)) - sy,
                            ScaleF(state, static_cast<float>(r - l)),
                            ScaleF(state, static_cast<float>(b - t)));
    };

    Gdiplus::Graphics g(mem);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);
    g.Clear(OpaqueBg(theme));

    const float cardRadius = theme.panelRadius * scale;
    const Gdiplus::Color cardFill = CardFillColor(theme);
    const Gdiplus::Color cardRim = theme.chamfered ? theme.borderStrong : theme.borderSubtle;

    for (const auto& card : state.cards) {
      if (card.page != state.page) continue;
      const Gdiplus::RectF rf = toRectF(card.bounds.left, card.bounds.top,
                                        card.bounds.right, card.bounds.bottom);
      auto path = CreateThemePath(rf, cardRadius, theme.chamfered);
      Gdiplus::SolidBrush fill(cardFill);
      g.FillPath(&fill, path.get());
      Gdiplus::Pen border(cardRim, 1.0f);
      g.DrawPath(&border, path.get());

      // Subtle specular top accent line on non-light themes
      if (!theme.isLight && rf.Width > 36.0f * scale) {
        const float inset = (theme.chamfered ? cardRadius + 4.0f : 16.0f) * scale;
        Gdiplus::Pen sheen(Gdiplus::Color(48, theme.topShineColor.GetR(),
                                          theme.topShineColor.GetG(), theme.topShineColor.GetB()),
                           1.0f);
        g.DrawLine(&sheen, rf.X + inset, rf.Y + 0.8f, rf.GetRight() - inset, rf.Y + 0.8f);
      }

      // Card section title
      if (card.titleEn && card.titleZh) {
        const Gdiplus::RectF titleRect(rf.X + 20.0f * scale, rf.Y + 14.0f * scale,
                                       rf.Width - 40.0f * scale, 24.0f * scale);
        DrawGdiText(g, TrDual(card.titleEn, card.titleZh), titleRect, 14.0f * scale,
                    theme.textPrimary, Gdiplus::FontStyleBold);
      }
    }

    // Page 4 (Annotation & Beautifier): 16-Color Recent Palette Swatch Strip
    if (state.page == PageAnnotation) {
      const float stripTop = ScaleF(state, 876.0f) - sy;
      const float startX = ScaleF(state, static_cast<float>(kInnerLeft)) - sx;
      const float swW = 33.0f * scale;
      const float swH = 28.0f * scale;
      const float gap = 6.9f * scale;
      for (int i = 0; i < 16; ++i) {
        const Gdiplus::RectF cell(startX + static_cast<float>(i) * (swW + gap),
                                  stripTop, swW, swH);
        auto cellPath = CreateThemePath(cell, 5.0f * scale, theme.chamfered);
        if (static_cast<size_t>(i) < state.pendingColorHistory.size()) {
          Gdiplus::SolidBrush sb(FromColorRef(state.pendingColorHistory[static_cast<size_t>(i)]));
          g.FillPath(&sb, cellPath.get());
          Gdiplus::Pen rim(theme.borderColor, 1.0f);
          g.DrawPath(&rim, cellPath.get());
        } else {
          Gdiplus::SolidBrush emptyBg(ElevatedFillColor(theme));
          g.FillPath(&emptyBg, cellPath.get());
          Gdiplus::Pen dashed(theme.borderSubtle, 1.0f);
          g.DrawPath(&dashed, cellPath.get());
        }
      }
    }

    // Page 10 (Automation, API & About JJJ): Quick Reference Code Box & About JJJ v1.0.0 Brand Card
    if (state.page == PageAutomation) {
      // Quick reference monospace box inside Card 2 (y = 244..526)
      const Gdiplus::RectF refBox = toRectF(kInnerLeft, 290, kCardRight - 20, 466);
      auto refPath = CreateThemePath(refBox, 8.0f * scale, theme.chamfered);
      Gdiplus::SolidBrush refBg(ElevatedFillColor(theme));
      g.FillPath(&refBg, refPath.get());
      Gdiplus::Pen refBorder(theme.borderSubtle, 1.0f);
      g.DrawPath(&refBorder, refPath.get());

      const std::array<std::wstring, 7> lines = {
          L"URL:   jjj://capture?mode=region|window|fullscreen|scroll|pin|translate|ocr|record",
          L"       jjj://history   ·   jjj://settings   ·   feathershot://... (legacy)",
          L"AUTH:  Authorization: Bearer <token>",
          L"GET    /v2/status                        GET  /v2/history?q=&mode=&limit=50",
          L"POST   /v2/capture                       POST /v2/capture/repeat",
          L"POST   /v2/ocr?source=clipboard|region   POST /v2/pin/clipboard",
          L"POST   /v2/pins/toggle | arrange | unghost | close"
      };
      for (size_t i = 0; i < lines.size(); ++i) {
        const Gdiplus::RectF lr(refBox.X + 12.0f * scale,
                                refBox.Y + (10.0f + static_cast<float>(i) * 22.0f) * scale,
                                refBox.Width - 24.0f * scale, 20.0f * scale);
        const Gdiplus::Color col = (i <= 2) ? theme.textAccent : theme.textSecondary;
        DrawGdiText(g, lines[i], lr, 11.0f * scale, col, Gdiplus::FontStyleRegular,
                    Gdiplus::StringAlignmentNear, MonoFontFamily());
      }

      // About JJJ v1.0.0 Brand Card (Card 3: y = 544..744)
      const Gdiplus::RectF brandBox = toRectF(kInnerLeft, 590, kInnerLeft + 54, 644);
      DrawBrandMark(g, brandBox, theme, theme.statusDotActive);

      const Gdiplus::RectF brandTitle = toRectF(kInnerLeft + 70, 588, kCardRight - 24, 616);
      const std::wstring versionTitle = std::wstring(BrandName()) + L"  v" + JJJ_WIDEN(JJJ_VERSION);
      DrawGdiText(g, versionTitle, brandTitle, 17.5f * scale, theme.textPrimary, Gdiplus::FontStyleBold);

      const Gdiplus::RectF taglineRect = toRectF(kInnerLeft + 70, 618, kCardRight - 24, 642);
      DrawGdiText(g, BrandTagline(), taglineRect, 12.5f * scale, theme.textAccent, Gdiplus::FontStyleRegular);

      const Gdiplus::RectF specRect = toRectF(kInnerLeft, 654, kCardRight - 20, 682);
      DrawGdiText(g,
                  TrDual(L"Native C++20 · WinRT OCR · 11 Studio Themes · Beautifier · GIF/MP4 · Pinboard v2 · Local API v2",
                         L"原生 C++20 · 本机 WinRT OCR · 11 款主题 · 美化工作室 · GIF/MP4 录屏 · 贴屏 v2 · 本机 API v2"),
                  specRect, 11.5f * scale, theme.textMuted);
    }
  }

  BitBlt(target, 0, 0, w, h, mem, 0, 0, SRCCOPY);
  SelectObject(mem, oldBmp);
  DeleteObject(bmp);
  DeleteDC(mem);
  EndPaint(window, &ps);
}

LRESULT CALLBACK ContentProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
  if (message == WM_NCCREATE) {
    SetWindowLongPtrW(window, GWLP_USERDATA,
                      reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams));
  }
  auto* state = GetState(window);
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
    case WM_PAINT:
      PaintContentPane(*state, window);
      return 0;
    case WM_MOUSEWHEEL:
    case WM_VSCROLL:
    case WM_HSCROLL: {
      const bool horizontal = (message == WM_HSCROLL);
      SCROLLINFO info{sizeof(info), SIF_ALL};
      GetScrollInfo(window, horizontal ? SB_HORZ : SB_VERT, &info);
      int pos = info.nPos;
      if (message == WM_MOUSEWHEEL) {
        pos -= GET_WHEEL_DELTA_WPARAM(wParam) * Scale(*state, 48) / WHEEL_DELTA;
      } else {
        switch (LOWORD(wParam)) {
          case SB_LINEUP:     pos -= Scale(*state, 36); break;
          case SB_LINEDOWN:   pos += Scale(*state, 36); break;
          case SB_PAGEUP:     pos -= static_cast<int>(info.nPage); break;
          case SB_PAGEDOWN:   pos += static_cast<int>(info.nPage); break;
          case SB_THUMBTRACK: pos = info.nTrackPos; break;
          case SB_TOP:        pos = info.nMin; break;
          case SB_BOTTOM:     pos = info.nMax; break;
          default: return 0;
        }
      }
      if (horizontal) state->scrollX = pos;
      else state->scrollY = pos;
      LayoutContent(*state);
      return 0;
    }
    default:
      break;
  }
  return DefWindowProcW(window, message, wParam, lParam);
}

// ---------------------------------------------------------------------------
// Folder Picker Dialog
// ---------------------------------------------------------------------------

std::optional<fs::path> PickFolder(HWND owner, const fs::path& initial) {
  ComPtr<IFileDialog> dialog;
  if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) {
    return std::nullopt;
  }
  DWORD options = 0;
  dialog->GetOptions(&options);
  dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
  const std::wstring title(TrDual(L"Select Capture Folder", L"选择截图保存目录"));
  dialog->SetTitle(title.c_str());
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

// ---------------------------------------------------------------------------
// Page Builders (All 10 Categories)
// ---------------------------------------------------------------------------

void BuildGeneralPage(HWND window, const Config& config) {
  auto& state = *GetState(window);

  AddCard(window, PageGeneral, 12, 232, L"Language & Interface", L"语言与界面");
  AddLabel(window, PageGeneral, L"Display Language", L"界面语言", kInnerLeft, 68, 160, 22);
  HWND langCombo = AddCombo(window, PageGeneral, IdLanguage, 214, 62, 462, 180);
  const int langIdx = state.pendingLanguage == Lang::En ? 1
      : (state.pendingLanguage == Lang::ZhCn ? 2 : 0);
  RefillComboPreserveSelection(langCombo, {
      std::wstring(TrDual(L"Auto (Follow Windows)", L"自动（跟随系统语言）")),
      std::wstring(TrDual(L"English", L"English（英文）")),
      std::wstring(TrDual(L"简体中文 (Chinese)", L"简体中文"))
  }, langIdx);
  SendMessageW(langCombo, CB_SETCURSEL, static_cast<WPARAM>(langIdx), 0);
  AddLabel(window, PageGeneral,
           L"Switches all JJJ menus, overlays, and studio windows live (restored if you cancel).",
           L"实时预览并切换所有菜单、取景器与工作室语言（取消设置时自动还原）。",
           214, 96, 462, 20, RoleMuted, FontSmall);

  AddToggle(window, PageGeneral, IdAutorun,
            L"Launch JJJ automatically at Windows sign-in",
            L"登录 Windows 后自动在托盘静默启动 JJJ",
            kInnerLeft, 130, kInnerWidth, config.launchAtLogin);
  AddToggle(window, PageGeneral, IdReducedMotion,
            L"Reduce motion & animations",
            L"减弱动态效果（关闭水波涟漪与淡入淡出）",
            kInnerLeft, 170, kInnerWidth, config.reducedMotion);
  AddDynamicLabel(window, PageGeneral, L"", kInnerLeft + 6, 206, kInnerWidth - 12, 24,
                  RoleMuted, FontSmall, IdReducedMotionNote);

  AddCard(window, PageGeneral, 260, 224, L"Sound & Configuration", L"音效与配置存储");
  AddToggle(window, PageGeneral, IdPlaySound,
            L"Play camera shutter sound when capture completes",
            L"截图完成时播放清脆提示音效",
            kInnerLeft, 314, kInnerWidth, config.playSound);
  AddLabel(window, PageGeneral, L"Configuration Directory", L"配置数据目录",
           kInnerLeft, 362, 220, 20, RoleMuted, FontSmall);
  AddDynamicLabel(window, PageGeneral, Config::DataDirectory().wstring(),
                  kInnerLeft, 386, 474, 24, RoleNormal, FontMonoSmall, IdConfigDirDisplay);
  AddOwnerButton(window, PageGeneral, IdOpenConfigPage, L"Open Folder", L"打开目录",
                 ButtonKind::Secondary, 534, 380, 142, 32, true, UiIcon::Folder);
  AddLabel(window, PageGeneral,
           L"Settings are stored in settings.ini and AI keys are protected with Windows DPAPI in secret.bin.",
           L"常规配置保存在 settings.ini，AI 密钥经 Windows DPAPI 加密后保存在 secret.bin。",
           kInnerLeft, 430, kInnerWidth, 34, RoleMuted, FontSmall);
}

void BuildCapturePage(HWND window, const Config& config) {
  AddCard(window, PageCapture, 12, 316, L"Capture Workflow & Stage", L"截图流程与阶段");
  AddToggle(window, PageCapture, IdSaveDefault,
            L"Automatically save every capture to disk (in addition to clipboard)",
            L"截图完成后自动保存图片文件（同时写入剪贴板）",
            kInnerLeft, 64, kInnerWidth, config.saveByDefault);

  AddLabel(window, PageCapture, L"Default Capture Stage", L"默认截图阶段",
           kInnerLeft, 114, 170, 22);
  AddOwnerButton(window, PageCapture, IdStageQuick, L"Quick (Instant Copy)", L"极速（松手即截）",
                 ButtonKind::Segment, 220, 108, 220, 34, true, UiIcon::QuickBolt);
  AddOwnerButton(window, PageCapture, IdStageEdit, L"Edit (Annotate Dock)", L"编辑（停留标注栏）",
                 ButtonKind::Segment, 452, 108, 224, 34, true, UiIcon::EditStage);
  AddLabel(window, PageCapture,
           L"Press E inside the capture overlay at any time to toggle between Quick and Edit stage.",
           L"在取景器内随时按 E 键可在极速模式与编辑标注模式之间切换。",
           220, 148, 456, 20, RoleMuted, FontSmall);

  AddToggle(window, PageCapture, IdShowCursor,
            L"Include mouse cursor in standard captures (always hidden during scroll capture)",
            L"普通截图包含鼠标指针（滚动长截图始终自动隐藏）",
            kInnerLeft, 182, kInnerWidth, config.showCursor);

  AddLabel(window, PageCapture, L"Delay Countdown", L"延时倒计时",
           kInnerLeft, 232, 170, 22);
  AddSlider(window, PageCapture, IdDelaySlider, 1, 30, 1, std::clamp(config.delaySeconds, 1, 30),
            L" s", 220, 228, 456);
  AddLabel(window, PageCapture,
           L"Used by Delay Capture in the tray and overlay tools popover (1–30 seconds).",
           L"用于托盘与取景器更多菜单中的延时截图功能（1–30 秒）。",
           220, 266, 456, 22, RoleMuted, FontSmall);

  AddCard(window, PageCapture, 344, 182, L"Output Capture Folder", L"截图输出目录");
  AddLabel(window, PageCapture, L"Save Location", L"保存路径", kInnerLeft, 396, 160, 22);
  AddEdit(window, PageCapture, IdCaptureFolder,
          ResolveCaptureDirectory(config.captureDirectory).wstring(),
          kInnerLeft, 424, 444, 32, false, false, false, false, FontMono);
  AddOwnerButton(window, PageCapture, IdBrowseFolder, L"Browse…", L"选择…",
                 ButtonKind::Secondary, 498, 424, 86, 32);
  AddOwnerButton(window, PageCapture, IdOpenCaptureFolder, L"Open", L"打开",
                 ButtonKind::Secondary, 592, 424, 84, 32);
  AddLabel(window, PageCapture,
           L"Hold Shift during capture to temporarily flip save-to-disk behavior. Configure filename templates in History & Export.",
           L"截图时按住 Shift 可临时反转是否落盘保存；自定义文件命名模板请前往「历史与导出」。",
           kInnerLeft, 468, kInnerWidth, 38, RoleMuted, FontSmall);
}

void BuildHotkeysPage(HWND window, const Config& config) {
  AddCard(window, PageHotkeys, 12, 446, L"Core Capture Hotkeys (Slots 1–6)", L"核心截图快捷键（槽位 1–6）");
  AddDynamicLabel(window, PageHotkeys, L"", kInnerLeft, 54, 476, 22,
                  RoleSuccess, FontSmall, IdHotkeyConflictNote);
  AddOwnerButton(window, PageHotkeys, IdHotkeyResetDefaults, L"Reset Defaults", L"恢复默认",
                 ButtonKind::Secondary, 534, 48, 142, 30);

  int y = 94;
  for (int i = 0; i < kRequiredHotkeyCount; ++i) {
    const auto& slot = kHotkeySlots[static_cast<size_t>(i)];
    AddLabel(window, PageHotkeys, slot.titleEn, slot.titleZh, kInnerLeft, y, 250, 20, RoleNormal, FontUiBold);
    AddLabel(window, PageHotkeys, slot.hintEn, slot.hintZh, kInnerLeft, y + 21, 286, 18, RoleMuted, FontSmall);
    HWND edit = AddEdit(window, PageHotkeys, slot.editId, config.*(slot.member),
                        346, y + 4, 330, 32, false, false, false, false, FontMono);
    SetWindowSubclass(edit, HotkeyEditProc, static_cast<UINT_PTR>(slot.editId), 0);
    y += 58;
  }

  AddCard(window, PageHotkeys, 474, 456,
          L"Optional Workflow Hotkeys (Slots 7–12 · Leave Blank to Disable)",
          L"扩展工具快捷键（槽位 7–12 · 留空即禁用）");
  AddLabel(window, PageHotkeys,
           L"Click a box and press any shortcut, or click Clear (or Backspace/Delete) to unassign.",
           L"点击输入框按下组合键绑定；点击「清空」或按 Backspace/Delete 解除绑定。",
           kInnerLeft, 520, kInnerWidth, 22, RoleMuted, FontSmall);

  y = 558;
  for (int i = kRequiredHotkeyCount; i < kHotkeySlotCount; ++i) {
    const auto& slot = kHotkeySlots[static_cast<size_t>(i)];
    AddLabel(window, PageHotkeys, slot.titleEn, slot.titleZh, kInnerLeft, y, 250, 20, RoleNormal, FontUiBold);
    AddLabel(window, PageHotkeys, slot.hintEn, slot.hintZh, kInnerLeft, y + 21, 286, 18, RoleMuted, FontSmall);
    HWND edit = AddEdit(window, PageHotkeys, slot.editId, config.*(slot.member),
                        346, y + 4, 244, 32, false, false, false, false, FontMono);
    SetPropW(edit, kPropHotkeyOptional, reinterpret_cast<HANDLE>(1));
    SetWindowSubclass(edit, HotkeyEditProc, static_cast<UINT_PTR>(slot.editId), 0);
    AddOwnerButton(window, PageHotkeys, slot.clearId, L"Clear", L"清空",
                   ButtonKind::Secondary, 598, y + 4, 78, 32);
    y += 58;
  }
}

void BuildAnnotationPage(HWND window, const Config& config) {
  // Card 1: 12-tile Backdrop Picker
  AddCard(window, PageAnnotation, 12, 208, L"Default Beautifier Backdrop", L"默认美化背景预设");
  AddDynamicLabel(window, PageAnnotation, L"", kInnerLeft, 54, kInnerWidth, 20,
                  RoleMuted, FontSmall, IdBackdropName);

  const auto& bgs = GetBeautifyBackgrounds();
  const int cols = 6;
  const int tileW = 98;
  const int tileH = 52;
  const int gapX = 9;
  const int gapY = 10;
  for (size_t i = 0; i < bgs.size() && i < 12; ++i) {
    const int row = static_cast<int>(i) / cols;
    const int col = static_cast<int>(i) % cols;
    const int tx = kInnerLeft + col * (tileW + gapX);
    const int ty = 84 + row * (tileH + gapY);
    AddOwnerButton(window, PageAnnotation, IdBackdropBase + static_cast<int>(i),
                   nullptr, nullptr, ButtonKind::BackdropTile, tx, ty, tileW, tileH,
                   false, UiIcon::Beautify, static_cast<int>(i));
  }

  // Card 2: Frame, Shadow & Layout
  AddCard(window, PageAnnotation, 236, 304, L"Frame, Shadow & Layout Defaults", L"边框、阴影与画布默认参数");
  AddLabel(window, PageAnnotation, L"Canvas Padding", L"画布边距", kInnerLeft, 290, 150, 22);
  AddSlider(window, PageAnnotation, IdPadSlider, 0, 160, 2,
            std::clamp(config.beautifyPadding, 0, 160), L" px", 204, 286, 472);

  AddLabel(window, PageAnnotation, L"Corner Radius", L"圆角半径", kInnerLeft, 330, 150, 22);
  AddSlider(window, PageAnnotation, IdRadiusSlider, 0, 32, 1,
            std::clamp(config.beautifyCornerRadius, 0, 32), L" px", 204, 326, 472);

  AddLabel(window, PageAnnotation, L"Auto-Inset Border", L"自动内衬边框", kInnerLeft, 370, 150, 22);
  AddSlider(window, PageAnnotation, IdInsetSlider, 0, 24, 1,
            std::clamp(config.beautifyInset, 0, 24), L" px", 204, 366, 472);

  AddLabel(window, PageAnnotation, L"Drop Shadow", L"投影强度", kInnerLeft, 410, 150, 22);
  AddSlider(window, PageAnnotation, IdShadowSlider, 0, 100, 1,
            std::clamp(config.beautifyShadowIntensity, 0, 100), L"%", 204, 406, 472);

  AddLabel(window, PageAnnotation, L"Window Chrome", L"窗口样式", kInnerLeft, 456, 150, 22);
  HWND chromeCombo = AddCombo(window, PageAnnotation, IdBeautifyChrome, 204, 450, 204, 180);
  const auto chrome = ParseBeautifyChrome(config.beautifyChrome);
  const int chromeIdx = chrome == BeautifyChromeStyle::None ? 0
      : (chrome == BeautifyChromeStyle::MacOs ? 1
      : (chrome == BeautifyChromeStyle::Win11 ? 2 : 3));
  RefillComboPreserveSelection(chromeCombo, {
      std::wstring(TrDual(L"None", L"无边框")), L"macOS", L"Win11",
      std::wstring(TrDual(L"Glass Bezel", L"磨砂玻璃框"))
  }, chromeIdx);
  SendMessageW(chromeCombo, CB_SETCURSEL, static_cast<WPARAM>(chromeIdx), 0);

  AddLabel(window, PageAnnotation, L"Aspect Ratio", L"画布比例", 428, 456, 98, 22);
  HWND aspectCombo = AddCombo(window, PageAnnotation, IdBeautifyAspect, 532, 450, 144, 200);
  const auto aspect = ParseBeautifyAspectRatio(config.beautifyAspectRatio);
  const int aspectIdx = static_cast<int>(aspect);
  RefillComboPreserveSelection(aspectCombo, {
      std::wstring(TrDual(L"Auto (Fit Screenshot)", L"自动（适配截图）")),
      L"16:9", L"4:3", L"1:1", L"3:2", L"9:16"
  }, aspectIdx);
  SendMessageW(aspectCombo, CB_SETCURSEL, static_cast<WPARAM>(aspectIdx), 0);

  AddLabel(window, PageAnnotation,
           L"These defaults pre-populate Beautifier Studio whenever you open a capture.",
           L"打开美化工作室时会自动载入上述默认参数，也可随时在工作室内微调。",
           kInnerLeft, 498, kInnerWidth, 22, RoleMuted, FontSmall);

  // Card 3: Watermark Defaults
  AddCard(window, PageAnnotation, 556, 224, L"Watermark Defaults", L"默认水印设置");
  AddToggle(window, PageAnnotation, IdWatermarkEnabled,
            L"Enable watermark on beautified exports by default",
            L"美化导出时默认开启文字水印",
            kInnerLeft, 608, kInnerWidth, config.beautifyWatermarkEnabled);
  AddLabel(window, PageAnnotation, L"Watermark Text", L"水印文字", kInnerLeft, 656, 150, 22);
  AddEdit(window, PageAnnotation, IdWatermarkText, config.beautifyWatermarkText, 204, 650, 226, 30);

  AddLabel(window, PageAnnotation, L"Corner", L"位置", 446, 656, 70, 22);
  HWND cornerCombo = AddCombo(window, PageAnnotation, IdWatermarkCorner, 520, 650, 156, 180);
  const int cornerIdx = std::clamp(config.beautifyWatermarkCorner, 0, 3);
  RefillComboPreserveSelection(cornerCombo, {
      std::wstring(TrDual(L"Top Left", L"左上角")),
      std::wstring(TrDual(L"Top Right", L"右上角")),
      std::wstring(TrDual(L"Bottom Left", L"左下角")),
      std::wstring(TrDual(L"Bottom Right", L"右下角"))
  }, cornerIdx);
  SendMessageW(cornerCombo, CB_SETCURSEL, static_cast<WPARAM>(cornerIdx), 0);

  AddLabel(window, PageAnnotation, L"Opacity", L"不透明度", kInnerLeft, 700, 150, 22);
  AddSlider(window, PageAnnotation, IdWatermarkOpacity, 5, 100, 1,
            std::clamp(config.beautifyWatermarkOpacity, 5, 100), L"%", 204, 696, 472);
  AddLabel(window, PageAnnotation,
           L"Watermark contrast adapts automatically to dark and light backdrops.",
           L"水印颜色会根据背景明暗度自动匹配高对比度前景色。",
           204, 736, 472, 20, RoleMuted, FontSmall);

  // Card 4: Recent 16-Color Palette
  AddCard(window, PageAnnotation, 796, 146, L"Annotation 16-Color Palette", L"标注近期 16 色板");
  AddDynamicLabel(window, PageAnnotation, L"", kInnerLeft, 838, 456, 22,
                  RoleMuted, FontSmall, IdPaletteStatus);
  AddOwnerButton(window, PageAnnotation, IdClearPalette, L"Clear Palette", L"清空色板",
                 ButtonKind::Danger, 524, 832, 152, 30, true, UiIcon::Trash);
  // Visual 16-color swatches painted at y = 872..896 in PaintContentPane!
}

void BuildRecordingPage(HWND window, const Config& config) {
  AddCard(window, PageRecording, 12, 278, L"Scrolling Capture Engine v2", L"滚动长截图引擎 v2");
  AddLabel(window, PageRecording,
           L"Automatic seam stitching ignores sticky headers/footers and stops smoothly at page end.",
           L"自动拼接引擎会忽略固定页头/页脚，并在到达页面底部时自动停止。",
           kInnerLeft, 56, kInnerWidth, 22, RoleMuted, FontSmall);

  AddLabel(window, PageRecording, L"Max Capture Frames", L"最大捕获帧数", kInnerLeft, 98, 170, 22);
  AddEdit(window, PageRecording, IdScrollPages, std::to_wstring(config.scrollPages),
          224, 92, 108, 32, false, true, false, false, FontMono);
  AddLabel(window, PageRecording, L"2–500 frames (recommended: 50)", L"2–500 帧（推荐 50）",
           346, 98, 330, 22, RoleMuted, FontSmall);

  AddLabel(window, PageRecording, L"Frame Wait Delay", L"每帧等待间隔", kInnerLeft, 146, 170, 22);
  AddEdit(window, PageRecording, IdScrollDelay, std::to_wstring(config.scrollDelayMs),
          224, 140, 108, 32, false, true, false, false, FontMono);
  AddLabel(window, PageRecording, L"80–2000 ms (use 300+ for slow/dynamic web pages)",
           L"80–2000 ms（动态加载网页建议 300 以上）", 346, 146, 330, 22, RoleMuted, FontSmall);

  AddLabel(window, PageRecording, L"Wheel Step Size", L"滚轮步长", kInnerLeft, 194, 170, 22);
  AddEdit(window, PageRecording, IdScrollClicks, std::to_wstring(config.scrollWheelClicks),
          224, 188, 108, 32, false, true, false, false, FontMono);
  AddLabel(window, PageRecording, L"1–20 clicks per scroll (lower improves seam stability)",
           L"1–20 步长（拼接不稳定时适当调小）", 346, 194, 330, 22, RoleMuted, FontSmall);

  AddLabel(window, PageRecording,
           L"Tip: Hover over any scrollable pane, press Scroll hotkey, and press Esc anytime to finish and keep progress.",
           L"提示：将鼠标置于可滚动区域按快捷键开始；捕获过程中随时按 Esc 即可提前结束并保留已拼接内容。",
           kInnerLeft, 238, kInnerWidth, 34, RoleMuted, FontSmall);

  AddCard(window, PageRecording, 306, 286, L"Region Recorder (GIF / MP4)", L"区域录屏（GIF / MP4）");
  AddLabel(window, PageRecording, L"Default Format", L"默认录制格式", kInnerLeft, 362, 170, 22);
  AddOwnerButton(window, PageRecording, IdRecFormatGif, L"GIF (Animated)", L"GIF 动图",
                 ButtonKind::Segment, 224, 356, 214, 34);
  AddOwnerButton(window, PageRecording, IdRecFormatMp4, L"MP4 (H.264 Video)", L"MP4 (H.264 视频)",
                 ButtonKind::Segment, 450, 356, 226, 34);

  AddLabel(window, PageRecording, L"Frame Rate", L"默认帧率", kInnerLeft, 412, 170, 22);
  AddSlider(window, PageRecording, IdRecFpsSlider, 5, 30, 1,
            std::clamp(config.recordFps, 5, 30), L" FPS", 224, 408, 452);

  AddLabel(window, PageRecording, L"Max Duration", L"最长录制时长", kInnerLeft, 462, 170, 22);
  AddEdit(window, PageRecording, IdRecMaxSeconds, std::to_wstring(config.recordMaxSeconds),
          224, 456, 108, 32, false, true, false, false, FontMono);
  AddLabel(window, PageRecording, L"5–600 seconds (auto-stops gracefully when reached)",
           L"5–600 秒（到达上限后自动保存并停止录制）", 346, 462, 330, 22, RoleMuted, FontSmall);

  AddToggle(window, PageRecording, IdRecCursor,
            L"Include mouse cursor in recorded GIF / MP4 videos",
            L"录屏时录制鼠标指针轨迹",
            kInnerLeft, 508, kInnerWidth, config.recordIncludeCursor);
  AddLabel(window, PageRecording,
           L"Recording HUD pills automatically exclude themselves from capture frames via WDA_EXCLUDEFROMCAPTURE.",
           L"录制悬浮胶囊自动启用捕获排除（WDA_EXCLUDEFROMCAPTURE），不会遮挡画面。",
           kInnerLeft, 548, kInnerWidth, 28, RoleMuted, FontSmall);
}

void BuildPinboardPage(HWND window, const Config& config) {
  AddCard(window, PagePinboard, 12, 206, L"Pin Window Experience", L"贴屏窗口体验");
  AddToggle(window, PagePinboard, IdPinHoverBar,
            L"Show auto-hide hover toolbar on pinned windows",
            L"鼠标悬停贴图时显示顶部快捷悬浮工具条",
            kInnerLeft, 66, kInnerWidth, config.pinShowHoverBar);
  AddToggle(window, PagePinboard, IdPinShadow,
            L"Enable soft elevation shadow on new pins",
            L"新建贴屏窗口默认启用柔和立体投影",
            kInnerLeft, 110, kInnerWidth, config.pinDefaultShadow);
  AddToggle(window, PagePinboard, IdPinRestore,
            L"Restore pins on startup",
            L"启动 JJJ 时自动恢复上次关闭前的贴屏会话",
            kInnerLeft, 154, kInnerWidth, config.pinRestoreSession);

  AddCard(window, PagePinboard, 234, 220, L"Active Pins & Saved Groups", L"贴图状态与分组管理");
  AddDynamicLabel(window, PagePinboard, L"", kInnerLeft, 288, kInnerWidth, 24,
                  RoleAccent, FontUiBold, IdPinSummary);
  AddDynamicLabel(window, PagePinboard, L"", kInnerLeft, 322, kInnerWidth, 44,
                  RoleMuted, FontSmall, IdPinGroupsList);
  AddOwnerButton(window, PagePinboard, IdResetPinGroups, L"Reset Saved Groups", L"重置已保存分组",
                 ButtonKind::Danger, kInnerLeft, 382, 184, 34, true, UiIcon::Trash);
  AddLabel(window, PagePinboard,
           L"Tips: Scroll wheel zooms pins; Ctrl+Wheel adjusts opacity; F3 toggles click-through Ghost Mode.",
           L"技巧：滚轮缩放贴图，Ctrl+滚轮调节透明度，按 F3 切换幽灵鼠标穿透模式。",
           244, 382, 432, 42, RoleMuted, FontSmall);
}

void BuildAiOcrPage(HWND window, const Config& config) {
  auto& state = *GetState(window);

  // Card 1: AI Provider & Credentials
  AddCard(window, PageAiOcr, 12, 384, L"AI Provider & Connection", L"AI 服务商与连通性");
  AddLabel(window, PageAiOcr, L"Provider Preset", L"服务商预设", kInnerLeft, 68, 136, 22);
  HWND providerCombo = AddCombo(window, PageAiOcr, IdProvider, 190, 62, 486, 260);

  const auto& presets = GetAiProviderPresets();
  state.customEndpoint = config.aiEndpoint;
  state.customModel = config.aiModel;
  int providerSel = 0;
  for (size_t i = 0; i < presets.size(); ++i) {
    SendMessageW(providerCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(presets[i].name.c_str()));
    if (_wcsicmp(presets[i].id.c_str(), config.aiProvider.c_str()) == 0) {
      providerSel = static_cast<int>(i);
      state.selectedProvider = presets[i].id;
    }
  }
  SendMessageW(providerCombo, CB_SETCURSEL, static_cast<WPARAM>(providerSel), 0);

  AddLabel(window, PageAiOcr, L"API Endpoint", L"接口地址", kInnerLeft, 114, 136, 22);
  AddEdit(window, PageAiOcr, IdEndpoint, config.aiEndpoint, 190, 108, 486, 32,
          false, false, false, false, FontMono);

  AddLabel(window, PageAiOcr, L"Model", L"模型名称", kInnerLeft, 160, 136, 22);
  AddEdit(window, PageAiOcr, IdModel, config.aiModel, 190, 154, 486, 32,
          false, false, false, false, FontMono);

  AddLabel(window, PageAiOcr, L"API Key", L"API Key", kInnerLeft, 206, 136, 22);
  AddEdit(window, PageAiOcr, IdApiKey, L"", 190, 200, 396, 32, true, false, false, false, FontMono);
  AddOwnerButton(window, PageAiOcr, IdShowKey, L"Show", L"显示",
                 ButtonKind::Secondary, 594, 200, 82, 32);

  AddDynamicLabel(window, PageAiOcr, L"", 190, 240, 486, 48,
                  RoleMuted, FontSmall, IdProviderNote);

  AddOwnerButton(window, PageAiOcr, IdTestAi, L"Test Connection", L"测试连接",
                 ButtonKind::Secondary, 190, 300, 152, 34, true, UiIcon::Sparkles);
  AddDynamicLabel(window, PageAiOcr, L"", 354, 298, 322, 68,
                  RoleMuted, FontSmall, IdTestAiStatus);

  // Card 2: Translation, Local OCR & Custom Vision Prompt
  AddCard(window, PageAiOcr, 412, 342, L"Translation, Local OCR & AI Vision Prompt",
          L"翻译、本机 OCR 与 AI 识图提示词");
  AddLabel(window, PageAiOcr, L"Target Language", L"翻译目标语言", kInnerLeft, 466, 136, 22);
  AddEdit(window, PageAiOcr, IdTarget, config.targetLanguage, 190, 460, 486, 32);

  AddLabel(window, PageAiOcr, L"OCR Language", L"OCR 识别语言", kInnerLeft, 514, 136, 22);
  HWND ocrCombo = AddCombo(window, PageAiOcr, IdOcrLanguage, 190, 508, 486, 260);

  // Populate OCR language options dynamically from installed Windows OCR packs + curated tags
  state.ocrOptions.clear();
  state.ocrOptions.push_back({
      L"",
      L"Auto-detect (Recommended · Installed Windows OCR packs)",
      L"自动识别（推荐 · 支持已安装的 Windows OCR 语言包）"
  });
  auto addOcrOpt = [&](const std::wstring& tag, const std::wstring& en, const std::wstring& zh) {
    const std::wstring norm = NormalizeOcrLanguageTag(tag);
    if (norm.empty()) return;
    const bool exists = std::any_of(state.ocrOptions.begin(), state.ocrOptions.end(),
        [&](const OcrLanguageOption& o) { return _wcsicmp(o.tag.c_str(), norm.c_str()) == 0; });
    if (!exists) state.ocrOptions.push_back({norm, en, zh});
  };
  auto friendlyName = [](const std::wstring& tag) -> std::pair<std::wstring, std::wstring> {
    if (_wcsicmp(tag.c_str(), L"zh-Hans-CN") == 0 || _wcsicmp(tag.c_str(), L"zh-CN") == 0)
      return {L"Simplified Chinese (" + tag + L")", L"简体中文 (" + tag + L")"};
    if (_wcsicmp(tag.c_str(), L"zh-Hant-TW") == 0 || _wcsicmp(tag.c_str(), L"zh-TW") == 0 ||
        _wcsicmp(tag.c_str(), L"zh-Hant-HK") == 0)
      return {L"Traditional Chinese (" + tag + L")", L"繁体中文 (" + tag + L")"};
    if (_wcsicmp(tag.c_str(), L"en-US") == 0 || _wcsicmp(tag.c_str(), L"en-GB") == 0 ||
        _wcsicmp(tag.c_str(), L"en") == 0)
      return {L"English (" + tag + L")", L"English (" + tag + L")"};
    if (_wcsicmp(tag.c_str(), L"ja") == 0 || _wcsicmp(tag.c_str(), L"ja-JP") == 0)
      return {L"Japanese (" + tag + L")", L"日本語 (" + tag + L")"};
    if (_wcsicmp(tag.c_str(), L"ko") == 0 || _wcsicmp(tag.c_str(), L"ko-KR") == 0)
      return {L"Korean (" + tag + L")", L"한국어 (" + tag + L")"};
    if (_wcsicmp(tag.c_str(), L"fr-FR") == 0 || _wcsicmp(tag.c_str(), L"fr") == 0)
      return {L"French (" + tag + L")", L"Français (" + tag + L")"};
    if (_wcsicmp(tag.c_str(), L"de-DE") == 0 || _wcsicmp(tag.c_str(), L"de") == 0)
      return {L"German (" + tag + L")", L"Deutsch (" + tag + L")"};
    if (_wcsicmp(tag.c_str(), L"es-ES") == 0 || _wcsicmp(tag.c_str(), L"es") == 0)
      return {L"Spanish (" + tag + L")", L"Español (" + tag + L")"};
    return {tag, tag};
  };

  const auto installed = ListInstalledOcrLanguages();
  for (const auto& tag : installed) {
    const auto [en, zh] = friendlyName(tag);
    addOcrOpt(tag, en + L"  [Installed]", zh + L"  [已安装]");
  }
  for (const wchar_t* commonTag : {L"zh-Hans-CN", L"zh-Hant-TW", L"en-US", L"ja", L"ko", L"fr-FR", L"de-DE"}) {
    const auto [en, zh] = friendlyName(commonTag);
    addOcrOpt(commonTag, en, zh);
  }
  const std::wstring normCfgOcr = NormalizeOcrLanguageTag(config.ocrLanguage);
  if (!normCfgOcr.empty()) {
    const auto [en, zh] = friendlyName(normCfgOcr);
    addOcrOpt(normCfgOcr, en, zh);
  }

  int selectedOcr = 0;
  std::vector<std::wstring> ocrLabels;
  ocrLabels.reserve(state.ocrOptions.size());
  for (size_t i = 0; i < state.ocrOptions.size(); ++i) {
    ocrLabels.push_back(IsChinese() ? state.ocrOptions[i].labelZh : state.ocrOptions[i].labelEn);
    if (!normCfgOcr.empty() && _wcsicmp(state.ocrOptions[i].tag.c_str(), normCfgOcr.c_str()) == 0) {
      selectedOcr = static_cast<int>(i);
    }
  }
  RefillComboPreserveSelection(ocrCombo, ocrLabels, selectedOcr);
  SendMessageW(ocrCombo, CB_SETCURSEL, static_cast<WPARAM>(selectedOcr), 0);

  AddDynamicLabel(window, PageAiOcr, L"", 190, 546, 486, 22, RoleSuccess, FontSmall, IdOcrEngineNote);

  AddLabel(window, PageAiOcr, L"Custom Vision Prompt", L"自定义识图提示词",
           kInnerLeft, 586, 136, 36);
  AddEdit(window, PageAiOcr, IdVisionPrompt, config.aiVisionPromptCustom,
          190, 582, 486, 114, false, false, false, true, FontUi);
  AddLabel(window, PageAiOcr,
           L"Used as the Custom prompt in OCR / AI Vision Studio. Press Enter inside this box for new lines.",
           L"在 OCR / AI 识图面板中选择「自定义」时生效；在此框内按 Enter 可直接换行。",
           190, 704, 486, 30, RoleMuted, FontSmall);
}

void BuildHistoryPage(HWND window, const Config& config) {
  AddCard(window, PageHistory, 12, 248, L"Capture History Library", L"截图历史库");
  AddToggle(window, PageHistory, IdHistoryEnabled,
            L"Enable searchable Capture History Library (records OCR text, app, tags)",
            L"启用可搜索截图历史库（自动索引 OCR 文字、来源应用与标签）",
            kInnerLeft, 64, kInnerWidth, config.historyEnabled);
  AddToggle(window, PageHistory, IdHistoryIncognito,
            L"Incognito mode (temporarily pause recording new captures)",
            L"隐私暂停模式（临时不将新截图写入历史记录）",
            kInnerLeft, 106, kInnerWidth, config.historyIncognito);

  AddLabel(window, PageHistory, L"Max Saved Items", L"最大保留条数", kInnerLeft, 158, 160, 22);
  AddEdit(window, PageHistory, IdHistoryMaxItems, std::to_wstring(config.historyMaxItems),
          216, 152, 110, 32, false, true, false, false, FontMono);
  AddLabel(window, PageHistory, L"10–5000 items (older entries pruned automatically)",
           L"10–5000 条（超出后按时间自动清理旧记录）", 340, 158, 336, 22, RoleMuted, FontSmall);

  AddLabel(window, PageHistory, L"Retention Days", L"保留天数", kInnerLeft, 206, 160, 22);
  AddEdit(window, PageHistory, IdHistoryRetention, std::to_wstring(config.historyRetentionDays),
          216, 200, 110, 32, false, true, false, false, FontMono);
  AddLabel(window, PageHistory, L"0–3650 days (0 = keep forever until max items)",
           L"0–3650 天（填 0 表示永久保留直至达到条数上限）", 340, 206, 336, 22, RoleMuted, FontSmall);

  AddCard(window, PageHistory, 276, 338, L"Export Format & Filename Template", L"导出格式与文件命名模板");
  AddLabel(window, PageHistory, L"Default Format", L"默认导出格式", kInnerLeft, 332, 160, 22);
  AddOwnerButton(window, PageHistory, IdFmtPng, L"PNG", L"PNG", ButtonKind::Segment, 216, 326, 106, 34);
  AddOwnerButton(window, PageHistory, IdFmtJpeg, L"JPEG", L"JPEG", ButtonKind::Segment, 332, 326, 106, 34);
  AddOwnerButton(window, PageHistory, IdFmtBmp, L"BMP", L"BMP", ButtonKind::Segment, 448, 326, 106, 34);
  AddOwnerButton(window, PageHistory, IdFmtTiff, L"TIFF", L"TIFF", ButtonKind::Segment, 564, 326, 112, 34);

  AddLabel(window, PageHistory, L"JPEG Quality", L"JPEG 压缩质量", kInnerLeft, 382, 160, 22);
  AddSlider(window, PageHistory, IdJpegQuality, 1, 100, 1,
            std::clamp(config.jpegQuality, 1, 100), L"%", 216, 378, 460);

  AddLabel(window, PageHistory, L"Filename Template", L"文件命名模板", kInnerLeft, 434, 160, 22);
  AddEdit(window, PageHistory, IdFilenameTemplate, config.filenameTemplate,
          216, 428, 460, 32, false, false, false, false, FontMono);

  AddLabel(window, PageHistory,
           L"Tokens: {yyyy} {MM} {dd} {HH} {mm} {ss} {ms} {mode} {app} {title} {w} {h} {WxH} {ext}",
           L"可用变量：{yyyy} {MM} {dd} {HH} {mm} {ss} {ms} {mode} {app} {title} {w} {h} {WxH} {ext}",
           216, 468, 460, 34, RoleMuted, FontMonoSmall);

  AddDynamicLabel(window, PageHistory, L"", 216, 514, 460, 32, RoleAccent, FontMono, IdFilenamePreview);
  AddLabel(window, PageHistory,
           L"Preview updates live as you type or switch format. Duplicate names receive an automatic _2 suffix.",
           L"输入模板或切换格式时实时预览；若目录内存在同名文件将自动追加 _2 序号避免覆盖。",
           kInnerLeft, 558, kInnerWidth, 34, RoleMuted, FontSmall);
}

void BuildThemesPage(HWND window, const Config& config) {
  AddCard(window, PageThemes, 12, 148, L"System Theme Sync", L"系统主题同步");
  AddToggle(window, PageThemes, IdFollowSystem,
            L"Follow Windows Light/Dark (Light → Pure Light, Dark → Aurora Purple)",
            L"跟随 Windows 浅色/深色（浅色→晨光素纸，深色→极光紫）",
            kInnerLeft, 64, kInnerWidth, config.themeFollowSystem);
  AddDynamicLabel(window, PageThemes, L"", kInnerLeft + 6, 104, kInnerWidth - 12, 42,
                  RoleMuted, FontSmall, IdActiveThemeDesc);

  AddCard(window, PageThemes, 176, 492, L"11 Studio Themes — Click for Instant Live Preview",
          L"11 款经典主题画廊 — 点击即时预览");

  const auto& themes = GetAvailableThemes();
  const int cols = 3;
  const int cardW = 202;
  const int cardH = 98;
  const int gapX = 13;
  const int gapY = 12;
  for (size_t i = 0; i < themes.size() && i < 11; ++i) {
    const int row = static_cast<int>(i) / cols;
    const int col = static_cast<int>(i) % cols;
    const int cx = kInnerLeft + col * (cardW + gapX);
    const int cy = 224 + row * (cardH + gapY);
    AddOwnerButton(window, PageThemes, IdThemeCardBase + static_cast<int>(i),
                   nullptr, nullptr, ButtonKind::ThemeCard, cx, cy, cardW, cardH,
                   false, UiIcon::Theme, static_cast<int>(i));
  }
}

void BuildAutomationPage(HWND window, const Config& config) {
  auto& state = *GetState(window);

  // Card 1: Local HTTP API
  AddCard(window, PageAutomation, 12, 214, L"Local HTTP API (127.0.0.1)", L"本机 HTTP API（仅限 127.0.0.1）");
  AddToggle(window, PageAutomation, IdLocalApi,
            L"Enable Local HTTP API for scripts, editors, and automation tools",
            L"启用本机 HTTP API（供脚本、编辑器与自动化工作流调用）",
            kInnerLeft, 62, kInnerWidth, config.localApiEnabled);

  AddLabel(window, PageAutomation, L"Loopback Port", L"监听端口", kInnerLeft, 112, 136, 22);
  AddEdit(window, PageAutomation, IdApiPort, std::to_wstring(config.apiPort),
          190, 106, 110, 32, false, true, false, false, FontMono);
  AddLabel(window, PageAutomation, L"1025–65535 (binds strictly to 127.0.0.1)",
           L"1025–65535（严格仅绑定本机 127.0.0.1）", 314, 112, 362, 22, RoleMuted, FontSmall);

  AddLabel(window, PageAutomation, L"Bearer Token", L"访问令牌", kInnerLeft, 160, 136, 22);
  AddEdit(window, PageAutomation, IdApiToken, state.pendingApiToken,
          190, 154, 276, 32, false, false, true, false, FontMono);
  AddOwnerButton(window, PageAutomation, IdCopyToken, L"Copy", L"复制",
                 ButtonKind::Secondary, 474, 154, 86, 32, true, UiIcon::Copy);
  AddOwnerButton(window, PageAutomation, IdRegenToken, L"Regenerate", L"重新生成",
                 ButtonKind::Secondary, 568, 154, 108, 32, true, UiIcon::Repeat);
  AddDynamicLabel(window, PageAutomation, L"", 190, 192, 486, 22, RoleSuccess, FontSmall, IdTokenFeedback);

  // Card 2: Protocols & API v2 Reference (monospace reference painted in PaintContentPane!)
  AddCard(window, PageAutomation, 242, 286,
          L"URL Protocols & HTTP API v2 Quick Reference",
          L"URL 协议与 HTTP API v2 速查");
  AddOwnerButton(window, PageAutomation, IdCopyApiUrl, L"Copy Base URL", L"复制接口基址",
                 ButtonKind::Secondary, kInnerLeft, 480, 168, 32, true, UiIcon::Copy);
  AddLabel(window, PageAutomation,
           L"Both jjj:// and legacy feathershot:// URL schemes are registered automatically on Save.",
           L"保存设置时会自动注册 jjj:// 与旧版 feathershot:// 协议处理器。",
           226, 486, 450, 22, RoleMuted, FontSmall);

  // Card 3: About JJJ v1.0.0 (brand mark & specs painted in PaintContentPane!)
  AddCard(window, PageAutomation, 544, 200, L"About JJJ", L"关于 JJJ · 捷截桀");
  AddOwnerButton(window, PageAutomation, IdOpenConfigAbout, L"Open Config Folder", L"打开配置目录",
                 ButtonKind::Secondary, kInnerLeft, 692, 186, 34, true, UiIcon::Folder);
  AddOwnerButton(window, PageAutomation, IdOpenCaptureAbout, L"Open Capture Folder", L"打开截图目录",
                 ButtonKind::Secondary, 244, 692, 186, 34, true, UiIcon::Folder);
}

// ---------------------------------------------------------------------------
// AI Provider Switching & Async Test Connection
// ---------------------------------------------------------------------------

void SelectProvider(HWND window) {
  auto& state = *GetState(window);
  const LRESULT sel = SendMessageW(Control(window, IdProvider), CB_GETCURSEL, 0, 0);
  const auto& presets = GetAiProviderPresets();
  if (sel < 0 || static_cast<size_t>(sel) >= presets.size()) return;
  const auto& preset = presets[static_cast<size_t>(sel)];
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
  UpdateProviderHint(window);
}

void MarkCustomProvider(HWND window) {
  auto& state = *GetState(window);
  if (state.building || state.choosingPreset || state.selectedProvider == L"custom") return;
  const auto& presets = GetAiProviderPresets();
  for (size_t i = 0; i < presets.size(); ++i) {
    if (presets[i].id == L"custom") {
      SendMessageW(Control(window, IdProvider), CB_SETCURSEL, static_cast<WPARAM>(i), 0);
      break;
    }
  }
  state.selectedProvider = L"custom";
  UpdateProviderHint(window);
}

void StartAsyncAiTest(HWND window) {
  auto& state = *GetState(window);
  if (state.aiTestRunning) return;

  Config probe = *state.config;
  probe.aiProvider = state.selectedProvider;
  probe.aiEndpoint = NormalizeAiEndpoint(TrimStr(ControlText(window, IdEndpoint)));
  probe.aiModel = TrimStr(ControlText(window, IdModel));
  probe.targetLanguage = TrimStr(ControlText(window, IdTarget));
  const std::wstring overrideKey = TrimStr(ControlText(window, IdApiKey));

  state.aiTestRunning = true;
  state.aiTestHasResult = false;
  const uint64_t gen = ++state.aiTestGeneration;
  if (HWND btn = Control(window, IdTestAi)) EnableWindow(btn, FALSE);
  UpdateAiTestStatusLabel(window);

  auto bridge = state.aiBridge;
  std::thread([bridge, probe = std::move(probe), overrideKey, gen]() {
    AiResult res = TestAiConnection(probe, overrideKey);
    auto* payload = new AiTestResultPayload{gen, std::move(res)};
    std::lock_guard<std::mutex> lock(bridge->mutex);
    if (!bridge->window || !IsWindow(bridge->window) ||
        !PostMessageW(bridge->window, kMsgAiTestDone, 0, reinterpret_cast<LPARAM>(payload))) {
      delete payload;
    }
  }).detach();
}

// ---------------------------------------------------------------------------
// Validation & Save
// ---------------------------------------------------------------------------

bool ReadIntField(HWND window, int page, int id, const wchar_t* labelEn, const wchar_t* labelZh,
                  int low, int high, int& outValue) {
  const std::wstring text = TrimStr(ControlText(window, id));
  wchar_t* end = nullptr;
  errno = 0;
  const long parsed = std::wcstol(text.c_str(), &end, 10);
  if (text.empty() || end == text.c_str() || *end != L'\0' || errno == ERANGE ||
      parsed < low || parsed > high) {
    ShowPage(window, page);
    const std::wstring msg = IsChinese()
        ? (std::wstring(labelZh) + L"请输入 " + std::to_wstring(low) + L"–" + std::to_wstring(high) + L" 之间的整数。")
        : (std::wstring(labelEn) + L" must be an integer between " + std::to_wstring(low) + L" and " + std::to_wstring(high) + L".");
    MessageBoxW(window, msg.c_str(),
                TrDual(L"Check Setting Value", L"请检查参数范围").data(), MB_OK | MB_ICONWARNING);
    if (HWND ctrl = Control(window, id)) {
      SetFocus(ctrl);
      EnsureVisible(*GetState(window), ctrl);
    }
    return false;
  }
  outValue = static_cast<int>(parsed);
  return true;
}

bool ValidateAndReadHotkeys(HWND window, Config& next) {
  std::vector<std::wstring> normalizedBindings;
  normalizedBindings.reserve(kHotkeySlotCount);

  for (int i = 0; i < kHotkeySlotCount; ++i) {
    const auto& slot = kHotkeySlots[static_cast<size_t>(i)];
    const std::wstring raw = TrimStr(ControlText(window, slot.editId));
    if (raw.empty()) {
      if (slot.optional) {
        normalizedBindings.emplace_back();
        continue;
      }
      ShowPage(window, PageHotkeys);
      const std::wstring msg = IsChinese()
          ? (L"核心快捷键「" + std::wstring(slot.titleZh) + L"」不能为空，请按下有效的组合键（如 PrtSc 或 Ctrl+Shift+A）。")
          : (L"Required hotkey \"" + std::wstring(slot.titleEn) + L"\" cannot be empty. Press a valid shortcut such as PrtSc or Ctrl+Shift+A.");
      MessageBoxW(window, msg.c_str(),
                  TrDual(L"Check Hotkeys", L"检查快捷键").data(), MB_OK | MB_ICONWARNING);
      if (HWND edit = Control(window, slot.editId)) {
        SetFocus(edit);
        EnsureVisible(*GetState(window), edit);
      }
      return false;
    }

    const auto parsed = ParseShortcut(raw);
    if (!parsed) {
      ShowPage(window, PageHotkeys);
      const std::wstring msg = IsChinese()
          ? (L"请检查「" + std::wstring(slot.titleZh) + L"」：不是有效的组合键格式（示例：Ctrl+Shift+A、Alt+F9 或 PrtSc）。")
          : (L"Invalid shortcut for \"" + std::wstring(slot.titleEn) + L"\". Use combinations like Ctrl+Shift+A, Alt+F9, or PrtSc.");
      MessageBoxW(window, msg.c_str(),
                  TrDual(L"Check Hotkeys", L"检查快捷键").data(), MB_OK | MB_ICONWARNING);
      if (HWND edit = Control(window, slot.editId)) {
        SetFocus(edit);
        EnsureVisible(*GetState(window), edit);
      }
      return false;
    }
    normalizedBindings.push_back(FormatShortcut(*parsed));
  }

  // FindHotkeyConflicts cleanly ignores blank optional bindings!
  const auto conflicts = FindHotkeyConflicts(normalizedBindings);
  if (!conflicts.empty()) {
    const auto& c = conflicts.front();
    const auto& s1 = kHotkeySlots[c.firstIndex];
    const auto& s2 = kHotkeySlots[c.secondIndex];
    ShowPage(window, PageHotkeys);
    const std::wstring msg = IsChinese()
        ? (L"快捷键冲突：「" + std::wstring(s1.titleZh) + L"」与「" + std::wstring(s2.titleZh) +
           L"」都绑定了 " + c.normalized + L"，请修改其中一项。")
        : (L"Hotkey conflict: \"" + std::wstring(s1.titleEn) + L"\" and \"" +
           std::wstring(s2.titleEn) + L"\" are both bound to " + c.normalized + L".");
    MessageBoxW(window, msg.c_str(),
                TrDual(L"Hotkey Conflict", L"快捷键冲突").data(), MB_OK | MB_ICONWARNING);
    if (HWND edit = Control(window, s2.editId)) {
      SetFocus(edit);
      EnsureVisible(*GetState(window), edit);
    }
    return false;
  }

  for (int i = 0; i < kHotkeySlotCount; ++i) {
    next.*(kHotkeySlots[static_cast<size_t>(i)].member) = normalizedBindings[static_cast<size_t>(i)];
  }
  return true;
}

void SaveSettings(HWND window) {
  auto& state = *GetState(window);
  Config next = *state.config;

  // 1. Hotkeys (all 12 slots)
  if (!ValidateAndReadHotkeys(window, next)) return;

  // 2. Numeric validations
  if (!ReadIntField(window, PageRecording, IdScrollPages, L"Max Capture Frames", L"最大捕获帧数", 2, 500, next.scrollPages) ||
      !ReadIntField(window, PageRecording, IdScrollDelay, L"Frame Wait Delay", L"每帧等待间隔", 80, 2000, next.scrollDelayMs) ||
      !ReadIntField(window, PageRecording, IdScrollClicks, L"Wheel Step Size", L"滚轮步长", 1, 20, next.scrollWheelClicks) ||
      !ReadIntField(window, PageRecording, IdRecMaxSeconds, L"Max Recording Duration", L"最长录制时长", 5, 600, next.recordMaxSeconds) ||
      !ReadIntField(window, PageHistory, IdHistoryMaxItems, L"Max History Items", L"最大保留条数", 10, 5000, next.historyMaxItems) ||
      !ReadIntField(window, PageHistory, IdHistoryRetention, L"Retention Days", L"保留天数", 0, 3650, next.historyRetentionDays) ||
      !ReadIntField(window, PageAutomation, IdApiPort, L"Local API Port", L"本机 API 端口", 1025, 65535, next.apiPort)) {
    return;
  }

  // 3. AI & OCR
  next.aiProvider = state.selectedProvider;
  next.aiEndpoint = NormalizeAiEndpoint(TrimStr(ControlText(window, IdEndpoint)));
  next.aiModel = TrimStr(ControlText(window, IdModel));
  next.targetLanguage = TrimStr(ControlText(window, IdTarget));
  next.aiVisionPromptCustom = TrimStr(ControlText(window, IdVisionPrompt));
  next.preferLocalOcr = true;

  const LRESULT ocrSel = SendMessageW(Control(window, IdOcrLanguage), CB_GETCURSEL, 0, 0);
  if (ocrSel >= 0 && static_cast<size_t>(ocrSel) < state.ocrOptions.size()) {
    next.ocrLanguage = state.ocrOptions[static_cast<size_t>(ocrSel)].tag;
  } else {
    next.ocrLanguage.clear();
  }

  if (!IsValidAiEndpoint(next.aiEndpoint) || next.aiModel.empty() || next.targetLanguage.empty()) {
    ShowPage(window, PageAiOcr);
    MessageBoxW(window,
                TrDual(L"Please enter a valid HTTP(S) AI endpoint URL, model name, and target language.",
                       L"请填写有效的 HTTP(S) 接口地址、模型名称和翻译目标语言。").data(),
                TrDual(L"Check AI Settings", L"检查 AI 设置").data(), MB_OK | MB_ICONWARNING);
    if (!IsValidAiEndpoint(next.aiEndpoint)) SetFocus(Control(window, IdEndpoint));
    else if (next.aiModel.empty()) SetFocus(Control(window, IdModel));
    else SetFocus(Control(window, IdTarget));
    return;
  }

  // 4. General & Language
  next.language = FormatLangCode(state.pendingLanguage);
  next.launchAtLogin = GetToggleValue(state, IdAutorun);
  next.reducedMotion = GetToggleValue(state, IdReducedMotion);
  next.playSound = GetToggleValue(state, IdPlaySound);

  // 5. Capture & Modes
  next.saveByDefault = GetToggleValue(state, IdSaveDefault);
  next.defaultEditStage = state.pendingDefaultEditStage;
  next.showCursor = GetToggleValue(state, IdShowCursor);
  next.delaySeconds = std::clamp(GetSliderValue(state, IdDelaySlider, next.delaySeconds), 1, 30);
  next.captureDirectory = TrimStr(ControlText(window, IdCaptureFolder));

  // 6. Annotation & Beautifier
  next.beautifyBackgroundId = state.pendingBeautifyBg;
  next.beautifyPadding = std::clamp(GetSliderValue(state, IdPadSlider, next.beautifyPadding), 0, 160);
  next.beautifyCornerRadius = std::clamp(GetSliderValue(state, IdRadiusSlider, next.beautifyCornerRadius), 0, 32);
  next.beautifyInset = std::clamp(GetSliderValue(state, IdInsetSlider, next.beautifyInset), 0, 24);
  next.beautifyShadowIntensity = std::clamp(GetSliderValue(state, IdShadowSlider, next.beautifyShadowIntensity), 0, 100);

  const LRESULT chromeSel = SendMessageW(Control(window, IdBeautifyChrome), CB_GETCURSEL, 0, 0);
  constexpr BeautifyChromeStyle kChromes[] = {
      BeautifyChromeStyle::None, BeautifyChromeStyle::MacOs,
      BeautifyChromeStyle::Win11, BeautifyChromeStyle::Glass
  };
  if (chromeSel >= 0 && chromeSel < 4) next.beautifyChrome = FormatBeautifyChrome(kChromes[chromeSel]);

  const LRESULT aspectSel = SendMessageW(Control(window, IdBeautifyAspect), CB_GETCURSEL, 0, 0);
  if (aspectSel >= 0 && aspectSel <= 5) {
    next.beautifyAspectRatio = FormatBeautifyAspectRatio(static_cast<BeautifyAspectRatio>(aspectSel));
  }

  next.beautifyWatermarkEnabled = GetToggleValue(state, IdWatermarkEnabled);
  next.beautifyWatermarkText = TrimStr(ControlText(window, IdWatermarkText));
  const LRESULT cornerSel = SendMessageW(Control(window, IdWatermarkCorner), CB_GETCURSEL, 0, 0);
  next.beautifyWatermarkCorner = std::clamp(static_cast<int>(cornerSel), 0, 3);
  next.beautifyWatermarkOpacity = std::clamp(GetSliderValue(state, IdWatermarkOpacity, next.beautifyWatermarkOpacity), 5, 100);
  next.colorHistory = state.pendingColorHistory;

  // 7. Recording
  next.recordFormat = state.pendingRecordFormat == L"mp4" ? L"mp4" : L"gif";
  next.recordFps = std::clamp(GetSliderValue(state, IdRecFpsSlider, next.recordFps), 5, 30);
  next.recordIncludeCursor = GetToggleValue(state, IdRecCursor);

  // 8. Pinboard
  next.pinShowHoverBar = GetToggleValue(state, IdPinHoverBar);
  next.pinDefaultShadow = GetToggleValue(state, IdPinShadow);
  next.pinRestoreSession = GetToggleValue(state, IdPinRestore);
  next.pinGroups = state.pendingPinGroups;

  // 9. History & Export
  next.historyEnabled = GetToggleValue(state, IdHistoryEnabled);
  next.historyIncognito = GetToggleValue(state, IdHistoryIncognito);
  next.exportFormat = state.pendingExportFormat;
  next.jpegQuality = std::clamp(GetSliderValue(state, IdJpegQuality, next.jpegQuality), 1, 100);
  next.filenameTemplate = TrimStr(ControlText(window, IdFilenameTemplate));
  if (next.filenameTemplate.empty()) {
    next.filenameTemplate = L"JJJ_{yyyy}-{MM}-{dd}_{HH}-{mm}-{ss}";
  }

  // 10. Themes & Appearance
  next.theme = ResolveThemeId(state.pendingTheme);
  next.themeFollowSystem = state.pendingFollowSystem;

  // 11. Automation & Local API
  next.localApiEnabled = GetToggleValue(state, IdLocalApi);
  next.apiToken = state.pendingApiToken.empty() ? GenerateApiToken() : state.pendingApiToken;

  // Persist atomically with optional DPAPI API key update
  const std::wstring rawKey = TrimStr(ControlText(window, IdApiKey));
  const auto saveResult = next.SaveWithApiKey(rawKey);
  if (saveResult != ConfigSaveResult::Saved) {
    const wchar_t* msg = TrDual(
        L"Failed to write settings.ini. Previous settings and API key were kept intact.",
        L"配置文件写入失败，原有设置和 API Key 未更改。请检查配置目录是否可写。").data();
    if (saveResult == ConfigSaveResult::ApiKeyWriteFailed) {
      ShowPage(window, PageAiOcr);
      msg = TrDual(
          L"Failed to encrypt and save the API key via DPAPI. Previous settings were restored.",
          L"API Key 加密保存失败，原有设置和 API Key 已保留，请重试。").data();
    } else if (saveResult == ConfigSaveResult::RollbackFailed) {
      msg = TrDual(
          L"API key save failed and settings rollback also failed. Check folder permissions and inspect .jjj-*.tmp backups.",
          L"API Key 保存失败且旧配置恢复失败。请检查配置目录权限并查看目录中的 .jjj-*.tmp 备份文件。").data();
    }
    MessageBoxW(window, msg, TrDual(L"Settings Not Saved", L"未保存设置").data(), MB_OK | MB_ICONERROR);
    return;
  }

  const bool autorunOk = next.ApplyAutorun(next.launchAtLogin);
  next.RegisterUrlProtocol();

  SetLanguage(next.language);
  SetCurrentTheme(next.EffectiveThemeId());
  *state.config = next;
  state.committed = true;
  if (state.saved) state.saved();

  if (!autorunOk) {
    MessageBoxW(window,
                TrDual(L"Settings were saved, but Windows startup registration could not be updated.",
                       L"设置已保存，但无法更新 Windows 开机自启注册表项。").data(),
                TrDual(L"Startup Not Updated", L"自动启动未更新").data(), MB_OK | MB_ICONWARNING);
  }
  DestroyWindow(window);
}

// ---------------------------------------------------------------------------
// Main Settings Window Painting & Window Procedure
// ---------------------------------------------------------------------------

void PaintMainWindow(SettingsState& state, HWND window) {
  PAINTSTRUCT ps{};
  HDC target = BeginPaint(window, &ps);
  RECT client{};
  GetClientRect(window, &client);
  const int w = std::max(1, RectWidth(client));
  const int h = std::max(1, RectHeight(client));

  HDC mem = CreateCompatibleDC(target);
  HBITMAP bmp = CreateCompatibleBitmap(target, w, h);
  HGDIOBJ oldBmp = SelectObject(mem, bmp);

  {
    const auto& theme = CurrentTheme();
    const float scale = static_cast<float>(state.dpi) / 96.0f;
    const float sidebarW = ScaleF(state, static_cast<float>(kSidebarW));
    const float headerH = ScaleF(state, static_cast<float>(kHeaderH));
    const float footerH = ScaleF(state, static_cast<float>(kFooterH));
    const float fw = static_cast<float>(w);
    const float fh = static_cast<float>(h);

    Gdiplus::Graphics g(mem);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);

    // Main canvas & subtle sidebar surface
    g.Clear(OpaqueBg(theme));
    Gdiplus::SolidBrush sidebarBrush(SidebarFillColor(theme));
    g.FillRectangle(&sidebarBrush, 0.0f, 0.0f, sidebarW, fh);

    // Sidebar brand header (JJJ Shutter-Prism mark + Brand lockup + Tagline)
    DrawBrandMark(g, Gdiplus::RectF(16.0f * scale, 18.0f * scale, 34.0f * scale, 34.0f * scale),
                  theme, theme.statusDotActive);
    DrawGdiText(g, BrandName(),
                Gdiplus::RectF(58.0f * scale, 15.0f * scale, sidebarW - 68.0f * scale, 22.0f * scale),
                15.0f * scale, theme.textPrimary, Gdiplus::FontStyleBold);
    DrawGdiText(g, BrandTagline(),
                Gdiplus::RectF(58.0f * scale, 37.0f * scale, sidebarW - 68.0f * scale, 16.0f * scale),
                10.5f * scale, theme.textMuted);

    // Subtle hairline below sidebar brand header
    Gdiplus::Pen sepPen(theme.borderSubtle, 1.0f);
    g.DrawLine(&sepPen, 16.0f * scale, 68.0f * scale, sidebarW - 16.0f * scale, 68.0f * scale);

    // Right page header: Icon badge + Title + Description
    const auto& spec = kPageSpecs[static_cast<size_t>(state.page)];
    const float hdrX = sidebarW + 24.0f * scale;
    const Gdiplus::RectF iconTile(hdrX, 20.0f * scale, 36.0f * scale, 36.0f * scale);
    auto iconPath = CreateThemePath(iconTile, 9.0f * scale, theme.chamfered);
    Gdiplus::SolidBrush iconBg(theme.surfaceActive);
    g.FillPath(&iconBg, iconPath.get());
    DrawUiIcon(g, spec.icon,
               Gdiplus::RectF(iconTile.X + 9.0f * scale, iconTile.Y + 9.0f * scale,
                              18.0f * scale, 18.0f * scale),
               theme.textAccent, 1.5f);

    DrawGdiText(g, Tr(spec.titleId),
                Gdiplus::RectF(iconTile.GetRight() + 14.0f * scale, 15.0f * scale,
                               fw - iconTile.GetRight() - 34.0f * scale, 26.0f * scale),
                19.0f * scale, theme.textPrimary, Gdiplus::FontStyleBold);
    DrawGdiText(g, TrDual(spec.descEn, spec.descZh),
                Gdiplus::RectF(iconTile.GetRight() + 14.0f * scale, 43.0f * scale,
                               fw - iconTile.GetRight() - 34.0f * scale, 20.0f * scale),
                12.0f * scale, theme.textMuted);

    // Footer status message (transient feedback or default save hint)
    const Gdiplus::RectF footerTextRect(sidebarW + 24.0f * scale, fh - footerH + 14.0f * scale,
                                        std::max(10.0f, fw - sidebarW - 266.0f * scale),
                                        footerH - 28.0f * scale);
    if (!state.transientStatus.empty()) {
      DrawGdiText(g, state.transientStatus, footerTextRect, 12.0f * scale,
                  state.transientIsError ? theme.semanticDanger : theme.semanticSuccess,
                  Gdiplus::FontStyleBold);
    } else {
      DrawGdiText(g,
                  TrDual(L"Theme & language preview live; click Save to persist all changes.",
                         L"主题与语言支持即时预览，点击「保存设置」后写入配置生效。"),
                  footerTextRect, 11.5f * scale, theme.textMuted);
    }

    // Crisp structural dividers
    g.DrawLine(&sepPen, sidebarW, 0.0f, sidebarW, fh);
    g.DrawLine(&sepPen, sidebarW, headerH - 1.0f, fw, headerH - 1.0f);
    g.DrawLine(&sepPen, 0.0f, fh - footerH, fw, fh - footerH);
  }

  BitBlt(target, 0, 0, w, h, mem, 0, 0, SRCCOPY);
  SelectObject(mem, oldBmp);
  DeleteObject(bmp);
  DeleteDC(mem);
  EndPaint(window, &ps);
}

LRESULT CALLBACK SettingsProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
  auto* state = GetState(window);
  if (message == WM_NCCREATE) {
    state = static_cast<SettingsState*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
    if (state->ncCreateFlag) {
      *state->ncCreateFlag = true;
      state->ncCreateFlag = nullptr;
    }
    state->window = window;
    {
      std::lock_guard<std::mutex> lock(state->aiBridge->mutex);
      state->aiBridge->window = window;
    }
    SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
  }
  if (!state) return DefWindowProcW(window, message, wParam, lParam);

  switch (message) {
    case WM_CREATE: {
      state->dpi = GetDpiForWindow(window);
      UpdateFonts(*state);
      ApplySettingsFrame(*state);

      state->content = CreateWindowExW(
          WS_EX_CONTROLPARENT, kContentClass, L"",
          WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_HSCROLL | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
          0, 0, 0, 0, window, nullptr, GetModuleHandleW(nullptr), state);
      if (!state->content) return -1;

      // Sidebar 10 category tabs
      for (int i = 0; i < PageCount; ++i) {
        const auto& spec = kPageSpecs[static_cast<size_t>(i)];
        const std::wstring title(Tr(spec.titleId));
        HWND tab = AddRawControl(window, -1, WC_BUTTONW, title, BS_OWNERDRAW,
                                 12, 82 + i * 44, kSidebarW - 24, 40, IdTabBase + i, FontUi, true);
        state->buttonMeta[IdTabBase + i] = ButtonMeta{ButtonKind::Nav, spec.icon, true, i};
        SetWindowSubclass(tab, HoverButtonProc, static_cast<UINT_PTR>(IdTabBase + i) + 10000u, 0);
      }

      // Build all 10 pages
      BuildGeneralPage(window, *state->config);
      BuildCapturePage(window, *state->config);
      BuildHotkeysPage(window, *state->config);
      BuildAnnotationPage(window, *state->config);
      BuildRecordingPage(window, *state->config);
      BuildPinboardPage(window, *state->config);
      BuildAiOcrPage(window, *state->config);
      BuildHistoryPage(window, *state->config);
      BuildThemesPage(window, *state->config);
      BuildAutomationPage(window, *state->config);

      // Footer controls
      AddOwnerButton(window, -1, IdOpenConfig, L"Config Folder", L"配置目录",
                     ButtonKind::Secondary, 12, 0, kSidebarW - 24, 36, true, UiIcon::Folder);
      AddOwnerButton(window, -1, IdCancel, L"Cancel", L"取消",
                     ButtonKind::Secondary, 0, 0, 92, 36);
      AddOwnerButton(window, -1, IdSave, L"Save", L"保存设置",
                     ButtonKind::Primary, 0, 0, 118, 36);

      state->building = false;
      RefreshLocalizedTexts(window);
      ShowPage(window, PageGeneral);
      return 0;
    }

    case WM_GETMINMAXINFO: {
      auto* info = reinterpret_cast<MINMAXINFO*>(lParam);
      MONITORINFO mi{sizeof(mi)};
      GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &mi);
      info->ptMinTrackSize = {
          std::min(Scale(*state, kMinLogicalW), RectWidth(mi.rcWork)),
          std::min(Scale(*state, kMinLogicalH), RectHeight(mi.rcWork))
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
      MONITORINFO mi{sizeof(mi)};
      GetMonitorInfoW(MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST), &mi);
      const int width = std::min(RectWidth(r), RectWidth(mi.rcWork));
      const int height = std::min(RectHeight(r), RectHeight(mi.rcWork));
      const int left = std::clamp(r.left, mi.rcWork.left, mi.rcWork.right - width);
      const int top = std::clamp(r.top, mi.rcWork.top, mi.rcWork.bottom - height);
      SetWindowPos(window, nullptr, left, top, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
      LayoutWindow(*state);
      return 0;
    }

    case WM_SETTINGCHANGE: {
      const wchar_t* area = reinterpret_cast<const wchar_t*>(lParam);
      if (state->pendingFollowSystem &&
          (!area || _wcsicmp(area, L"ImmersiveColorSet") == 0)) {
        SetCurrentTheme(ResolveThemeId(state->pendingTheme, true));
        ApplyLiveThemeRefresh(window);
      }
      return 0;
    }

    case kThemeChangedMessage:
      ApplyLiveThemeRefresh(window);
      return 0;

    case kLanguageChangedMessage:
      RefreshLocalizedTexts(window);
      return 0;

    case WM_TIMER:
      if (wParam == kTimerTransientStatus) {
        KillTimer(window, kTimerTransientStatus);
        state->transientStatus.clear();
        InvalidateRect(window, nullptr, FALSE);
      }
      return 0;

    case kMsgAiTestDone: {
      std::unique_ptr<AiTestResultPayload> payload(reinterpret_cast<AiTestResultPayload*>(lParam));
      if (!payload || payload->generation != state->aiTestGeneration) return 0;
      state->aiTestRunning = false;
      state->aiTestHasResult = true;
      state->aiTestOk = payload->result.ok;
      state->aiTestMessage = payload->result.ok ? payload->result.text : payload->result.error;
      if (HWND btn = Control(window, IdTestAi)) EnableWindow(btn, TRUE);
      UpdateAiTestStatusLabel(window);
      return 0;
    }

    case kMsgSliderChanged:
      // Value already stored in SliderState; trigger any live side-effects if needed
      return 0;

    case WM_DRAWITEM:
      DrawOwnerButton(*reinterpret_cast<DRAWITEMSTRUCT*>(lParam), *state);
      return TRUE;

    case WM_ERASEBKGND:
      return 1;

    case WM_PAINT:
      PaintMainWindow(*state, window);
      return 0;

    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN: {
      HDC dc = reinterpret_cast<HDC>(wParam);
      const auto& theme = CurrentTheme();
      const auto role = reinterpret_cast<INT_PTR>(GetPropW(reinterpret_cast<HWND>(lParam), kPropTextRole));
      COLORREF textCol = theme.win32Text;
      switch (role) {
        case RoleMuted:   textCol = MutedColorRef(theme); break;
        case RoleAccent:  textCol = ToColorRef(theme.textAccent); break;
        case RoleSuccess: textCol = ToColorRef(theme.semanticSuccess); break;
        case RoleDanger:  textCol = ToColorRef(theme.semanticDanger); break;
        case RoleWarning: textCol = ToColorRef(theme.semanticWarning); break;
        case RoleNormal:
        default:          textCol = theme.win32Text; break;
      }
      SetTextColor(dc, textCol);
      SetBkMode(dc, TRANSPARENT);
      return reinterpret_cast<LRESULT>(GetCachedBrush(*state, 1, CardColorRef(theme)));
    }

    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX: {
      HDC dc = reinterpret_cast<HDC>(wParam);
      const auto& theme = CurrentTheme();
      SetTextColor(dc, theme.win32EditText);
      SetBkColor(dc, theme.win32EditBg);
      return reinterpret_cast<LRESULT>(GetCachedBrush(*state, 2, theme.win32EditBg));
    }

    case DM_GETDEFID:
      return MAKELRESULT(IdSave, DC_HASDEFID);

    case WM_COMMAND: {
      const int id = LOWORD(wParam);
      const int ev = HIWORD(wParam);
      if (ev == EN_SETFOCUS || ev == CBN_SETFOCUS || ev == BN_SETFOCUS) {
        EnsureVisible(*state, reinterpret_cast<HWND>(lParam));
      }

      // Sidebar navigation
      if (id >= static_cast<int>(IdTabBase) &&
          id < static_cast<int>(IdTabBase) + static_cast<int>(PageCount) && ev == BN_CLICKED) {
        ShowPage(window, id - static_cast<int>(IdTabBase));
        return 0;
      }

      // Fluent toggle switches
      if (ev == BN_CLICKED && state->toggleStates.find(id) != state->toggleStates.end()) {
        const bool nextVal = !GetToggleValue(*state, id);
        SetToggleValue(*state, id, nextVal);
        if (id == IdFollowSystem) {
          state->pendingFollowSystem = nextVal;
          SetCurrentTheme(ResolveThemeId(state->pendingTheme, state->pendingFollowSystem));
          ApplyLiveThemeRefresh(window);
        }
        return 0;
      }

      // Language live preview
      if (id == IdLanguage && ev == CBN_SELCHANGE) {
        const LRESULT sel = SendMessageW(Control(window, IdLanguage), CB_GETCURSEL, 0, 0);
        state->pendingLanguage = sel == 1 ? Lang::En : (sel == 2 ? Lang::ZhCn : Lang::Auto);
        SetLanguage(state->pendingLanguage);
        RefreshLocalizedTexts(window);
        return 0;
      }

      // Capture stage segmented control
      if ((id == IdStageQuick || id == IdStageEdit) && ev == BN_CLICKED) {
        state->pendingDefaultEditStage = (id == IdStageEdit);
        InvalidateRect(Control(window, IdStageQuick), nullptr, FALSE);
        InvalidateRect(Control(window, IdStageEdit), nullptr, FALSE);
        return 0;
      }

      // Capture folder actions
      if (id == IdBrowseFolder && ev == BN_CLICKED) {
        if (auto selected = PickFolder(window, ControlText(window, IdCaptureFolder))) {
          SetWindowTextW(Control(window, IdCaptureFolder), selected->c_str());
        }
        return 0;
      }
      if ((id == IdOpenCaptureFolder || id == IdOpenCaptureAbout) && ev == BN_CLICKED) {
        const fs::path folder = ResolveCaptureDirectory(ControlText(window, IdCaptureFolder));
        ShellExecuteW(window, L"open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        return 0;
      }
      if ((id == IdOpenConfig || id == IdOpenConfigPage || id == IdOpenConfigAbout) && ev == BN_CLICKED) {
        ShellExecuteW(window, L"open", Config::DataDirectory().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        return 0;
      }

      // Hotkeys live validation, Clear buttons (slots 7-12), Reset Defaults
      if (id >= IdHotkeyBase && id < IdHotkeyBase + kHotkeySlotCount && ev == EN_CHANGE && !state->building) {
        UpdateHotkeyConflictStatus(window);
        return 0;
      }
      if (id >= IdHotkeyClearBase && id < IdHotkeyClearBase + kOptionalHotkeyCount && ev == BN_CLICKED) {
        const int slotIdx = kRequiredHotkeyCount + (id - IdHotkeyClearBase);
        if (HWND edit = Control(window, kHotkeySlots[static_cast<size_t>(slotIdx)].editId)) {
          SetWindowTextW(edit, L"");
          UpdateHotkeyConflictStatus(window);
        }
        return 0;
      }
      if (id == IdHotkeyResetDefaults && ev == BN_CLICKED) {
        for (const auto& slot : kHotkeySlots) {
          if (HWND edit = Control(window, slot.editId)) {
            SetWindowTextW(edit, slot.defaultBinding);
          }
        }
        UpdateHotkeyConflictStatus(window);
        SetTransientStatus(window, std::wstring(TrDual(L"Restored default hotkeys — click Save to apply.",
                                                       L"已恢复默认快捷键 — 点击保存后生效。")));
        return 0;
      }

      // Beautifier 12-tile backdrop picker & palette clear
      if (id >= IdBackdropBase && id < IdBackdropBase + 12 && ev == BN_CLICKED) {
        const auto& bgs = GetBeautifyBackgrounds();
        const size_t idx = static_cast<size_t>(id - IdBackdropBase);
        if (idx < bgs.size()) {
          state->pendingBeautifyBg = bgs[idx].id;
          UpdateBackdropLabel(window);
          for (int i = 0; i < 12; ++i) {
            if (HWND tile = Control(window, IdBackdropBase + i)) InvalidateRect(tile, nullptr, FALSE);
          }
        }
        return 0;
      }
      if (id == IdClearPalette && ev == BN_CLICKED) {
        state->pendingColorHistory.clear();
        UpdatePaletteLabel(window);
        InvalidateRect(state->content, nullptr, FALSE);
        SetTransientStatus(window, std::wstring(TrDual(L"16-color palette cleared — click Save to apply.",
                                                       L"已清空 16 色板 — 点击保存后生效。")));
        return 0;
      }

      // Recording format segmented pills
      if ((id == IdRecFormatGif || id == IdRecFormatMp4) && ev == BN_CLICKED) {
        state->pendingRecordFormat = (id == IdRecFormatMp4) ? L"mp4" : L"gif";
        InvalidateRect(Control(window, IdRecFormatGif), nullptr, FALSE);
        InvalidateRect(Control(window, IdRecFormatMp4), nullptr, FALSE);
        return 0;
      }

      // Pinboard reset groups
      if (id == IdResetPinGroups && ev == BN_CLICKED) {
        state->pendingPinGroups.clear();
        UpdatePinSummary(window);
        SetTransientStatus(window, std::wstring(TrDual(L"Saved pin groups cleared — click Save to apply.",
                                                       L"已重置贴图分组 — 点击保存后生效。")));
        return 0;
      }

      // AI & OCR actions
      if (id == IdProvider && ev == CBN_SELCHANGE) {
        SelectProvider(window);
        return 0;
      }
      if ((id == IdEndpoint || id == IdModel) && ev == EN_CHANGE) {
        MarkCustomProvider(window);
        if (id == IdEndpoint) UpdateProviderHint(window);
        return 0;
      }
      if (id == IdShowKey && ev == BN_CLICKED) {
        HWND key = Control(window, IdApiKey);
        state->passwordVisible = !state->passwordVisible;
        SendMessageW(key, EM_SETPASSWORDCHAR, state->passwordVisible ? 0 : L'●', 0);
        InvalidateRect(key, nullptr, TRUE);
        SetWindowTextW(Control(window, IdShowKey),
                       state->passwordVisible ? TrDual(L"Hide", L"隐藏").data()
                                              : TrDual(L"Show", L"显示").data());
        return 0;
      }
      if (id == IdTestAi && ev == BN_CLICKED) {
        StartAsyncAiTest(window);
        return 0;
      }

      // History & Export format segmented pills + live filename preview
      if ((id == IdFmtPng || id == IdFmtJpeg || id == IdFmtBmp || id == IdFmtTiff) && ev == BN_CLICKED) {
        state->pendingExportFormat = id == IdFmtJpeg ? L"jpg"
            : (id == IdFmtBmp ? L"bmp" : (id == IdFmtTiff ? L"tiff" : L"png"));
        for (int fid : {IdFmtPng, IdFmtJpeg, IdFmtBmp, IdFmtTiff}) {
          InvalidateRect(Control(window, fid), nullptr, FALSE);
        }
        UpdateFilenamePreview(window);
        return 0;
      }
      if (id == IdFilenameTemplate && ev == EN_CHANGE && !state->building) {
        UpdateFilenamePreview(window);
        return 0;
      }

      // 11-Theme Visual Swatch Card Grid (instant live preview!)
      if (id >= IdThemeCardBase && id < IdThemeCardBase + 11 && ev == BN_CLICKED) {
        const auto& themes = GetAvailableThemes();
        const size_t idx = static_cast<size_t>(id - IdThemeCardBase);
        if (idx < themes.size()) {
          state->pendingTheme = themes[idx].id;
          if (state->pendingFollowSystem) {
            state->pendingFollowSystem = false;
            SetToggleValue(*state, IdFollowSystem, false);
          }
          SetCurrentTheme(state->pendingTheme);
          ApplyLiveThemeRefresh(window);
        }
        return 0;
      }

      // Automation API token copy / regenerate / copy base URL
      if (id == IdCopyToken && ev == BN_CLICKED) {
        const bool ok = CopyTextToClipboard(window, state->pendingApiToken);
        if (HWND fb = Control(window, IdTokenFeedback)) {
          SetTextRole(fb, ok ? RoleSuccess : RoleDanger);
          SetWindowTextW(fb, ok
              ? TrDual(L"API token copied to clipboard.", L"API 令牌已复制到剪贴板。").data()
              : TrDual(L"Clipboard busy — please try again.", L"剪贴板被占用，请重试。").data());
          InvalidateRect(fb, nullptr, TRUE);
        }
        return 0;
      }
      if (id == IdRegenToken && ev == BN_CLICKED) {
        state->pendingApiToken = GenerateApiToken();
        if (HWND tok = Control(window, IdApiToken)) {
          SetWindowTextW(tok, state->pendingApiToken.c_str());
        }
        if (HWND fb = Control(window, IdTokenFeedback)) {
          SetTextRole(fb, RoleWarning);
          SetWindowTextW(fb, TrDual(L"New token generated — click Save to activate.",
                                    L"已生成新令牌 — 点击「保存设置」后生效。").data());
          InvalidateRect(fb, nullptr, TRUE);
        }
        return 0;
      }
      if (id == IdCopyApiUrl && ev == BN_CLICKED) {
        const std::wstring portText = TrimStr(ControlText(window, IdApiPort));
        const std::wstring url = L"http://127.0.0.1:" + (portText.empty() ? std::to_wstring(state->config->apiPort) : portText);
        const bool ok = CopyTextToClipboard(window, url);
        SetTransientStatus(window, ok
            ? (std::wstring(TrDual(L"Copied ", L"已复制 ")) + url)
            : std::wstring(TrDual(L"Clipboard busy.", L"剪贴板被占用。")), !ok);
        return 0;
      }

      // Dialog commit / cancel
      if (id == IdSave || id == IDOK) {
        SaveSettings(window);
        return 0;
      }
      if (id == IdCancel || id == IDCANCEL) {
        SendMessageW(window, WM_CLOSE, 0, 0);
        return 0;
      }
      return 0;
    }

    case WM_CLOSE:
      DestroyWindow(window);
      return 0;

    case WM_DESTROY:
      for (const auto& item : state->controls) {
        if (IsWindow(item.window)) RemovePropW(item.window, kPropTextRole);
      }
      return 0;

    case WM_NCDESTROY: {
      KillTimer(window, kTimerTransientStatus);
      {
        std::lock_guard<std::mutex> lock(state->aiBridge->mutex);
        state->aiBridge->window = nullptr;
      }
      // Cancel invariant: restore original language and effective theme if not saved!
      if (!state->committed) {
        SetLanguage(state->originalLanguage);
        SetCurrentTheme(state->originalEffectiveTheme);
      }
      for (auto& font : state->fonts) {
        if (font) DeleteObject(font);
      }
      for (auto& brush : state->cachedBrushes) {
        if (brush) DeleteObject(brush);
      }
      if (state->bigIcon) DestroyIcon(state->bigIcon);
      if (state->smallIcon) DestroyIcon(state->smallIcon);
      SetWindowLongPtrW(window, GWLP_USERDATA, 0);
      delete state;
      return DefWindowProcW(window, message, wParam, lParam);
    }

    default:
      break;
  }
  return DefWindowProcW(window, message, wParam, lParam);
}

bool RegisterWindowClasses(HINSTANCE instance) {
  WNDCLASSEXW slider{sizeof(slider)};
  slider.hInstance = instance;
  slider.lpfnWndProc = SliderProc;
  slider.lpszClassName = kSliderClass;
  slider.hCursor = LoadCursorW(nullptr, IDC_HAND);
  if (!RegisterClassExW(&slider) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;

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
  return RegisterClassExW(&cls) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
}

}  // namespace

// ---------------------------------------------------------------------------
// Public API (Exact Signatures from src/settings_window.h)
// ---------------------------------------------------------------------------

bool HandleSettingsMessage(MSG* message) {
  HWND window = FindWindowW(kSettingsClass, nullptr);
  if (!window || !message || (message->hwnd != window && !IsChild(window, message->hwnd))) {
    return false;
  }

  auto* state = GetState(window);
  if (message->message == WM_MOUSEWHEEL && state && state->content) {
    bool comboDropped = false;
    for (int id : {IdLanguage, IdBeautifyChrome, IdBeautifyAspect,
                   IdWatermarkCorner, IdProvider, IdOcrLanguage}) {
      HWND combo = Control(window, id);
      if (combo && SendMessageW(combo, CB_GETDROPPEDSTATE, 0, 0) != 0) {
        comboDropped = true;
        break;
      }
    }
    if (!comboDropped) {
      POINT cursor{GET_X_LPARAM(message->lParam), GET_Y_LPARAM(message->lParam)};
      // Let multiline Vision Prompt handle wheel when hovered and visible
      HWND promptEdit = Control(window, IdVisionPrompt);
      bool overPrompt = false;
      if (promptEdit && IsWindowVisible(promptEdit)) {
        RECT pr{};
        GetWindowRect(promptEdit, &pr);
        overPrompt = PtInRect(&pr, cursor) != FALSE;
      }
      if (!overPrompt) {
        RECT contentRect{};
        GetWindowRect(state->content, &contentRect);
        if (PtInRect(&contentRect, cursor)) {
          SendMessageW(state->content, WM_MOUSEWHEEL, message->wParam, message->lParam);
          return true;
        }
      }
    }
  }

  // Support Ctrl+Tab / Ctrl+Shift+Tab and Ctrl+PageUp/PageDown to cycle the 10 categories
  if (message->message == WM_KEYDOWN && state && (GetKeyState(VK_CONTROL) & 0x8000) != 0) {
    if (message->wParam == VK_TAB || message->wParam == VK_NEXT || message->wParam == VK_PRIOR) {
      const bool backward = (message->wParam == VK_PRIOR) ||
          (message->wParam == VK_TAB && (GetKeyState(VK_SHIFT) & 0x8000) != 0);
      const int nextPage = (state->page + (backward ? (static_cast<int>(PageCount) - 1) : 1)) %
                           static_cast<int>(PageCount);
      ShowPage(window, nextPage);
      if (HWND tab = Control(window, static_cast<int>(IdTabBase) + nextPage)) SetFocus(tab);
      return true;
    }
  }

  const HWND focus = GetFocus();
  if (message->message == WM_KEYDOWN && message->wParam == VK_RETURN && focus && IsChild(window, focus)) {
    // Allow multiline Vision Prompt to accept Enter for newlines instead of triggering Save
    if (GetDlgCtrlID(focus) == IdVisionPrompt) {
      TranslateMessage(message);
      DispatchMessageW(message);
      return true;
    }
    wchar_t className[32]{};
    GetClassNameW(focus, className, _countof(className));
    if (_wcsicmp(className, WC_BUTTONW) == 0 && IsWindowEnabled(focus)) {
      SendMessageW(focus, BM_CLICK, 0, 0);
      return true;
    }
  }

  const bool handled = IsDialogMessageW(window, message) != FALSE;
  if (handled && IsWindow(window) && focus != GetFocus()) {
    if (auto* st = GetState(window)) EnsureVisible(*st, GetFocus());
  }
  return handled;
}

void ShowSettingsWindow(HINSTANCE instance, HWND, Config* config, std::function<void()> saved) {
  if (!config) return;
  if (HWND existing = FindWindowW(kSettingsClass, nullptr)) {
    ShowWindow(existing, SW_RESTORE);
    SetWindowPos(existing, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    SetForegroundWindow(existing);
    return;
  }

  HINSTANCE inst = instance ? instance : GetModuleHandleW(nullptr);
  if (!RegisterWindowClasses(inst)) {
    const std::wstring error = std::wstring(TrDual(L"Failed to register settings window: ",
                                                   L"无法注册设置窗口：")) + GetLastErrorText();
    MessageBoxW(nullptr, error.c_str(), std::wstring(BrandName()).c_str(), MB_OK | MB_ICONERROR);
    return;
  }

  auto* state = new SettingsState;
  state->config = config;
  state->saved = std::move(saved);

  // Snapshot original language & effective theme for strict Cancel invariant
  state->originalLanguage = ConfiguredLanguage();
  state->originalEffectiveTheme = ResolveThemeId(config->theme, config->themeFollowSystem);

  state->pendingLanguage = ParseLangCode(config->language);
  state->pendingTheme = ResolveThemeId(config->theme);
  state->pendingFollowSystem = config->themeFollowSystem;
  state->pendingDefaultEditStage = config->defaultEditStage;
  state->pendingBeautifyBg = config->beautifyBackgroundId.empty() ? L"aurora_mesh" : config->beautifyBackgroundId;
  state->pendingRecordFormat =
      _wcsicmp(config->recordFormat.c_str(), L"mp4") == 0 ? L"mp4" : L"gif";
  const ImageFormat initialExportFmt = ParseImageFormat(config->exportFormat);
  state->pendingExportFormat = initialExportFmt == ImageFormat::Jpeg ? L"jpg"
      : (initialExportFmt == ImageFormat::Bmp ? L"bmp"
      : (initialExportFmt == ImageFormat::Tiff ? L"tiff" : L"png"));
  state->pendingPinGroups = config->pinGroups;
  state->pendingColorHistory = config->colorHistory;
  state->pendingApiToken = config->apiToken.empty() ? GenerateApiToken() : config->apiToken;

  POINT cursor{};
  GetCursorPos(&cursor);
  HMONITOR hmon = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
  MONITORINFO mi{sizeof(mi)};
  GetMonitorInfoW(hmon, &mi);
  const DWORD style = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
  const UINT dpi = EffectiveMonitorDpi(hmon);
  RECT size{0, 0, ScalePx(dpi, kWindowLogicalW), ScalePx(dpi, kWindowLogicalH)};
  AdjustWindowRectExForDpi(&size, style, FALSE, WS_EX_CONTROLPARENT, dpi);
  const int width = std::min(RectWidth(size), RectWidth(mi.rcWork) - 24);
  const int height = std::min(RectHeight(size), RectHeight(mi.rcWork) - 24);
  const int x = mi.rcWork.left + (RectWidth(mi.rcWork) - width) / 2;
  const int y = mi.rcWork.top + (RectHeight(mi.rcWork) - height) / 2;

  bool ownedByWindow = false;
  state->ncCreateFlag = &ownedByWindow;

  const std::wstring title = FormatWindowTitle(Tr(StrId::SettingsTitle));
  HWND window = CreateWindowExW(
      WS_EX_CONTROLPARENT, kSettingsClass, title.c_str(), style,
      x, y, width, height, nullptr, nullptr, inst, state);
  if (!window) {
    if (!ownedByWindow) delete state;
    const std::wstring error = std::wstring(TrDual(L"Failed to create settings window: ",
                                                   L"无法创建设置窗口：")) + GetLastErrorText();
    MessageBoxW(nullptr, error.c_str(), std::wstring(BrandName()).c_str(), MB_OK | MB_ICONERROR);
    return;
  }

  ShowWindow(window, SW_SHOW);
  SetWindowPos(window, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
  SetForegroundWindow(window);
  SetFocus(Control(window, static_cast<int>(IdTabBase) + static_cast<int>(PageGeneral)));
}

}  // namespace feather
