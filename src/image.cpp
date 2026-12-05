#include "image.h"
#include "config.h"
#include <objidl.h>
#include <cstdio>

namespace feather {
namespace {

const wchar_t* MimeForFormat(ImageFormat format) {
  switch (format) {
    case ImageFormat::Jpeg: return L"image/jpeg";
    case ImageFormat::Bmp:  return L"image/bmp";
    case ImageFormat::Tiff: return L"image/tiff";
    case ImageFormat::Png:
    default:                return L"image/png";
  }
}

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

Image FlattenAlphaOnWhite(const Image& source) {
  Image out = source;
  for (size_t i = 0; i + 3 < out.pixels.size(); i += 4) {
    const unsigned a = out.pixels[i + 3];
    if (a < 255) {
      for (int c = 0; c < 3; ++c) {
        out.pixels[i + c] = static_cast<uint8_t>(
            (out.pixels[i + c] * a + 255u * (255u - a) + 127u) / 255u);
      }
      out.pixels[i + 3] = 255;
    }
  }
  return out;
}

void DrawCursorOntoDc(HDC memoryDc, const RECT& captureRect) {
  CURSORINFO ci{sizeof(ci)};
  if (!GetCursorInfo(&ci)) return;
  if ((ci.flags & CURSOR_SHOWING) == 0 || !ci.hCursor) return;

  ICONINFO ii{};
  LONG hotX = 0;
  LONG hotY = 0;
  if (GetIconInfo(ci.hCursor, &ii)) {
    hotX = static_cast<LONG>(ii.xHotspot);
    hotY = static_cast<LONG>(ii.yHotspot);
    if (ii.hbmMask) DeleteObject(ii.hbmMask);
    if (ii.hbmColor) DeleteObject(ii.hbmColor);
  }
  const int drawX = ci.ptScreenPos.x - hotX - captureRect.left;
  const int drawY = ci.ptScreenPos.y - hotY - captureRect.top;
  const int width = RectWidth(captureRect);
  const int height = RectHeight(captureRect);
  if (drawX < -128 || drawY < -128 || drawX > width + 128 || drawY > height + 128) return;
  DrawIconEx(memoryDc, drawX, drawY, ci.hCursor, 0, 0, 0, nullptr, DI_NORMAL);
}

class GlobalMemory {
 public:
  explicit GlobalMemory(size_t bytes)
      : handle_(GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, bytes)) {}
  ~GlobalMemory() { if (handle_) GlobalFree(handle_); }
  GlobalMemory(const GlobalMemory&) = delete;
  GlobalMemory& operator=(const GlobalMemory&) = delete;
  void* Lock() const { return handle_ ? GlobalLock(handle_) : nullptr; }
  void Unlock() const { GlobalUnlock(handle_); }
  bool Publish(UINT format) {
    if (!format || !handle_ || !SetClipboardData(format, handle_)) return false;
    handle_ = nullptr;  // Windows owns the allocation after publication.
    return true;
  }
 private:
  HGLOBAL handle_{};
};

bool OpenClipboardWithRetry(HWND owner, bool requireValidWindow) {
  if (requireValidWindow && (!owner || !IsWindow(owner))) return false;
  for (int attempt = 0; attempt < 8; ++attempt) {
    if (OpenClipboard(owner)) return true;
    if (attempt != 7) Sleep(15);
  }
  return false;
}

Image BitmapToImage(Gdiplus::Bitmap& bitmap) {
  const int w = static_cast<int>(bitmap.GetWidth());
  const int h = static_cast<int>(bitmap.GetHeight());
  if (w <= 0 || h <= 0) return {};
  Gdiplus::BitmapData data{};
  Gdiplus::Rect rect(0, 0, w, h);
  if (bitmap.LockBits(&rect, Gdiplus::ImageLockModeRead, PixelFormat32bppARGB, &data) != Gdiplus::Ok) {
    return {};
  }
  Image result;
  result.width = w;
  result.height = h;
  result.pixels.resize(static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
  const auto* srcBase = static_cast<const uint8_t*>(data.Scan0);
  for (int y = 0; y < h; ++y) {
    const uint8_t* srcRow = srcBase + static_cast<ptrdiff_t>(y) * data.Stride;
    std::memcpy(result.row(y), srcRow, static_cast<size_t>(w) * 4);
  }
  bitmap.UnlockBits(&data);
  return result;
}

std::optional<Image> DecodeImageBytes(const uint8_t* data, size_t size) {
  if (!data || size == 0) return std::nullopt;
  HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, size);
  if (!mem) return std::nullopt;
  if (void* dst = GlobalLock(mem)) {
    std::memcpy(dst, data, size);
    GlobalUnlock(mem);
  } else {
    GlobalFree(mem);
    return std::nullopt;
  }
  IStream* stream = nullptr;
  if (FAILED(CreateStreamOnHGlobal(mem, TRUE, &stream))) {
    GlobalFree(mem);
    return std::nullopt;
  }
  std::unique_ptr<Gdiplus::Bitmap> bitmap(Gdiplus::Bitmap::FromStream(stream));
  stream->Release();
  if (!bitmap || bitmap->GetLastStatus() != Gdiplus::Ok) return std::nullopt;
  Image img = BitmapToImage(*bitmap);
  return img.empty() ? std::nullopt : std::optional<Image>(std::move(img));
}

void ReplaceAll(std::wstring& text, std::wstring_view token, std::wstring_view value) {
  if (token.empty()) return;
  size_t pos = 0;
  while ((pos = text.find(token, pos)) != std::wstring::npos) {
    text.replace(pos, token.size(), value);
    pos += value.size();
  }
}

int HexDigitValue(wchar_t ch) {
  if (ch >= L'0' && ch <= L'9') return ch - L'0';
  if (ch >= L'a' && ch <= L'f') return ch - L'a' + 10;
  if (ch >= L'A' && ch <= L'F') return ch - L'A' + 10;
  return -1;
}

}  // namespace

