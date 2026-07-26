#include "theme.h"
#include <algorithm>
#include <mutex>

namespace feather {
namespace {

std::wstring g_currentThemeId = L"aurora_purple";
std::mutex g_themeMutex;

const std::vector<Theme>& InitThemes() {
  static const std::vector<Theme> themes = [] {
    std::vector<Theme> list;

    // 1. 极光紫 (Aurora Purple - Default)
    Theme aurora;
    aurora.id = L"aurora_purple";
    aurora.name = L"极光紫 (Aurora Purple)";
    aurora.description = L"经典深紫暗黑液态玻璃，配以霓虹紫与亮青渐变";
    aurora.windowTint = 0xD91E1B2A;
    aurora.bgGradientStart = Gdiplus::Color(242, 24, 27, 42);
    aurora.bgGradientEnd = Gdiplus::Color(246, 11, 14, 25);
    aurora.borderColor = Gdiplus::Color(100, 255, 255, 255);
    aurora.topShineColor = Gdiplus::Color(95, 129, 232, 255);
    aurora.ambientGlowColor = Gdiplus::Color(45, 68, 214, 255);
    aurora.accentPrimary = Gdiplus::Color(255, 116, 220, 255);
    aurora.accentSecondary = Gdiplus::Color(255, 76, 230, 190);
    aurora.accentGradStart = Gdiplus::Color(175, 57, 188, 241);
    aurora.accentGradEnd = Gdiplus::Color(150, 112, 80, 239);
    aurora.accentBorder = Gdiplus::Color(125, 210, 248, 255);
    aurora.textPrimary = Gdiplus::Color(255, 246, 249, 255);
    aurora.textSecondary = Gdiplus::Color(235, 239, 244, 252);
    aurora.textMuted = Gdiplus::Color(170, 185, 196, 216);
    aurora.textAccent = Gdiplus::Color(255, 116, 220, 255);
    aurora.tempToggleFill = Gdiplus::Color(115, 43, 214, 196);
    aurora.tempToggleBorder = Gdiplus::Color(160, 83, 242, 211);
    aurora.statusDotActive = Gdiplus::Color(255, 76, 238, 194);
    aurora.statusDotNormal = Gdiplus::Color(255, 119, 193, 255);
    aurora.win32Bg = RGB(22, 25, 38);
    aurora.win32EditBg = RGB(31, 35, 51);
    aurora.win32Text = RGB(231, 238, 249);
    aurora.win32EditText = RGB(239, 245, 255);
    aurora.win32Accent = RGB(116, 220, 255);
    aurora.overlayShade = Gdiplus::Color(148, 4, 7, 14);
    aurora.selectionGlow = Gdiplus::Color(80, 92, 222, 255);
    aurora.selectionBorder = Gdiplus::Color(255, 116, 225, 255);
    aurora.selectionHandle = Gdiplus::Color(255, 255, 255, 255);
    aurora.pinBorder = RGB(92, 110, 140);
    list.push_back(aurora);

    // 2. 深空黑曜 (Cyber Obsidian)
    Theme obsidian;
    obsidian.id = L"cyber_obsidian";
    obsidian.name = L"深空黑曜 (Cyber Obsidian)";
    obsidian.description = L"酷炫极致黑曜石暗黑，电光强劲蔚蓝光芒";
    obsidian.windowTint = 0xD912141C;
    obsidian.bgGradientStart = Gdiplus::Color(245, 16, 19, 28);
    obsidian.bgGradientEnd = Gdiplus::Color(248, 8, 9, 15);
    obsidian.borderColor = Gdiplus::Color(80, 0, 210, 255);
    obsidian.topShineColor = Gdiplus::Color(110, 0, 195, 255);
    obsidian.ambientGlowColor = Gdiplus::Color(55, 0, 150, 255);
    obsidian.accentPrimary = Gdiplus::Color(255, 0, 230, 255);
    obsidian.accentSecondary = Gdiplus::Color(255, 0, 180, 255);
    obsidian.accentGradStart = Gdiplus::Color(180, 0, 170, 255);
    obsidian.accentGradEnd = Gdiplus::Color(150, 0, 110, 230);
    obsidian.accentBorder = Gdiplus::Color(135, 120, 235, 255);
    obsidian.textPrimary = Gdiplus::Color(255, 240, 248, 255);
    obsidian.textSecondary = Gdiplus::Color(225, 215, 230, 245);
    obsidian.textMuted = Gdiplus::Color(160, 140, 165, 190);
    obsidian.textAccent = Gdiplus::Color(255, 0, 220, 255);
    obsidian.tempToggleFill = Gdiplus::Color(120, 0, 140, 210);
    obsidian.tempToggleBorder = Gdiplus::Color(160, 0, 200, 255);
    obsidian.statusDotActive = Gdiplus::Color(255, 0, 230, 255);
    obsidian.statusDotNormal = Gdiplus::Color(255, 80, 160, 255);
    obsidian.win32Bg = RGB(14, 16, 24);
    obsidian.win32EditBg = RGB(24, 28, 42);
    obsidian.win32Text = RGB(225, 238, 255);
    obsidian.win32EditText = RGB(240, 248, 255);
    obsidian.win32Accent = RGB(0, 220, 255);
    obsidian.overlayShade = Gdiplus::Color(160, 2, 4, 10);
    obsidian.selectionGlow = Gdiplus::Color(100, 0, 160, 255);
    obsidian.selectionBorder = Gdiplus::Color(255, 0, 210, 255);
    obsidian.selectionHandle = Gdiplus::Color(255, 200, 245, 255);
    obsidian.pinBorder = RGB(0, 170, 230);
    list.push_back(obsidian);

    // 3. 极光冰霜 (Nordic Frost)
    Theme frost;
    frost.id = L"nordic_frost";
    frost.name = L"极光冰霜 (Nordic Frost)";
    frost.description = L"冷调青翠与极光冰蓝结合，清新高雅冰霜质感";
    frost.windowTint = 0xD90E1E24;
    frost.bgGradientStart = Gdiplus::Color(242, 14, 30, 36);
    frost.bgGradientEnd = Gdiplus::Color(246, 6, 15, 20);
    frost.borderColor = Gdiplus::Color(85, 120, 240, 230);
    frost.topShineColor = Gdiplus::Color(100, 60, 230, 215);
    frost.ambientGlowColor = Gdiplus::Color(45, 20, 180, 170);
    frost.accentPrimary = Gdiplus::Color(255, 67, 233, 216);
    frost.accentSecondary = Gdiplus::Color(255, 56, 249, 215);
    frost.accentGradStart = Gdiplus::Color(175, 40, 180, 170);
    frost.accentGradEnd = Gdiplus::Color(150, 20, 130, 140);
    frost.accentBorder = Gdiplus::Color(130, 100, 245, 230);
    frost.textPrimary = Gdiplus::Color(255, 240, 253, 250);
    frost.textSecondary = Gdiplus::Color(230, 215, 242, 238);
    frost.textMuted = Gdiplus::Color(165, 150, 195, 190);
    frost.textAccent = Gdiplus::Color(255, 67, 233, 216);
    frost.tempToggleFill = Gdiplus::Color(115, 25, 150, 140);
    frost.tempToggleBorder = Gdiplus::Color(155, 50, 210, 195);
    frost.statusDotActive = Gdiplus::Color(255, 56, 249, 215);
    frost.statusDotNormal = Gdiplus::Color(255, 80, 220, 200);
    frost.win32Bg = RGB(14, 28, 34);
    frost.win32EditBg = RGB(22, 42, 50);
    frost.win32Text = RGB(225, 248, 245);
    frost.win32EditText = RGB(238, 255, 252);
    frost.win32Accent = RGB(67, 233, 216);
    frost.overlayShade = Gdiplus::Color(150, 3, 10, 16);
    frost.selectionGlow = Gdiplus::Color(90, 40, 200, 180);
    frost.selectionBorder = Gdiplus::Color(255, 67, 233, 216);
    frost.selectionHandle = Gdiplus::Color(255, 220, 255, 250);
    frost.pinBorder = RGB(40, 180, 170);
    list.push_back(frost);

    // 4. 落日流光 (Sunset Amber)
    Theme amber;
    amber.id = L"sunset_amber";
    amber.name = L"落日流光 (Sunset Amber)";
    amber.description = L"深沉可可与温暖落日橘金，奢华典雅晚霞视觉";
    amber.windowTint = 0xD9241918;
    amber.bgGradientStart = Gdiplus::Color(242, 36, 25, 24);
    amber.bgGradientEnd = Gdiplus::Color(246, 20, 12, 11);
    amber.borderColor = Gdiplus::Color(95, 255, 200, 160);
    amber.topShineColor = Gdiplus::Color(110, 255, 170, 120);
    amber.ambientGlowColor = Gdiplus::Color(50, 220, 100, 40);
    amber.accentPrimary = Gdiplus::Color(255, 255, 140, 90);
    amber.accentSecondary = Gdiplus::Color(255, 255, 180, 110);
    amber.accentGradStart = Gdiplus::Color(175, 230, 80, 45);
    amber.accentGradEnd = Gdiplus::Color(150, 180, 45, 30);
    amber.accentBorder = Gdiplus::Color(130, 255, 160, 110);
    amber.textPrimary = Gdiplus::Color(255, 255, 245, 240);
    amber.textSecondary = Gdiplus::Color(235, 245, 225, 215);
    amber.textMuted = Gdiplus::Color(170, 200, 170, 155);
    amber.textAccent = Gdiplus::Color(255, 255, 140, 90);
    amber.tempToggleFill = Gdiplus::Color(115, 180, 60, 30);
    amber.tempToggleBorder = Gdiplus::Color(160, 230, 110, 60);
    amber.statusDotActive = Gdiplus::Color(255, 255, 170, 80);
    amber.statusDotNormal = Gdiplus::Color(255, 255, 130, 100);
    amber.win32Bg = RGB(34, 24, 23);
    amber.win32EditBg = RGB(50, 34, 32);
    amber.win32Text = RGB(255, 242, 235);
    amber.win32EditText = RGB(255, 250, 245);
    amber.win32Accent = RGB(255, 140, 90);
    amber.overlayShade = Gdiplus::Color(150, 16, 8, 6);
    amber.selectionGlow = Gdiplus::Color(90, 220, 90, 30);
    amber.selectionBorder = Gdiplus::Color(255, 255, 130, 70);
    amber.selectionHandle = Gdiplus::Color(255, 255, 240, 220);
    amber.pinBorder = RGB(200, 100, 50);
    list.push_back(amber);

    // 5. 樱花幻梦 (Sakura Dream)
    Theme sakura;
    sakura.id = L"sakura_dream";
    sakura.name = L"樱花幻梦 (Sakura Dream)";
    sakura.description = L"梦幻深莓紫与绚丽霓虹樱粉，柔美浪漫视觉体验";
    sakura.windowTint = 0xD9261520;
    sakura.bgGradientStart = Gdiplus::Color(242, 38, 21, 32);
    sakura.bgGradientEnd = Gdiplus::Color(246, 20, 9, 16);
    sakura.borderColor = Gdiplus::Color(95, 255, 190, 220);
    sakura.topShineColor = Gdiplus::Color(110, 255, 150, 195);
    sakura.ambientGlowColor = Gdiplus::Color(50, 210, 40, 120);
    sakura.accentPrimary = Gdiplus::Color(255, 255, 117, 140);
    sakura.accentSecondary = Gdiplus::Color(255, 255, 145, 175);
    sakura.accentGradStart = Gdiplus::Color(175, 215, 50, 110);
    sakura.accentGradEnd = Gdiplus::Color(150, 160, 30, 85);
    sakura.accentBorder = Gdiplus::Color(130, 255, 130, 170);
    sakura.textPrimary = Gdiplus::Color(255, 255, 242, 248);
    sakura.textSecondary = Gdiplus::Color(235, 245, 220, 235);
    sakura.textMuted = Gdiplus::Color(170, 200, 165, 185);
    sakura.textAccent = Gdiplus::Color(255, 255, 117, 140);
    sakura.tempToggleFill = Gdiplus::Color(115, 175, 35, 90);
    sakura.tempToggleBorder = Gdiplus::Color(160, 225, 75, 130);
    sakura.statusDotActive = Gdiplus::Color(255, 255, 120, 160);
    sakura.statusDotNormal = Gdiplus::Color(255, 240, 100, 180);
    sakura.win32Bg = RGB(36, 20, 30);
    sakura.win32EditBg = RGB(52, 28, 44);
    sakura.win32Text = RGB(255, 238, 246);
    sakura.win32EditText = RGB(255, 248, 252);
    sakura.win32Accent = RGB(255, 117, 140);
    sakura.overlayShade = Gdiplus::Color(150, 16, 6, 12);
    sakura.selectionGlow = Gdiplus::Color(90, 210, 40, 120);
    sakura.selectionBorder = Gdiplus::Color(255, 255, 110, 150);
    sakura.selectionHandle = Gdiplus::Color(255, 255, 235, 245);
    sakura.pinBorder = RGB(210, 70, 130);
    list.push_back(sakura);

    // 6. 摩登明亮 (Modern Light)
    Theme lightTheme;
    lightTheme.id = L"pure_light";
    lightTheme.name = L"摩登明亮 (Modern Light)";
    lightTheme.description = L"高质感明亮磨砂玻璃，极简清爽黑白靛蓝配色";
    lightTheme.windowTint = 0xD9F0F3F8;
    lightTheme.bgGradientStart = Gdiplus::Color(245, 248, 250, 255);
    lightTheme.bgGradientEnd = Gdiplus::Color(248, 228, 233, 242);
    lightTheme.borderColor = Gdiplus::Color(140, 190, 200, 215);
    lightTheme.topShineColor = Gdiplus::Color(160, 255, 255, 255);
    lightTheme.ambientGlowColor = Gdiplus::Color(40, 99, 102, 241);
    lightTheme.accentPrimary = Gdiplus::Color(255, 79, 70, 229);
    lightTheme.accentSecondary = Gdiplus::Color(255, 99, 102, 241);
    lightTheme.accentGradStart = Gdiplus::Color(210, 79, 70, 229);
    lightTheme.accentGradEnd = Gdiplus::Color(190, 99, 102, 241);
    lightTheme.accentBorder = Gdiplus::Color(160, 129, 140, 248);
    lightTheme.textPrimary = Gdiplus::Color(255, 15, 23, 42);
    lightTheme.textSecondary = Gdiplus::Color(235, 51, 65, 85);
    lightTheme.textMuted = Gdiplus::Color(180, 100, 116, 139);
    lightTheme.textAccent = Gdiplus::Color(255, 67, 56, 202);
    lightTheme.tempToggleFill = Gdiplus::Color(160, 224, 231, 255);
    lightTheme.tempToggleBorder = Gdiplus::Color(180, 165, 180, 252);
    lightTheme.statusDotActive = Gdiplus::Color(255, 16, 185, 129);
    lightTheme.statusDotNormal = Gdiplus::Color(255, 79, 70, 229);
    lightTheme.win32Bg = RGB(241, 245, 249);
    lightTheme.win32EditBg = RGB(255, 255, 255);
    lightTheme.win32Text = RGB(15, 23, 42);
    lightTheme.win32EditText = RGB(30, 41, 59);
    lightTheme.win32Accent = RGB(79, 70, 229);
    lightTheme.overlayShade = Gdiplus::Color(110, 15, 23, 42);
    lightTheme.selectionGlow = Gdiplus::Color(80, 99, 102, 241);
    lightTheme.selectionBorder = Gdiplus::Color(255, 79, 70, 229);
    lightTheme.selectionHandle = Gdiplus::Color(255, 255, 255, 255);
    lightTheme.pinBorder = RGB(79, 70, 229);
    list.push_back(lightTheme);

    // ---- 以下为低饱和材质系列：不追求霓虹亮色，靠明度层次和材质暗示拉开区别 ----

    // 7. 石墨灰阶 (Graphite) —— 强调色也保持中性，截图取色时不会被界面染色干扰
    Theme graphite;
    graphite.id = L"graphite_mono";
    graphite.name = L"石墨灰阶 (Graphite)";
    graphite.description = L"完全无彩的中性灰，界面不干扰被截画面的判色";
    graphite.windowTint = 0xD91A1A1C;
    graphite.bgGradientStart = Gdiplus::Color(242, 26, 26, 28);
    graphite.bgGradientEnd = Gdiplus::Color(246, 15, 15, 17);
    graphite.borderColor = Gdiplus::Color(90, 255, 255, 255);
    graphite.topShineColor = Gdiplus::Color(85, 235, 238, 245);
    graphite.ambientGlowColor = Gdiplus::Color(30, 180, 190, 205);
    graphite.accentPrimary = Gdiplus::Color(255, 225, 230, 238);
    graphite.accentSecondary = Gdiplus::Color(255, 168, 175, 186);
    graphite.accentGradStart = Gdiplus::Color(170, 120, 126, 138);
    graphite.accentGradEnd = Gdiplus::Color(145, 78, 83, 94);
    graphite.accentBorder = Gdiplus::Color(120, 200, 206, 216);
    graphite.textPrimary = Gdiplus::Color(255, 244, 246, 250);
    graphite.textSecondary = Gdiplus::Color(235, 214, 218, 226);
    graphite.textMuted = Gdiplus::Color(170, 140, 146, 158);
    graphite.textAccent = Gdiplus::Color(255, 236, 240, 247);
    graphite.tempToggleFill = Gdiplus::Color(115, 96, 102, 114);
    graphite.tempToggleBorder = Gdiplus::Color(160, 150, 157, 170);
    graphite.statusDotActive = Gdiplus::Color(255, 236, 240, 247);
    graphite.statusDotNormal = Gdiplus::Color(255, 150, 157, 170);
    graphite.win32Bg = RGB(26, 26, 28);
    graphite.win32EditBg = RGB(38, 38, 41);
    graphite.win32Text = RGB(238, 240, 244);
    graphite.win32EditText = RGB(246, 248, 252);
    graphite.win32Accent = RGB(214, 219, 228);
    graphite.overlayShade = Gdiplus::Color(150, 6, 6, 7);
    graphite.selectionGlow = Gdiplus::Color(75, 210, 216, 226);
    graphite.selectionBorder = Gdiplus::Color(255, 245, 247, 251);
    graphite.selectionHandle = Gdiplus::Color(255, 255, 255, 255);
    graphite.pinBorder = RGB(110, 112, 118);
    list.push_back(graphite);

    // 8. 暗室红光 (Darkroom) —— 暗房安全灯，夜里截图不炫眼
    Theme darkroom;
    darkroom.id = L"darkroom_red";
    darkroom.name = L"暗室红光 (Darkroom)";
    darkroom.description = L"近乎全黑配暗房安全灯的红，夜间使用不刺眼";
    darkroom.windowTint = 0xD9160B0B;
    darkroom.bgGradientStart = Gdiplus::Color(244, 22, 11, 11);
    darkroom.bgGradientEnd = Gdiplus::Color(248, 11, 5, 5);
    darkroom.borderColor = Gdiplus::Color(85, 255, 120, 90);
    darkroom.topShineColor = Gdiplus::Color(100, 255, 110, 80);
    darkroom.ambientGlowColor = Gdiplus::Color(48, 220, 60, 40);
    darkroom.accentPrimary = Gdiplus::Color(255, 255, 94, 74);
    darkroom.accentSecondary = Gdiplus::Color(255, 255, 150, 90);
    darkroom.accentGradStart = Gdiplus::Color(175, 200, 50, 38);
    darkroom.accentGradEnd = Gdiplus::Color(150, 130, 26, 20);
    darkroom.accentBorder = Gdiplus::Color(128, 255, 140, 115);
    darkroom.textPrimary = Gdiplus::Color(255, 255, 236, 230);
    darkroom.textSecondary = Gdiplus::Color(232, 240, 205, 196);
    darkroom.textMuted = Gdiplus::Color(170, 190, 140, 132);
    darkroom.textAccent = Gdiplus::Color(255, 255, 110, 88);
    darkroom.tempToggleFill = Gdiplus::Color(118, 150, 40, 32);
    darkroom.tempToggleBorder = Gdiplus::Color(158, 220, 80, 62);
    darkroom.statusDotActive = Gdiplus::Color(255, 255, 120, 90);
    darkroom.statusDotNormal = Gdiplus::Color(255, 200, 90, 70);
    darkroom.win32Bg = RGB(22, 12, 12);
    darkroom.win32EditBg = RGB(34, 19, 18);
    darkroom.win32Text = RGB(248, 226, 219);
    darkroom.win32EditText = RGB(255, 236, 230);
    darkroom.win32Accent = RGB(255, 110, 88);
    darkroom.overlayShade = Gdiplus::Color(155, 12, 3, 3);
    darkroom.selectionGlow = Gdiplus::Color(85, 230, 70, 50);
    darkroom.selectionBorder = Gdiplus::Color(255, 255, 105, 80);
    darkroom.selectionHandle = Gdiplus::Color(255, 255, 220, 205);
    darkroom.pinBorder = RGB(150, 60, 48);
    list.push_back(darkroom);

    // 9. 青瓷墨影 (Celadon Ink) —— 冷灰青，克制的东方色感
    Theme celadon;
    celadon.id = L"celadon_ink";
    celadon.name = L"青瓷墨影 (Celadon Ink)";
    celadon.description = L"青瓷釉的冷灰绿配墨黑，低饱和、安静耐看";
    celadon.windowTint = 0xD9171F1E;
    celadon.bgGradientStart = Gdiplus::Color(242, 23, 31, 30);
    celadon.bgGradientEnd = Gdiplus::Color(246, 12, 17, 17);
    celadon.borderColor = Gdiplus::Color(88, 190, 225, 212);
    celadon.topShineColor = Gdiplus::Color(88, 150, 205, 188);
    celadon.ambientGlowColor = Gdiplus::Color(36, 90, 165, 145);
    celadon.accentPrimary = Gdiplus::Color(255, 141, 196, 176);
    celadon.accentSecondary = Gdiplus::Color(255, 176, 206, 180);
    celadon.accentGradStart = Gdiplus::Color(172, 92, 150, 132);
    celadon.accentGradEnd = Gdiplus::Color(148, 54, 96, 86);
    celadon.accentBorder = Gdiplus::Color(122, 168, 214, 196);
    celadon.textPrimary = Gdiplus::Color(255, 238, 246, 242);
    celadon.textSecondary = Gdiplus::Color(232, 209, 224, 218);
    celadon.textMuted = Gdiplus::Color(170, 142, 164, 157);
    celadon.textAccent = Gdiplus::Color(255, 148, 203, 182);
    celadon.tempToggleFill = Gdiplus::Color(115, 60, 112, 98);
    celadon.tempToggleBorder = Gdiplus::Color(158, 100, 164, 146);
    celadon.statusDotActive = Gdiplus::Color(255, 141, 205, 180);
    celadon.statusDotNormal = Gdiplus::Color(255, 130, 170, 160);
    celadon.win32Bg = RGB(23, 30, 29);
    celadon.win32EditBg = RGB(34, 44, 42);
    celadon.win32Text = RGB(230, 242, 237);
    celadon.win32EditText = RGB(240, 250, 246);
    celadon.win32Accent = RGB(141, 196, 176);
    celadon.overlayShade = Gdiplus::Color(150, 5, 9, 8);
    celadon.selectionGlow = Gdiplus::Color(80, 110, 190, 168);
    celadon.selectionBorder = Gdiplus::Color(255, 150, 210, 188);
    celadon.selectionHandle = Gdiplus::Color(255, 232, 248, 242);
    celadon.pinBorder = RGB(84, 124, 112);
    list.push_back(celadon);

    // 10. 陈纸褐墨 (Sepia Archive) —— 暖褐低对比，长时间盯着不累
    Theme sepia;
    sepia.id = L"sepia_archive";
    sepia.name = L"陈纸褐墨 (Sepia Archive)";
    sepia.description = L"旧档案纸的暖褐调，低对比、久看不累";
    sepia.windowTint = 0xD9221C17;
    sepia.bgGradientStart = Gdiplus::Color(242, 34, 28, 23);
    sepia.bgGradientEnd = Gdiplus::Color(246, 20, 16, 13);
    sepia.borderColor = Gdiplus::Color(85, 232, 214, 186);
    sepia.topShineColor = Gdiplus::Color(85, 214, 190, 152);
    sepia.ambientGlowColor = Gdiplus::Color(34, 170, 132, 84);
    sepia.accentPrimary = Gdiplus::Color(255, 214, 178, 124);
    sepia.accentSecondary = Gdiplus::Color(255, 196, 166, 138);
    sepia.accentGradStart = Gdiplus::Color(170, 150, 118, 76);
    sepia.accentGradEnd = Gdiplus::Color(146, 96, 74, 48);
    sepia.accentBorder = Gdiplus::Color(120, 218, 190, 146);
    sepia.textPrimary = Gdiplus::Color(255, 244, 238, 228);
    sepia.textSecondary = Gdiplus::Color(232, 222, 212, 196);
    sepia.textMuted = Gdiplus::Color(170, 164, 150, 130);
    sepia.textAccent = Gdiplus::Color(255, 218, 182, 128);
    sepia.tempToggleFill = Gdiplus::Color(115, 112, 88, 58);
    sepia.tempToggleBorder = Gdiplus::Color(156, 158, 128, 88);
    sepia.statusDotActive = Gdiplus::Color(255, 214, 178, 124);
    sepia.statusDotNormal = Gdiplus::Color(255, 172, 150, 120);
    sepia.win32Bg = RGB(32, 27, 22);
    sepia.win32EditBg = RGB(45, 38, 31);
    sepia.win32Text = RGB(240, 233, 221);
    sepia.win32EditText = RGB(248, 242, 232);
    sepia.win32Accent = RGB(214, 178, 124);
    sepia.overlayShade = Gdiplus::Color(150, 10, 8, 6);
    sepia.selectionGlow = Gdiplus::Color(78, 190, 150, 96);
    sepia.selectionBorder = Gdiplus::Color(255, 220, 184, 130);
    sepia.selectionHandle = Gdiplus::Color(255, 250, 242, 228);
    sepia.pinBorder = RGB(126, 106, 78);
    list.push_back(sepia);

    // 11. 深林苔痕 (Deep Moss) —— 暖黄绿，比青瓷更深更"有机"
    Theme moss;
    moss.id = L"deep_moss";
    moss.name = L"深林苔痕 (Deep Moss)";
    moss.description = L"深墨绿底配苔藓黄绿高光，沉静而不冷硬";
    moss.windowTint = 0xD9151B14;
    moss.bgGradientStart = Gdiplus::Color(243, 21, 27, 20);
    moss.bgGradientEnd = Gdiplus::Color(247, 10, 14, 10);
    moss.borderColor = Gdiplus::Color(85, 200, 224, 168);
    moss.topShineColor = Gdiplus::Color(92, 168, 214, 130);
    moss.ambientGlowColor = Gdiplus::Color(40, 110, 170, 70);
    moss.accentPrimary = Gdiplus::Color(255, 158, 206, 110);
    moss.accentSecondary = Gdiplus::Color(255, 202, 220, 140);
    moss.accentGradStart = Gdiplus::Color(172, 106, 158, 72);
    moss.accentGradEnd = Gdiplus::Color(148, 62, 100, 44);
    moss.accentBorder = Gdiplus::Color(124, 184, 220, 142);
    moss.textPrimary = Gdiplus::Color(255, 240, 247, 234);
    moss.textSecondary = Gdiplus::Color(232, 214, 228, 206);
    moss.textMuted = Gdiplus::Color(170, 150, 168, 140);
    moss.textAccent = Gdiplus::Color(255, 164, 210, 116);
    moss.tempToggleFill = Gdiplus::Color(116, 70, 116, 52);
    moss.tempToggleBorder = Gdiplus::Color(158, 112, 168, 84);
    moss.statusDotActive = Gdiplus::Color(255, 166, 214, 116);
    moss.statusDotNormal = Gdiplus::Color(255, 146, 180, 120);
    moss.win32Bg = RGB(21, 27, 20);
    moss.win32EditBg = RGB(32, 40, 30);
    moss.win32Text = RGB(232, 244, 226);
    moss.win32EditText = RGB(242, 250, 236);
    moss.win32Accent = RGB(158, 206, 110);
    moss.overlayShade = Gdiplus::Color(150, 5, 8, 4);
    moss.selectionGlow = Gdiplus::Color(82, 120, 190, 80);
    moss.selectionBorder = Gdiplus::Color(255, 168, 214, 118);
    moss.selectionHandle = Gdiplus::Color(255, 238, 250, 232);
    moss.pinBorder = RGB(90, 126, 74);
    list.push_back(moss);

    return list;
  }();
  return themes;
}

}  // namespace

const std::vector<Theme>& GetAvailableThemes() {
  return InitThemes();
}

std::wstring ResolveThemeId(std::wstring_view id) {
  const auto& themes = GetAvailableThemes();
  for (const auto& theme : themes) {
    if (theme.id == id) return theme.id;
  }
  // 早期文档里流传过一批与代码不一致的 id，这里做兼容映射，
  // 免得用户照着旧说明写进 settings.ini 后静默退回默认主题。
  struct Alias { const wchar_t* from; const wchar_t* to; };
  static constexpr Alias kAliases[] = {
    {L"deep_ocean",    L"cyber_obsidian"},
    {L"obsidian",      L"cyber_obsidian"},
    {L"arctic_frost",  L"nordic_frost"},
    {L"frost",         L"nordic_frost"},
    {L"modern_light",  L"pure_light"},
    {L"light",         L"pure_light"},
    {L"aurora",        L"aurora_purple"},
    {L"purple",        L"aurora_purple"},
    {L"amber",         L"sunset_amber"},
    {L"sunset",        L"sunset_amber"},
    {L"sakura",        L"sakura_dream"},
  };
  for (const auto& alias : kAliases) {
    if (id == alias.from) return alias.to;
  }
  return themes.front().id;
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
  return themes.front(); // Default: aurora_purple
}

const Theme& CurrentTheme() {
  std::lock_guard<std::mutex> lock(g_themeMutex);
  return GetTheme(g_currentThemeId);
}

void SetCurrentTheme(std::wstring_view id) {
  std::lock_guard<std::mutex> lock(g_themeMutex);
  g_currentThemeId = ResolveThemeId(id);
}

}  // namespace feather
