#include "hotkey.h"
#include <cassert>
#include <iostream>

using namespace feather;

int main() {
  const auto scroll = ParseShortcut(L" Ctrl + Shift + PrtSc ");
  assert(scroll && scroll->virtualKey == VK_SNAPSHOT);
  assert(scroll->modifiers == (MOD_CONTROL | MOD_SHIFT));
  assert(FormatShortcut(*scroll) == L"Ctrl+Shift+PrtSc");
  assert(ShortcutMatches(*scroll, VK_SNAPSHOT, MOD_SHIFT | MOD_CONTROL));
  assert(!ShortcutMatches(*scroll, VK_SNAPSHOT, MOD_CONTROL));

  const auto function = ParseShortcut(L"Alt+F12");
  assert(function && FormatShortcut(*function) == L"Alt+F12");
  const auto letter = ParseShortcut(L"Win+Ctrl+k");
  assert(letter && FormatShortcut(*letter) == L"Ctrl+Win+K");
  assert(!ParseShortcut(L"Ctrl+Shift"));
  assert(!ParseShortcut(L"Ctrl+A+B"));
  assert(!ParseShortcut(L"Ctrl+NotAKey"));
  std::cout << "hotkey tests passed\n";
  return 0;
}
