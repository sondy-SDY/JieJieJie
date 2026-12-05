#include "theme.h"
#include <iostream>
#include <set>

using namespace feather;

int wmain() {
  const auto& themes = GetAvailableThemes();
  if (themes.size() != 4) {
    std::wcerr << L"Expected 4 curated themes, got " << themes.size() << L'\n';
    return 1;
  }

  std::set<std::wstring> ids;
  std::set<uint8_t> styles;
  for (const auto& theme : themes) {
    if (theme.id.empty() || theme.name.empty() || theme.shortName.empty() ||
        theme.description.empty() || theme.releaseEffect.empty() ||
        !ids.insert(theme.id).second) {
      std::wcerr << L"Theme metadata must be complete and unique\n";
      return 1;
    }
    styles.insert(static_cast<uint8_t>(theme.style));
  }
  if (styles.size() != 4) {
    std::wcerr << L"Expected 4 distinct ThemeStyle values\n";
    return 1;
  }

  if (ResolveThemeId(L"graphite_mono") != L"studio_mono" ||
      ResolveThemeId(L"aurora_purple") != L"ripple_glass" ||
      ResolveThemeId(L"cyber_obsidian") != L"cyber_hud" ||
      ResolveThemeId(L"modern_light") != L"frosted_paper" ||
      ResolveThemeId(L"pure_light") != L"frosted_paper" ||
      ResolveThemeId(L"does-not-exist") != themes.front().id) {
    std::wcerr << L"Theme id resolution is not stable\n";
    return 1;
  }

  SetCurrentTheme(L"studio_mono");
  if (CurrentTheme().id != L"studio_mono") {
    std::wcerr << L"Theme selection failed\n";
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
