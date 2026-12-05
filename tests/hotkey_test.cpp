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

  const auto repeatLast = ParseShortcut(L"Ctrl+Alt+PrtSc");
  assert(repeatLast && FormatShortcut(*repeatLast) == L"Ctrl+Alt+PrtSc");

  const auto function = ParseShortcut(L"Alt+F12");
  assert(function && FormatShortcut(*function) == L"Alt+F12");
  const auto letter = ParseShortcut(L"Win+Ctrl+k");
  assert(letter && FormatShortcut(*letter) == L"Ctrl+Win+K");
  const auto oem = ParseShortcut(L"Ctrl+Shift+-");
  assert(oem && FormatShortcut(*oem) == L"Ctrl+Shift+-");
  const auto num = ParseShortcut(L"Alt+Num5");
  assert(num && FormatShortcut(*num) == L"Alt+Num5");

  assert(NormalizeShortcutString(L" shift + ctrl + a ") == L"Ctrl+Shift+A");
  assert(NormalizeShortcutString(L"") == L"");

  assert(!ParseShortcut(L"Ctrl+Shift"));
  assert(!ParseShortcut(L"Ctrl+A+B"));
  assert(!ParseShortcut(L"Ctrl+NotAKey"));

  // Conflict detection across 12 hotkey slots (empty opt-in slots ignored)
  const std::vector<std::wstring> clean = {
      L"PrtSc", L"Shift+PrtSc", L"Ctrl+PrtSc", L"Alt+PrtSc",
      L"Ctrl+Shift+PrtSc", L"Ctrl+Alt+PrtSc",
      L"", L"", L"", L"", L"", L""
  };
  assert(FindHotkeyConflicts(clean).empty());

  const std::vector<std::wstring> duplicated = {
      L"PrtSc", L"Shift+Ctrl+o", L"", L"Ctrl+Shift+O"
  };
  const auto conflicts = FindHotkeyConflicts(duplicated);
  assert(conflicts.size() == 1);
  assert(conflicts[0].firstIndex == 1 && conflicts[0].secondIndex == 3);
  assert(conflicts[0].normalized == L"Ctrl+Shift+O");

  std::cout << "hotkey tests passed\n";
  return 0;
}
