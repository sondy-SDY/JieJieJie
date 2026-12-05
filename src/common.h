#pragma once

#include <winsock2.h>
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <shlobj.h>
#include <commctrl.h>
#include <commdlg.h>
#include <gdiplus.h>
#include <winhttp.h>
#include <uiautomation.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cctype>
#include <cmath>
#include <cstring>
#include <cstdint>
#include <cwctype>
#include <filesystem>
#include <functional>
#include <iterator>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace fs = std::filesystem;
using Microsoft::WRL::ComPtr;

namespace feather {

constexpr wchar_t kAppName[] = L"JJJ";
constexpr wchar_t kLegacyAppName[] = L"捷截桀";
constexpr wchar_t kBrandShort[] = L"JJJ";
constexpr wchar_t kBrandZh[] = L"JJJ · 捷截桀";
constexpr wchar_t kMainWindowClass[] = L"FeatherShot.MessageWindow";
constexpr wchar_t kSingleInstanceMutex[] = L"Local\\FeatherShot.SingleInstance.v1";

constexpr UINT kTrayId = 1;
constexpr UINT kTrayCallback = WM_APP + 1;
constexpr UINT kStartCaptureMessage = WM_APP + 2;
constexpr UINT kShowSettingsMessage = WM_APP + 3;
constexpr UINT kApiCaptureMessage = WM_APP + 4;
constexpr UINT kAiFinishedMessage = WM_APP + 5;
constexpr UINT kTrayCommandMessage = WM_APP + 6;
constexpr UINT kCancelCaptureMessage = WM_APP + 7;
constexpr UINT kScrollProgressMessage = WM_APP + 8;
constexpr UINT kScrollFinishedMessage = WM_APP + 9;
constexpr UINT kRecorderFinishedMessage = WM_APP + 10;
constexpr UINT kOcrFinishedMessage = WM_APP + 11;
constexpr UINT kHistoryChangedMessage = WM_APP + 12;
constexpr UINT kGhostModeChangedMessage = WM_APP + 13;
constexpr UINT kLanguageChangedMessage = WM_APP + 14;
constexpr UINT kThemeChangedMessage = WM_APP + 15;
constexpr UINT kGlassMenuCommandMessage = WM_APP + 16;

enum class CaptureMode : uint8_t {
  Region,
  Scroll,
  Translate,
  Pin,
  Fullscreen,
  Window,
  Ocr,
  Record,
  Freehand,
  Ellipse
};

enum class FinishAction : uint8_t {
  Commit,
  CopyOnly,
  SaveAs,
  Pin,
  Scroll,
  Translate,
  Cancel,
  Ocr,
  Beautify,
  Record
};

enum class CaptureShape : uint8_t { Rectangle, Freehand, Ellipse };
enum class ImageFormat : uint8_t { Png, Jpeg, Bmp, Tiff };
enum class RecordFormat : uint8_t { Gif, Mp4 };

struct CaptureRequest {
  CaptureMode mode{CaptureMode::Region};
  bool temporary{false};
  HWND activationSource{};
  bool editStage{false};
  int delaySeconds{0};
  CaptureShape shape{CaptureShape::Rectangle};
  std::optional<RECT> repeatRect;
};

inline RECT NormalizeRect(POINT a, POINT b) {
  return RECT{std::min(a.x, b.x), std::min(a.y, b.y),
              std::max(a.x, b.x), std::max(a.y, b.y)};
}

inline int RectWidth(const RECT& r) { return r.right - r.left; }
inline int RectHeight(const RECT& r) { return r.bottom - r.top; }
inline bool IsUsefulRect(const RECT& r) { return RectWidth(r) >= 2 && RectHeight(r) >= 2; }

std::wstring Utf8ToWide(std::string_view value);
UINT EffectiveMonitorDpi(HMONITOR monitor);
std::string WideToUtf8(std::wstring_view value);
std::wstring GetLastErrorText(DWORD error = GetLastError());
std::wstring QuoteArg(std::wstring_view value);
std::wstring UrlDecode(std::wstring_view value);
std::optional<std::wstring> QueryValue(std::wstring_view url, std::wstring_view key);
std::wstring NormalizeOcrLanguageTag(std::wstring_view value);

bool IsWindows11OrLater();
bool IsSystemReducedMotionEnabled();
fs::path ExecutableFilePath();
fs::path ExecutableDirectoryPath();
std::string JsonEscape(std::wstring_view value);
std::string JsonEscapeUtf8(std::string_view value);
std::wstring FormatByteSize(uint64_t bytes);
std::wstring SanitizeFilenameSegment(std::wstring_view raw);
std::wstring ActiveWindowProcessName(HWND hwnd = nullptr);
std::wstring ActiveWindowTitle(HWND hwnd = nullptr);

}  // namespace feather
