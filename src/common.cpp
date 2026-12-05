#include "common.h"
#include <cstdio>

namespace feather {
namespace {

struct RtlOsVersionInfoW {
  ULONG dwOSVersionInfoSize;
  ULONG dwMajorVersion;
  ULONG dwMinorVersion;
  ULONG dwBuildNumber;
  ULONG dwPlatformId;
  WCHAR szCSDVersion[128];
};

bool IsReservedWindowsName(std::wstring_view name) {
  if (name.empty() || name.size() > 4) return false;
  std::wstring upper;
  upper.reserve(name.size());
  for (wchar_t ch : name) {
    upper.push_back(static_cast<wchar_t>(std::towupper(ch)));
  }
  if (upper == L"CON" || upper == L"PRN" || upper == L"AUX" || upper == L"NUL") return true;
  if (upper.size() == 4 &&
      ((upper.rfind(L"COM", 0) == 0) || (upper.rfind(L"LPT", 0) == 0)) &&
      upper[3] >= L'1' && upper[3] <= L'9') {
    return true;
  }
  return false;
}

}  // namespace

UINT EffectiveMonitorDpi(HMONITOR monitor) {
  using GetMonitorDpiFn = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
  static HMODULE shcore = LoadLibraryW(L"shcore.dll");
  static auto getDpi = shcore ? reinterpret_cast<GetMonitorDpiFn>(
      GetProcAddress(shcore, "GetDpiForMonitor")) : nullptr;
  UINT x = 96, y = 96;
  if (getDpi && SUCCEEDED(getDpi(monitor, 0, &x, &y)) && x) return x;
  return GetDpiForSystem();
}

std::wstring Utf8ToWide(std::string_view value) {
  if (value.empty()) return {};
  const int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
      value.data(), static_cast<int>(value.size()), nullptr, 0);
  if (size <= 0) return {};
  std::wstring result(size, L'\0');
  MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
      static_cast<int>(value.size()), result.data(), size);
  return result;
}

std::string WideToUtf8(std::wstring_view value) {
  if (value.empty()) return {};
  const int size = WideCharToMultiByte(CP_UTF8, 0, value.data(),
      static_cast<int>(value.size()), nullptr, 0, nullptr, nullptr);
  std::string result(size, '\0');
  WideCharToMultiByte(CP_UTF8, 0, value.data(), static_cast<int>(value.size()),
      result.data(), size, nullptr, nullptr);
  return result;
}

std::wstring GetLastErrorText(DWORD error) {
  wchar_t* raw = nullptr;
  const DWORD size = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER |
      FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, error,
      MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT), reinterpret_cast<wchar_t*>(&raw), 0, nullptr);
  std::wstring result = size && raw ? std::wstring(raw, size) : L"Unknown error";
  if (raw) LocalFree(raw);
  while (!result.empty() && (result.back() == L'\r' || result.back() == L'\n')) result.pop_back();
  return result;
}

std::wstring QuoteArg(std::wstring_view value) {
  std::wstring result = L"\"";
  size_t slashes = 0;
  for (wchar_t ch : value) {
    if (ch == L'\\') {
      ++slashes;
    } else if (ch == L'\"') {
      result.append(slashes * 2 + 1, L'\\');
      result.push_back(L'\"');
      slashes = 0;
    } else {
      result.append(slashes, L'\\');
      slashes = 0;
      result.push_back(ch);
    }
  }
  result.append(slashes * 2, L'\\');
  result.push_back(L'\"');
  return result;
}

std::wstring UrlDecode(std::wstring_view value) {
  std::string utf8;
  for (size_t i = 0; i < value.size(); ++i) {
    if (value[i] == L'%' && i + 2 < value.size()) {
      const auto hex = [](wchar_t c) -> int {
        if (c >= L'0' && c <= L'9') return c - L'0';
        if (c >= L'a' && c <= L'f') return c - L'a' + 10;
        if (c >= L'A' && c <= L'F') return c - L'A' + 10;
        return -1;
      };
      const int hi = hex(value[i + 1]), lo = hex(value[i + 2]);
      if (hi >= 0 && lo >= 0) {
        utf8.push_back(static_cast<char>((hi << 4) | lo));
        i += 2;
        continue;
      }
    }
    if (value[i] == L'+') utf8.push_back(' ');
    else if (value[i] <= 0x7f) utf8.push_back(static_cast<char>(value[i]));
    else utf8 += WideToUtf8(std::wstring_view(&value[i], 1));
  }
  return Utf8ToWide(utf8);
}

