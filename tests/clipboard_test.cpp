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
    ok &= Check(CopyTextToClipboard(owner, L"'/mnt/c/test/图片.png'"), "explicit WSL path copy");
    ok &= Check(!IsClipboardFormatAvailable(CF_DIB), "explicit path replaces image clipboard");
  }
  ok &= Check(CopyImageToClipboard(owner, image), "return to image after path");
  ok &= Inspect(image);
  ok &= Check(WslPathForWindowsPath(LR"(C:\截图\a'b.png)") == LR"('/mnt/c/截图/a'\''b.png')",
              "WSL path shell quoting");
  DestroyWindow(owner);
  Gdiplus::GdiplusShutdown(token);
  if (SUCCEEDED(com)) CoUninitialize();
  return ok ? 0 : 1;
}
