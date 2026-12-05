#pragma once
#include "image.h"

namespace feather {

enum class BeautifyChromeStyle : uint8_t {
  None,
  MacOs,
  Win11,
  Glass
};

enum class BeautifyBackdropKind : uint8_t {
  Gradient,
  Mesh,
  Solid,
  Transparent
};

enum class BeautifyAspectRatio : uint8_t {
  Auto,
  Ratio16x9,
  Ratio4x3,
  Ratio1x1,
  Ratio3x2,
  Ratio9x16
};

enum class WatermarkCorner : uint8_t {
  TopLeft,
  TopRight,
  BottomLeft,
  BottomRight
};

struct BeautifyPreset {
  std::wstring id;
  std::wstring nameEn;
  std::wstring nameZh;
  BeautifyBackdropKind kind{BeautifyBackdropKind::Gradient};
  Gdiplus::Color colorA{255, 56, 189, 248};
  Gdiplus::Color colorB{255, 129, 140, 248};
  Gdiplus::Color colorC{255, 236, 72, 153};
  float angleDegrees{135.0f};
};

struct BeautifySettings {
  std::wstring backgroundId{L"aurora_mesh"};
  Gdiplus::Color customSolidColor{255, 24, 28, 44};
  int padding{48};            // 0..160 logical px
  int cornerRadius{14};       // 0..32 logical px
  int autoInset{0};           // 0..24 logical px inner frame matching image edge color
  bool useAutoInsetColor{true};
  Gdiplus::Color customInsetColor{255, 255, 255, 255};
  int shadowIntensity{65};    // 0..100
  BeautifyChromeStyle chrome{BeautifyChromeStyle::MacOs};
  std::wstring windowTitle;
  BeautifyAspectRatio aspectRatio{BeautifyAspectRatio::Auto};
  bool watermarkEnabled{false};
  std::wstring watermarkText{L"JJJ"};
  int watermarkOpacity{35};   // 5..100
  WatermarkCorner watermarkCorner{WatermarkCorner::BottomRight};
};

// 12 curated wallpapers (mesh, gradients, solid, transparent)
const std::vector<BeautifyPreset>& GetBeautifyBackgrounds();
const BeautifyPreset* FindBeautifyBackground(std::wstring_view id);

// Samples dominant edge border color for CleanShot-style auto-inset padding.
Gdiplus::Color SampleAutoInsetColor(const Image& source);

SIZE ComputeBeautifiedSize(int srcWidth, int srcHeight, const BeautifySettings& settings);
Image RenderBeautified(const Image& source, const BeautifySettings& settings);

BeautifyChromeStyle ParseBeautifyChrome(std::wstring_view value);
std::wstring FormatBeautifyChrome(BeautifyChromeStyle style);
BeautifyAspectRatio ParseBeautifyAspectRatio(std::wstring_view value);
std::wstring FormatBeautifyAspectRatio(BeautifyAspectRatio ratio);

}  // namespace feather
