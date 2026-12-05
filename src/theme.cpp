#include "theme.h"
#include <algorithm>
#include <mutex>

namespace feather {
namespace {

std::wstring g_currentThemeId = L"ripple_glass";
std::mutex g_themeMutex;

const std::vector<Theme>& InitThemes() {
  static const std::vector<Theme> themes = [] {
    std::vector<Theme> list;

    // 1. 流光涟漪 (Ripple Glass - Default)
    Theme ripple;
    ripple.id = L"ripple_glass";
    ripple.name = L"流光涟漪 (Ripple Glass)";
    ripple.shortName = L"流光涟漪";
    ripple.description = L"深邃液态玻璃质感 · 框选松手后向四周扩散多重水波涟漪特效";
    ripple.releaseEffect = L"松手水波涟漪扩散";
    ripple.style = ThemeStyle::RippleGlass;
    ripple.isLight = false;
    ripple.chamfered = false;
    ripple.panelRadius = 14.0f;
    ripple.buttonRadius = 8.0f;
    ripple.windowTint = 0xD9161A28;
    ripple.bgGradientStart = Gdiplus::Color(240, 22, 27, 42);
    ripple.bgGradientEnd = Gdiplus::Color(246, 11, 14, 24);
    ripple.borderColor = Gdiplus::Color(92, 255, 255, 255);
    ripple.topShineColor = Gdiplus::Color(115, 116, 228, 255);
    ripple.ambientGlowColor = Gdiplus::Color(42, 76, 210, 255);
    ripple.accentPrimary = Gdiplus::Color(255, 102, 218, 255);
    ripple.accentSecondary = Gdiplus::Color(255, 76, 232, 192);
    ripple.accentGradStart = Gdiplus::Color(175, 56, 184, 242);
    ripple.accentGradEnd = Gdiplus::Color(152, 96, 102, 241);
    ripple.accentBorder = Gdiplus::Color(140, 196, 244, 255);
    ripple.textPrimary = Gdiplus::Color(255, 246, 249, 255);
    ripple.textSecondary = Gdiplus::Color(235, 224, 234, 248);
    ripple.textMuted = Gdiplus::Color(175, 168, 182, 206);
    ripple.textAccent = Gdiplus::Color(255, 116, 224, 255);
    ripple.tempToggleFill = Gdiplus::Color(118, 36, 188, 178);
    ripple.tempToggleBorder = Gdiplus::Color(168, 90, 240, 216);
    ripple.statusDotActive = Gdiplus::Color(255, 76, 238, 194);
    ripple.statusDotNormal = Gdiplus::Color(255, 116, 204, 255);
    ripple.win32Bg = RGB(20, 24, 36);
    ripple.win32EditBg = RGB(30, 35, 52);
    ripple.win32Text = RGB(234, 240, 250);
    ripple.win32EditText = RGB(242, 247, 255);
    ripple.win32Accent = RGB(102, 218, 255);
    ripple.overlayShade = Gdiplus::Color(142, 4, 7, 14);
    ripple.selectionGlow = Gdiplus::Color(86, 92, 220, 255);
    ripple.selectionBorder = Gdiplus::Color(255, 110, 225, 255);
    ripple.selectionHandle = Gdiplus::Color(255, 244, 250, 255);
    ripple.pinBorder = RGB(92, 128, 162);
    list.push_back(ripple);

    // 2. 胶片取景 (Studio Mono)
    Theme studio;
    studio.id = L"studio_mono";
    studio.name = L"胶片取景 (Studio Mono)";
    studio.shortName = L"胶片取景";
    studio.description = L"零色偏中性石墨 · L 形取景卡尺与三分构图线，松手机械快门闪拍";
    studio.releaseEffect = L"快门闪光与卡尺回弹";
    studio.style = ThemeStyle::StudioMono;
    studio.isLight = false;
    studio.chamfered = false;
    studio.panelRadius = 6.0f;
    studio.buttonRadius = 4.0f;
    studio.windowTint = 0xDC18191B;
    studio.bgGradientStart = Gdiplus::Color(244, 27, 28, 31);
    studio.bgGradientEnd = Gdiplus::Color(248, 17, 18, 20);
    studio.borderColor = Gdiplus::Color(88, 255, 255, 255);
    studio.topShineColor = Gdiplus::Color(70, 240, 242, 245);
    studio.ambientGlowColor = Gdiplus::Color(22, 220, 224, 230);
    studio.accentPrimary = Gdiplus::Color(255, 234, 237, 242);
    studio.accentSecondary = Gdiplus::Color(255, 176, 182, 192);
    studio.accentGradStart = Gdiplus::Color(170, 96, 100, 108);
    studio.accentGradEnd = Gdiplus::Color(150, 64, 67, 74);
    studio.accentBorder = Gdiplus::Color(165, 232, 236, 242);
    studio.textPrimary = Gdiplus::Color(255, 246, 247, 249);
    studio.textSecondary = Gdiplus::Color(235, 214, 217, 222);
    studio.textMuted = Gdiplus::Color(175, 146, 150, 158);
    studio.textAccent = Gdiplus::Color(255, 238, 240, 244);
    studio.tempToggleFill = Gdiplus::Color(115, 86, 90, 98);
    studio.tempToggleBorder = Gdiplus::Color(155, 165, 170, 180);
    studio.statusDotActive = Gdiplus::Color(255, 242, 245, 248);
    studio.statusDotNormal = Gdiplus::Color(255, 158, 163, 172);
    studio.win32Bg = RGB(24, 25, 28);
    studio.win32EditBg = RGB(36, 38, 42);
    studio.win32Text = RGB(238, 240, 244);
    studio.win32EditText = RGB(246, 248, 252);
    studio.win32Accent = RGB(224, 228, 235);
    studio.overlayShade = Gdiplus::Color(148, 8, 8, 9);
    studio.selectionGlow = Gdiplus::Color(48, 245, 245, 245);
    studio.selectionBorder = Gdiplus::Color(255, 246, 248, 250);
    studio.selectionHandle = Gdiplus::Color(255, 255, 255, 255);
    studio.pinBorder = RGB(122, 126, 134);
    list.push_back(studio);

    // 3. 赛博光栅 (Cyber HUD)
    Theme cyber;
    cyber.id = L"cyber_hud";
    cyber.name = L"赛博光栅 (Cyber HUD)";
    cyber.shortName = L"赛博光栅";
    cyber.description = L"45° 切角机甲面板 · 全屏准星参考线与刻度框，松手脉冲冲击波扩散";
    cyber.releaseEffect = L"脉冲冲击波与扫描线";
    cyber.style = ThemeStyle::CyberHud;
    cyber.isLight = false;
    cyber.chamfered = true;
    cyber.panelRadius = 10.0f;
    cyber.buttonRadius = 5.0f;
    cyber.windowTint = 0xDE0C1018;
    cyber.bgGradientStart = Gdiplus::Color(244, 15, 20, 30);
    cyber.bgGradientEnd = Gdiplus::Color(248, 7, 10, 17);
    cyber.borderColor = Gdiplus::Color(110, 0, 216, 255);
    cyber.topShineColor = Gdiplus::Color(140, 0, 232, 255);
    cyber.ambientGlowColor = Gdiplus::Color(55, 0, 170, 255);
    cyber.accentPrimary = Gdiplus::Color(255, 0, 228, 255);
    cyber.accentSecondary = Gdiplus::Color(255, 92, 128, 255);
    cyber.accentGradStart = Gdiplus::Color(185, 0, 168, 235);
    cyber.accentGradEnd = Gdiplus::Color(165, 58, 86, 220);
    cyber.accentBorder = Gdiplus::Color(175, 110, 242, 255);
    cyber.textPrimary = Gdiplus::Color(255, 238, 248, 255);
    cyber.textSecondary = Gdiplus::Color(232, 204, 228, 246);
    cyber.textMuted = Gdiplus::Color(175, 126, 158, 188);
    cyber.textAccent = Gdiplus::Color(255, 0, 228, 255);
    cyber.tempToggleFill = Gdiplus::Color(125, 0, 128, 192);
    cyber.tempToggleBorder = Gdiplus::Color(175, 0, 215, 255);
    cyber.statusDotActive = Gdiplus::Color(255, 0, 240, 255);
    cyber.statusDotNormal = Gdiplus::Color(255, 92, 148, 255);
    cyber.win32Bg = RGB(12, 16, 25);
    cyber.win32EditBg = RGB(20, 26, 40);
    cyber.win32Text = RGB(228, 242, 255);
    cyber.win32EditText = RGB(240, 249, 255);
    cyber.win32Accent = RGB(0, 224, 255);
    cyber.overlayShade = Gdiplus::Color(156, 2, 5, 12);
    cyber.selectionGlow = Gdiplus::Color(96, 0, 190, 255);
    cyber.selectionBorder = Gdiplus::Color(255, 0, 228, 255);
    cyber.selectionHandle = Gdiplus::Color(255, 190, 248, 255);
    cyber.pinBorder = RGB(0, 190, 238);
    list.push_back(cyber);

    // 4. 晨光素纸 (Frosted Paper)
    Theme paper;
    paper.id = L"frosted_paper";
    paper.name = L"晨光素纸 (Frosted Paper)";
    paper.shortName = L"晨光素纸";
    paper.description = L"明亮清爽磨砂纸感 · 轻盈柔雾遮罩不压暗屏幕，松手墨韵光晕扩散";
    paper.releaseEffect = L"柔光墨韵光晕扩散";
    paper.style = ThemeStyle::FrostedPaper;
    paper.isLight = true;
    paper.chamfered = false;
    paper.panelRadius = 14.0f;
    paper.buttonRadius = 8.0f;
    paper.windowTint = 0xE6F4F6FA;
    paper.bgGradientStart = Gdiplus::Color(246, 250, 251, 255);
    paper.bgGradientEnd = Gdiplus::Color(248, 235, 240, 248);
    paper.borderColor = Gdiplus::Color(145, 184, 196, 214);
    paper.topShineColor = Gdiplus::Color(200, 255, 255, 255);
    paper.ambientGlowColor = Gdiplus::Color(36, 79, 70, 229);
    paper.accentPrimary = Gdiplus::Color(255, 67, 70, 218);
    paper.accentSecondary = Gdiplus::Color(255, 99, 102, 241);
    paper.accentGradStart = Gdiplus::Color(225, 79, 70, 229);
    paper.accentGradEnd = Gdiplus::Color(210, 99, 102, 241);
    paper.accentBorder = Gdiplus::Color(180, 129, 140, 248);
    paper.textPrimary = Gdiplus::Color(255, 15, 23, 42);
    paper.textSecondary = Gdiplus::Color(235, 51, 65, 85);
    paper.textMuted = Gdiplus::Color(190, 100, 116, 139);
    paper.textAccent = Gdiplus::Color(255, 67, 56, 202);
    paper.tempToggleFill = Gdiplus::Color(175, 224, 231, 255);
    paper.tempToggleBorder = Gdiplus::Color(195, 148, 163, 250);
    paper.statusDotActive = Gdiplus::Color(255, 16, 185, 129);
    paper.statusDotNormal = Gdiplus::Color(255, 79, 70, 229);
    paper.win32Bg = RGB(241, 245, 249);
    paper.win32EditBg = RGB(255, 255, 255);
    paper.win32Text = RGB(15, 23, 42);
    paper.win32EditText = RGB(30, 41, 59);
    paper.win32Accent = RGB(79, 70, 229);
    paper.overlayShade = Gdiplus::Color(88, 18, 24, 38);
    paper.selectionGlow = Gdiplus::Color(72, 99, 102, 241);
    paper.selectionBorder = Gdiplus::Color(255, 79, 70, 229);
    paper.selectionHandle = Gdiplus::Color(255, 255, 255, 255);
    paper.pinBorder = RGB(99, 102, 241);
    list.push_back(paper);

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
  struct Alias { const wchar_t* from; const wchar_t* to; };
  static constexpr Alias kAliases[] = {
    {L"aurora_purple",  L"ripple_glass"},
    {L"aurora",         L"ripple_glass"},
    {L"purple",         L"ripple_glass"},
    {L"nordic_frost",   L"ripple_glass"},
    {L"arctic_frost",   L"ripple_glass"},
    {L"frost",          L"ripple_glass"},
    {L"celadon_ink",    L"ripple_glass"},
    {L"deep_moss",      L"ripple_glass"},
    {L"graphite_mono",  L"studio_mono"},
    {L"graphite",       L"studio_mono"},
    {L"sepia_archive",  L"studio_mono"},
    {L"cyber_obsidian", L"cyber_hud"},
    {L"deep_ocean",     L"cyber_hud"},
    {L"obsidian",       L"cyber_hud"},
    {L"darkroom_red",   L"cyber_hud"},
    {L"pure_light",     L"frosted_paper"},
    {L"modern_light",   L"frosted_paper"},
    {L"light",          L"frosted_paper"},
    {L"sunset_amber",   L"frosted_paper"},
    {L"amber",          L"frosted_paper"},
    {L"sunset",         L"frosted_paper"},
    {L"sakura_dream",   L"frosted_paper"},
    {L"sakura",         L"frosted_paper"},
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
