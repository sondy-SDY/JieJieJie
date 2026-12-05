#pragma once
#include "common.h"

namespace feather {

enum class ThemeStyle : uint8_t {
  RippleGlass,   // Liquid glass + 3-ring ripple release
  StudioMono,    // Neutral viewfinder + L-calipers + rule-of-thirds + shutter flash
  CyberHud,      // 45° chamfered octagon + crosshair guides + scanline shockwave
  FrostedPaper   // Light frosted glass + airy mist veil + ink bloom
};

struct Theme {
  std::wstring id;
  std::wstring name;
  std::wstring shortName;
  std::wstring description;
  std::wstring releaseEffect;

  std::wstring nameEn;
  std::wstring shortNameEn;
  std::wstring descriptionEn;
  std::wstring releaseEffectEn;

  ThemeStyle style{ThemeStyle::RippleGlass};
  bool isLight{false};
  bool chamfered{false};
  float panelRadius{14.0f};
  float buttonRadius{8.0f};

  DWORD windowTint{0xD9161A28};

  Gdiplus::Color bgGradientStart{242, 22, 27, 42};
  Gdiplus::Color bgGradientEnd{246, 11, 14, 24};

  Gdiplus::Color borderColor{95, 255, 255, 255};
  Gdiplus::Color topShineColor{105, 116, 225, 255};
  Gdiplus::Color ambientGlowColor{42, 76, 210, 255};

  Gdiplus::Color accentPrimary{255, 116, 220, 255};
  Gdiplus::Color accentSecondary{255, 76, 232, 192};
  Gdiplus::Color accentGradStart{175, 57, 188, 241};
  Gdiplus::Color accentGradEnd{155, 112, 80, 239};
  Gdiplus::Color accentBorder{140, 210, 248, 255};

  Gdiplus::Color textPrimary{255, 246, 249, 255};
  Gdiplus::Color textSecondary{242, 228, 236, 250};
  Gdiplus::Color textMuted{224, 178, 192, 214};
  Gdiplus::Color textAccent{255, 116, 224, 255};

  // Semantic WCAG AA surface, border, status, and contrast tokens (v1.0)
  Gdiplus::Color surfaceElevated{244, 30, 35, 54};
  Gdiplus::Color surfaceCard{238, 26, 30, 46};
  Gdiplus::Color surfaceHover{58, 116, 220, 255};
  Gdiplus::Color surfaceActive{94, 116, 220, 255};
  Gdiplus::Color surfaceInput{245, 18, 22, 34};
  Gdiplus::Color borderSubtle{58, 255, 255, 255};
  Gdiplus::Color borderStrong{148, 210, 244, 255};
  Gdiplus::Color textOnAccent{255, 11, 18, 24};
  Gdiplus::Color semanticSuccess{255, 52, 211, 153};
  Gdiplus::Color semanticWarning{255, 251, 191, 36};
  Gdiplus::Color semanticDanger{255, 248, 113, 113};
  Gdiplus::Color loupeGridLine{64, 255, 255, 255};

  Gdiplus::Color tempToggleFill{118, 38, 198, 186};
  Gdiplus::Color tempToggleBorder{165, 90, 240, 216};
  Gdiplus::Color statusDotActive{255, 76, 238, 194};
  Gdiplus::Color statusDotNormal{255, 116, 204, 255};

  COLORREF win32Bg{RGB(20, 24, 36)};
  COLORREF win32EditBg{RGB(30, 35, 52)};
  COLORREF win32Text{RGB(234, 240, 250)};
  COLORREF win32EditText{RGB(242, 247, 255)};
  COLORREF win32Accent{RGB(102, 218, 255)};

  Gdiplus::Color overlayShade{142, 4, 7, 14};
  Gdiplus::Color selectionGlow{82, 92, 220, 255};
  Gdiplus::Color selectionBorder{255, 110, 225, 255};
  Gdiplus::Color selectionHandle{255, 244, 250, 255};

  COLORREF pinBorder{RGB(92, 118, 148)};

  std::wstring_view LocalizedName() const;
  std::wstring_view LocalizedShortName() const;
  std::wstring_view LocalizedDescription() const;
  std::wstring_view LocalizedReleaseEffect() const;
};

const Theme& GetTheme(std::wstring_view id);
const std::vector<Theme>& GetAvailableThemes();
const Theme& CurrentTheme();
void SetCurrentTheme(std::wstring_view id);

bool IsWindowsLightTheme();

// Maps canonical IDs, system_auto, and all legacy v0.4/v0.5 IDs to one of the 11 themes.
std::wstring ResolveThemeId(std::wstring_view id);
std::wstring ResolveThemeId(std::wstring_view id, bool followSystem);

// Cycles to the next theme ID in GetAvailableThemes().
std::wstring NextThemeId(std::wstring_view id);

// WCAG 2.1 contrast helpers (automatically alpha-composites translucent fg over opaque bg).
double RelativeLuminance(Gdiplus::Color color);
Gdiplus::Color AlphaCompositeOver(Gdiplus::Color fg, Gdiplus::Color bg);
double ContrastRatio(Gdiplus::Color fg, Gdiplus::Color bg);

// Creates a rounded or 45-degree chamfered theme panel path.
std::unique_ptr<Gdiplus::GraphicsPath> CreateThemePath(
    const Gdiplus::RectF& rect, float radius, bool chamfered);

}  // namespace feather
