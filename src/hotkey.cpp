#include "hotkey.h"

namespace feather {
namespace {

std::wstring Trim(std::wstring_view value) {
  size_t first = 0;
  while (first < value.size() && std::iswspace(value[first])) ++first;
  size_t last = value.size();
  while (last > first && std::iswspace(value[last - 1])) --last;
  return std::wstring(value.substr(first, last - first));
}

std::wstring Lower(std::wstring value) {
  std::transform(value.begin(), value.end(), value.begin(),
                 [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
  return value;
}

std::optional<UINT> ParseKey(std::wstring token) {
  token = Lower(Trim(token));
  if (token.size() == 1) {
    const wchar_t key = token.front();
    if ((key >= L'a' && key <= L'z') || (key >= L'0' && key <= L'9')) {
      return static_cast<UINT>(std::towupper(key));
    }
    switch (key) {
      case L'-': return VK_OEM_MINUS;
      case L'=': return VK_OEM_PLUS;
      case L'[': return VK_OEM_4;
      case L']': return VK_OEM_6;
      case L'\\': return VK_OEM_5;
      case L';': return VK_OEM_1;
      case L'\'': return VK_OEM_7;
      case L',': return VK_OEM_COMMA;
      case L'.': return VK_OEM_PERIOD;
      case L'/': return VK_OEM_2;
      case L'`': return VK_OEM_3;
      default: break;
    }
  }
  if (token.size() >= 2 && token.front() == L'f') {
    wchar_t* end = nullptr;
    const long function = std::wcstol(token.c_str() + 1, &end, 10);
    if (end && *end == L'\0' && function >= 1 && function <= 24) {
      return static_cast<UINT>(VK_F1 + function - 1);
    }
  }
  if (token.size() == 4 && token.rfind(L"num", 0) == 0 &&
      token[3] >= L'0' && token[3] <= L'9') {
    return static_cast<UINT>(VK_NUMPAD0 + (token[3] - L'0'));
  }
  struct NamedKey { const wchar_t* name; UINT key; };
  static constexpr NamedKey keys[] = {
      {L"printscreen", VK_SNAPSHOT}, {L"print screen", VK_SNAPSHOT},
      {L"prtsc", VK_SNAPSHOT}, {L"print", VK_SNAPSHOT}, {L"snapshot", VK_SNAPSHOT},
      {L"space", VK_SPACE}, {L"enter", VK_RETURN}, {L"return", VK_RETURN},
      {L"tab", VK_TAB}, {L"esc", VK_ESCAPE}, {L"escape", VK_ESCAPE},
      {L"insert", VK_INSERT}, {L"ins", VK_INSERT},
      {L"delete", VK_DELETE}, {L"del", VK_DELETE},
      {L"home", VK_HOME}, {L"end", VK_END},
      {L"pageup", VK_PRIOR}, {L"pgup", VK_PRIOR},
      {L"pagedown", VK_NEXT}, {L"pgdn", VK_NEXT},
      {L"up", VK_UP}, {L"down", VK_DOWN}, {L"left", VK_LEFT}, {L"right", VK_RIGHT},
      {L"backspace", VK_BACK}, {L"pause", VK_PAUSE},
      {L"capslock", VK_CAPITAL}, {L"scrolllock", VK_SCROLL}, {L"numlock", VK_NUMLOCK},
      {L"minus", VK_OEM_MINUS}, {L"equals", VK_OEM_PLUS}, {L"plus", VK_OEM_PLUS},
  };
  for (const auto& named : keys) if (token == named.name) return named.key;
  return std::nullopt;
}

std::wstring KeyName(UINT key) {
  if ((key >= 'A' && key <= 'Z') || (key >= '0' && key <= '9')) {
    return std::wstring(1, static_cast<wchar_t>(key));
  }
  if (key >= VK_F1 && key <= VK_F24) return L"F" + std::to_wstring(key - VK_F1 + 1);
  if (key >= VK_NUMPAD0 && key <= VK_NUMPAD9) {
    return L"Num" + std::to_wstring(key - VK_NUMPAD0);
  }
  struct NamedKey { UINT key; const wchar_t* name; };
  static constexpr NamedKey keys[] = {
      {VK_SNAPSHOT, L"PrtSc"}, {VK_SPACE, L"Space"}, {VK_RETURN, L"Enter"},
      {VK_TAB, L"Tab"}, {VK_ESCAPE, L"Esc"}, {VK_INSERT, L"Insert"},
      {VK_DELETE, L"Delete"}, {VK_HOME, L"Home"}, {VK_END, L"End"},
      {VK_PRIOR, L"PageUp"}, {VK_NEXT, L"PageDown"}, {VK_UP, L"Up"},
      {VK_DOWN, L"Down"}, {VK_LEFT, L"Left"}, {VK_RIGHT, L"Right"},
      {VK_BACK, L"Backspace"}, {VK_PAUSE, L"Pause"},
      {VK_CAPITAL, L"CapsLock"}, {VK_SCROLL, L"ScrollLock"}, {VK_NUMLOCK, L"NumLock"},
      {VK_OEM_MINUS, L"-"}, {VK_OEM_PLUS, L"="},
      {VK_OEM_4, L"["}, {VK_OEM_6, L"]"}, {VK_OEM_5, L"\\"},
      {VK_OEM_1, L";"}, {VK_OEM_7, L"'"},
      {VK_OEM_COMMA, L","}, {VK_OEM_PERIOD, L"."}, {VK_OEM_2, L"/"}, {VK_OEM_3, L"`"},
  };
  for (const auto& named : keys) if (key == named.key) return named.name;
  return {};
}

}  // namespace

std::optional<Shortcut> ParseShortcut(std::wstring_view text) {
  Shortcut shortcut;
  size_t start = 0;
  bool sawKey = false;
  while (start <= text.size()) {
    const size_t separator = text.find(L'+', start);
    const size_t end = separator == std::wstring_view::npos ? text.size() : separator;
    std::wstring token = Lower(Trim(text.substr(start, end - start)));
    if (token.empty()) return std::nullopt;
    if (token == L"ctrl" || token == L"control") shortcut.modifiers |= MOD_CONTROL;
    else if (token == L"shift") shortcut.modifiers |= MOD_SHIFT;
    else if (token == L"alt") shortcut.modifiers |= MOD_ALT;
    else if (token == L"win" || token == L"windows" || token == L"meta") shortcut.modifiers |= MOD_WIN;
    else {
      const auto key = ParseKey(token);
      if (!key || sawKey) return std::nullopt;
      shortcut.virtualKey = *key;
      sawKey = true;
    }
    if (separator == std::wstring_view::npos) break;
    start = separator + 1;
  }
  return sawKey ? std::optional<Shortcut>(shortcut) : std::nullopt;
}

std::wstring FormatShortcut(const Shortcut& shortcut) {
  if (!shortcut.valid()) return {};
  std::wstring result;
  auto append = [&](std::wstring_view part) {
    if (!result.empty()) result += L'+';
    result += part;
  };
  if (shortcut.modifiers & MOD_CONTROL) append(L"Ctrl");
  if (shortcut.modifiers & MOD_SHIFT) append(L"Shift");
  if (shortcut.modifiers & MOD_ALT) append(L"Alt");
  if (shortcut.modifiers & MOD_WIN) append(L"Win");
  const std::wstring key = KeyName(shortcut.virtualKey);
  if (key.empty()) return {};
  append(key);
  return result;
}

std::wstring NormalizeShortcutString(std::wstring_view text) {
  const auto parsed = ParseShortcut(text);
  return parsed ? FormatShortcut(*parsed) : std::wstring{};
}

bool ShortcutMatches(const Shortcut& shortcut, UINT virtualKey, UINT modifiers) {
  constexpr UINT mask = MOD_CONTROL | MOD_SHIFT | MOD_ALT | MOD_WIN;
  return shortcut.valid() && shortcut.virtualKey == virtualKey &&
         shortcut.modifiers == (modifiers & mask);
}

std::vector<HotkeyConflict> FindHotkeyConflicts(const std::vector<std::wstring>& bindings) {
  std::vector<std::optional<Shortcut>> parsed;
  parsed.reserve(bindings.size());
  for (const auto& binding : bindings) {
    parsed.push_back(ParseShortcut(binding));
  }
  std::vector<HotkeyConflict> conflicts;
  for (size_t i = 0; i < parsed.size(); ++i) {
    if (!parsed[i]) continue;
    for (size_t j = i + 1; j < parsed.size(); ++j) {
      if (parsed[j] && *parsed[i] == *parsed[j]) {
        conflicts.push_back(HotkeyConflict{i, j, FormatShortcut(*parsed[i])});
      }
    }
  }
  return conflicts;
}

}  // namespace feather