VirtualDesktop CaptureDesktop(bool includeCursor) {
  VirtualDesktop result;
  result.bounds = RECT{
      GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN),
      GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN),
      GetSystemMetrics(SM_YVIRTUALSCREEN) + GetSystemMetrics(SM_CYVIRTUALSCREEN)};
  result.image = CaptureScreenRect(result.bounds, includeCursor);
  return result;
}

Image CaptureScreenRect(const RECT& rect, bool includeCursor) {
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
    if (includeCursor) {
      DrawCursorOntoDc(memory, rect);
    }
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

Image CaptureRect(const RECT& rect, bool includeCursor) {
  return CaptureScreenRect(rect, includeCursor);
}

Image CropImage(const VirtualDesktop& desktop, const RECT& screenRect) {
  RECT local{screenRect.left - desktop.bounds.left, screenRect.top - desktop.bounds.top,
             screenRect.right - desktop.bounds.left, screenRect.bottom - desktop.bounds.top};
  return CropImage(desktop.image, local);
}

Image CropImage(const Image& source, const RECT& localRect) {
  if (source.empty()) return {};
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

Image ResizeImageBicubic(const Image& source, int targetWidth, int targetHeight) {
  if (source.empty() || targetWidth <= 0 || targetHeight <= 0) return {};
  if (source.width == targetWidth && source.height == targetHeight) return source;
  Gdiplus::Bitmap srcBmp(source.width, source.height, source.stride(), PixelFormat32bppARGB,
                         const_cast<BYTE*>(source.pixels.data()));
  Gdiplus::Bitmap dstBmp(targetWidth, targetHeight, PixelFormat32bppARGB);
  {
    Gdiplus::Graphics g(&dstBmp);
    g.SetCompositingMode(Gdiplus::CompositingModeSourceCopy);
    g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
    g.DrawImage(&srcBmp, Gdiplus::Rect(0, 0, targetWidth, targetHeight),
                0, 0, source.width, source.height, Gdiplus::UnitPixel);
  }
  return BitmapToImage(dstBmp);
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

bool CopyImageToClipboard(HWND owner, const Image& image) {
  if (image.empty()) return false;
  const size_t dibStride = (static_cast<size_t>(image.width) * 3 + 3) & ~size_t{3};
  const size_t dibBytes = dibStride * static_cast<size_t>(image.height);
  const size_t pixelBytes = static_cast<size_t>(image.stride()) * image.height;
  if (dibBytes > MAXDWORD || pixelBytes > MAXDWORD) return false;
  GlobalMemory dib(sizeof(BITMAPINFOHEADER) + dibBytes);
  auto* raw = static_cast<uint8_t*>(dib.Lock());
  if (!raw) return false;
  auto* header = reinterpret_cast<BITMAPINFOHEADER*>(raw);
  *header = {};
  header->biSize = sizeof(BITMAPINFOHEADER);
  header->biWidth = image.width;
  header->biHeight = image.height;
  header->biPlanes = 1;
  header->biBitCount = 24;
  header->biCompression = BI_RGB;
  header->biSizeImage = static_cast<DWORD>(dibBytes);
  uint8_t* target = raw + sizeof(BITMAPINFOHEADER);
  for (int y = 0; y < image.height; ++y) {
    uint8_t* row = target + static_cast<size_t>(image.height - 1 - y) * dibStride;
    const uint8_t* source = image.row(y);
    for (int x = 0; x < image.width; ++x) {
      const unsigned alpha = source[x * 4 + 3];
      for (int c = 0; c < 3; ++c) {
        row[x * 3 + c] = static_cast<uint8_t>((source[x * 4 + c] * alpha +
                                               255 * (255 - alpha) + 127) / 255);
      }
    }
  }
  dib.Unlock();
  GlobalMemory v5(sizeof(BITMAPV5HEADER) + pixelBytes);
  bool v5Ready = false;
  if (auto* data = static_cast<uint8_t*>(v5.Lock())) {
    auto* v5Header = reinterpret_cast<BITMAPV5HEADER*>(data);
    v5Header->bV5Size = sizeof(BITMAPV5HEADER);
    v5Header->bV5Width = image.width;
    v5Header->bV5Height = -image.height;
    v5Header->bV5Planes = 1;
    v5Header->bV5BitCount = 32;
    v5Header->bV5Compression = BI_BITFIELDS;
    v5Header->bV5SizeImage = static_cast<DWORD>(pixelBytes);
    v5Header->bV5RedMask = 0x00FF0000;
    v5Header->bV5GreenMask = 0x0000FF00;
    v5Header->bV5BlueMask = 0x000000FF;
    v5Header->bV5AlphaMask = 0xFF000000;
    v5Header->bV5CSType = LCS_sRGB;
    v5Header->bV5Intent = LCS_GM_IMAGES;
    std::memcpy(data + sizeof(BITMAPV5HEADER), image.pixels.data(), pixelBytes);
    v5.Unlock();
    v5Ready = true;
  }
  const auto png = EncodePng(image);
  GlobalMemory pngMemory(png.size());
  bool pngReady = false;
  if (!png.empty()) {
    if (void* data = pngMemory.Lock()) {
      std::memcpy(data, png.data(), png.size());
      pngMemory.Unlock();
      pngReady = true;
    }
  }
  if (!OpenClipboardWithRetry(owner, true)) return false;
  if (!EmptyClipboard()) { CloseClipboard(); return false; }
  const bool copied = dib.Publish(CF_DIB);
  if (copied) {
    if (v5Ready) v5.Publish(CF_DIBV5);
    if (pngReady) pngMemory.Publish(RegisterClipboardFormatW(L"PNG"));
  }
  CloseClipboard();
  return copied;
}

bool CopyTextToClipboard(HWND owner, std::wstring_view text) {
  if (text.empty() || text.size() > MAXDWORD / sizeof(wchar_t) - 1) return false;
  GlobalMemory memory((text.size() + 1) * sizeof(wchar_t));
  auto* target = static_cast<wchar_t*>(memory.Lock());
  if (!target) return false;
  std::memcpy(target, text.data(), text.size() * sizeof(wchar_t));
  target[text.size()] = L'\0';
  memory.Unlock();
  if (!OpenClipboardWithRetry(owner, true)) return false;
  const bool copied = EmptyClipboard() && memory.Publish(CF_UNICODETEXT);
  CloseClipboard();
  return copied;
}

std::optional<std::wstring> ReadClipboardText(HWND owner) {
  if (!IsClipboardFormatAvailable(CF_UNICODETEXT)) return std::nullopt;
  if (!OpenClipboardWithRetry(owner, false)) return std::nullopt;
  std::optional<std::wstring> result;
  if (HANDLE data = GetClipboardData(CF_UNICODETEXT)) {
    const size_t maxChars = GlobalSize(data) / sizeof(wchar_t);
    if (const auto* raw = static_cast<const wchar_t*>(GlobalLock(data))) {
      const size_t len = wcsnlen(raw, maxChars);
      result.emplace(raw, len);
      GlobalUnlock(data);
    }
  }
  CloseClipboard();
  return result;
}

std::optional<Image> ReadClipboardImage(HWND owner) {
  const UINT pngFormat = RegisterClipboardFormatW(L"PNG");
  if (!IsClipboardFormatAvailable(pngFormat) &&
      !IsClipboardFormatAvailable(CF_DIBV5) &&
      !IsClipboardFormatAvailable(CF_DIB)) {
    return std::nullopt;
  }
  if (!OpenClipboardWithRetry(owner, false)) return std::nullopt;
  std::optional<Image> result;

  if (IsClipboardFormatAvailable(pngFormat)) {
    if (HANDLE pngHandle = GetClipboardData(pngFormat)) {
      const size_t bytes = GlobalSize(pngHandle);
      if (const auto* raw = static_cast<const uint8_t*>(GlobalLock(pngHandle))) {
        result = DecodeImageBytes(raw, bytes);
        GlobalUnlock(pngHandle);
      }
    }
  }

  if (!result && (IsClipboardFormatAvailable(CF_DIBV5) || IsClipboardFormatAvailable(CF_DIB))) {
    const UINT fmt = IsClipboardFormatAvailable(CF_DIBV5) ? CF_DIBV5 : CF_DIB;
    if (HANDLE dibHandle = GetClipboardData(fmt)) {
      const size_t totalBytes = GlobalSize(dibHandle);
      if (const auto* raw = static_cast<const uint8_t*>(GlobalLock(dibHandle))) {
        if (totalBytes >= sizeof(BITMAPINFOHEADER)) {
          const auto* hdr = reinterpret_cast<const BITMAPINFOHEADER*>(raw);
          const int w = hdr->biWidth;
          const int h = std::abs(hdr->biHeight);
          const bool topDown = hdr->biHeight < 0;
          const int bpp = hdr->biBitCount;
          if (w > 0 && h > 0 && w <= 16384 && h <= 16384 && (bpp == 24 || bpp == 32)) {
            size_t pixelOffset = hdr->biSize;
            if (hdr->biSize == sizeof(BITMAPINFOHEADER) && hdr->biCompression == BI_BITFIELDS) {
              pixelOffset += 12;
            }
            const size_t srcStride = ((static_cast<size_t>(w) * static_cast<size_t>(bpp) + 31) / 32) * 4;
            if (pixelOffset + srcStride * static_cast<size_t>(h) <= totalBytes) {
              Image img;
              img.width = w;
              img.height = h;
              img.pixels.resize(static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
              const uint8_t* srcBase = raw + pixelOffset;
              const bool hasAlphaMask = fmt == CF_DIBV5 &&
                  hdr->biSize >= sizeof(BITMAPV5HEADER) &&
                  reinterpret_cast<const BITMAPV5HEADER*>(hdr)->bV5AlphaMask != 0;
              for (int y = 0; y < h; ++y) {
                const int srcY = topDown ? y : (h - 1 - y);
                const uint8_t* srcRow = srcBase + static_cast<size_t>(srcY) * srcStride;
                uint8_t* dstRow = img.row(y);
                if (bpp == 32) {
                  std::memcpy(dstRow, srcRow, static_cast<size_t>(w) * 4);
                  if (!hasAlphaMask) {
                    for (int x = 0; x < w; ++x) dstRow[x * 4 + 3] = 255;
                  }
                } else {
                  for (int x = 0; x < w; ++x) {
                    dstRow[x * 4 + 0] = srcRow[x * 3 + 0];
                    dstRow[x * 4 + 1] = srcRow[x * 3 + 1];
                    dstRow[x * 4 + 2] = srcRow[x * 3 + 2];
                    dstRow[x * 4 + 3] = 255;
                  }
                }
              }
              result = std::move(img);
            }
          }
        }
        GlobalUnlock(dibHandle);
      }
    }
  }

  CloseClipboard();
  return result;
}

std::optional<COLORREF> TryParseHexColor(std::wstring_view text) {
  while (!text.empty() && std::iswspace(text.front())) text.remove_prefix(1);
  while (!text.empty() && std::iswspace(text.back())) text.remove_suffix(1);
  if (text.empty()) return std::nullopt;

  // Support rgb(r, g, b)
  if (text.size() >= 10 &&
      (text.rfind(L"rgb(", 0) == 0 || text.rfind(L"RGB(", 0) == 0) &&
      text.back() == L')') {
    std::wstring inner(text.substr(4, text.size() - 5));
    int r = -1, g = -1, b = -1;
    wchar_t trailing = 0;
    if (swscanf_s(inner.c_str(), L" %d , %d , %d %lc", &r, &g, &b, &trailing, 1u) == 3 &&
        r >= 0 && r <= 255 && g >= 0 && g <= 255 && b >= 0 && b <= 255) {
      return RGB(r, g, b);
    }
    return std::nullopt;
  }

  if (text.front() == L'#') {
    text.remove_prefix(1);
  } else if (text.size() >= 2 && text[0] == L'0' && (text[1] == L'x' || text[1] == L'X')) {
    text.remove_prefix(2);
  }

  if (text.size() == 3) {
    const int r = HexDigitValue(text[0]);
    const int g = HexDigitValue(text[1]);
    const int b = HexDigitValue(text[2]);
    if (r < 0 || g < 0 || b < 0) return std::nullopt;
    return RGB(r * 17, g * 17, b * 17);
  }
  if (text.size() == 6 || text.size() == 8) {
    const size_t offset = text.size() == 8 ? 2 : 0;  // #AARRGGBB -> skip AA
    int vals[6]{};
    for (size_t i = 0; i < 6; ++i) {
      vals[i] = HexDigitValue(text[offset + i]);
      if (vals[i] < 0) return std::nullopt;
    }
    if (text.size() == 8) {
      if (HexDigitValue(text[0]) < 0 || HexDigitValue(text[1]) < 0) return std::nullopt;
    }
    return RGB((vals[0] << 4) | vals[1], (vals[2] << 4) | vals[3], (vals[4] << 4) | vals[5]);
  }
  return std::nullopt;
}

std::wstring FormatHexColor(COLORREF color) {
  wchar_t buf[16]{};
  swprintf_s(buf, L"#%02X%02X%02X", GetRValue(color), GetGValue(color), GetBValue(color));
  return buf;
}

ImageFormat ParseImageFormat(std::wstring_view name) {
  std::wstring lower(name);
  if (!lower.empty() && lower.front() == L'.') lower.erase(lower.begin());
  std::transform(lower.begin(), lower.end(), lower.begin(),
                 [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
  if (lower == L"jpg" || lower == L"jpeg") return ImageFormat::Jpeg;
  if (lower == L"bmp") return ImageFormat::Bmp;
  if (lower == L"tif" || lower == L"tiff") return ImageFormat::Tiff;
  return ImageFormat::Png;
}

std::wstring ImageFormatExtension(ImageFormat format) {
  switch (format) {
    case ImageFormat::Jpeg: return L".jpg";
    case ImageFormat::Bmp:  return L".bmp";
    case ImageFormat::Tiff: return L".tif";
    case ImageFormat::Png:
    default:                return L".png";
  }
}

std::wstring ImageFormatLabel(ImageFormat format) {
  switch (format) {
    case ImageFormat::Jpeg: return L"JPEG";
    case ImageFormat::Bmp:  return L"BMP";
    case ImageFormat::Tiff: return L"TIFF";
    case ImageFormat::Png:
    default:                return L"PNG";
  }
}

bool SaveImage(const Image& image, const fs::path& path, ImageFormat format, int jpegQuality) {
  if (image.empty() || path.empty()) return false;
  std::error_code error;
  if (path.has_parent_path()) {
    fs::create_directories(path.parent_path(), error);
    if (error) return false;
  }
  const CLSID encoder = FindEncoder(MimeForFormat(format));
  const Image flattened = (format == ImageFormat::Jpeg || format == ImageFormat::Bmp)
      ? FlattenAlphaOnWhite(image) : Image{};
  const Image& src = flattened.empty() ? image : flattened;
  Gdiplus::Bitmap bitmap(src.width, src.height, src.stride(), PixelFormat32bppARGB,
                         const_cast<BYTE*>(src.pixels.data()));
  if (format == ImageFormat::Jpeg) {
    ULONG quality = static_cast<ULONG>(std::clamp(jpegQuality, 1, 100));
    Gdiplus::EncoderParameters params{};
    params.Count = 1;
    params.Parameter[0].Guid = Gdiplus::EncoderQuality;
    params.Parameter[0].Type = Gdiplus::EncoderParameterValueTypeLong;
    params.Parameter[0].NumberOfValues = 1;
    params.Parameter[0].Value = &quality;
    return bitmap.Save(path.c_str(), &encoder, &params) == Gdiplus::Ok;
  }
  return bitmap.Save(path.c_str(), &encoder, nullptr) == Gdiplus::Ok;
}

bool SaveImageByExtension(const Image& image, const fs::path& path, int jpegQuality) {
  return SaveImage(image, path, ParseImageFormat(path.extension().wstring()), jpegQuality);
}

bool SavePng(const Image& image, const fs::path& path) {
  return SaveImage(image, path, ImageFormat::Png);
}

Image LoadImageFile(const fs::path& path) {
  if (path.empty()) return {};
  std::unique_ptr<Gdiplus::Bitmap> bitmap(Gdiplus::Bitmap::FromFile(path.c_str()));
  if (!bitmap || bitmap->GetLastStatus() != Gdiplus::Ok) return {};
  return BitmapToImage(*bitmap);
}

std::vector<uint8_t> EncodeImage(const Image& image, ImageFormat format, int jpegQuality) {
  std::vector<uint8_t> result;
  if (image.empty()) return result;
  IStream* stream = nullptr;
  if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &stream))) return result;
  const CLSID encoder = FindEncoder(MimeForFormat(format));
  const Image flattened = (format == ImageFormat::Jpeg || format == ImageFormat::Bmp)
      ? FlattenAlphaOnWhite(image) : Image{};
  const Image& src = flattened.empty() ? image : flattened;
  Gdiplus::Bitmap bitmap(src.width, src.height, src.stride(), PixelFormat32bppARGB,
                         const_cast<BYTE*>(src.pixels.data()));
  Gdiplus::Status status = Gdiplus::GenericError;
  if (format == ImageFormat::Jpeg) {
    ULONG quality = static_cast<ULONG>(std::clamp(jpegQuality, 1, 100));
    Gdiplus::EncoderParameters params{};
    params.Count = 1;
    params.Parameter[0].Guid = Gdiplus::EncoderQuality;
    params.Parameter[0].Type = Gdiplus::EncoderParameterValueTypeLong;
    params.Parameter[0].NumberOfValues = 1;
    params.Parameter[0].Value = &quality;
    status = bitmap.Save(stream, &encoder, &params);
  } else {
    status = bitmap.Save(stream, &encoder, nullptr);
  }
  if (status == Gdiplus::Ok) {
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

std::vector<uint8_t> EncodePng(const Image& image) {
  return EncodeImage(image, ImageFormat::Png);
}

std::vector<uint8_t> EncodePngBytes(const Image& image) {
  return EncodePng(image);
}

std::wstring EncodePngDataUri(const Image& image) {
  const auto bytes = EncodePng(image);
  if (bytes.empty()) return {};
  return L"data:image/png;base64," + Base64Encode(bytes);
}

std::wstring FormatCaptureFilename(std::wstring_view tmpl, const FilenameContext& ctx) {
  SYSTEMTIME t{};
  if (ctx.timestamp) t = *ctx.timestamp;
  else GetLocalTime(&t);

  auto pad = [](unsigned v, int digits) -> std::wstring {
    wchar_t buf[16]{};
    swprintf_s(buf, L"%0*u", digits, v);
    return buf;
  };

  std::wstring out = tmpl.empty()
      ? std::wstring(L"JJJ_{yyyy}-{MM}-{dd}_{HH}-{mm}-{ss}")
      : std::wstring(tmpl);
  const std::wstring ext = ImageFormatExtension(ctx.format);
  const std::wstring extNoDot = ext.empty() ? L"png" : ext.substr(1);

  ReplaceAll(out, L"{yyyy}", pad(t.wYear, 4));
  ReplaceAll(out, L"{MM}", pad(t.wMonth, 2));
  ReplaceAll(out, L"{dd}", pad(t.wDay, 2));
  ReplaceAll(out, L"{HH}", pad(t.wHour, 2));
  ReplaceAll(out, L"{mm}", pad(t.wMinute, 2));
  ReplaceAll(out, L"{ss}", pad(t.wSecond, 2));
  ReplaceAll(out, L"{ms}", pad(t.wMilliseconds, 3));
  ReplaceAll(out, L"{mode}", ctx.mode.empty() ? L"capture" : SanitizeFilenameSegment(ctx.mode));
  ReplaceAll(out, L"{app}", ctx.app.empty() ? L"desktop" : SanitizeFilenameSegment(ctx.app));
  ReplaceAll(out, L"{title}", ctx.title.empty() ? L"window" : SanitizeFilenameSegment(ctx.title));
  ReplaceAll(out, L"{w}", std::to_wstring(ctx.width));
  ReplaceAll(out, L"{h}", std::to_wstring(ctx.height));
  ReplaceAll(out, L"{WxH}", std::to_wstring(ctx.width) + L"x" + std::to_wstring(ctx.height));
  ReplaceAll(out, L"{ext}", extNoDot);

  // Strip any existing matching extension before sanitizing stem so dots aren't mangled.
  std::wstring stem = out;
  if (stem.size() > ext.size() &&
      _wcsicmp(stem.c_str() + stem.size() - ext.size(), ext.c_str()) == 0) {
    stem.resize(stem.size() - ext.size());
  }
  stem = SanitizeFilenameSegment(stem);
  if (stem.empty()) {
    stem = L"JJJ_" + pad(t.wYear, 4) + L"-" + pad(t.wMonth, 2) + L"-" + pad(t.wDay, 2) +
           L"_" + pad(t.wHour, 2) + L"-" + pad(t.wMinute, 2) + L"-" + pad(t.wSecond, 2);
  }
  return stem + ext;
}

std::wstring TimestampFileName(ImageFormat format) {
  SYSTEMTIME time{};
  GetLocalTime(&time);
  wchar_t value[64]{};
  swprintf_s(value, L"JJJ_%04u-%02u-%02u_%02u-%02u-%02u-%03u",
             time.wYear, time.wMonth, time.wDay, time.wHour, time.wMinute,
             time.wSecond, time.wMilliseconds);
  return std::wstring(value) + ImageFormatExtension(format);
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
  const fs::path path = (directory.empty() ? DefaultCaptureDirectory() : directory) /
                        TimestampFileName(ImageFormat::Png);
  return SavePng(image, path) ? path : fs::path{};
}

fs::path SaveDefault(const Image& image, const fs::path& directory, ImageFormat format,
                     int jpegQuality, std::wstring_view filenameTemplate,
                     const FilenameContext* context) {
  FilenameContext ctx = context ? *context : FilenameContext{};
  ctx.format = format;
  if (ctx.width <= 0) ctx.width = image.width;
  if (ctx.height <= 0) ctx.height = image.height;
  const fs::path baseDir = directory.empty() ? DefaultCaptureDirectory() : directory;
  const std::wstring baseName = filenameTemplate.empty()
      ? TimestampFileName(format)
      : FormatCaptureFilename(filenameTemplate, ctx);
  fs::path candidate = baseDir / baseName;
  std::error_code ec;
  if (fs::exists(candidate, ec)) {
    const std::wstring stem = candidate.stem().wstring();
    const std::wstring ext = candidate.extension().wstring();
    for (int suffix = 2; suffix <= 999; ++suffix) {
      candidate = baseDir / (stem + L"_" + std::to_wstring(suffix) + ext);
      if (!fs::exists(candidate, ec)) break;
    }
  }
  return SaveImage(image, candidate, format, jpegQuality) ? candidate : fs::path{};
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

  const fs::path path = directory / TimestampFileName(ImageFormat::Png);
  return SavePng(image, path) ? path : fs::path{};
}

std::wstring WslPathForWindowsPath(const fs::path& path) {
  std::error_code error;
  std::wstring windows = fs::absolute(path, error).wstring();
  if (error || windows.empty()) return {};
  std::replace(windows.begin(), windows.end(), L'\\', L'/');
  std::wstring linux;
  if (windows.size() >= 3 && std::iswalpha(windows[0]) && windows[1] == L':' &&
      windows[2] == L'/') {
    linux = L"/mnt/";
    linux.push_back(static_cast<wchar_t>(std::towlower(windows[0])));
    linux.append(windows.substr(2));
  } else {
    const size_t prefix = windows.rfind(L"//wsl.localhost/", 0) == 0 ? 16 :
                          windows.rfind(L"//wsl$/", 0) == 0 ? 7 : 0;
    const size_t slash = prefix ? windows.find(L'/', prefix) : std::wstring::npos;
    if (slash == std::wstring::npos) return {};
    linux = windows.substr(slash);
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
