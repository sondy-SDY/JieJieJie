#include "beautifier.h"
#include <cmath>
#include <iostream>
#include <set>

using namespace feather;

namespace {

bool Check(bool cond, const char* msg) {
  if (!cond) {
    std::cerr << "FAIL [beautifier]: " << msg << '\n';
    return false;
  }
  return true;
}

Image MakeSampleShot(int w, int h, uint8_t borderR, uint8_t borderG, uint8_t borderB) {
  Image img{w, h, {}};
  img.pixels.resize(static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
  for (int y = 0; y < h; ++y) {
    uint8_t* row = img.row(y);
    for (int x = 0; x < w; ++x) {
      const bool onBorder = (x < 6 || y < 6 || x >= w - 6 || y >= h - 6);
      row[x * 4 + 0] = onBorder ? borderB : static_cast<uint8_t>((x * 2) % 255);
      row[x * 4 + 1] = onBorder ? borderG : static_cast<uint8_t>((y * 3) % 255);
      row[x * 4 + 2] = onBorder ? borderR : 180;
      row[x * 4 + 3] = 255;
    }
  }
  return img;
}

bool TestPresetsAndAllBackdrops() {
  bool ok = true;
  const auto& presets = GetBeautifyBackgrounds();
  ok &= Check(presets.size() == 12, "Exactly 12 curated beautifier presets");

  std::set<std::wstring> ids;
  std::set<uint8_t> kinds;
  for (const auto& p : presets) {
    ok &= Check(!p.id.empty() && !p.nameEn.empty() && !p.nameZh.empty(),
                "Preset metadata (id, nameEn, nameZh) complete");
    ok &= Check(ids.insert(p.id).second, "Preset IDs unique");
    kinds.insert(static_cast<uint8_t>(p.kind));
  }
  ok &= Check(kinds.size() == 4, "Presets span Mesh, Gradient, Solid, and Transparent");
  ok &= Check(FindBeautifyBackground(L"aurora_mesh") != nullptr, "Find aurora_mesh");
  ok &= Check(FindBeautifyBackground(L"AURORA_MESH") != nullptr, "Case-insensitive preset lookup");
  ok &= Check(FindBeautifyBackground(L"nonexistent_bg") == nullptr, "Unknown preset returns nullptr");

  const Image src = MakeSampleShot(140, 90, 28, 32, 46);
  for (const auto& p : presets) {
    BeautifySettings s;
    s.backgroundId = p.id;
    s.padding = 32;
    s.cornerRadius = 14;
    s.shadowIntensity = 60;
    s.chrome = BeautifyChromeStyle::MacOs;
    s.customSolidColor = Gdiplus::Color(255, 16, 120, 88);

    const SIZE expected = ComputeBeautifiedSize(src.width, src.height, s);
    const Image rendered = RenderBeautified(src, s);
    ok &= Check(!rendered.empty(), "Rendered image non-empty");
    ok &= Check(rendered.width == expected.cx && rendered.height == expected.cy,
                "Rendered size matches ComputeBeautifiedSize");

    const uint8_t* cornerPx = rendered.row(0) + 0;
    const uint8_t* brPx = rendered.row(rendered.height - 1) + static_cast<size_t>(rendered.width - 1) * 4;
    if (p.kind == BeautifyBackdropKind::Transparent) {
      ok &= Check(cornerPx[3] == 0 && brPx[3] == 0, "Transparent backdrop outer corners have alpha == 0");
      const uint8_t* centerPx = rendered.row(rendered.height / 2) + (rendered.width / 2) * 4;
      ok &= Check(centerPx[3] == 255, "Transparent backdrop card interior is opaque");
    } else {
      ok &= Check(cornerPx[3] == 255 && brPx[3] == 255, "Opaque backdrop outer corners have alpha == 255");
    }
    if (p.id == L"custom_solid") {
      ok &= Check(cornerPx[2] == 16 && cornerPx[1] == 120 && cornerPx[0] == 88,
                  "custom_solid uses settings.customSolidColor");
    }
  }
  return ok;
}

bool TestAspectRatios() {
  bool ok = true;
  struct RatioCase {
    BeautifyAspectRatio ratio;
    double expected;
  };
  const RatioCase cases[] = {
      {BeautifyAspectRatio::Ratio16x9, 16.0 / 9.0},
      {BeautifyAspectRatio::Ratio4x3, 4.0 / 3.0},
      {BeautifyAspectRatio::Ratio1x1, 1.0},
      {BeautifyAspectRatio::Ratio3x2, 3.0 / 2.0},
      {BeautifyAspectRatio::Ratio9x16, 9.0 / 16.0},
  };

  for (const auto& c : cases) {
    BeautifySettings s;
    s.padding = 40;
    s.chrome = BeautifyChromeStyle::None;
    s.aspectRatio = c.ratio;
    const SIZE sz = ComputeBeautifiedSize(200, 120, s);
    ok &= Check(sz.cx >= 280 && sz.cy >= 200, "Aspect expansion never clips padded card");
    const double actual = static_cast<double>(sz.cx) / static_cast<double>(sz.cy);
    ok &= Check(std::abs(actual - c.expected) < 0.02, "Aspect ratio geometry matches target");
  }
  return ok;
}

bool TestAutoInsetColorSampling() {
  bool ok = true;
  Image shot = MakeSampleShot(120, 80, 34, 42, 68);
  // Inject a small 10px bright outlier on top edge to verify dominant-edge robustness
  for (int x = 0; x < 10; ++x) {
    uint8_t* p = shot.row(0) + static_cast<size_t>(x) * 4;
    p[0] = 255;
    p[1] = 255;
    p[2] = 255;
  }
  const Gdiplus::Color sampled = SampleAutoInsetColor(shot);
  ok &= Check(std::abs(int(sampled.GetR()) - 34) <= 2 &&
                  std::abs(int(sampled.GetG()) - 42) <= 2 &&
                  std::abs(int(sampled.GetB()) - 68) <= 2,
              "SampleAutoInsetColor nails dominant edge color despite outlier");

  // Verify autoInset draws matching inset padding around source
  BeautifySettings s;
  s.backgroundId = L"paper_white";
  s.padding = 20;
  s.cornerRadius = 0;
  s.autoInset = 12;
  s.shadowIntensity = 0;
  s.chrome = BeautifyChromeStyle::None;
  const Image out = RenderBeautified(shot, s);
  const uint8_t* insetPx = out.row(24) + 24 * 4;
  ok &= Check(std::abs(int(insetPx[2]) - 34) <= 3 &&
                  std::abs(int(insetPx[1]) - 42) <= 3 &&
                  std::abs(int(insetPx[0]) - 68) <= 3,
              "Auto-inset frame uses sampled border color");
  return ok;
}

bool TestChromeRoundedCornersShadowAndWatermark() {
  bool ok = true;
  const Image src = MakeSampleShot(220, 120, 26, 30, 42);

  // macOS chrome traffic light pixels
  {
    BeautifySettings s;
    s.backgroundId = L"obsidian_solid";
    s.padding = 20;
    s.cornerRadius = 12;
    s.shadowIntensity = 0;
    s.chrome = BeautifyChromeStyle::MacOs;
    s.windowTitle = L"JJJ Studio";
    const Image out = RenderBeautified(src, s);
    // Card starts at (20, 20), red traffic light centered at (20 + 20, 20 + 18) = (40, 38)
    const uint8_t* redDot = out.row(38) + 40 * 4;
    const uint8_t* yelDot = out.row(38) + 60 * 4;
    const uint8_t* grnDot = out.row(38) + 80 * 4;
    ok &= Check(redDot[2] > 230 && redDot[1] < 120, "macOS red traffic light rendered");
    ok &= Check(yelDot[2] > 230 && yelDot[1] > 160 && yelDot[0] < 80, "macOS yellow traffic light rendered");
    ok &= Check(grnDot[1] > 175 && grnDot[2] < 80, "macOS green traffic light rendered");
  }

  // Win11 & Glass chrome size + visual rendering
  {
    BeautifySettings winS;
    winS.chrome = BeautifyChromeStyle::Win11;
    winS.windowTitle = L"Win11 Title";
    const Image winImg = RenderBeautified(src, winS);

    BeautifySettings glassS;
    glassS.chrome = BeautifyChromeStyle::Glass;
    glassS.windowTitle = L"Glass Frame";
    const Image glassImg = RenderBeautified(src, glassS);

    BeautifySettings noneS;
    noneS.chrome = BeautifyChromeStyle::None;
    const Image noneImg = RenderBeautified(src, noneS);

    ok &= Check(winImg.height > noneImg.height, "Win11 chrome adds titlebar height");
    ok &= Check(glassImg.width > noneImg.width && glassImg.height > noneImg.height,
                "Glass chrome adds bezel + header dimensions");
  }

  // Rounded corners + soft multi-layer drop shadow on transparent canvas
  {
    BeautifySettings s;
    s.backgroundId = L"transparent";
    s.padding = 48;
    s.cornerRadius = 24;
    s.shadowIntensity = 80;
    s.chrome = BeautifyChromeStyle::None;
    const Image withShadow = RenderBeautified(src, s);

    s.shadowIntensity = 0;
    const Image noShadow = RenderBeautified(src, s);

    // Card corner at (48, 48): rounded corner clips the exact outer corner pixel to alpha == 0
    ok &= Check(noShadow.row(48)[48 * 4 + 3] == 0, "Rounded corner clips outer card corner");
    // Soft shadow below card bottom (cardY + cardH = 48 + 120 = 168): smooth translucent shadow gradient
    const uint8_t alphaNear = withShadow.row(172)[(withShadow.width / 2) * 4 + 3];
    const uint8_t alphaMid = withShadow.row(184)[(withShadow.width / 2) * 4 + 3];
    const uint8_t alphaFar = withShadow.row(withShadow.height - 1)[0 * 4 + 3];
    ok &= Check(alphaNear > 20 && alphaNear < 230, "Soft shadow below card has translucent alpha");
    ok &= Check(alphaNear > alphaMid && alphaMid > alphaFar,
                "Multi-layer soft drop shadow smoothly attenuates outward");
    ok &= Check(noShadow.row(172)[(noShadow.width / 2) * 4 + 3] == 0,
                "Zero shadow intensity emits no shadow pixels");
  }

  // Watermark visibility across corners
  {
    BeautifySettings baseS;
    baseS.backgroundId = L"obsidian_solid";
    baseS.padding = 44;
    baseS.chrome = BeautifyChromeStyle::None;
    baseS.watermarkEnabled = false;
    const Image noWm = RenderBeautified(src, baseS);

    baseS.watermarkEnabled = true;
    baseS.watermarkText = L"JJJ Studio";
    baseS.watermarkOpacity = 80;
    baseS.watermarkCorner = WatermarkCorner::BottomRight;
    const Image withWm = RenderBeautified(src, baseS);

    size_t wmDiff = 0;
    for (int y = withWm.height - 44; y < withWm.height; ++y) {
      for (int x = withWm.width - 140; x < withWm.width; ++x) {
        const size_t off = static_cast<size_t>(x) * 4;
        if (withWm.row(y)[off + 2] != noWm.row(y)[off + 2]) ++wmDiff;
      }
    }
    ok &= Check(wmDiff > 25, "Watermark renders visibly in BottomRight corner");
  }

  return ok;
}

bool TestParseFormatRoundTrips() {
  bool ok = true;
  for (BeautifyChromeStyle c : {BeautifyChromeStyle::None, BeautifyChromeStyle::MacOs,
                                BeautifyChromeStyle::Win11, BeautifyChromeStyle::Glass}) {
    const std::wstring formatted = FormatBeautifyChrome(c);
    ok &= Check(ParseBeautifyChrome(formatted) == c, "Chrome parse/format round-trip");
  }
  ok &= Check(ParseBeautifyChrome(L"MACOS") == BeautifyChromeStyle::MacOs, "Case-insensitive chrome parse");
  ok &= Check(ParseBeautifyChrome(L"Win11") == BeautifyChromeStyle::Win11, "Win11 chrome parse");

  for (BeautifyAspectRatio r : {BeautifyAspectRatio::Auto, BeautifyAspectRatio::Ratio16x9,
                                BeautifyAspectRatio::Ratio4x3, BeautifyAspectRatio::Ratio1x1,
                                BeautifyAspectRatio::Ratio3x2, BeautifyAspectRatio::Ratio9x16}) {
    const std::wstring formatted = FormatBeautifyAspectRatio(r);
    ok &= Check(ParseBeautifyAspectRatio(formatted) == r, "AspectRatio parse/format round-trip");
  }
  ok &= Check(ParseBeautifyAspectRatio(L"16x9") == BeautifyAspectRatio::Ratio16x9, "16x9 alias parse");
  ok &= Check(ParseBeautifyAspectRatio(L"unknown") == BeautifyAspectRatio::Auto, "Unknown aspect fallback");

  return ok;
}

}  // namespace

int main() {
  Gdiplus::GdiplusStartupInput input;
  ULONG_PTR token{};
  if (Gdiplus::GdiplusStartup(&token, &input, nullptr) != Gdiplus::Ok) {
    std::cerr << "FAIL [beautifier]: GdiplusStartup failed\n";
    return 1;
  }

  bool ok = true;
  ok &= TestPresetsAndAllBackdrops();
  ok &= TestAspectRatios();
  ok &= TestAutoInsetColorSampling();
  ok &= TestChromeRoundedCornersShadowAndWatermark();
  ok &= TestParseFormatRoundTrips();

  Gdiplus::GdiplusShutdown(token);
  if (!ok) return 1;
  std::cout << "beautifier tests passed\n";
  return 0;
}
