#include "i18n.h"
#include <array>

namespace feather {
namespace {

std::atomic<uint8_t> g_configuredLang{static_cast<uint8_t>(Lang::Auto)};

bool IsFontInstalled(const wchar_t* familyName) {
  HDC dc = GetDC(nullptr);
  if (!dc) return false;
  LOGFONTW lf{};
  lf.lfCharSet = DEFAULT_CHARSET;
  wcsncpy_s(lf.lfFaceName, familyName, _TRUNCATE);
  bool found = false;
  EnumFontFamiliesExW(
      dc, &lf,
      [](const LOGFONTW*, const TEXTMETRICW*, DWORD, LPARAM param) -> int {
        *reinterpret_cast<bool*>(param) = true;
        return 0;
      },
      reinterpret_cast<LPARAM>(&found), 0);
  ReleaseDC(nullptr, dc);
  return found;
}

struct BilingualPair {
  std::wstring_view en;
  std::wstring_view zh;
};

constexpr std::array<BilingualPair, static_cast<size_t>(StrId::Count)> kStrings = {{
    {L"JJJ", L"JJJ · 捷截桀"},                                  // BrandName
    {L"Snap · Annotate · Pin", L"随手截 · 精标注 · 随处贴"},     // BrandTagline

    {L"Region", L"区域"},                                       // ModeRegion
    {L"Window", L"窗口"},                                       // ModeWindow
    {L"Full", L"全屏"},                                         // ModeFullscreen
    {L"Scroll", L"滚动"},                                       // ModeScroll
    {L"Pin", L"贴屏"},                                          // ModePin
    {L"Translate", L"翻译"},                                    // ModeTranslate
    {L"OCR", L"取字"},                                          // ModeOcr
    {L"Record", L"录屏"},                                       // ModeRecord
    {L"Freehand Lasso", L"自由套索"},                           // ModeFreehand
    {L"Ellipse", L"椭圆截图"},                                  // ModeEllipse

    {L"Quick", L"极速"},                                        // QuickStage
    {L"Edit", L"编辑"},                                         // EditStage
    {L"Save", L"自动保存"},                                     // SaveAndCopy
    {L"Copy Only", L"仅复制"},                                  // CopyOnly
    {L"Delay Capture", L"延时截图"},                            // DelayCapture
    {L"Repeat Last", L"重复上次区域"},                          // RepeatLast
    {L"Pixel Ruler", L"像素标尺"},                              // PixelRuler
    {L"Color Palette", L"取色板"},                              // ColorPalette
    {L"Copied!", L"已复制!"},                                   // CopiedToast

    {L"Select", L"选择"},                                       // ToolSelect
    {L"Pen", L"画笔"},                                          // ToolPen
    {L"Highlighter", L"荧光笔"},                                // ToolHighlighter
    {L"Arrow", L"箭头"},                                        // ToolArrow
    {L"Line", L"直线"},                                         // ToolLine
    {L"Shape", L"形状"},                                        // ToolShape
    {L"Text", L"文字"},                                         // ToolText
    {L"Step", L"序号"},                                         // ToolStep
    {L"Privacy", L"隐私打码"},                                  // ToolPrivacy
    {L"Spotlight", L"聚光灯"},                                  // ToolSpotlight
    {L"Eraser", L"橡皮擦"},                                     // ToolEraser
    {L"Auto-Redact PII", L"一键隐私脱敏"},                      // ToolAutoRedactPii
    {L"Undo", L"撤销"},                                         // ActionUndo
    {L"Redo", L"重做"},                                         // ActionRedo

    {L"Annotate", L"标注"},                                     // ActionAnnotate
    {L"Beautify", L"美化"},                                     // ActionBeautify
    {L"OCR", L"取字"},                                          // ActionOcr
    {L"AI Vision", L"AI 识图"},                                 // ActionAiVision
    {L"QR Code", L"二维码"},                                    // ActionQrCode
    {L"Pin", L"贴屏"},                                          // ActionPin
    {L"Copy", L"复制"},                                         // ActionCopy
    {L"Copy Image", L"复制图片"},                               // ActionCopyImage
    {L"Copy As", L"复制为"},                                    // ActionCopyAs
    {L"Copy File Path", L"复制文件路径"},                       // ActionCopyPath
    {L"Copy WSL Path", L"复制 WSL 路径"},                       // ActionCopyWslPath
    {L"Copy Markdown", L"复制 Markdown"},                       // ActionCopyMarkdown
    {L"Copy Base64 URI", L"复制 Base64"},                       // ActionCopyBase64
    {L"Save", L"保存"},                                         // ActionSave
    {L"Save As…", L"另存为…"},                                  // ActionSaveAs
    {L"History", L"历史"},                                      // ActionHistory
    {L"Reset", L"重置"},                                        // ActionReset
    {L"Save as Default", L"设为默认"},                          // ActionSaveDefault
    {L"Close", L"关闭"},                                        // ActionClose
    {L"Cancel", L"取消"},                                       // ActionCancel
    {L"Pause", L"暂停"},                                        // ActionPause
    {L"Resume", L"继续"},                                       // ActionResume
    {L"Stop", L"停止"},                                         // ActionStop

    {L"Copied & Saved", L"已复制并保存"},                       // PreviewCopiedSaved
    {L"Copied to Clipboard", L"已复制到剪贴板"},                // PreviewCopiedOnly
    {L"Clipboard busy · Try again", L"剪贴板被占用 · 请稍后重试"}, // PreviewClipboardBusy
    {L"Image copied · Ready to paste", L"图片已复制 · 可直接粘贴"}, // PreviewImageCopied
    {L"Saved · Clipboard preserved", L"图片已保存 · 剪贴板保持不变"}, // PreviewSavedKeepClipboard
    {L"Save failed · Check folder", L"保存失败 · 请检查目录权限"}, // PreviewSaveFailed
    {L"Failed to create temp image", L"创建临时图片失败 · 可先另存为"}, // PreviewTempFailed
    {L"Cannot convert to WSL path", L"此目录无法转换为 WSL 路径"}, // PreviewWslFailed
    {L"File path copied", L"文件路径已复制"},                   // PreviewPathCopied
    {L"WSL path copied", L"WSL 路径已复制"},                    // PreviewWslCopied
    {L"Markdown image copied", L"Markdown 已复制"},             // PreviewMarkdownCopied
    {L"Base64 Data URI copied", L"Base64 Data URI 已复制"},     // PreviewBase64Copied
    {L"QR Code", L"二维码"},                                    // PreviewQrDetected
    {L"QR payload copied", L"二维码内容已复制"},                // PreviewQrCopied
    {L"Open URL", L"打开链接"},                                 // PreviewOpenUrl
    {L"Double-click preview to annotate", L"双击预览图进入标注"}, // PreviewDoubleClickHint

    {L"Ghost Mode (Click-Through)", L"幽灵穿透模式"},           // PinGhostMode
    {L"Opacity", L"透明度"},                                    // PinOpacity
    {L"Collapse to Tile", L"收起为图标"},                       // PinCollapse
    {L"Expand Pin", L"展开贴图"},                               // PinExpand
    {L"Restore Ghost Pins", L"恢复幽灵穿透贴图"},               // PinRestoreGhost
    {L"Show / Hide All Pins", L"显示/隐藏全部贴图"},            // PinToggleAll
    {L"Arrange Pins", L"整理排列贴图"},                         // PinArrangeAll
    {L"Close All Pins", L"关闭全部贴图"},                       // PinCloseAll
    {L"Pin Clipboard", L"贴出剪贴板"},                          // PinClipboard

    {L"Capture History", L"截图历史库"},                        // HistoryTitle
    {L"Search OCR text, app, tag…", L"搜索 OCR 文字、应用或标签…"}, // HistorySearchPlaceholder
    {L"All", L"全部"},                                          // HistoryFilterAll
    {L"Favorites", L"收藏"},                                    // HistoryFilterFavorites
    {L"Annotated", L"已标注"},                                  // HistoryFilterAnnotated
    {L"Translated", L"已翻译"},                                 // HistoryFilterTranslated
    {L"Recordings", L"录屏"},                                   // HistoryFilterRecordings
    {L"Open Folder", L"打开目录"},                              // HistoryOpenFolder
    {L"No captures yet", L"暂无截图记录"},                      // HistoryEmpty

    {L"Settings", L"设置"},                                     // SettingsTitle
    {L"General & Language", L"常规与语言"},                     // CatGeneral
    {L"Capture & Modes", L"截图与模式"},                        // CatCapture
    {L"Hotkeys", L"快捷键"},                                    // CatHotkeys
    {L"Annotation & Beautifier", L"标注与美化"},                // CatAnnotation
    {L"Scroll & Recording", L"滚动与录屏"},                     // CatRecording
    {L"Pinboard", L"贴屏管理"},                                 // CatPinboard
    {L"AI & OCR", L"AI 与 OCR"},                                // CatAiOcr
    {L"History & Export", L"历史与导出"},                       // CatHistory
    {L"Themes & Appearance", L"主题与外观"},                    // CatThemes
    {L"Automation & About", L"自动化与关于"},                   // CatAutomation

    {L"Switch Theme", L"切换主题"},                             // TraySwitchTheme
    {L"Tools", L"实用工具"},                                    // TrayTools
    {L"Open Capture Folder", L"打开截图目录"},                  // TrayOpenFolder
    {L"Settings", L"设置"},                                     // TraySettings
    {L"Exit JJJ", L"退出 JJJ"},                                 // TrayExit
    {L"Follow Windows Light/Dark", L"跟随系统浅色/深色"},       // ThemeFollowSystem
    {L"REC", L"录制中"},                                        // RecordingStatus
}};

}  // namespace

Lang DetectSystemLang() {
  const LANGID langId = GetUserDefaultUILanguage();
  return PRIMARYLANGID(langId) == LANG_CHINESE ? Lang::ZhCn : Lang::En;
}

Lang ParseLangCode(std::wstring_view code) {
  std::wstring lower;
  lower.reserve(code.size());
  for (wchar_t ch : code) {
    if (!std::iswspace(ch)) lower.push_back(static_cast<wchar_t>(std::towlower(ch)));
  }
  std::replace(lower.begin(), lower.end(), L'_', L'-');
  if (lower == L"en" || lower.rfind(L"en-", 0) == 0 || lower == L"english") return Lang::En;
  if (lower == L"zh" || lower.rfind(L"zh-", 0) == 0 || lower == L"chinese" ||
      code == L"中文" || code == L"简体中文") {
    return Lang::ZhCn;
  }
  return Lang::Auto;
}

std::wstring FormatLangCode(Lang lang) {
  switch (lang) {
    case Lang::En: return L"en";
    case Lang::ZhCn: return L"zh-CN";
    case Lang::Auto:
    default: return L"auto";
  }
}

void SetLanguage(Lang lang) {
  g_configuredLang.store(static_cast<uint8_t>(lang), std::memory_order_relaxed);
}

void SetLanguage(std::wstring_view code) {
  SetLanguage(ParseLangCode(code));
}

Lang ConfiguredLanguage() {
  return static_cast<Lang>(g_configuredLang.load(std::memory_order_relaxed));
}

Lang CurrentLanguage() {
  const Lang configured = ConfiguredLanguage();
  return configured == Lang::Auto ? DetectSystemLang() : configured;
}

bool IsChinese() {
  return CurrentLanguage() == Lang::ZhCn;
}

std::wstring_view Tr(StrId id) {
  const size_t idx = static_cast<size_t>(id);
  if (idx >= kStrings.size()) return {};
  return IsChinese() ? kStrings[idx].zh : kStrings[idx].en;
}

std::wstring_view TrDual(std::wstring_view en, std::wstring_view zh) {
  return IsChinese() ? zh : en;
}

const wchar_t* UiFontFamily() {
  static const bool hasSegoeVariable = IsFontInstalled(L"Segoe UI Variable Text");
  if (IsChinese()) return L"Microsoft YaHei UI";
  return hasSegoeVariable ? L"Segoe UI Variable Text" : L"Segoe UI";
}

const wchar_t* MonoFontFamily() {
  static const bool hasCascadiaMono = IsFontInstalled(L"Cascadia Mono");
  return hasCascadiaMono ? L"Cascadia Mono" : L"Consolas";
}

std::wstring_view BrandName() {
  return Tr(StrId::BrandName);
}

std::wstring_view BrandCompactName() {
  return kBrandShort;
}

std::wstring_view BrandTagline() {
  return Tr(StrId::BrandTagline);
}

std::wstring FormatWindowTitle(std::wstring_view viewTitle) {
  if (viewTitle.empty()) return std::wstring(BrandName());
  if (IsChinese()) return std::wstring(L"JJJ 捷截桀 · ") + std::wstring(viewTitle);
  return std::wstring(L"JJJ · ") + std::wstring(viewTitle);
}

}  // namespace feather
