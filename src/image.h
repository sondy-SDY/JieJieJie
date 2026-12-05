#pragma once
#include "common.h"
#include <limits>

namespace feather {

// Top-down, straight (non-premultiplied) BGRA pixels. Alpha is 255 for opaque captures.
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

struct FilenameContext {
  std::wstring mode;
  std::wstring app;
  std::wstring title;
  int width{};
  int height{};
  ImageFormat format{ImageFormat::Png};
  std::optional<SYSTEMTIME> timestamp;
};

// Capture functions (includeCursor defaults to false for full backward compatibility).
VirtualDesktop CaptureDesktop(bool includeCursor = false);
Image CaptureScreenRect(const RECT& rect, bool includeCursor = false);
Image CaptureRect(const RECT& rect, bool includeCursor = false);

Image CropImage(const VirtualDesktop& desktop, const RECT& screenRect);
Image CropImage(const Image& source, const RECT& localRect);
Image ResizeImageBicubic(const Image& source, int targetWidth, int targetHeight);
HBITMAP CreateBitmap(const Image& image);

// Clipboard read & write
// Image copy never publishes path text: some editors prefer text over pixels.
bool CopyImageToClipboard(HWND owner, const Image& image);
bool CopyTextToClipboard(HWND owner, std::wstring_view text);
std::optional<std::wstring> ReadClipboardText(HWND owner = nullptr);
std::optional<Image> ReadClipboardImage(HWND owner = nullptr);
std::optional<COLORREF> TryParseHexColor(std::wstring_view text);
std::wstring FormatHexColor(COLORREF color);

// Multi-format encoding & file I/O (PNG, JPEG w/ quality, BMP, TIFF)
ImageFormat ParseImageFormat(std::wstring_view name);
std::wstring ImageFormatExtension(ImageFormat format);
std::wstring ImageFormatLabel(ImageFormat format);

bool SaveImage(const Image& image, const fs::path& path,
               ImageFormat format = ImageFormat::Png, int jpegQuality = 92);
bool SaveImageByExtension(const Image& image, const fs::path& path, int jpegQuality = 92);
bool SavePng(const Image& image, const fs::path& path);
Image LoadImageFile(const fs::path& path);

std::vector<uint8_t> EncodeImage(const Image& image, ImageFormat format, int jpegQuality = 92);
std::vector<uint8_t> EncodePng(const Image& image);
std::vector<uint8_t> EncodePngBytes(const Image& image);
std::wstring EncodePngDataUri(const Image& image);

// Filenames & Directories
std::wstring FormatCaptureFilename(std::wstring_view tmpl, const FilenameContext& ctx);
std::wstring TimestampFileName(ImageFormat format = ImageFormat::Png);
fs::path DefaultCaptureDirectory();
fs::path ResolveCaptureDirectory(std::wstring_view configured);
fs::path SaveDefault(const Image& image, const fs::path& directory = {});
fs::path SaveDefault(const Image& image, const fs::path& directory, ImageFormat format,
                     int jpegQuality, std::wstring_view filenameTemplate = {},
                     const FilenameContext* context = nullptr);
fs::path SaveClipboardBridge(const Image& image);
std::wstring WslPathForWindowsPath(const fs::path& path);
std::wstring Base64Encode(const std::vector<uint8_t>& data);

}  // namespace feather
