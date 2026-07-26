#include "image.h"
#include "config.h"
#include <objidl.h>

namespace feather {
namespace {

CLSID FindEncoder(const wchar_t* mime) {
  UINT count = 0, bytes = 0;
  if (Gdiplus::GetImageEncodersSize(&count, &bytes) != Gdiplus::Ok || !bytes) return {};
  std::vector<uint8_t> storage(bytes);
  auto* encoders = reinterpret_cast<Gdiplus::ImageCodecInfo*>(storage.data());
  if (Gdiplus::GetImageEncoders(count, bytes, encoders) != Gdiplus::Ok) return {};
  for (UINT i = 0; i < count; ++i) {
    if (_wcsicmp(encoders[i].MimeType, mime) == 0) return encoders[i].Clsid;
  }
  return {};
}

void MakeOpaque(Image& image) {
  for (size_t i = 3; i < image.pixels.size(); i += 4) image.pixels[i] = 255;
}

}  // namespace

VirtualDesktop CaptureDesktop() {
  VirtualDesktop result;
  result.bounds = RECT{
    GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN),
    GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN),
    GetSystemMetrics(SM_YVIRTUALSCREEN) + GetSystemMetrics(SM_CYVIRTUALSCREEN)};
  result.image = CaptureScreenRect(result.bounds);
  return result;
}

Image CaptureScreenRect(const RECT& rect) {
  Image result;
  result.width = RectWidth(rect);
  result.height = RectHeight(rect);
  if (result.width <= 0 || result.height <= 0) return {};
  result.pixels.resize(static_cast<size_t>(result.width) * result.height * 4);

  HDC screen = GetDC(nullptr);
  HDC memory = CreateCompatibleDC(screen);
  BITMAPINFO info{};
  info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  info.bmiHeader.biWidth = result.width;
  info.bmiHeader.biHeight = -result.height;
  info.bmiHeader.biPlanes = 1;
  info.bmiHeader.biBitCount = 32;
  info.bmiHeader.biCompression = BI_RGB;
  void* bits = nullptr;
  HBITMAP bitmap = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
  HGDIOBJ old = bitmap ? SelectObject(memory, bitmap) : nullptr;
  if (bitmap && BitBlt(memory, 0, 0, result.width, result.height, screen,
                      rect.left, rect.top, SRCCOPY | CAPTUREBLT)) {
    std::memcpy(result.pixels.data(), bits, result.pixels.size());
    MakeOpaque(result);
  } else {
    result = {};
  }
  if (old) SelectObject(memory, old);
  if (bitmap) DeleteObject(bitmap);
  DeleteDC(memory);
  ReleaseDC(nullptr, screen);
  return result;
}

Image CropImage(const VirtualDesktop& desktop, const RECT& screenRect) {
  RECT local{screenRect.left - desktop.bounds.left, screenRect.top - desktop.bounds.top,
             screenRect.right - desktop.bounds.left, screenRect.bottom - desktop.bounds.top};
  return CropImage(desktop.image, local);
}

Image CropImage(const Image& source, const RECT& localRect) {
  RECT rect{std::clamp(localRect.left, 0L, static_cast<LONG>(source.width)),
            std::clamp(localRect.top, 0L, static_cast<LONG>(source.height)),
            std::clamp(localRect.right, 0L, static_cast<LONG>(source.width)),
            std::clamp(localRect.bottom, 0L, static_cast<LONG>(source.height))};
  if (!IsUsefulRect(rect)) return {};
  Image result{RectWidth(rect), RectHeight(rect), {}};
  result.pixels.resize(static_cast<size_t>(result.width) * result.height * 4);
  for (int y = 0; y < result.height; ++y) {
    std::memcpy(result.row(y), source.row(rect.top + y) + rect.left * 4, result.stride());
  }
  return result;
}

