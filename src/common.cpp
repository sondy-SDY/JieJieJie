#include "common.h"

namespace feather {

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

}  // namespace feather
