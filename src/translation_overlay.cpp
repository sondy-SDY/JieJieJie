#include "translation_overlay.h"
#include <array>

namespace feather {
namespace {

struct BlockStyle {
  RECT bounds{};
  std::array<uint8_t, 3> background{};
  std::array<uint8_t, 3> foreground{};
  std::wstring text;
};

RECT ClampToImage(RECT rect, const Image& image) {
  rect.left = std::clamp<LONG>(rect.left, 0, image.width);
  rect.top = std::clamp<LONG>(rect.top, 0, image.height);
  rect.right = std::clamp<LONG>(rect.right, 0, image.width);
  rect.bottom = std::clamp<LONG>(rect.bottom, 0, image.height);
  return rect;
}

double Luminance(const std::array<uint8_t, 3>& color) {
  return 0.114 * color[0] + 0.587 * color[1] + 0.299 * color[2];
}

std::array<uint8_t, 3> DominantBorderColor(const Image& image, RECT bounds) {
  struct Bucket { uint32_t count{}, blue{}, green{}, red{}; };
  std::array<Bucket, 512> buckets{};
  RECT outer = ClampToImage(RECT{bounds.left - 3, bounds.top - 3,
      bounds.right + 3, bounds.bottom + 3}, image);
  for (int y = outer.top; y < outer.bottom; ++y) {
    const uint8_t* row = image.row(y);
    for (int x = outer.left; x < outer.right; ++x) {
      if (x >= bounds.left && x < bounds.right && y >= bounds.top && y < bounds.bottom) continue;
      const uint8_t* pixel = row + static_cast<size_t>(x) * 4;
      const size_t key = static_cast<size_t>(pixel[0] >> 5) * 64 +
                         static_cast<size_t>(pixel[1] >> 5) * 8 + (pixel[2] >> 5);
      auto& bucket = buckets[key];
      ++bucket.count;
      bucket.blue += pixel[0]; bucket.green += pixel[1]; bucket.red += pixel[2];
    }
  }
  const Bucket* best = &buckets[0];
  for (const auto& bucket : buckets) if (bucket.count > best->count) best = &bucket;
  if (!best->count) {
    const int x = std::clamp<LONG>(bounds.left, 0, image.width - 1);
    const int y = std::clamp<LONG>(bounds.top, 0, image.height - 1);
    const uint8_t* pixel = image.row(y) + static_cast<size_t>(x) * 4;
    return {pixel[0], pixel[1], pixel[2]};
  }
  return {static_cast<uint8_t>(best->blue / best->count),
          static_cast<uint8_t>(best->green / best->count),
          static_cast<uint8_t>(best->red / best->count)};
}

std::array<uint8_t, 3> InkColor(const Image& image, RECT bounds,
                                const std::array<uint8_t, 3>& background) {
  uint64_t blue = 0, green = 0, red = 0, count = 0;
  bounds = ClampToImage(bounds, image);
  for (int y = bounds.top; y < bounds.bottom; ++y) {
    const uint8_t* row = image.row(y);
    for (int x = bounds.left; x < bounds.right; ++x) {
      const uint8_t* pixel = row + static_cast<size_t>(x) * 4;
      const int distance = std::abs(static_cast<int>(pixel[0]) - background[0]) +
                           std::abs(static_cast<int>(pixel[1]) - background[1]) +
                           std::abs(static_cast<int>(pixel[2]) - background[2]);
      if (distance > 100) {
        blue += pixel[0]; green += pixel[1]; red += pixel[2]; ++count;
      }
    }
  }
  std::array<uint8_t, 3> foreground = count
      ? std::array<uint8_t, 3>{static_cast<uint8_t>(blue / count),
          static_cast<uint8_t>(green / count), static_cast<uint8_t>(red / count)}
      : (Luminance(background) > 127
          ? std::array<uint8_t, 3>{20, 20, 20}
          : std::array<uint8_t, 3>{245, 245, 245});
  if (std::abs(Luminance(foreground) - Luminance(background)) < 110) {
    foreground = Luminance(background) > 127
        ? std::array<uint8_t, 3>{18, 18, 18}
        : std::array<uint8_t, 3>{246, 246, 246};
  }
  return foreground;
}

void Fill(Image& image, RECT bounds, const std::array<uint8_t, 3>& color) {
  bounds = ClampToImage(bounds, image);
  for (int y = bounds.top; y < bounds.bottom; ++y) {
    uint8_t* row = image.row(y);
    for (int x = bounds.left; x < bounds.right; ++x) {
      uint8_t* pixel = row + static_cast<size_t>(x) * 4;
      pixel[0] = color[0]; pixel[1] = color[1]; pixel[2] = color[2]; pixel[3] = 255;
    }
  }
}

void DrawBlock(Gdiplus::Graphics& graphics, const BlockStyle& style) {
  const float rawWidth = static_cast<float>(RectWidth(style.bounds));
  const float rawHeight = static_cast<float>(RectHeight(style.bounds));
  if (rawWidth < 3 || rawHeight < 3 || style.text.empty()) return;
  const float padX = rawWidth > 24.0f ? 2.0f : 0.0f;
  const float width = rawWidth - padX * 2.0f;
  const float height = rawHeight;
  Gdiplus::StringFormat format;
  const bool wideLine = rawWidth > rawHeight * 3.0f;
  format.SetAlignment(wideLine ? Gdiplus::StringAlignmentNear : Gdiplus::StringAlignmentCenter);
  format.SetLineAlignment(Gdiplus::StringAlignmentCenter);
  format.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
  if (rawHeight < 30.0f) format.SetFormatFlags(Gdiplus::StringFormatFlagsLineLimit);
  const Gdiplus::RectF layout(static_cast<float>(style.bounds.left) + padX,
      static_cast<float>(style.bounds.top), width, height);
  float fontSize = std::clamp(height * 0.76f, 8.0f, 44.0f);
  std::unique_ptr<Gdiplus::Font> font;
  for (; fontSize >= 8.0f; fontSize -= 1.0f) {
    auto candidate = std::make_unique<Gdiplus::Font>(L"Microsoft YaHei UI", fontSize,
        Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::RectF measured;
    graphics.MeasureString(style.text.c_str(), static_cast<INT>(style.text.size()),
        candidate.get(), Gdiplus::RectF(0, 0, width, height * 4), &format, &measured);
    font = std::move(candidate);
    if (measured.Width <= width + 1.0f && measured.Height <= height + 1.0f) break;
  }
  Gdiplus::SolidBrush brush(Gdiplus::Color(255, style.foreground[2],
      style.foreground[1], style.foreground[0]));
  graphics.DrawString(style.text.c_str(), static_cast<INT>(style.text.size()),
      font.get(), layout, &format, &brush);
}

}  // namespace

Image RenderTranslationOverlay(const Image& source,
                               const std::vector<TranslationBlock>& blocks) {
  if (source.empty() || blocks.empty()) return source;
  Image result = source;
  std::vector<BlockStyle> styles;
  styles.reserve(blocks.size());
  for (const auto& block : blocks) {
    RECT bounds = ClampToImage(block.bounds, source);
    if (!IsUsefulRect(bounds) || block.translatedText.empty()) continue;
    BlockStyle style;
    style.bounds = bounds;
    style.background = DominantBorderColor(source, bounds);
    style.foreground = InkColor(source, bounds, style.background);
    style.text = block.translatedText;
    Fill(result, RECT{bounds.left - 2, bounds.top - 2,
                      bounds.right + 2, bounds.bottom + 2}, style.background);
    styles.push_back(std::move(style));
  }
  Gdiplus::Bitmap bitmap(result.width, result.height, result.stride(),
      PixelFormat32bppARGB, result.pixels.data());
  Gdiplus::Graphics graphics(&bitmap);
  graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
  graphics.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);
  for (const auto& style : styles) DrawBlock(graphics, style);
  graphics.Flush(Gdiplus::FlushIntentionSync);
  return result;
}

Image RenderVisionTranslationOverlay(const Image& source,
                                     std::wstring_view translatedText) {
  if (source.empty() || translatedText.empty()) return source;
  Image result = source;
  Gdiplus::Bitmap bitmap(result.width, result.height, result.stride(),
      PixelFormat32bppARGB, result.pixels.data());
  Gdiplus::Graphics graphics(&bitmap);
  graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
  graphics.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);

