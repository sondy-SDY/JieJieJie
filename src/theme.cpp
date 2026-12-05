#include "theme.h"
#include "i18n.h"
#include <algorithm>
#include <cmath>
#include <mutex>

namespace feather {
namespace {

std::wstring g_currentThemeId = L"aurora_purple";
std::mutex g_themeMutex;

Gdiplus::Color BlendColor(Gdiplus::Color a, Gdiplus::Color b, float t, BYTE alpha) {
  auto mix = [t](BYTE x, BYTE y) -> BYTE {
    return static_cast<BYTE>(std::clamp(
        static_cast<int>(std::round(x + (static_cast<float>(y) - x) * t)), 0, 255));
  };
  return Gdiplus::Color(alpha, mix(a.GetR(), b.GetR()),
                        mix(a.GetG(), b.GetG()), mix(a.GetB(), b.GetB()));
}

void FinalizeSemanticTokens(Theme& t) {
  const Gdiplus::Color white(255, 255, 255, 255);
  const Gdiplus::Color darkInk(255, 11, 18, 24);
  if (t.isLight) {
    t.surfaceElevated = BlendColor(t.bgGradientStart, white, 0.72f, 248);
    t.surfaceCard = BlendColor(t.bgGradientStart, white, 0.50f, 244);
    t.surfaceHover = Gdiplus::Color(36, t.accentPrimary.GetR(),
                                    t.accentPrimary.GetG(), t.accentPrimary.GetB());
    t.surfaceActive = Gdiplus::Color(62, t.accentPrimary.GetR(),
                                     t.accentPrimary.GetG(), t.accentPrimary.GetB());
    t.surfaceInput = Gdiplus::Color(255, 255, 255, 255);
    t.borderSubtle = Gdiplus::Color(92, 148, 163, 184);
    t.borderStrong = Gdiplus::Color(195, t.accentPrimary.GetR(),
                                    t.accentPrimary.GetG(), t.accentPrimary.GetB());
    t.semanticSuccess = Gdiplus::Color(255, 5, 150, 105);
    t.semanticWarning = Gdiplus::Color(255, 217, 119, 6);
    t.semanticDanger = Gdiplus::Color(255, 220, 38, 38);
    t.loupeGridLine = Gdiplus::Color(70, 15, 23, 42);
  } else {
    t.surfaceElevated = BlendColor(t.bgGradientStart, white, 0.06f, 246);
    t.surfaceCard = BlendColor(t.bgGradientStart, white, 0.03f, 240);
    t.surfaceHover = Gdiplus::Color(52, t.accentPrimary.GetR(),
                                    t.accentPrimary.GetG(), t.accentPrimary.GetB());
    t.surfaceActive = Gdiplus::Color(86, t.accentPrimary.GetR(),
                                     t.accentPrimary.GetG(), t.accentPrimary.GetB());
    t.surfaceInput = BlendColor(t.bgGradientEnd, t.bgGradientStart, 0.40f, 248);
    t.borderSubtle = Gdiplus::Color(54, t.borderColor.GetR(),
                                    t.borderColor.GetG(), t.borderColor.GetB());
    t.borderStrong = Gdiplus::Color(168, t.accentBorder.GetR(),
                                    t.accentBorder.GetG(), t.accentBorder.GetB());
    t.semanticSuccess = Gdiplus::Color(255, 52, 211, 153);
    t.semanticWarning = Gdiplus::Color(255, 251, 191, 36);
    t.semanticDanger = Gdiplus::Color(255, 248, 113, 113);
    t.loupeGridLine = Gdiplus::Color(68, 255, 255, 255);
  }

  // Pick optimal WCAG textOnAccent automatically (>= 7:1 across all 11 themes).
  const double cWhite = ContrastRatio(white, t.accentPrimary);
  const double cDark = ContrastRatio(darkInk, t.accentPrimary);
  t.textOnAccent = (cWhite >= cDark) ? white : darkInk;
}

const std::vector<Theme>& InitThemes() {
  static const std::vector<Theme> themes = [] {
    std::vector<Theme> list;
    list.reserve(11);

    // 1. Aurora Purple (Default - RippleGlass)
    {
      Theme t;
      t.id = L"aurora_purple";
      t.name = L"极光紫 (Aurora Purple)";
      t.shortName = L"极光紫";
      t.description = L"深邃液态玻璃 · 霓虹紫与极光青渐变，松手多重水波涟漪扩散";
      t.releaseEffect = L"松手水波涟漪扩散";
      t.nameEn = L"Aurora Purple";
      t.shortNameEn = L"Aurora";
      t.descriptionEn = L"Deep liquid glass with aurora cyan-violet sheen & triple ripple release";
      t.releaseEffectEn = L"Triple ripple diffusion";
      t.style = ThemeStyle::RippleGlass;
      t.isLight = false;
      t.chamfered = false;
      t.panelRadius = 14.0f;
      t.buttonRadius = 8.0f;
      t.windowTint = 0xD91E1B2A;
      t.bgGradientStart = Gdiplus::Color(242, 24, 27, 42);
      t.bgGradientEnd = Gdiplus::Color(246, 11, 14, 25);
      t.borderColor = Gdiplus::Color(100, 255, 255, 255);
      t.topShineColor = Gdiplus::Color(108, 129, 232, 255);
      t.ambientGlowColor = Gdiplus::Color(45, 68, 214, 255);
      t.accentPrimary = Gdiplus::Color(255, 116, 220, 255);
      t.accentSecondary = Gdiplus::Color(255, 76, 230, 190);
      t.accentGradStart = Gdiplus::Color(175, 57, 188, 241);
      t.accentGradEnd = Gdiplus::Color(152, 112, 80, 239);
      t.accentBorder = Gdiplus::Color(135, 210, 248, 255);
      t.textPrimary = Gdiplus::Color(255, 246, 249, 255);
      t.textSecondary = Gdiplus::Color(242, 228, 236, 250);
      t.textMuted = Gdiplus::Color(224, 178, 190, 214);
      t.textAccent = Gdiplus::Color(255, 116, 220, 255);
      t.tempToggleFill = Gdiplus::Color(115, 43, 214, 196);
      t.tempToggleBorder = Gdiplus::Color(160, 83, 242, 211);
      t.statusDotActive = Gdiplus::Color(255, 76, 238, 194);
      t.statusDotNormal = Gdiplus::Color(255, 119, 193, 255);
      t.win32Bg = RGB(22, 25, 38);
      t.win32EditBg = RGB(31, 35, 51);
      t.win32Text = RGB(234, 240, 250);
      t.win32EditText = RGB(242, 247, 255);
      t.win32Accent = RGB(116, 220, 255);
      t.overlayShade = Gdiplus::Color(146, 4, 7, 14);
      t.selectionGlow = Gdiplus::Color(84, 92, 222, 255);
      t.selectionBorder = Gdiplus::Color(255, 116, 225, 255);
      t.selectionHandle = Gdiplus::Color(255, 255, 255, 255);
      t.pinBorder = RGB(92, 128, 162);
      FinalizeSemanticTokens(t);
      list.push_back(std::move(t));
    }

    // 2. Nordic Frost (RippleGlass)
    {
      Theme t;
      t.id = L"nordic_frost";
      t.name = L"极光冰霜 (Nordic Frost)";
      t.shortName = L"极光冰霜";
      t.description = L"冷调青翠与极光冰蓝 · 清新高雅液态冰霜玻璃，松手水波涟漪";
      t.releaseEffect = L"松手水波涟漪扩散";
      t.nameEn = L"Nordic Frost";
      t.shortNameEn = L"Frost";
      t.descriptionEn = L"Glacial mint & arctic teal liquid glass with ripple release";
      t.releaseEffectEn = L"Triple ripple diffusion";
      t.style = ThemeStyle::RippleGlass;
      t.isLight = false;
      t.chamfered = false;
      t.panelRadius = 14.0f;
      t.buttonRadius = 8.0f;
      t.windowTint = 0xD90E1E24;
      t.bgGradientStart = Gdiplus::Color(242, 14, 30, 36);
      t.bgGradientEnd = Gdiplus::Color(246, 6, 15, 20);
      t.borderColor = Gdiplus::Color(92, 120, 240, 230);
      t.topShineColor = Gdiplus::Color(104, 60, 230, 215);
      t.ambientGlowColor = Gdiplus::Color(45, 20, 180, 170);
      t.accentPrimary = Gdiplus::Color(255, 67, 233, 216);
      t.accentSecondary = Gdiplus::Color(255, 56, 249, 215);
      t.accentGradStart = Gdiplus::Color(175, 40, 180, 170);
      t.accentGradEnd = Gdiplus::Color(150, 20, 130, 140);
      t.accentBorder = Gdiplus::Color(135, 100, 245, 230);
      t.textPrimary = Gdiplus::Color(255, 240, 253, 250);
      t.textSecondary = Gdiplus::Color(240, 212, 242, 238);
      t.textMuted = Gdiplus::Color(222, 154, 204, 200);
      t.textAccent = Gdiplus::Color(255, 67, 233, 216);
      t.tempToggleFill = Gdiplus::Color(115, 25, 150, 140);
      t.tempToggleBorder = Gdiplus::Color(155, 50, 210, 195);
      t.statusDotActive = Gdiplus::Color(255, 56, 249, 215);
      t.statusDotNormal = Gdiplus::Color(255, 80, 220, 200);
      t.win32Bg = RGB(14, 28, 34);
      t.win32EditBg = RGB(22, 42, 50);
      t.win32Text = RGB(228, 249, 246);
      t.win32EditText = RGB(240, 255, 252);
      t.win32Accent = RGB(67, 233, 216);
      t.overlayShade = Gdiplus::Color(150, 3, 10, 16);
      t.selectionGlow = Gdiplus::Color(90, 40, 200, 180);
      t.selectionBorder = Gdiplus::Color(255, 67, 233, 216);
      t.selectionHandle = Gdiplus::Color(255, 220, 255, 250);
      t.pinBorder = RGB(40, 180, 170);
      FinalizeSemanticTokens(t);
      list.push_back(std::move(t));
    }

    // 3. Sunset Amber (RippleGlass)
    {
      Theme t;
      t.id = L"sunset_amber";
      t.name = L"落日流光 (Sunset Amber)";
      t.shortName = L"落日流光";
      t.description = L"深沉可可与温暖落日橘金 · 晚霞液态玻璃，松手暖光涟漪";
      t.releaseEffect = L"松手水波涟漪扩散";
      t.nameEn = L"Sunset Amber";
      t.shortNameEn = L"Amber";
      t.descriptionEn = L"Warm espresso glass with golden sunset coral highlights & ripple release";
      t.releaseEffectEn = L"Triple ripple diffusion";
      t.style = ThemeStyle::RippleGlass;
      t.isLight = false;
      t.chamfered = false;
      t.panelRadius = 14.0f;
      t.buttonRadius = 8.0f;
      t.windowTint = 0xD9241918;
      t.bgGradientStart = Gdiplus::Color(242, 36, 25, 24);
      t.bgGradientEnd = Gdiplus::Color(246, 20, 12, 11);
      t.borderColor = Gdiplus::Color(98, 255, 200, 160);
      t.topShineColor = Gdiplus::Color(112, 255, 176, 128);
      t.ambientGlowColor = Gdiplus::Color(50, 220, 100, 40);
      t.accentPrimary = Gdiplus::Color(255, 255, 152, 96);
      t.accentSecondary = Gdiplus::Color(255, 255, 190, 118);
      t.accentGradStart = Gdiplus::Color(175, 230, 88, 48);
      t.accentGradEnd = Gdiplus::Color(150, 180, 48, 32);
      t.accentBorder = Gdiplus::Color(135, 255, 168, 116);
      t.textPrimary = Gdiplus::Color(255, 255, 245, 240);
      t.textSecondary = Gdiplus::Color(242, 245, 226, 216);
      t.textMuted = Gdiplus::Color(224, 214, 184, 170);
      t.textAccent = Gdiplus::Color(255, 255, 152, 96);
      t.tempToggleFill = Gdiplus::Color(115, 180, 60, 30);
      t.tempToggleBorder = Gdiplus::Color(160, 230, 110, 60);
      t.statusDotActive = Gdiplus::Color(255, 255, 178, 86);
      t.statusDotNormal = Gdiplus::Color(255, 255, 140, 104);
      t.win32Bg = RGB(34, 24, 23);
      t.win32EditBg = RGB(50, 34, 32);
      t.win32Text = RGB(255, 242, 235);
      t.win32EditText = RGB(255, 250, 245);
      t.win32Accent = RGB(255, 152, 96);
      t.overlayShade = Gdiplus::Color(150, 16, 8, 6);
      t.selectionGlow = Gdiplus::Color(90, 220, 96, 36);
      t.selectionBorder = Gdiplus::Color(255, 255, 142, 82);
      t.selectionHandle = Gdiplus::Color(255, 255, 242, 226);
      t.pinBorder = RGB(205, 108, 56);
      FinalizeSemanticTokens(t);
      list.push_back(std::move(t));
    }

    // 4. Sakura Dream (RippleGlass)
    {
      Theme t;
      t.id = L"sakura_dream";
      t.name = L"樱花幻梦 (Sakura Dream)";
      t.shortName = L"樱花幻梦";
      t.description = L"梦幻深莓紫与霓虹樱粉 · 柔美浪漫液态玻璃，松手水波涟漪";
      t.releaseEffect = L"松手水波涟漪扩散";
      t.nameEn = L"Sakura Dream";
      t.shortNameEn = L"Sakura";
      t.descriptionEn = L"Deep plum glass with luminous sakura blossom pink & ripple release";
      t.releaseEffectEn = L"Triple ripple diffusion";
      t.style = ThemeStyle::RippleGlass;
      t.isLight = false;
      t.chamfered = false;
      t.panelRadius = 14.0f;
      t.buttonRadius = 8.0f;
      t.windowTint = 0xD9261520;
      t.bgGradientStart = Gdiplus::Color(242, 38, 21, 32);
      t.bgGradientEnd = Gdiplus::Color(246, 20, 9, 16);
      t.borderColor = Gdiplus::Color(98, 255, 190, 220);
      t.topShineColor = Gdiplus::Color(112, 255, 156, 200);
      t.ambientGlowColor = Gdiplus::Color(50, 210, 48, 128);
      t.accentPrimary = Gdiplus::Color(255, 255, 136, 164);
      t.accentSecondary = Gdiplus::Color(255, 255, 168, 196);
      t.accentGradStart = Gdiplus::Color(175, 218, 58, 118);
      t.accentGradEnd = Gdiplus::Color(150, 164, 34, 92);
      t.accentBorder = Gdiplus::Color(135, 255, 146, 182);
      t.textPrimary = Gdiplus::Color(255, 255, 242, 248);
      t.textSecondary = Gdiplus::Color(242, 246, 222, 236);
      t.textMuted = Gdiplus::Color(224, 216, 180, 202);
      t.textAccent = Gdiplus::Color(255, 255, 136, 164);
      t.tempToggleFill = Gdiplus::Color(115, 175, 35, 90);
      t.tempToggleBorder = Gdiplus::Color(160, 225, 75, 130);
      t.statusDotActive = Gdiplus::Color(255, 255, 136, 172);
      t.statusDotNormal = Gdiplus::Color(255, 242, 118, 188);
      t.win32Bg = RGB(36, 20, 30);
      t.win32EditBg = RGB(52, 28, 44);
      t.win32Text = RGB(255, 238, 246);
      t.win32EditText = RGB(255, 248, 252);
      t.win32Accent = RGB(255, 136, 164);
      t.overlayShade = Gdiplus::Color(150, 16, 6, 12);
      t.selectionGlow = Gdiplus::Color(90, 210, 48, 128);
      t.selectionBorder = Gdiplus::Color(255, 255, 130, 164);
      t.selectionHandle = Gdiplus::Color(255, 255, 238, 246);
      t.pinBorder = RGB(212, 78, 136);
      FinalizeSemanticTokens(t);
      list.push_back(std::move(t));
    }

    // 5. Celadon Ink (RippleGlass)
    {
      Theme t;
      t.id = L"celadon_ink";
      t.name = L"青瓷墨影 (Celadon Ink)";
      t.shortName = L"青瓷墨影";
      t.description = L"青瓷釉冷灰绿配墨黑 · 东方克制质感，松手墨波涟漪";
      t.releaseEffect = L"松手水波涟漪扩散";
      t.nameEn = L"Celadon Ink";
      t.shortNameEn = L"Celadon";
      t.descriptionEn = L"Restrained jade-celadon porcelain glaze over charcoal ink";
      t.releaseEffectEn = L"Triple ripple diffusion";
      t.style = ThemeStyle::RippleGlass;
      t.isLight = false;
      t.chamfered = false;
      t.panelRadius = 14.0f;
      t.buttonRadius = 8.0f;
      t.windowTint = 0xD9171F1E;
      t.bgGradientStart = Gdiplus::Color(242, 23, 31, 30);
      t.bgGradientEnd = Gdiplus::Color(246, 12, 17, 17);
      t.borderColor = Gdiplus::Color(92, 190, 225, 212);
      t.topShineColor = Gdiplus::Color(96, 150, 205, 188);
      t.ambientGlowColor = Gdiplus::Color(36, 90, 165, 145);
      t.accentPrimary = Gdiplus::Color(255, 144, 202, 182);
      t.accentSecondary = Gdiplus::Color(255, 178, 212, 186);
      t.accentGradStart = Gdiplus::Color(172, 92, 150, 132);
      t.accentGradEnd = Gdiplus::Color(148, 54, 96, 86);
      t.accentBorder = Gdiplus::Color(128, 172, 218, 200);
      t.textPrimary = Gdiplus::Color(255, 238, 246, 242);
      t.textSecondary = Gdiplus::Color(240, 212, 228, 222);
      t.textMuted = Gdiplus::Color(224, 166, 190, 182);
      t.textAccent = Gdiplus::Color(255, 152, 208, 188);
      t.tempToggleFill = Gdiplus::Color(115, 60, 112, 98);
      t.tempToggleBorder = Gdiplus::Color(158, 100, 164, 146);
      t.statusDotActive = Gdiplus::Color(255, 148, 210, 186);
      t.statusDotNormal = Gdiplus::Color(255, 136, 178, 168);
      t.win32Bg = RGB(23, 30, 29);
      t.win32EditBg = RGB(34, 44, 42);
      t.win32Text = RGB(232, 244, 239);
      t.win32EditText = RGB(242, 250, 246);
      t.win32Accent = RGB(144, 202, 182);
      t.overlayShade = Gdiplus::Color(150, 5, 9, 8);
      t.selectionGlow = Gdiplus::Color(80, 110, 190, 168);
      t.selectionBorder = Gdiplus::Color(255, 152, 212, 190);
      t.selectionHandle = Gdiplus::Color(255, 232, 248, 242);
      t.pinBorder = RGB(84, 126, 114);
      FinalizeSemanticTokens(t);
      list.push_back(std::move(t));
    }

    // 6. Deep Moss (RippleGlass)
    {
      Theme t;
      t.id = L"deep_moss";
      t.name = L"深林苔痕 (Deep Moss)";
      t.shortName = L"深林苔痕";
      t.description = L"深墨绿底配苔藓黄绿高光 · 沉静有机液态玻璃，松手水波涟漪";
      t.releaseEffect = L"松手水波涟漪扩散";
      t.nameEn = L"Deep Moss";
      t.shortNameEn = L"Moss";
      t.descriptionEn = L"Forest charcoal green with organic sunlit moss highlights";
      t.releaseEffectEn = L"Triple ripple diffusion";
      t.style = ThemeStyle::RippleGlass;
      t.isLight = false;
      t.chamfered = false;
      t.panelRadius = 14.0f;
      t.buttonRadius = 8.0f;
      t.windowTint = 0xD9151B14;
      t.bgGradientStart = Gdiplus::Color(243, 21, 27, 20);
      t.bgGradientEnd = Gdiplus::Color(247, 10, 14, 10);
      t.borderColor = Gdiplus::Color(90, 200, 224, 168);
      t.topShineColor = Gdiplus::Color(96, 168, 214, 130);
      t.ambientGlowColor = Gdiplus::Color(40, 110, 170, 70);
      t.accentPrimary = Gdiplus::Color(255, 164, 212, 114);
      t.accentSecondary = Gdiplus::Color(255, 204, 224, 144);
      t.accentGradStart = Gdiplus::Color(172, 106, 158, 72);
      t.accentGradEnd = Gdiplus::Color(148, 62, 100, 44);
      t.accentBorder = Gdiplus::Color(128, 186, 222, 146);
      t.textPrimary = Gdiplus::Color(255, 240, 247, 234);
      t.textSecondary = Gdiplus::Color(240, 218, 232, 208);
      t.textMuted = Gdiplus::Color(224, 172, 192, 160);
      t.textAccent = Gdiplus::Color(255, 168, 216, 120);
      t.tempToggleFill = Gdiplus::Color(116, 70, 116, 52);
      t.tempToggleBorder = Gdiplus::Color(158, 112, 168, 84);
      t.statusDotActive = Gdiplus::Color(255, 168, 216, 120);
      t.statusDotNormal = Gdiplus::Color(255, 148, 184, 124);
      t.win32Bg = RGB(21, 27, 20);
      t.win32EditBg = RGB(32, 40, 30);
      t.win32Text = RGB(234, 245, 228);
      t.win32EditText = RGB(244, 250, 238);
      t.win32Accent = RGB(164, 212, 114);
      t.overlayShade = Gdiplus::Color(150, 5, 8, 4);
      t.selectionGlow = Gdiplus::Color(82, 120, 190, 80);
      t.selectionBorder = Gdiplus::Color(255, 168, 216, 120);
      t.selectionHandle = Gdiplus::Color(255, 238, 250, 232);
      t.pinBorder = RGB(90, 126, 74);
      FinalizeSemanticTokens(t);
      list.push_back(std::move(t));
    }

    // 7. Graphite Mono (StudioMono)
    {
      Theme t;
      t.id = L"graphite_mono";
      t.name = L"石墨灰阶 (Graphite Mono)";
      t.shortName = L"石墨灰阶";
      t.description = L"零色偏中性石墨 · L 形取景卡尺与三分构图线，松手机械快门闪拍";
      t.releaseEffect = L"快门闪光与卡尺回弹";
      t.nameEn = L"Graphite Mono";
      t.shortNameEn = L"Graphite";
      t.descriptionEn = L"Color-neutral studio graphite with L-calipers, thirds grid & shutter flash";
      t.releaseEffectEn = L"Mechanical shutter flash";
      t.style = ThemeStyle::StudioMono;
      t.isLight = false;
      t.chamfered = false;
      t.panelRadius = 6.0f;
      t.buttonRadius = 4.0f;
      t.windowTint = 0xDC18191B;
      t.bgGradientStart = Gdiplus::Color(244, 27, 28, 31);
      t.bgGradientEnd = Gdiplus::Color(248, 17, 18, 20);
      t.borderColor = Gdiplus::Color(92, 255, 255, 255);
      t.topShineColor = Gdiplus::Color(76, 240, 242, 245);
      t.ambientGlowColor = Gdiplus::Color(24, 220, 224, 230);
      t.accentPrimary = Gdiplus::Color(255, 232, 236, 242);
      t.accentSecondary = Gdiplus::Color(255, 178, 184, 194);
      t.accentGradStart = Gdiplus::Color(170, 96, 100, 108);
      t.accentGradEnd = Gdiplus::Color(150, 64, 67, 74);
      t.accentBorder = Gdiplus::Color(165, 232, 236, 242);
      t.textPrimary = Gdiplus::Color(255, 246, 247, 249);
      t.textSecondary = Gdiplus::Color(242, 218, 221, 226);
      t.textMuted = Gdiplus::Color(224, 176, 181, 190);
      t.textAccent = Gdiplus::Color(255, 238, 240, 244);
      t.tempToggleFill = Gdiplus::Color(115, 86, 90, 98);
      t.tempToggleBorder = Gdiplus::Color(155, 165, 170, 180);
      t.statusDotActive = Gdiplus::Color(255, 242, 245, 248);
      t.statusDotNormal = Gdiplus::Color(255, 168, 173, 182);
      t.win32Bg = RGB(24, 25, 28);
      t.win32EditBg = RGB(36, 38, 42);
      t.win32Text = RGB(238, 240, 244);
      t.win32EditText = RGB(246, 248, 252);
      t.win32Accent = RGB(224, 228, 235);
      t.overlayShade = Gdiplus::Color(148, 8, 8, 9);
      t.selectionGlow = Gdiplus::Color(50, 245, 245, 245);
      t.selectionBorder = Gdiplus::Color(255, 246, 248, 250);
      t.selectionHandle = Gdiplus::Color(255, 255, 255, 255);
      t.pinBorder = RGB(122, 126, 134);
      FinalizeSemanticTokens(t);
      list.push_back(std::move(t));
    }

    // 8. Sepia Archive (StudioMono)
    {
      Theme t;
      t.id = L"sepia_archive";
      t.name = L"陈纸褐墨 (Sepia Archive)";
      t.shortName = L"陈纸褐墨";
      t.description = L"旧档案纸的暖褐胶片调 · L 形卡尺取景与快门闪拍，久看不累";
      t.releaseEffect = L"快门闪光与卡尺回弹";
      t.nameEn = L"Sepia Archive";
      t.shortNameEn = L"Sepia";
      t.descriptionEn = L"Warm archival sepia viewfinder with L-calipers & easy-on-eyes tone";
      t.releaseEffectEn = L"Mechanical shutter flash";
      t.style = ThemeStyle::StudioMono;
      t.isLight = false;
      t.chamfered = false;
      t.panelRadius = 6.0f;
      t.buttonRadius = 4.0f;
      t.windowTint = 0xDC221C17;
      t.bgGradientStart = Gdiplus::Color(244, 34, 28, 23);
      t.bgGradientEnd = Gdiplus::Color(248, 20, 16, 13);
      t.borderColor = Gdiplus::Color(92, 232, 214, 186);
      t.topShineColor = Gdiplus::Color(90, 214, 190, 152);
      t.ambientGlowColor = Gdiplus::Color(34, 170, 132, 84);
      t.accentPrimary = Gdiplus::Color(255, 222, 186, 132);
      t.accentSecondary = Gdiplus::Color(255, 198, 168, 140);
      t.accentGradStart = Gdiplus::Color(170, 150, 118, 76);
      t.accentGradEnd = Gdiplus::Color(146, 96, 74, 48);
      t.accentBorder = Gdiplus::Color(128, 222, 194, 150);
      t.textPrimary = Gdiplus::Color(255, 246, 240, 230);
      t.textSecondary = Gdiplus::Color(240, 226, 216, 200);
      t.textMuted = Gdiplus::Color(224, 194, 180, 158);
      t.textAccent = Gdiplus::Color(255, 224, 188, 134);
      t.tempToggleFill = Gdiplus::Color(115, 112, 88, 58);
      t.tempToggleBorder = Gdiplus::Color(156, 158, 128, 88);
      t.statusDotActive = Gdiplus::Color(255, 222, 186, 132);
      t.statusDotNormal = Gdiplus::Color(255, 178, 156, 126);
      t.win32Bg = RGB(32, 27, 22);
      t.win32EditBg = RGB(45, 38, 31);
      t.win32Text = RGB(242, 235, 223);
      t.win32EditText = RGB(250, 244, 234);
      t.win32Accent = RGB(222, 186, 132);
      t.overlayShade = Gdiplus::Color(150, 10, 8, 6);
      t.selectionGlow = Gdiplus::Color(78, 190, 150, 96);
      t.selectionBorder = Gdiplus::Color(255, 224, 188, 134);
      t.selectionHandle = Gdiplus::Color(255, 250, 242, 228);
      t.pinBorder = RGB(130, 110, 82);
      FinalizeSemanticTokens(t);
      list.push_back(std::move(t));
    }

    // 9. Cyber Obsidian (CyberHud)
    {
      Theme t;
      t.id = L"cyber_obsidian";
      t.name = L"深空黑曜 (Cyber Obsidian)";
      t.shortName = L"深空黑曜";
      t.description = L"45° 切角黑曜机甲面板 · 全屏准星参考线与刻度框，松手脉冲冲击波";
      t.releaseEffect = L"脉冲冲击波与扫描线";
      t.nameEn = L"Cyber Obsidian";
      t.shortNameEn = L"Cyber";
      t.descriptionEn = L"45° chamfered obsidian HUD with full crosshairs & pulse shockwave";
      t.releaseEffectEn = L"Scanline shockwave";
      t.style = ThemeStyle::CyberHud;
      t.isLight = false;
      t.chamfered = true;
      t.panelRadius = 10.0f;
      t.buttonRadius = 5.0f;
      t.windowTint = 0xDE0C1018;
      t.bgGradientStart = Gdiplus::Color(244, 15, 20, 30);
      t.bgGradientEnd = Gdiplus::Color(248, 7, 10, 17);
      t.borderColor = Gdiplus::Color(115, 0, 216, 255);
      t.topShineColor = Gdiplus::Color(145, 0, 232, 255);
      t.ambientGlowColor = Gdiplus::Color(55, 0, 170, 255);
      t.accentPrimary = Gdiplus::Color(255, 0, 228, 255);
      t.accentSecondary = Gdiplus::Color(255, 92, 128, 255);
      t.accentGradStart = Gdiplus::Color(185, 0, 168, 235);
      t.accentGradEnd = Gdiplus::Color(165, 58, 86, 220);
      t.accentBorder = Gdiplus::Color(175, 110, 242, 255);
      t.textPrimary = Gdiplus::Color(255, 238, 248, 255);
      t.textSecondary = Gdiplus::Color(240, 206, 230, 248);
      t.textMuted = Gdiplus::Color(224, 154, 188, 218);
      t.textAccent = Gdiplus::Color(255, 0, 228, 255);
      t.tempToggleFill = Gdiplus::Color(125, 0, 128, 192);
      t.tempToggleBorder = Gdiplus::Color(175, 0, 215, 255);
      t.statusDotActive = Gdiplus::Color(255, 0, 240, 255);
      t.statusDotNormal = Gdiplus::Color(255, 92, 148, 255);
      t.win32Bg = RGB(12, 16, 25);
      t.win32EditBg = RGB(20, 26, 40);
      t.win32Text = RGB(228, 242, 255);
      t.win32EditText = RGB(240, 249, 255);
      t.win32Accent = RGB(0, 224, 255);
      t.overlayShade = Gdiplus::Color(156, 2, 5, 12);
      t.selectionGlow = Gdiplus::Color(96, 0, 190, 255);
      t.selectionBorder = Gdiplus::Color(255, 0, 228, 255);
      t.selectionHandle = Gdiplus::Color(255, 190, 248, 255);
      t.pinBorder = RGB(0, 190, 238);
      FinalizeSemanticTokens(t);
      list.push_back(std::move(t));
    }

    // 10. Darkroom Red (CyberHud)
    {
      Theme t;
      t.id = L"darkroom_red";
      t.name = L"暗室红光 (Darkroom Red)";
      t.shortName = L"暗室红光";
      t.description = L"45° 切角暗房安全灯 · 极低蓝光护眼准星，夜间截图不刺眼";
      t.releaseEffect = L"脉冲冲击波与扫描线";
      t.nameEn = L"Darkroom Red";
      t.shortNameEn = L"Darkroom";
      t.descriptionEn = L"Low-glare red safelight HUD with 45° chamfer & night-vision contrast";
      t.releaseEffectEn = L"Scanline shockwave";
      t.style = ThemeStyle::CyberHud;
      t.isLight = false;
      t.chamfered = true;
      t.panelRadius = 10.0f;
      t.buttonRadius = 5.0f;
      t.windowTint = 0xDE160B0B;
      t.bgGradientStart = Gdiplus::Color(244, 22, 11, 11);
      t.bgGradientEnd = Gdiplus::Color(248, 11, 5, 5);
      t.borderColor = Gdiplus::Color(96, 255, 126, 102);
      t.topShineColor = Gdiplus::Color(110, 255, 118, 92);
      t.ambientGlowColor = Gdiplus::Color(48, 220, 64, 44);
      t.accentPrimary = Gdiplus::Color(255, 255, 130, 110);
      t.accentSecondary = Gdiplus::Color(255, 255, 168, 108);
      t.accentGradStart = Gdiplus::Color(175, 205, 54, 42);
      t.accentGradEnd = Gdiplus::Color(150, 134, 28, 22);
      t.accentBorder = Gdiplus::Color(140, 255, 148, 124);
      t.textPrimary = Gdiplus::Color(255, 255, 238, 232);
      t.textSecondary = Gdiplus::Color(240, 244, 210, 200);
      t.textMuted = Gdiplus::Color(226, 214, 164, 156);
      t.textAccent = Gdiplus::Color(255, 255, 130, 110);
      t.tempToggleFill = Gdiplus::Color(118, 150, 40, 32);
      t.tempToggleBorder = Gdiplus::Color(158, 220, 80, 62);
      t.statusDotActive = Gdiplus::Color(255, 255, 134, 106);
      t.statusDotNormal = Gdiplus::Color(255, 212, 106, 86);
      t.win32Bg = RGB(22, 12, 12);
      t.win32EditBg = RGB(34, 19, 18);
      t.win32Text = RGB(250, 228, 222);
      t.win32EditText = RGB(255, 238, 232);
      t.win32Accent = RGB(255, 130, 110);
      t.overlayShade = Gdiplus::Color(155, 12, 3, 3);
      t.selectionGlow = Gdiplus::Color(85, 230, 72, 52);
      t.selectionBorder = Gdiplus::Color(255, 255, 124, 100);
      t.selectionHandle = Gdiplus::Color(255, 255, 224, 210);
      t.pinBorder = RGB(165, 68, 54);
      FinalizeSemanticTokens(t);
      list.push_back(std::move(t));
    }

    // 11. Pure Light (FrostedPaper)
    {
      Theme t;
      t.id = L"pure_light";
      t.name = L"晨光素纸 (Pure Light)";
      t.shortName = L"晨光素纸";
      t.description = L"明亮清爽磨砂纸感 · 轻盈柔雾遮罩不压暗屏幕，松手墨韵光晕扩散";
      t.releaseEffect = L"柔光墨韵光晕扩散";
      t.nameEn = L"Pure Light";
      t.shortNameEn = L"Light";
      t.descriptionEn = L"Crisp daylight frosted paper with airy mist veil & ink bloom release";
      t.releaseEffectEn = L"Soft ink bloom";
      t.style = ThemeStyle::FrostedPaper;
      t.isLight = true;
      t.chamfered = false;
      t.panelRadius = 14.0f;
      t.buttonRadius = 8.0f;
      t.windowTint = 0xE6F4F6FA;
      t.bgGradientStart = Gdiplus::Color(248, 250, 251, 255);
      t.bgGradientEnd = Gdiplus::Color(250, 236, 241, 249);
      t.borderColor = Gdiplus::Color(148, 184, 196, 214);
      t.topShineColor = Gdiplus::Color(210, 255, 255, 255);
      t.ambientGlowColor = Gdiplus::Color(36, 67, 56, 202);
      t.accentPrimary = Gdiplus::Color(255, 67, 56, 202);
      t.accentSecondary = Gdiplus::Color(255, 99, 102, 241);
      t.accentGradStart = Gdiplus::Color(225, 67, 56, 202);
      t.accentGradEnd = Gdiplus::Color(210, 99, 102, 241);
      t.accentBorder = Gdiplus::Color(180, 129, 140, 248);
      t.textPrimary = Gdiplus::Color(255, 15, 23, 42);
      t.textSecondary = Gdiplus::Color(245, 45, 58, 78);
      t.textMuted = Gdiplus::Color(235, 71, 85, 105);
      t.textAccent = Gdiplus::Color(255, 67, 56, 202);
      t.tempToggleFill = Gdiplus::Color(175, 224, 231, 255);
      t.tempToggleBorder = Gdiplus::Color(195, 148, 163, 250);
      t.statusDotActive = Gdiplus::Color(255, 16, 185, 129);
      t.statusDotNormal = Gdiplus::Color(255, 67, 56, 202);
      t.win32Bg = RGB(241, 245, 249);
      t.win32EditBg = RGB(255, 255, 255);
      t.win32Text = RGB(15, 23, 42);
      t.win32EditText = RGB(30, 41, 59);
      t.win32Accent = RGB(67, 56, 202);
      t.overlayShade = Gdiplus::Color(88, 18, 24, 38);
      t.selectionGlow = Gdiplus::Color(72, 99, 102, 241);
      t.selectionBorder = Gdiplus::Color(255, 67, 56, 202);
      t.selectionHandle = Gdiplus::Color(255, 255, 255, 255);
      t.pinBorder = RGB(99, 102, 241);
      FinalizeSemanticTokens(t);
      list.push_back(std::move(t));
    }

    return list;
  }();
  return themes;
}

double LinearizeChannel(BYTE c) {
  const double s = static_cast<double>(c) / 255.0;
  return s <= 0.03928 ? s / 12.92 : std::pow((s + 0.055) / 1.055, 2.4);
}

}  // namespace

std::wstring_view Theme::LocalizedName() const {
  return IsChinese() ? std::wstring_view(name) : std::wstring_view(nameEn);
}

std::wstring_view Theme::LocalizedShortName() const {
  return IsChinese() ? std::wstring_view(shortName) : std::wstring_view(shortNameEn);
}

std::wstring_view Theme::LocalizedDescription() const {
  return IsChinese() ? std::wstring_view(description) : std::wstring_view(descriptionEn);
}

std::wstring_view Theme::LocalizedReleaseEffect() const {
  return IsChinese() ? std::wstring_view(releaseEffect) : std::wstring_view(releaseEffectEn);
}

bool IsWindowsLightTheme() {
  HKEY key{};
  if (RegOpenKeyExW(HKEY_CURRENT_USER,
                    L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                    0, KEY_READ, &key) != ERROR_SUCCESS) {
    return false;
  }
  DWORD value = 0;
  DWORD size = sizeof(value);
  DWORD type = 0;
  const LSTATUS status = RegQueryValueExW(
      key, L"AppsUseLightTheme", nullptr, &type, reinterpret_cast<BYTE*>(&value), &size);
  RegCloseKey(key);
  return status == ERROR_SUCCESS && type == REG_DWORD && value != 0;
}

const std::vector<Theme>& GetAvailableThemes() {
  return InitThemes();
}

std::wstring ResolveThemeId(std::wstring_view id) {
  if (id == L"system_auto" || id == L"system" || id == L"auto") {
    return IsWindowsLightTheme() ? L"pure_light" : L"aurora_purple";
  }
  const auto& themes = GetAvailableThemes();
  for (const auto& theme : themes) {
    if (theme.id == id) return theme.id;
  }
  struct Alias { const wchar_t* from; const wchar_t* to; };
  static constexpr Alias kAliases[] = {
      {L"ripple_glass",  L"aurora_purple"},
      {L"studio_mono",   L"graphite_mono"},
      {L"cyber_hud",     L"cyber_obsidian"},
      {L"frosted_paper", L"pure_light"},
      {L"aurora",        L"aurora_purple"},
      {L"purple",        L"aurora_purple"},
      {L"arctic_frost",  L"nordic_frost"},
      {L"frost",         L"nordic_frost"},
      {L"amber",         L"sunset_amber"},
      {L"sunset",        L"sunset_amber"},
      {L"sakura",        L"sakura_dream"},
      {L"celadon",       L"celadon_ink"},
      {L"moss",          L"deep_moss"},
      {L"graphite",      L"graphite_mono"},
      {L"mono",          L"graphite_mono"},
      {L"sepia",         L"sepia_archive"},
      {L"deep_ocean",    L"cyber_obsidian"},
      {L"obsidian",      L"cyber_obsidian"},
      {L"cyber",         L"cyber_obsidian"},
      {L"darkroom",      L"darkroom_red"},
      {L"red",           L"darkroom_red"},
      {L"modern_light",  L"pure_light"},
      {L"light",         L"pure_light"},
      {L"paper",         L"pure_light"},
  };
  for (const auto& alias : kAliases) {
    if (id == alias.from) return alias.to;
  }
  return themes.front().id;
}

std::wstring ResolveThemeId(std::wstring_view id, bool followSystem) {
  if (followSystem) return ResolveThemeId(L"system_auto");
  return ResolveThemeId(id);
}

std::wstring NextThemeId(std::wstring_view id) {
  const auto& themes = GetAvailableThemes();
  const std::wstring current = ResolveThemeId(id);
  for (size_t i = 0; i < themes.size(); ++i) {
    if (themes[i].id == current) return themes[(i + 1) % themes.size()].id;
  }
  return themes.front().id;
}

const Theme& GetTheme(std::wstring_view id) {
  const auto& themes = GetAvailableThemes();
  for (const auto& theme : themes) {
    if (theme.id == id) return theme;
  }
  const std::wstring resolved = ResolveThemeId(id);
  for (const auto& theme : themes) {
    if (theme.id == resolved) return theme;
  }
  return themes.front();
}

const Theme& CurrentTheme() {
  std::lock_guard<std::mutex> lock(g_themeMutex);
  return GetTheme(g_currentThemeId);
}

void SetCurrentTheme(std::wstring_view id) {
  std::lock_guard<std::mutex> lock(g_themeMutex);
  g_currentThemeId = ResolveThemeId(id);
}

double RelativeLuminance(Gdiplus::Color color) {
  return 0.2126 * LinearizeChannel(color.GetR()) +
         0.7152 * LinearizeChannel(color.GetG()) +
         0.0722 * LinearizeChannel(color.GetB());
}

Gdiplus::Color AlphaCompositeOver(Gdiplus::Color fg, Gdiplus::Color bg) {
  const double a = static_cast<double>(fg.GetA()) / 255.0;
  auto blend = [a](BYTE f, BYTE b) -> BYTE {
    return static_cast<BYTE>(std::clamp(
        static_cast<int>(std::round(f * a + b * (1.0 - a))), 0, 255));
  };
  return Gdiplus::Color(255, blend(fg.GetR(), bg.GetR()),
                        blend(fg.GetG(), bg.GetG()), blend(fg.GetB(), bg.GetB()));
}

double ContrastRatio(Gdiplus::Color fg, Gdiplus::Color bg) {
  const Gdiplus::Color opaqueBg(255, bg.GetR(), bg.GetG(), bg.GetB());
  const Gdiplus::Color blendedFg = fg.GetA() < 255 ? AlphaCompositeOver(fg, opaqueBg) : fg;
  const double l1 = RelativeLuminance(blendedFg);
  const double l2 = RelativeLuminance(opaqueBg);
  const double hi = std::max(l1, l2);
  const double lo = std::min(l1, l2);
  return (hi + 0.05) / (lo + 0.05);
}

std::unique_ptr<Gdiplus::GraphicsPath> CreateThemePath(
    const Gdiplus::RectF& rect, float radius, bool chamfered) {
  auto path = std::make_unique<Gdiplus::GraphicsPath>();
  const float maxCut = std::max(0.5f, std::min(rect.Width, rect.Height) * 0.45f);
  const float r = std::min(radius, maxCut);
  if (chamfered) {
    const float l = rect.X, t = rect.Y, ri = rect.GetRight(), b = rect.GetBottom();
    const Gdiplus::PointF pts[] = {
        {l + r, t}, {ri - r, t},
        {ri, t + r}, {ri, b - r},
        {ri - r, b}, {l + r, b},
        {l, b - r}, {l, t + r}
    };
    path->AddPolygon(pts, 8);
    path->CloseFigure();
    return path;
  }
  if (r <= 0.5f) {
    path->AddRectangle(rect);
    return path;
  }
  const float d = r * 2.0f;
  path->AddArc(rect.X, rect.Y, d, d, 180.0f, 90.0f);
  path->AddArc(rect.GetRight() - d, rect.Y, d, d, 270.0f, 90.0f);
  path->AddArc(rect.GetRight() - d, rect.GetBottom() - d, d, d, 0.0f, 90.0f);
  path->AddArc(rect.X, rect.GetBottom() - d, d, d, 90.0f, 90.0f);
  path->CloseFigure();
  return path;
}

}  // namespace feather
