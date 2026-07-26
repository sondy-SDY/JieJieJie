#pragma once
#include "common.h"

namespace feather {

// A portable representation of one global shortcut.  The modifier bits use
// MOD_CONTROL/MOD_SHIFT/MOD_ALT/MOD_WIN so the same value can be passed to
// RegisterHotKey when the low-level keyboard hook is unavailable.
struct Shortcut {
  UINT virtualKey{};
  UINT modifiers{};

  bool valid() const { return virtualKey != 0; }
  friend bool operator==(const Shortcut&, const Shortcut&) = default;
};

std::optional<Shortcut> ParseShortcut(std::wstring_view text);
std::wstring FormatShortcut(const Shortcut& shortcut);
bool ShortcutMatches(const Shortcut& shortcut, UINT virtualKey, UINT modifiers);

}  // namespace feather
