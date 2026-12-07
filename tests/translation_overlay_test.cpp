#include "translation_overlay.h"
#include "theme.h"
#include <cmath>
#include <iostream>

using namespace feather;

namespace {

bool Expect(bool condition, const char* scenario) {
  if (condition) return true;
  std::cerr << "FAIL " << scenario << '\n';
  return false;
}

int DarkPixels(const Image& image, const RECT& rect) {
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

int LightPixels(const Image& image, const RECT& rect) {
  int count = 0;
  for (int y = rect.top; y < rect.bottom; ++y) {
    const uint8_t* row = image.row(y);
    for (int x = rect.left; x < rect.right; ++x) {
      const uint8_t* pixel = row + static_cast<size_t>(x) * 4;
      if (pixel[0] > 185 && pixel[1] > 185 && pixel[2] > 185) ++count;
    }
  }
  return count;
}

Image MakeSolidImage(int w, int h, uint8_t b, uint8_t g, uint8_t r) {
  Image img;
  img.width = w;
  img.height = h;
  img.pixels.resize(static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
  for (int y = 0; y < h; ++y) {
    uint8_t* row = img.row(y);
    for (int x = 0; x < w; ++x) {
      row[x * 4 + 0] = b;
      row[x * 4 + 1] = g;
      row[x * 4 + 2] = r;
      row[x * 4 + 3] = 255;
    }
  }
  return img;
}

void FillSolidRect(Image& img, const RECT& r, uint8_t b, uint8_t g, uint8_t rCol) {
  for (int y = std::max<LONG>(0, r.top); y < std::min<LONG>(img.height, r.bottom); ++y) {
    uint8_t* row = img.row(y);
    for (int x = std::max<LONG>(0, r.left); x < std::min<LONG>(img.width, r.right); ++x) {
      row[x * 4 + 0] = b;
      row[x * 4 + 1] = g;
      row[x * 4 + 2] = rCol;
      row[x * 4 + 3] = 255;
    }
  }
}

Gdiplus::Color BgrToGdip(const std::array<uint8_t, 3>& bgr) {
  return Gdiplus::Color(255, bgr[2], bgr[1], bgr[0]);
}

}  // namespace

int main() {
  Gdiplus::GdiplusStartupInput input;
  ULONG_PTR token{};
  if (Gdiplus::GdiplusStartup(&token, &input, nullptr) != Gdiplus::Ok) return 1;

  bool ok = true;

  // 1. Baseline erase + redraw + untouched pixel preservation + vision fallback overlay
  {
    Image source = MakeSolidImage(320, 100, 255, 255, 255);
    const RECT textRect{30, 25, 290, 65};
    FillSolidRect(source, RECT{textRect.left + 3, textRect.top + 5,
                               textRect.right - 3, textRect.bottom - 5}, 18, 18, 18);
    source.row(5)[5 * 4 + 0] = 11;
    source.row(5)[5 * 4 + 1] = 77;
    source.row(5)[5 * 4 + 2] = 153;

    TranslationBlock block;
    block.bounds = textRect;
    block.sourceText = L"A deliberately dense English source line";
    block.translatedText = L"这是一段中文翻译";
    const int before = DarkPixels(source, textRect);
    const Image rendered = RenderTranslationOverlay(source, {block});
    const int after = DarkPixels(rendered, textRect);

    ok &= Expect(!rendered.empty() && rendered.pixels != source.pixels,
                 "baseline overlay modifies image");
    ok &= Expect(after < before / 2 && after > 20,
                 "baseline overlay erases old block and renders crisp glyphs");
    ok &= Expect(rendered.row(5)[5 * 4 + 0] == 11 &&
                 rendered.row(5)[5 * 4 + 1] == 77 &&
                 rendered.row(5)[5 * 4 + 2] == 153,
                 "outside sentinel pixel untouched");

    const Image visionRendered = RenderVisionTranslationOverlay(
        source, L"这是一段直译的屏幕文本");
    ok &= Expect(!visionRendered.empty() && visionRendered.pixels != source.pixels &&
                 visionRendered.width == source.width && visionRendered.height == source.height,
                 "vision overlay renders cleanly");
  }

  // 2. Intelligent Line-to-Paragraph Grouping
  {
    Image canvas = MakeSolidImage(560, 260, 248, 248, 250);
    // Dark pill badge on bottom-left (different background -> must stay separate!)
    FillSolidRect(canvas, RECT{20, 140, 150, 178}, 45, 30, 25);
    // Horizontal divider line between y=195..198
    FillSolidRect(canvas, RECT{20, 196, 320, 198}, 80, 80, 90);

    std::vector<TranslationBlock> blocks = {
      // 3 adjacent paragraph lines in left column (same bg, similar height, small gap)
      {RECT{24, 20, 300, 42}, L"First line of the", L"这是第一段的第一行"},
      {RECT{24, 46, 296, 68}, L"wrapped paragraph that", L"内容并且会自然地"},
      {RECT{24, 72, 260, 94}, L"should merge cleanly.", L"合并为一个完整段落。"},
      // Right column at same vertical band -> must NOT merge with left column!
      {RECT{350, 20, 530, 42}, L"Sidebar item one", L"侧边栏第一项"},
      {RECT{350, 46, 520, 68}, L"Sidebar item two", L"侧边栏第二项"},
      // Dark button badge below left paragraph -> different background, must stay separate!
      {RECT{26, 146, 140, 170}, L"Submit", L"提交"},
      // Two lines separated by a horizontal divider line -> must stay separate!
      {RECT{24, 170, 300, 192}, L"Above divider", L"分割线上方"},
      {RECT{24, 202, 300, 224}, L"Below divider", L"分割线下方"},
    };

    const auto grouped = GroupTranslationBlocks(canvas, blocks);
    ok &= Expect(grouped.size() == 5,
                 "paragraph grouping merges 3 left-col lines + 2 right-col lines and separates badge/divider");

    bool foundLeftPara = false;
    bool foundRightPara = false;
    bool foundButton = false;
    for (const auto& g : grouped) {
      if (g.lineCount == 3 && g.bounds.left == 24 && g.bounds.top == 20 && g.bounds.bottom == 94) {
        foundLeftPara = (g.translatedText == L"这是第一段的第一行内容并且会自然地合并为一个完整段落。");
      }
      if (g.lineCount == 2 && g.bounds.left == 350) {
        foundRightPara = (g.translatedText == L"侧边栏第一项侧边栏第二项");
      }
      if (g.lineCount == 1 && g.translatedText == L"提交") {
        foundButton = true;
      }
    }
    ok &= Expect(foundLeftPara, "left 3-line CJK paragraph merged without spurious spaces");
    ok &= Expect(foundRightPara, "right column merged independently of left column");
    ok &= Expect(foundButton, "colored badge button kept separate");
  }

  // 3. Feathered gradient inpainting (smooth left-to-right gradient, zero flat-box artifact)
  {
    Image grad;
    grad.width = 360;
    grad.height = 120;
    grad.pixels.resize(static_cast<size_t>(grad.width) * static_cast<size_t>(grad.height) * 4);
    for (int y = 0; y < grad.height; ++y) {
      uint8_t* row = grad.row(y);
      for (int x = 0; x < grad.width; ++x) {
        const float u = static_cast<float>(x) / static_cast<float>(grad.width - 1);
        // Smooth gradient from deep navy (R=24,G=48,B=120) to warm plum (R=136,G=44,B=128)
        row[x * 4 + 0] = static_cast<uint8_t>(std::lround(120.0f + u * 8.0f));
        row[x * 4 + 1] = static_cast<uint8_t>(std::lround(48.0f - u * 4.0f));
        row[x * 4 + 2] = static_cast<uint8_t>(std::lround(24.0f + u * 112.0f));
        row[x * 4 + 3] = 255;
      }
    }
    // Paint bright white fake text block inside [40, 35, 320, 80]
    const RECT box{40, 35, 320, 80};
    FillSolidRect(grad, RECT{48, 44, 312, 72}, 250, 250, 250);

    TranslationBlock b{box, L"Long gradient banner headline", L"渐变标题"};
    const Image out = RenderTranslationOverlay(grad, {b});

    // Check left interior background vs right interior background (sampled near top-left & top-right
    // inside erased box where no glyphs sit because short text is near-aligned left/center).
    const uint8_t* leftPx = out.row(36) + static_cast<size_t>(42) * 4;
    const uint8_t* rightPx = out.row(36) + static_cast<size_t>(316) * 4;
    // Original gradient red channel at x=42 is ~37, at x=316 is ~122 (delta ~85!)
    ok &= Expect(rightPx[2] > leftPx[2] + 55,
                 "gradient inpainting reconstructs horizontal color gradient across box");
    ok &= Expect(std::abs(static_cast<int>(rightPx[2]) - static_cast<int>(grad.row(10)[316 * 4 + 2])) <= 12,
                 "right side of inpainted box matches surrounding gradient closely");
    ok &= Expect(LightPixels(out, box) > 20,
                 "light high-contrast foreground text rendered on dark gradient");
  }

  // 4. WCAG >= 4.5:1 foreground contrast selection across light, dark, mid-gray, and tinted surfaces
  {
    struct Case {
      const char* name;
      std::array<uint8_t, 3> bg;
      std::array<uint8_t, 3> lowContrastInk;
    };
    const Case cases[] = {
      {"light background", {252, 250, 248}, {190, 190, 190}},
      {"dark background", {34, 22, 18}, {68, 60, 56}},
      {"tricky mid-gray", {118, 118, 118}, {140, 140, 140}},
      {"saturated blue", {216, 78, 29}, {200, 120, 90}},
      {"warm amber", {42, 190, 245}, {120, 210, 240}},
    };
    for (const auto& c : cases) {
      Image img = MakeSolidImage(120, 50, c.bg[0], c.bg[1], c.bg[2]);
      const RECT r{15, 12, 105, 38};
      FillSolidRect(img, RECT{25, 18, 95, 32}, c.lowContrastInk[0], c.lowContrastInk[1], c.lowContrastInk[2]);
      const auto sampledBg = SampleBlockBackgroundBgr(img, r);
      const auto fg = SelectHighContrastForegroundBgr(img, r, sampledBg);
      const double ratio = ContrastRatio(BgrToGdip(fg), BgrToGdip(sampledBg));
      ok &= Expect(ratio >= 4.5, c.name);
    }
  }

  // 5. Multi-line CJK and English fitting inside tall dark & light paragraph boxes
  {
    Image darkCard = MakeSolidImage(380, 160, 38, 26, 20);
    const RECT paraRect{24, 24, 356, 136};
    std::vector<TranslationBlock> lines = {
      {RECT{24, 24, 350, 54}, L"Line 1", L"This is a multi-line English translation block"},
      {RECT{24, 60, 348, 90}, L"Line 2", L"that wraps cleanly across the dark surface"},
      {RECT{24, 96, 310, 126}, L"Line 3", L"with crisp high-contrast typography."},
    };
    const Image rendered = RenderTranslationOverlay(darkCard, lines);
    ok &= Expect(LightPixels(rendered, paraRect) > 150,
                 "multi-line English paragraph renders crisp high-contrast glyphs on dark card");
  }

  Gdiplus::GdiplusShutdown(token);
  return ok ? 0 : 1;
}
