#include "translation_overlay.h"
#include <iostream>

namespace {

int DarkPixels(const feather::Image& image, const RECT& rect) {
  int count = 0;
  for (int y = rect.top; y < rect.bottom; ++y) {
    const uint8_t* row = image.row(y);
    for (int x = rect.left; x < rect.right; ++x) {
      const uint8_t* pixel = row + static_cast<size_t>(x) * 4;
      if (pixel[0] < 80 && pixel[1] < 80 && pixel[2] < 80) ++count;
    }
  }
  return count;
}

}  // namespace

int main() {
  Gdiplus::GdiplusStartupInput input;
  ULONG_PTR token{};
  if (Gdiplus::GdiplusStartup(&token, &input, nullptr) != Gdiplus::Ok) return 1;

  feather::Image source;
  source.width = 320;
  source.height = 100;
  source.pixels.assign(static_cast<size_t>(source.width) * source.height * 4, 255);
  const RECT textRect{30, 25, 290, 65};
  for (int x = textRect.left + 3; x < textRect.right - 3; ++x) {
    for (int y = textRect.top + 5; y < textRect.bottom - 5; ++y) {
      uint8_t* pixel = source.row(y) + static_cast<size_t>(x) * 4;
      pixel[0] = pixel[1] = pixel[2] = 18;
    }
  }
  source.row(5)[5 * 4 + 0] = 11;
  source.row(5)[5 * 4 + 1] = 77;
  source.row(5)[5 * 4 + 2] = 153;

  feather::TranslationBlock block;
  block.bounds = textRect;
  block.sourceText = L"A deliberately dense English source line";
  block.translatedText = L"这是一段中文翻译";
  const int before = DarkPixels(source, textRect);
  feather::Image rendered = feather::RenderTranslationOverlay(source, {block});
  const int after = DarkPixels(rendered, textRect);

  bool ok = !rendered.empty() && rendered.pixels != source.pixels;
  ok = ok && after < before / 2;
  ok = ok && rendered.row(5)[5 * 4 + 0] == 11;
  ok = ok && rendered.row(5)[5 * 4 + 1] == 77;
  ok = ok && rendered.row(5)[5 * 4 + 2] == 153;

  feather::Image visionRendered = feather::RenderVisionTranslationOverlay(
      source, L"这是一段直译的屏幕文本");
  ok = ok && !visionRendered.empty() && visionRendered.pixels != source.pixels;
  ok = ok && visionRendered.width == source.width && visionRendered.height == source.height;

  Gdiplus::GdiplusShutdown(token);
  if (!ok) {
    std::cerr << "translation overlay did not erase and redraw only the OCR region: before="
              << before << " after=" << after << '\n';
    return 1;
  }
  return 0;
}
