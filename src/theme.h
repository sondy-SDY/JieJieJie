#pragma once
#include "common.h"

namespace feather {

enum class ThemeStyle : uint8_t {
  RippleGlass,   // 流光涟漪：液态玻璃 + 松手向四周涟漪扩散
  StudioMono,    // 胶片取景：中性零色偏 + 直角L卡尺 + 三分构图线 + 快门闪拍
  CyberHud,      // 赛博光栅：45°切角几何 + 全屏准星参考线 + 脉冲冲击波
  FrostedPaper   // 晨光素纸：明亮磨砂纸面 + 轻柔雾遮罩 + 墨韵光晕扩散
};

struct Theme {
  std::wstring id;
  std::wstring name;
  std::wstring shortName;
  std::wstring description;
  std::wstring releaseEffect;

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

  Gdiplus::Color accentPrimary{255, 102, 218, 255};
  Gdiplus::Color accentSecondary{255, 76, 232, 192};
  Gdiplus::Color accentGradStart{175, 56, 184, 242};
  Gdiplus::Color accentGradEnd{155, 96, 102, 241};
  Gdiplus::Color accentBorder{135, 196, 244, 255};

  Gdiplus::Color textPrimary{255, 246, 249, 255};
  Gdiplus::Color textSecondary{235, 226, 234, 248};
  Gdiplus::Color textMuted{175, 168, 182, 206};
  Gdiplus::Color textAccent{255, 116, 224, 255};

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
};

const Theme& GetTheme(std::wstring_view id);
const std::vector<Theme>& GetAvailableThemes();
const Theme& CurrentTheme();
void SetCurrentTheme(std::wstring_view id);

// 把历史主题 id（如 graphite_mono、aurora_purple、pure_light 等）映射为当前精选主题 id。
std::wstring ResolveThemeId(std::wstring_view id);

// 返回列表中当前主题的下一个主题 id，用于托盘快速轮换。
std::wstring NextThemeId(std::wstring_view id);

// 按主题几何风格生成圆角或 45° 切角路径。
std::unique_ptr<Gdiplus::GraphicsPath> CreateThemePath(
    const Gdiplus::RectF& rect, float radius, bool chamfered);

}  // namespace feather
