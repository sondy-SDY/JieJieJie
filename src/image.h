#pragma once
#include "common.h"

namespace feather {

// Top-down, premultiplied-free BGRA pixels. Alpha is always 255 for captures.
struct Image {
  int width{};
  int height{};
  std::vector<uint8_t> pixels;

  bool empty() const { return width <= 0 || height <= 0 || pixels.empty(); }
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
bool CopyImageToClipboard(HWND owner, const Image& image,
                          std::wstring_view terminalText = {});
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
