#include "image.h"
#include <iostream>

using namespace feather;

namespace {
bool Check(bool condition, const char* scenario) {
  if (!condition) std::cerr << "FAIL: " << scenario << '\n';
  return condition;
}

bool Inspect(const Image& image) {
  bool ok = Check(IsClipboardFormatAvailable(CF_DIB) != FALSE, "CF_DIB published");
  ok &= Check(IsClipboardFormatAvailable(CF_DIBV5) != FALSE, "CF_DIBV5 published");
  ok &= Check(!IsClipboardFormatAvailable(CF_UNICODETEXT), "image copy has no text fallback");
  ok &= Check(!IsClipboardFormatAvailable(CF_HDROP), "image copy has no file-drop fallback");
  const UINT pngFormat = RegisterClipboardFormatW(L"PNG");
  ok &= Check(IsClipboardFormatAvailable(pngFormat) != FALSE, "PNG published");
  if (!OpenClipboard(nullptr)) return Check(false, "open clipboard for inspection");
  const HANDLE dib = GetClipboardData(CF_DIB);
  const auto* header = static_cast<const BITMAPINFOHEADER*>(GlobalLock(dib));
  if (header) {
    ok &= Check(header->biWidth == image.width && header->biHeight == image.height,
                "DIB dimensions and bottom-up orientation");
    ok &= Check(header->biBitCount == 24 && header->biCompression == BI_RGB,
                "legacy-compatible 24-bit DIB");
    const size_t stride = (static_cast<size_t>(image.width) * 3 + 3) & ~size_t{3};
    const auto* pixels = reinterpret_cast<const uint8_t*>(header) + header->biSize;
    for (int y = 0; y < image.height; ++y) {
      for (int x = 0; x < image.width; ++x) {
        for (int c = 0; c < 3; ++c) {
          ok &= Check(pixels[(image.height - y - 1) * stride + x * 3 + c] == image.row(y)[x * 4 + c],
                      "DIB pixel colors, row order and odd-width padding");
        }
      }
    }
    GlobalUnlock(dib);
  } else ok &= Check(false, "DIB memory readable");
  const HANDLE v5 = GetClipboardData(CF_DIBV5);
  const auto* v5Header = static_cast<const BITMAPV5HEADER*>(GlobalLock(v5));
  if (v5Header) {
    ok &= Check(v5Header->bV5Height == -image.height && v5Header->bV5AlphaMask == 0xFF000000,
                "DIBV5 top-down alpha mask");
    ok &= Check(std::memcmp(reinterpret_cast<const uint8_t*>(v5Header) + sizeof(BITMAPV5HEADER),
                           image.pixels.data(), image.pixels.size()) == 0, "DIBV5 source pixels");
    GlobalUnlock(v5);
  } else ok &= Check(false, "DIBV5 memory readable");
  const HANDLE png = GetClipboardData(pngFormat);
  const auto* bytes = static_cast<const uint8_t*>(GlobalLock(png));
  if (bytes) {
    const uint8_t signature[] = {137, 80, 78, 71, 13, 10, 26, 10};
    ok &= Check(GlobalSize(png) > 24 && std::memcmp(bytes, signature, sizeof(signature)) == 0,
                "PNG is encoded image data");
    GlobalUnlock(png);
  } else ok &= Check(false, "PNG memory readable");
  CloseClipboard();
  return ok;
}
}  // namespace

