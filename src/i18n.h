#pragma once
#include "common.h"

namespace feather {

enum class Lang : uint8_t { Auto, En, ZhCn };

enum class StrId : uint16_t {
  BrandName,
  BrandTagline,

  // Capture modes
  ModeRegion,
  ModeWindow,
  ModeFullscreen,
  ModeScroll,
  ModePin,
  ModeTranslate,
  ModeOcr,
  ModeRecord,
  ModeFreehand,
  ModeEllipse,

  // Overlay & quick actions
  QuickStage,
  EditStage,
  SaveAndCopy,
  CopyOnly,
  DelayCapture,
  RepeatLast,
  PixelRuler,
  ColorPalette,
  CopiedToast,

  // Annotation tools
  ToolSelect,
  ToolPen,
  ToolHighlighter,
  ToolArrow,
  ToolLine,
  ToolShape,
  ToolText,
  ToolStep,
  ToolPrivacy,
  ToolSpotlight,
  ToolEraser,
  ToolAutoRedactPii,
  ActionUndo,
  ActionRedo,

  // Studio & actions
  ActionAnnotate,
  ActionBeautify,
  ActionOcr,
  ActionAiVision,
  ActionQrCode,
  ActionPin,
  ActionCopy,
  ActionCopyImage,
  ActionCopyAs,
  ActionCopyPath,
  ActionCopyWslPath,
  ActionCopyMarkdown,
  ActionCopyBase64,
  ActionSave,
  ActionSaveAs,
  ActionHistory,
  ActionReset,
  ActionSaveDefault,
  ActionClose,
  ActionCancel,
  ActionPause,
  ActionResume,
  ActionStop,

  // Preview toast messages
  PreviewCopiedSaved,
  PreviewCopiedOnly,
  PreviewClipboardBusy,
  PreviewImageCopied,
  PreviewSavedKeepClipboard,
  PreviewSaveFailed,
  PreviewTempFailed,
  PreviewWslFailed,
  PreviewPathCopied,
  PreviewWslCopied,
  PreviewMarkdownCopied,
  PreviewBase64Copied,
  PreviewQrDetected,
  PreviewQrCopied,
  PreviewOpenUrl,
  PreviewDoubleClickHint,

  // Pinboard
  PinGhostMode,
  PinOpacity,
  PinCollapse,
  PinExpand,
  PinRestoreGhost,
  PinToggleAll,
  PinArrangeAll,
  PinCloseAll,
  PinClipboard,

  // History Gallery
  HistoryTitle,
  HistorySearchPlaceholder,
  HistoryFilterAll,
  HistoryFilterFavorites,
  HistoryFilterAnnotated,
  HistoryFilterTranslated,
  HistoryFilterRecordings,
  HistoryOpenFolder,
  HistoryEmpty,

  // Settings categories
  SettingsTitle,
  CatGeneral,
  CatCapture,
  CatHotkeys,
  CatAnnotation,
  CatRecording,
  CatPinboard,
  CatAiOcr,
  CatHistory,
  CatThemes,
  CatAutomation,

  // Tray & Misc
  TraySwitchTheme,
  TrayTools,
  TrayOpenFolder,
  TraySettings,
  TrayExit,
  ThemeFollowSystem,
  RecordingStatus,

  Count
};

Lang DetectSystemLang();
Lang ParseLangCode(std::wstring_view code);
std::wstring FormatLangCode(Lang lang);

void SetLanguage(Lang lang);
void SetLanguage(std::wstring_view code);
Lang ConfiguredLanguage();
Lang CurrentLanguage();
bool IsChinese();

std::wstring_view Tr(StrId id);
std::wstring_view TrDual(std::wstring_view en, std::wstring_view zh);

const wchar_t* UiFontFamily();
const wchar_t* MonoFontFamily();

std::wstring_view BrandName();
std::wstring_view BrandCompactName();
std::wstring_view BrandTagline();
std::wstring FormatWindowTitle(std::wstring_view viewTitle);

}  // namespace feather