  Gdiplus::SolidBrush scrim(Gdiplus::Color(218, 16, 20, 30));
  graphics.FillRectangle(&scrim, 0, 0, result.width, result.height);

  const float pad = std::clamp(std::min(result.width, result.height) * 0.06f, 8.0f, 22.0f);
  const float availW = std::max(24.0f, static_cast<float>(result.width) - pad * 2.0f);
  const float availH = std::max(24.0f, static_cast<float>(result.height) - pad * 2.0f);
  Gdiplus::RectF layout(pad, pad, availW, availH);
  Gdiplus::StringFormat format;
  format.SetAlignment(Gdiplus::StringAlignmentNear);
  format.SetLineAlignment(Gdiplus::StringAlignmentNear);
  format.SetTrimming(Gdiplus::StringTrimmingEllipsisWord);

  std::wstring text(translatedText);
  float fontSize = std::clamp(availH * 0.14f, 11.0f, 22.0f);
  std::unique_ptr<Gdiplus::Font> font;
  for (; fontSize >= 10.0f; fontSize -= 1.0f) {
    auto candidate = std::make_unique<Gdiplus::Font>(L"Microsoft YaHei UI", fontSize,
        Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::RectF measured;
    graphics.MeasureString(text.c_str(), static_cast<INT>(text.size()),
        candidate.get(), Gdiplus::RectF(0, 0, availW, availH * 3.0f), &format, &measured);
    font = std::move(candidate);
    if (measured.Height <= availH + 2.0f) break;
  }
  Gdiplus::SolidBrush brush(Gdiplus::Color(255, 240, 246, 255));
  graphics.DrawString(text.c_str(), static_cast<INT>(text.size()), font.get(), layout, &format, &brush);
  graphics.Flush(Gdiplus::FlushIntentionSync);
  return result;
}

}  // namespace feather