int wmain() {
  const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  Gdiplus::GdiplusStartupInput input;
  ULONG_PTR token{};
  if (Gdiplus::GdiplusStartup(&token, &input, nullptr) != Gdiplus::Ok) return 1;
  HWND owner = CreateWindowExW(0, L"STATIC", L"clipboard regression test", WS_POPUP,
                               0, 0, 10, 10, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
  bool ok = Check(owner != nullptr, "clipboard owner exists");
  Image image{3, 2, {
      0,0,255,255, 0,255,0,255, 255,0,0,255,
      17,31,47,255, 83,97,109,255, 131,151,179,255
  }};
  ok &= Check(CopyTextToClipboard(owner, LR"(C:\test\图片.png)"), "explicit path copy");
  const auto readText = ReadClipboardText(owner);
  ok &= Check(readText && *readText == LR"(C:\test\图片.png)", "ReadClipboardText round trip");

  Image malformed{100, 100, {1,2,3,4}};
  ok &= Check(!CopyImageToClipboard(owner, malformed), "reject truncated pixel data");
  Image oversized{1, 1, {0,0,0,255,0,0,0,255}};
  ok &= Check(oversized.empty(), "reject oversized pixel buffer");
  ok &= Check(CreateBitmap(oversized) == nullptr, "invalid buffer cannot overflow a bitmap");
  ok &= Check(CropImage(malformed, RECT{0,0,1,1}).empty(), "invalid source cannot be cropped");
  ok &= Check(IsClipboardFormatAvailable(CF_UNICODETEXT) != FALSE, "invalid image preserves clipboard");
  ok &= Check(!CopyImageToClipboard(nullptr, image), "reject null clipboard owner");

  for (int i = 0; i < 5; ++i) {
    ok &= Check(CopyImageToClipboard(owner, image), "repeat image publication");
    ok &= Inspect(image);
    const auto readImg = ReadClipboardImage(owner);
    ok &= Check(readImg && readImg->width == image.width && readImg->height == image.height &&
                readImg->pixels == image.pixels, "ReadClipboardImage exact pixel round trip");
    ok &= Check(CopyTextToClipboard(owner, L"'/mnt/c/test/图片.png'"), "explicit WSL path copy");
    ok &= Check(!IsClipboardFormatAvailable(CF_DIB), "explicit path replaces image clipboard");
  }
  ok &= Check(CopyImageToClipboard(owner, image), "return to image after path");
  ok &= Inspect(image);
  ok &= Check(WslPathForWindowsPath(LR"(C:\截图\a'b.png)") == LR"('/mnt/c/截图/a'\''b.png')",
              "WSL path shell quoting");

  // Multi-format encoding & file I/O (PNG, JPEG w/ quality, BMP, TIFF)
  const auto pngBytes = EncodePngBytes(image);
  ok &= Check(pngBytes.size() > 24 && pngBytes[0] == 0x89 && pngBytes[1] == 0x50, "EncodePngBytes valid");
  const auto dataUri = EncodePngDataUri(image);
  ok &= Check(dataUri.rfind(L"data:image/png;base64,", 0) == 0 && dataUri.size() > 40,
              "EncodePngDataUri valid");

  // Larger patterned image for JPEG quality comparison & resize test
  Image gradient{64, 48, {}};
  gradient.pixels.resize(static_cast<size_t>(gradient.width) * gradient.height * 4);
  for (int y = 0; y < gradient.height; ++y) {
    uint8_t* row = gradient.row(y);
    for (int x = 0; x < gradient.width; ++x) {
      row[x * 4 + 0] = static_cast<uint8_t>((x * 4) & 0xFF);
      row[x * 4 + 1] = static_cast<uint8_t>((y * 5) & 0xFF);
      row[x * 4 + 2] = static_cast<uint8_t>(((x ^ y) * 7) & 0xFF);
      row[x * 4 + 3] = 255;
    }
  }
  const auto jpgHigh = EncodeImage(gradient, ImageFormat::Jpeg, 96);
  const auto jpgLow = EncodeImage(gradient, ImageFormat::Jpeg, 20);
  ok &= Check(jpgHigh.size() > 2 && jpgHigh[0] == 0xFF && jpgHigh[1] == 0xD8, "JPEG SOI header");
  ok &= Check(jpgLow.size() > 2 && jpgLow.size() < jpgHigh.size(), "JPEG quality controls output size");
  const auto bmpBytes = EncodeImage(gradient, ImageFormat::Bmp);
  ok &= Check(bmpBytes.size() > 54 && bmpBytes[0] == 'B' && bmpBytes[1] == 'M', "BMP header");
  const auto tiffBytes = EncodeImage(gradient, ImageFormat::Tiff);
  ok &= Check(tiffBytes.size() > 16 &&
              ((tiffBytes[0] == 'I' && tiffBytes[1] == 'I') || (tiffBytes[0] == 'M' && tiffBytes[1] == 'M')),
              "TIFF header");

  const fs::path tempDir = fs::temp_directory_path() /
      (L"JJJ-image-test-" + std::to_wstring(GetCurrentProcessId()));
  ok &= Check(SaveImage(gradient, tempDir / L"test.png", ImageFormat::Png), "SaveImage PNG");
  ok &= Check(SaveImage(gradient, tempDir / L"test.jpg", ImageFormat::Jpeg, 90), "SaveImage JPEG");
  ok &= Check(SaveImage(gradient, tempDir / L"test.bmp", ImageFormat::Bmp), "SaveImage BMP");
  ok &= Check(SaveImage(gradient, tempDir / L"test.tif", ImageFormat::Tiff), "SaveImage TIFF");
  const Image reloaded = LoadImageFile(tempDir / L"test.png");
  ok &= Check(!reloaded.empty() && reloaded.width == 64 && reloaded.height == 48 &&
              reloaded.pixels == gradient.pixels, "LoadImageFile exact PNG round trip");
  const Image resized = ResizeImageBicubic(gradient, 32, 24);
  ok &= Check(!resized.empty() && resized.width == 32 && resized.height == 24, "ResizeImageBicubic");
  std::error_code ignored;
  fs::remove_all(tempDir, ignored);

  // Hex color parser
  ok &= Check(TryParseHexColor(L" #F0A ") == RGB(0xFF, 0x00, 0xAA), "parse 3-digit hex");
  ok &= Check(TryParseHexColor(L"#123456") == RGB(0x12, 0x34, 0x56), "parse 6-digit hex");
  ok &= Check(TryParseHexColor(L"#80112233") == RGB(0x11, 0x22, 0x33), "parse 8-digit ARGB hex");
  ok &= Check(TryParseHexColor(L"0xABCDEF") == RGB(0xAB, 0xCD, 0xEF), "parse 0x hex");
  ok &= Check(TryParseHexColor(L"rgb(10, 20, 30)") == RGB(10, 20, 30), "parse rgb()");
  ok &= Check(!TryParseHexColor(L"not-a-color"), "reject invalid color");
  ok &= Check(!TryParseHexColor(L"rgb(300, 0, 0)"), "reject out-of-range rgb()");
  ok &= Check(FormatHexColor(RGB(0x12, 0xAB, 0x05)) == L"#12AB05", "FormatHexColor");

  // Filename template engine & Windows sanitization
  FilenameContext ctx;
  ctx.mode = L"region";
  ctx.app = L"Code:Insider/1*";
  ctx.width = 1920;
  ctx.height = 1080;
  ctx.format = ImageFormat::Jpeg;
  ctx.timestamp = SYSTEMTIME{2026, 12, 6, 5, 14, 30, 45, 123};
  const std::wstring formatted = FormatCaptureFilename(L"JJJ_{yyyy}-{MM}-{dd}_{mode}_{app}_{WxH}", ctx);
  ok &= Check(formatted == L"JJJ_2026-12-05_region_Code_Insider_1_1920x1080.jpg",
              "FormatCaptureFilename placeholders & sanitization");
  ctx.format = ImageFormat::Png;
  const std::wstring reserved = FormatCaptureFilename(L"CON", ctx);
  ok &= Check(reserved == L"_CON.png", "FormatCaptureFilename guards Windows reserved device name");

  DestroyWindow(owner);
  Gdiplus::GdiplusShutdown(token);
  if (SUCCEEDED(com)) CoUninitialize();
  return ok ? 0 : 1;
}
