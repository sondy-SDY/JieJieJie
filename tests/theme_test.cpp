#include "theme.h"
#include "i18n.h"
#include <iostream>
#include <set>

using namespace feather;

int wmain() {
  const auto& themes = GetAvailableThemes();
  if (themes.size() != 11) {
    std::wcerr << L"Expected 11 classic themes, got " << themes.size() << L'\n';
    return 1;
  }

  std::set<std::wstring> ids;
  std::set<uint8_t> styles;
  for (const auto& theme : themes) {
    if (theme.id.empty() || theme.name.empty() || theme.shortName.empty() ||
        theme.description.empty() || theme.releaseEffect.empty() ||
        theme.nameEn.empty() || theme.shortNameEn.empty() ||
        theme.descriptionEn.empty() || theme.releaseEffectEn.empty() ||
        !ids.insert(theme.id).second) {
      std::wcerr << L"Theme metadata must be complete (EN & ZH) and unique: " << theme.id << L'\n';
      return 1;
    }
    styles.insert(static_cast<uint8_t>(theme.style));

    // Verify WCAG AA/AAA semantic contrast ratios across ALL 11 themes
    const double primaryStart = ContrastRatio(theme.textPrimary, theme.bgGradientStart);
    const double primaryEnd = ContrastRatio(theme.textPrimary, theme.bgGradientEnd);
    const double secondaryStart = ContrastRatio(theme.textSecondary, theme.bgGradientStart);
    const double secondaryEnd = ContrastRatio(theme.textSecondary, theme.bgGradientEnd);
    const double mutedStart = ContrastRatio(theme.textMuted, theme.bgGradientStart);
    const double mutedEnd = ContrastRatio(theme.textMuted, theme.bgGradientEnd);
    const double onAccent = ContrastRatio(theme.textOnAccent, theme.accentPrimary);

    if (primaryStart < 7.0 || primaryEnd < 7.0) {
      std::wcerr << L"WCAG FAIL textPrimary contrast for " << theme.id
                 << L": " << primaryStart << L" / " << primaryEnd << L'\n';
      return 1;
    }
    if (secondaryStart < 5.5 || secondaryEnd < 5.5) {
      std::wcerr << L"WCAG FAIL textSecondary contrast for " << theme.id
                 << L": " << secondaryStart << L" / " << secondaryEnd << L'\n';
      return 1;
    }
    if (mutedStart < 4.5 || mutedEnd < 4.5) {
      std::wcerr << L"WCAG FAIL textMuted contrast (<4.5:1) for " << theme.id
                 << L": " << mutedStart << L" / " << mutedEnd << L'\n';
      return 1;
    }
    if (onAccent < 7.0) {
      std::wcerr << L"WCAG FAIL textOnAccent contrast (<7.0:1) for " << theme.id
                 << L": " << onAccent << L'\n';
      return 1;
    }
  }
  if (styles.size() != 4) {
    std::wcerr << L"Expected all 4 animated ThemeStyle engines represented\n";
    return 1;
  }

  // Legacy & v0.5 alias resolution
  if (ResolveThemeId(L"ripple_glass") != L"aurora_purple" ||
      ResolveThemeId(L"studio_mono") != L"graphite_mono" ||
      ResolveThemeId(L"cyber_hud") != L"cyber_obsidian" ||
      ResolveThemeId(L"frosted_paper") != L"pure_light" ||
      ResolveThemeId(L"modern_light") != L"pure_light" ||
      ResolveThemeId(L"deep_ocean") != L"cyber_obsidian" ||
      ResolveThemeId(L"arctic_frost") != L"nordic_frost" ||
      ResolveThemeId(L"sunset") != L"sunset_amber" ||
      ResolveThemeId(L"does-not-exist") != L"aurora_purple") {
    std::wcerr << L"Theme id alias resolution failed\n";
    return 1;
  }

  // system_auto resolution matches Windows light/dark setting
  const std::wstring expectedAuto = IsWindowsLightTheme() ? L"pure_light" : L"aurora_purple";
  if (ResolveThemeId(L"system_auto") != expectedAuto ||
      ResolveThemeId(L"graphite_mono", true) != expectedAuto) {
    std::wcerr << L"system_auto theme resolution failed\n";
    return 1;
  }

  // Style engine mapping spot-check
  if (GetTheme(L"aurora_purple").style != ThemeStyle::RippleGlass ||
      GetTheme(L"graphite_mono").style != ThemeStyle::StudioMono ||
      GetTheme(L"sepia_archive").style != ThemeStyle::StudioMono ||
      GetTheme(L"cyber_obsidian").style != ThemeStyle::CyberHud ||
      !GetTheme(L"darkroom_red").chamfered ||
      GetTheme(L"pure_light").style != ThemeStyle::FrostedPaper ||
      !GetTheme(L"pure_light").isLight) {
    std::wcerr << L"ThemeStyle engine mapping mismatch\n";
    return 1;
  }

  SetCurrentTheme(L"studio_mono");
  if (CurrentTheme().id != L"graphite_mono") {
    std::wcerr << L"Theme selection via legacy alias failed\n";
    return 1;
  }

  // Bilingual display helpers
  SetLanguage(Lang::En);
  if (GetTheme(L"aurora_purple").LocalizedShortName() != L"Aurora") {
    std::wcerr << L"English theme shortName lookup failed\n";
    return 1;
  }
  SetLanguage(Lang::ZhCn);
  if (GetTheme(L"aurora_purple").LocalizedShortName() != L"极光紫") {
    std::wcerr << L"Chinese theme shortName lookup failed\n";
    return 1;
  }

  std::wstring cursor = themes.front().id;
  std::set<std::wstring> visited;
  for (size_t i = 0; i < themes.size(); ++i) {
    visited.insert(cursor);
    cursor = NextThemeId(cursor);
  }
  if (visited.size() != themes.size() || cursor != themes.front().id) {
    std::wcerr << L"Theme cycling did not visit every theme cleanly\n";
    return 1;
  }
  return 0;
}
