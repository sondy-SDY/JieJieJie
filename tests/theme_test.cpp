#include "theme.h"
#include <iostream>
#include <set>

using namespace feather;

int wmain() {
  const auto& themes = GetAvailableThemes();
  if (themes.size() < 8) {
    std::wcerr << L"Expected at least 8 themes, got " << themes.size() << L'\n';
    return 1;
  }

  std::set<std::wstring> ids;
  for (const auto& theme : themes) {
    if (theme.id.empty() || theme.name.empty() || !ids.insert(theme.id).second) {
      std::wcerr << L"Theme ids and names must be non-empty and unique\n";
      return 1;
    }
  }
  if (ResolveThemeId(L"graphite_mono") != L"graphite_mono" ||
      ResolveThemeId(L"modern_light") != L"pure_light" ||
      ResolveThemeId(L"does-not-exist") != themes.front().id) {
    std::wcerr << L"Theme id resolution is not stable\n";
    return 1;
  }
  SetCurrentTheme(L"graphite_mono");
  if (CurrentTheme().id != L"graphite_mono" ||
      NextThemeId(L"graphite_mono") == L"graphite_mono") {
    std::wcerr << L"Theme selection or cycling failed\n";
    return 1;
  }
  return 0;
}
