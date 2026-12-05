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

constexpr wchar_t kAppName[] = L"捷截桀";
constexpr wchar_t kMainWindowClass[] = L"FeatherShot.MessageWindow";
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

enum class CaptureMode : uint8_t { Region, Scroll, Translate, Pin, Fullscreen, Window };
enum class FinishAction : uint8_t { Commit, CopyOnly, SaveAs, Pin, Scroll, Translate, Cancel };

struct CaptureRequest {
  CaptureMode mode{CaptureMode::Region};
  bool temporary{false};
  HWND activationSource{};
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

}  // namespace feather
