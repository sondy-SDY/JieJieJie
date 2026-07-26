#pragma once
#include "common.h"

namespace feather {

struct Theme {
  std::wstring id;
  std::wstring name;
  std::wstring description;

  DWORD windowTint{0xD91E1B2A};

  Gdiplus::Color bgGradientStart{242, 24, 27, 42};
  Gdiplus::Color bgGradientEnd{246, 11, 14, 25};

  Gdiplus::Color borderColor{100, 255, 255, 255};
  Gdiplus::Color topShineColor{95, 129, 232, 255};
  Gdiplus::Color ambientGlowColor{38, 68, 214, 255};

  Gdiplus::Color accentPrimary{255, 116, 220, 255};
  Gdiplus::Color accentSecondary{255, 76, 230, 190};
  Gdiplus::Color accentGradStart{175, 57, 188, 241};
  Gdiplus::Color accentGradEnd{150, 112, 80, 239};
  Gdiplus::Color accentBorder{125, 210, 248, 255};

  Gdiplus::Color textPrimary{255, 246, 249, 255};
  Gdiplus::Color textSecondary{235, 239, 244, 252};
  Gdiplus::Color textMuted{170, 185, 196, 216};
  Gdiplus::Color textAccent{255, 116, 220, 255};

  Gdiplus::Color tempToggleFill{115, 43, 214, 196};
  Gdiplus::Color tempToggleBorder{160, 83, 242, 211};
  Gdiplus::Color statusDotActive{255, 76, 238, 194};
  Gdiplus::Color statusDotNormal{255, 119, 193, 255};

  COLORREF win32Bg{RGB(22, 25, 38)};
  COLORREF win32EditBg{RGB(31, 35, 51)};
  COLORREF win32Text{RGB(231, 238, 249)};
  COLORREF win32EditText{RGB(239, 245, 255)};
  COLORREF win32Accent{RGB(116, 220, 255)};

  Gdiplus::Color overlayShade{148, 4, 7, 14};
  Gdiplus::Color selectionGlow{80, 92, 222, 255};
  Gdiplus::Color selectionBorder{255, 116, 225, 255};
  Gdiplus::Color selectionHandle{255, 220, 240, 255};

  COLORREF pinBorder{RGB(92, 110, 140)};
};

const Theme& GetTheme(std::wstring_view id);
const std::vector<Theme>& GetAvailableThemes();
const Theme& CurrentTheme();
void SetCurrentTheme(std::wstring_view id);

// 把历史/别名写法（如 deep_ocean、arctic_frost）解析成真实主题 id。
// 无法识别时返回默认主题 id，绝不返回空串。
std::wstring ResolveThemeId(std::wstring_view id);

// 返回列表中当前主题的下一个主题 id，用于托盘快速轮换。
std::wstring NextThemeId(std::wstring_view id);

}  // namespace feather