std::optional<std::wstring> QueryValue(std::wstring_view url, std::wstring_view key) {
  const size_t q = url.find(L'?');
  if (q == std::wstring_view::npos) return std::nullopt;
  size_t at = q + 1;
  while (at < url.size()) {
    const size_t end = url.find(L'&', at);
    const auto pair = url.substr(at, end == std::wstring_view::npos ? url.size() - at : end - at);
    const size_t eq = pair.find(L'=');
    if (UrlDecode(pair.substr(0, eq)) == key) {
      return eq == std::wstring_view::npos ? L"" : UrlDecode(pair.substr(eq + 1));
    }
    if (end == std::wstring_view::npos) break;
    at = end + 1;
  }
  return std::nullopt;
}

std::wstring NormalizeOcrLanguageTag(std::wstring_view value) {
  const size_t first = value.find_first_not_of(L" \t\r\n");
  if (first == std::wstring_view::npos) return {};
  const size_t last = value.find_last_not_of(L" \t\r\n");
  std::wstring text(value.substr(first, last - first + 1));

  std::wstring lower = text;
  for (wchar_t& ch : lower) ch = static_cast<wchar_t>(std::towlower(ch));
  std::replace(lower.begin(), lower.end(), L'_', L'-');

  if (lower == L"auto" || lower == L"自动" || lower == L"默认" || lower == L"default") return {};
  if (lower == L"zh" || lower == L"zh-cn" || lower == L"zh-hans" ||
      text == L"中文" || text == L"简体中文") return L"zh-Hans";
  if (lower == L"zh-tw" || lower == L"zh-hk" || lower == L"zh-hant" ||
      text == L"繁体中文") return L"zh-Hant";
  if (lower == L"en" || lower == L"en-us" || text == L"英文" || text == L"英语") return L"en-US";
  if (lower == L"ja" || lower == L"ja-jp" || text == L"日文" || text == L"日语") return L"ja";
  if (lower == L"ko" || lower == L"ko-kr" || text == L"韩文" || text == L"韩语") return L"ko";

  std::replace(text.begin(), text.end(), L'_', L'-');
  if (text.size() < 2 || text.size() > 35) return {};
  size_t subtagLen = 0;
  size_t primaryLen = 0;
  bool inPrimary = true;
  for (size_t i = 0; i < text.size(); ++i) {
    const wchar_t ch = text[i];
    if (ch == L'-') {
      if (subtagLen == 0) return {};
      if (inPrimary) {
        primaryLen = subtagLen;
        inPrimary = false;
      }
      subtagLen = 0;
      continue;
    }
    const bool alpha = (ch >= L'A' && ch <= L'Z') || (ch >= L'a' && ch <= L'z');
    const bool digit = ch >= L'0' && ch <= L'9';
    if (!alpha && !digit) return {};
    if (inPrimary && !alpha) return {};
    ++subtagLen;
    if (subtagLen > 8) return {};
  }
  if (subtagLen == 0) return {};
  if (inPrimary) primaryLen = subtagLen;
  if (primaryLen < 2 || primaryLen > 3) return {};
  return text;
}

bool IsWindows11OrLater() {
  static const bool isWin11 = [] {
    using RtlGetVersionFn = LONG(WINAPI*)(RtlOsVersionInfoW*);
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    auto rtlGetVersion = ntdll ? reinterpret_cast<RtlGetVersionFn>(
        GetProcAddress(ntdll, "RtlGetVersion")) : nullptr;
    if (!rtlGetVersion) return false;
    RtlOsVersionInfoW info{};
    info.dwOSVersionInfoSize = sizeof(info);
    if (rtlGetVersion(&info) != 0) return false;
    return info.dwMajorVersion > 10 ||
           (info.dwMajorVersion == 10 && info.dwBuildNumber >= 22000);
  }();
  return isWin11;
}