HBITMAP CreateBitmap(const Image& image) {
  if (image.empty()) return nullptr;
  BITMAPINFO info{};
  info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  info.bmiHeader.biWidth = image.width;
  info.bmiHeader.biHeight = -image.height;
  info.bmiHeader.biPlanes = 1;
  info.bmiHeader.biBitCount = 32;
  info.bmiHeader.biCompression = BI_RGB;
  void* bits = nullptr;
  HBITMAP result = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
  if (result && bits) std::memcpy(bits, image.pixels.data(), image.pixels.size());
  return result;
}

bool CopyImageToClipboard(HWND owner, const Image& image,
                          std::wstring_view terminalText) {
  if (image.empty() || !OpenClipboard(owner)) return false;
  EmptyClipboard();
  const size_t bytes = sizeof(BITMAPINFOHEADER) + image.pixels.size();
  HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
  if (!memory) { CloseClipboard(); return false; }
  auto* raw = static_cast<uint8_t*>(GlobalLock(memory));
  auto* header = reinterpret_cast<BITMAPINFOHEADER*>(raw);
  *header = {};
  header->biSize = sizeof(BITMAPINFOHEADER);
  header->biWidth = image.width;
  header->biHeight = image.height;
  header->biPlanes = 1;
  header->biBitCount = 32;
  header->biCompression = BI_RGB;
  header->biSizeImage = static_cast<DWORD>(image.pixels.size());
  uint8_t* target = raw + sizeof(BITMAPINFOHEADER);
  for (int y = 0; y < image.height; ++y) {
    std::memcpy(target + static_cast<size_t>(image.height - 1 - y) * image.stride(),
                image.row(y), image.stride());
  }
  GlobalUnlock(memory);
  const bool imageCopied = SetClipboardData(CF_DIB, memory) != nullptr;
  if (!imageCopied) {
    GlobalFree(memory);
    CloseClipboard();
    return false;
  }
  bool textCopied = terminalText.empty();
  if (!terminalText.empty()) {
    const size_t textBytes = (terminalText.size() + 1) * sizeof(wchar_t);
    HGLOBAL textMemory = GlobalAlloc(GMEM_MOVEABLE, textBytes);
    if (textMemory) {
      auto* textTarget = static_cast<wchar_t*>(GlobalLock(textMemory));
      if (textTarget) {
        std::memcpy(textTarget, terminalText.data(), terminalText.size() * sizeof(wchar_t));
        textTarget[terminalText.size()] = L'\0';
        GlobalUnlock(textMemory);
        textCopied = SetClipboardData(CF_UNICODETEXT, textMemory) != nullptr;
      }
      if (!textCopied) GlobalFree(textMemory);
    }
  }
  CloseClipboard();
  return imageCopied && textCopied;
}

bool SavePng(const Image& image, const fs::path& path) {
  if (image.empty()) return false;
  std::error_code error;
  fs::create_directories(path.parent_path(), error);
  if (error) return false;
  const CLSID encoder = FindEncoder(L"image/png");
  Gdiplus::Bitmap bitmap(image.width, image.height, image.stride(), PixelFormat32bppARGB,
                         const_cast<BYTE*>(image.pixels.data()));
  return bitmap.Save(path.c_str(), &encoder, nullptr) == Gdiplus::Ok;
}

std::vector<uint8_t> EncodePng(const Image& image) {
  std::vector<uint8_t> result;
  if (image.empty()) return result;
  IStream* stream = nullptr;
  if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &stream))) return result;
  const CLSID encoder = FindEncoder(L"image/png");
  Gdiplus::Bitmap bitmap(image.width, image.height, image.stride(), PixelFormat32bppARGB,
                         const_cast<BYTE*>(image.pixels.data()));
  if (bitmap.Save(stream, &encoder, nullptr) == Gdiplus::Ok) {
    STATSTG stat{};
    if (SUCCEEDED(stream->Stat(&stat, STATFLAG_NONAME))) {
      result.resize(static_cast<size_t>(stat.cbSize.QuadPart));
      LARGE_INTEGER start{};
      stream->Seek(start, STREAM_SEEK_SET, nullptr);
      ULONG read = 0;
      stream->Read(result.data(), static_cast<ULONG>(result.size()), &read);
      result.resize(read);
    }
  }
  stream->Release();
  return result;
}

