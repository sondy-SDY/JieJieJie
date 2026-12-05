#pragma once
#include "common.h"
#include <limits>

namespace feather {

// Top-down, premultiplied-free BGRA pixels. Alpha is always 255 for captures.
struct Image {
  int width{};
  int height{};
  std::vector<uint8_t> pixels;

  bool empty() const {
    if (width <= 0 || height <= 0 || width > (std::numeric_limits<int>::max)() / 4) return true;
    const size_t rowBytes = static_cast<size_t>(width) * 4;
    return pixels.size() % rowBytes != 0 ||
           static_cast<size_t>(height) != pixels.size() / rowBytes;
  }
  int stride() const { return width * 4; }
  uint8_t* row(int y) { return pixels.data() + static_cast<size_t>(y) * stride(); }
  const uint8_t* row(int y) const { return pixels.data() + static_cast<size_t>(y) * stride(); }
};

struct VirtualDesktop {
  RECT bounds{};
  Image image;
};

VirtualDesktop CaptureDesktop();
Image CaptureScreenRect(const RECT& rect);
Image CropImage(const VirtualDesktop& desktop, const RECT& screenRect);
Image CropImage(const Image& source, const RECT& localRect);
HBITMAP CreateBitmap(const Image& image);
// Image copy never publishes path text: some editors prefer text over pixels.
bool CopyImageToClipboard(HWND owner, const Image& image);
bool CopyTextToClipboard(HWND owner, std::wstring_view text);
bool SavePng(const Image& image, const fs::path& path);
std::vector<uint8_t> EncodePng(const Image& image);
std::wstring TimestampFileName();
fs::path DefaultCaptureDirectory();
fs::path ResolveCaptureDirectory(std::wstring_view configured);
fs::path SaveDefault(const Image& image, const fs::path& directory = {});
fs::path SaveClipboardBridge(const Image& image);
std::wstring WslPathForWindowsPath(const fs::path& path);
std::wstring Base64Encode(const std::vector<uint8_t>& data);

}  // namespace feather