bool IsSystemReducedMotionEnabled() {
  BOOL animationsEnabled = TRUE;
  if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animationsEnabled, 0)) {
    return animationsEnabled == FALSE;
  }
  return false;
}

fs::path ExecutableFilePath() {
  std::vector<wchar_t> buffer(32768);
  const DWORD size = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
  return fs::path(std::wstring(buffer.data(), size));
}

fs::path ExecutableDirectoryPath() {
  return ExecutableFilePath().parent_path();
}

std::string JsonEscapeUtf8(std::string_view utf8) {
  std::string result;
  result.reserve(utf8.size() + 16);
  for (unsigned char ch : utf8) {
    switch (ch) {
      case '\"': result += "\\\""; break;
      case '\\': result += "\\\\"; break;
      case '\b': result += "\\b"; break;
      case '\f': result += "\\f"; break;
      case '\n': result += "\\n"; break;
      case '\r': result += "\\r"; break;
      case '\t': result += "\\t"; break;
      default:
        if (ch < 0x20) {
          char escaped[8]{};
          sprintf_s(escaped, "\\u%04x", ch);
          result += escaped;
        } else {
          result.push_back(static_cast<char>(ch));
        }
    }
  }
  return result;
}

std::string JsonEscape(std::wstring_view value) {
  return JsonEscapeUtf8(WideToUtf8(value));
}

std::wstring FormatByteSize(uint64_t bytes) {
  wchar_t buffer[64]{};
  if (bytes < 1024) {
    swprintf_s(buffer, L"%llu B", static_cast<unsigned long long>(bytes));
  } else if (bytes < 1024ull * 1024ull) {
    swprintf_s(buffer, L"%.1f KB", static_cast<double>(bytes) / 1024.0);
  } else if (bytes < 1024ull * 1024ull * 1024ull) {
    swprintf_s(buffer, L"%.2f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
  } else {
    swprintf_s(buffer, L"%.2f GB", static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0));
  }
  return buffer;
}

std::wstring SanitizeFilenameSegment(std::wstring_view raw) {
  std::wstring out;
  out.reserve(raw.size());
  for (wchar_t ch : raw) {
    if (ch < 0x20 || ch == L'\\' || ch == L'/' || ch == L':' || ch == L'*' ||
        ch == L'?' || ch == L'\"' || ch == L'<' || ch == L'>' || ch == L'|') {
      if (!out.empty() && out.back() != L'_') out.push_back(L'_');
    } else {
      out.push_back(ch);
    }
  }
  while (!out.empty() && (out.front() == L' ' || out.front() == L'.')) out.erase(out.begin());
  while (!out.empty() && (out.back() == L' ' || out.back() == L'.' || out.back() == L'_')) {
    out.pop_back();
  }
  if (out.size() > 80) out.resize(80);
  while (!out.empty() && (out.back() == L' ' || out.back() == L'.')) out.pop_back();
  if (IsReservedWindowsName(out)) out = L"_" + out;
  return out;
}

std::wstring ActiveWindowProcessName(HWND hwnd) {
  HWND target = hwnd ? hwnd : GetForegroundWindow();
  if (!target) return {};
  DWORD pid = 0;
  GetWindowThreadProcessId(target, &pid);
  if (!pid) return {};
  HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
  if (!process) return {};
  wchar_t path[MAX_PATH * 4]{};
  DWORD size = _countof(path);
  std::wstring result;
  if (QueryFullProcessImageNameW(process, 0, path, &size) && size > 0) {
    result = SanitizeFilenameSegment(fs::path(std::wstring(path, size)).stem().wstring());
  }
  CloseHandle(process);
  return result;
}

std::wstring ActiveWindowTitle(HWND hwnd) {
  HWND target = hwnd ? hwnd : GetForegroundWindow();
  if (!target) return {};
  const int len = GetWindowTextLengthW(target);
  if (len <= 0) return {};
  std::wstring title(static_cast<size_t>(len) + 1, L'\0');
  const int copied = GetWindowTextW(target, title.data(), len + 1);
  title.resize(copied > 0 ? static_cast<size_t>(copied) : 0);
  return title;
}

}  // namespace feather