std::wstring TimestampFileName() {
  SYSTEMTIME time{};
  GetLocalTime(&time);
  wchar_t value[64]{};
  swprintf_s(value, L"捷截桀_%04u-%02u-%02u_%02u-%02u-%02u-%03u.png",
             time.wYear, time.wMonth, time.wDay, time.wHour, time.wMinute,
             time.wSecond, time.wMilliseconds);
  return value;
}

fs::path DefaultCaptureDirectory() {
  PWSTR raw = nullptr;
  fs::path result;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Pictures, KF_FLAG_CREATE, nullptr, &raw))) {
    result = fs::path(raw) / kAppName;
    CoTaskMemFree(raw);
  } else {
    result = Config::DataDirectory() / L"Captures";
  }
  std::error_code ignored;
  fs::create_directories(result, ignored);
  return result;
}

fs::path ResolveCaptureDirectory(std::wstring_view configured) {
  if (configured.empty()) return DefaultCaptureDirectory();
  fs::path result(configured);
  std::error_code error;
  fs::create_directories(result, error);
  return error ? DefaultCaptureDirectory() : result;
}

fs::path SaveDefault(const Image& image, const fs::path& directory) {
  fs::path path = (directory.empty() ? DefaultCaptureDirectory() : directory) / TimestampFileName();
  return SavePng(image, path) ? path : fs::path{};
}

fs::path SaveClipboardBridge(const Image& image) {
  const fs::path directory = Config::DataDirectory() / L"ClipboardBridge";
  std::error_code error;
  fs::create_directories(directory, error);
  if (error) return {};

  std::vector<std::pair<fs::file_time_type, fs::path>> recent;
  const auto cutoff = fs::file_time_type::clock::now() - std::chrono::hours(24);
  for (fs::directory_iterator item(directory, error), end; !error && item != end;
       item.increment(error)) {
    if (!item->is_regular_file(error) || item->path().extension() != L".png") continue;
    const auto modified = item->last_write_time(error);
    if (error) break;
    if (modified < cutoff) fs::remove(item->path(), error);
    else recent.emplace_back(modified, item->path());
    if (error) break;
  }
  error.clear();
  std::sort(recent.begin(), recent.end(), [](const auto& a, const auto& b) {
    return a.first > b.first;
  });
  for (size_t i = 24; i < recent.size(); ++i) fs::remove(recent[i].second, error);

  const fs::path path = directory / TimestampFileName();
  return SavePng(image, path) ? path : fs::path{};
}

std::wstring WslPathForWindowsPath(const fs::path& path) {
  std::wstring windows = fs::absolute(path).wstring();
  std::replace(windows.begin(), windows.end(), L'\\', L'/');
  std::wstring linux;
  if (windows.size() >= 3 && std::iswalpha(windows[0]) && windows[1] == L':' &&
      windows[2] == L'/') {
    linux = L"/mnt/";
    linux.push_back(static_cast<wchar_t>(std::towlower(windows[0])));
    linux.append(windows.substr(2));
  } else {
    linux = windows;
  }
  std::wstring quoted = L"'";
  for (wchar_t value : linux) {
    if (value == L'\'') quoted.append(L"'\\''");
    else quoted.push_back(value);
  }
  quoted.push_back(L'\'');
  return quoted;
}

std::wstring Base64Encode(const std::vector<uint8_t>& data) {
  static constexpr wchar_t table[] =
      L"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::wstring result;
  result.reserve(((data.size() + 2) / 3) * 4);
  for (size_t i = 0; i < data.size(); i += 3) {
    uint32_t value = static_cast<uint32_t>(data[i]) << 16;
    if (i + 1 < data.size()) value |= static_cast<uint32_t>(data[i + 1]) << 8;
    if (i + 2 < data.size()) value |= data[i + 2];
    result.push_back(table[(value >> 18) & 63]);
    result.push_back(table[(value >> 12) & 63]);
    result.push_back(i + 1 < data.size() ? table[(value >> 6) & 63] : L'=');
    result.push_back(i + 2 < data.size() ? table[value & 63] : L'=');
  }
  return result;
}

}  // namespace feather
