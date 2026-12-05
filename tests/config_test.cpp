#include "config.h"
#include <dpapi.h>
#include <fstream>
#include <iostream>

using namespace feather;

namespace {
bool Expect(bool condition, const char* scenario) {
  if (!condition) std::cerr << "FAIL " << scenario << '\n';
  return condition;
}

std::vector<BYTE> ReadBytes(const fs::path& path) {
  std::ifstream stream(path, std::ios::binary);
  return {(std::istreambuf_iterator<char>(stream)), {}};
}

bool KeyEquals(const fs::path& path, std::wstring_view expected) {
  auto bytes = ReadBytes(path);
  if (bytes.empty()) return false;
  DATA_BLOB input{static_cast<DWORD>(bytes.size()), bytes.data()}, output{};
  if (!CryptUnprotectData(&input, nullptr, nullptr, nullptr, nullptr,
      CRYPTPROTECT_UI_FORBIDDEN, &output)) return false;
  const bool same = output.cbData == expected.size() * sizeof(wchar_t) &&
      std::memcmp(output.pbData, expected.data(), output.cbData) == 0;
  SecureZeroMemory(output.pbData, output.cbData);
  LocalFree(output.pbData);
  return same;
}

struct TestDirectory {
  fs::path path = fs::temp_directory_path() /
      (L"JJJ-config-test-" + std::to_wstring(GetCurrentProcessId()) +
       L"-" + std::to_wstring(GetTickCount64()));
  ~TestDirectory() { std::error_code error; fs::remove_all(path, error); }
};

struct FileLock {
  HANDLE handle;
  explicit FileLock(const fs::path& path) : handle(CreateFileW(path.c_str(),
      GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr)) {}
  ~FileLock() { if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle); }
};
}  // namespace

int wmain() {
  TestDirectory directory;
  const fs::path ini = directory.path / L"settings.ini";
  const fs::path secret = directory.path / L"secret.bin";

  Config config;
  config.language = L"en";
  config.theme = L"nordic_frost";
  config.themeFollowSystem = true;
  config.reducedMotion = true;
  config.playSound = true;
  config.showCursor = true;
  config.defaultEditStage = true;
  config.exportFormat = L"jpg";
  config.jpegQuality = 88;
  config.filenameTemplate = L"Snap_{app}_{WxH}";
  config.recordFormat = L"mp4";
  config.recordFps = 30;
  config.recordIncludeCursor = false;
  config.historyEnabled = true;
  config.historyIncognito = true;
  config.historyMaxItems = 350;
  config.historyRetentionDays = 14;
  config.pinRestoreSession = true;
  config.pinShowHoverBar = false;
  config.pinDefaultShadow = false;
  config.beautifyBackgroundId = L"sunset_glow";
  config.beautifyPadding = 64;
  config.beautifyCornerRadius = 18;
  config.beautifyShadowIntensity = 80;
  config.beautifyInset = 8;
  config.beautifyChrome = L"win11";
  config.beautifyAspectRatio = L"16:9";
  config.beautifyWatermarkEnabled = true;
  config.beautifyWatermarkText = L"JJJ Pro";
  config.beautifyWatermarkOpacity = 42;
  config.beautifyWatermarkCorner = 2;
  config.hotkeyRepeatLast = L"Ctrl+Alt+PrtSc";
  config.hotkeyOcr = L"Ctrl+Alt+O";
  config.hotkeyRecord = L"Ctrl+Alt+R";
  config.hotkeyPinClipboard = L"Ctrl+Alt+V";
  config.hotkeyToggleGhostPins = L"Ctrl+Alt+G";
  config.hotkeyHistoryGallery = L"Ctrl+Alt+H";
  config.hotkeyColorPicker = L"Ctrl+Alt+C";
  config.aiEndpoint = L"https://original.example/v1/chat/completions";
  config.aiVisionPromptCustom = L"Extract JSON schema";
  config.captureDirectory = L"C:\\截图测试";

  for (int i = 0; i < 20; ++i) {
    config.AddColorToHistory(RGB(i * 10, 50, 200 - i * 5));
  }
  bool ok = Expect(config.colorHistory.size() == 16, "color history capped at 16");
  config.AddColorToHistory(RGB(190, 50, 105));
  ok &= Expect(config.colorHistory.size() == 16 && config.colorHistory.front() == RGB(190, 50, 105),
               "color history moves duplicate to front");

  ok &= Expect(config.SaveWithApiKey(L"test-original-key", directory.path) ==
      ConfigSaveResult::Saved, "initial combined save");
  if (!ok) return 1;
  ok &= Expect(KeyEquals(secret, L"test-original-key"), "encrypted key round trip");
  const auto originalKey = ReadBytes(secret);
  const auto initialIni = ReadBytes(ini);
  ok &= Expect(initialIni.size() > 2 && initialIni[0] == 0xff && initialIni[1] == 0xfe,
      "new INI uses UTF-16 for Unicode paths");

  // Full v1.0 LoadFrom round-trip verification
  const Config loaded = Config::LoadFrom(directory.path);
  ok &= Expect(loaded.language == L"en", "language round trip");
  ok &= Expect(loaded.theme == L"nordic_frost" && loaded.themeFollowSystem, "theme settings round trip");
  ok &= Expect(loaded.reducedMotion && loaded.playSound && loaded.showCursor && loaded.defaultEditStage,
               "capture & motion booleans round trip");
  ok &= Expect(loaded.exportFormat == L"jpg" && loaded.jpegQuality == 88 &&
               loaded.filenameTemplate == L"Snap_{app}_{WxH}", "export settings round trip");
  ok &= Expect(loaded.recordFormat == L"mp4" && loaded.recordFps == 30 && !loaded.recordIncludeCursor,
               "recording settings round trip");
  ok &= Expect(loaded.historyEnabled && loaded.historyIncognito &&
               loaded.historyMaxItems == 350 && loaded.historyRetentionDays == 14,
               "history settings round trip");
  ok &= Expect(loaded.pinRestoreSession && !loaded.pinShowHoverBar && !loaded.pinDefaultShadow,
               "pinboard settings round trip");
  ok &= Expect(loaded.beautifyBackgroundId == L"sunset_glow" && loaded.beautifyPadding == 64 &&
               loaded.beautifyCornerRadius == 18 && loaded.beautifyShadowIntensity == 80 &&
               loaded.beautifyInset == 8 && loaded.beautifyChrome == L"win11" &&
               loaded.beautifyAspectRatio == L"16:9" && loaded.beautifyWatermarkEnabled &&
               loaded.beautifyWatermarkText == L"JJJ Pro" && loaded.beautifyWatermarkOpacity == 42 &&
               loaded.beautifyWatermarkCorner == 2, "beautifier defaults round trip");
  ok &= Expect(loaded.colorHistory.size() == 16 && loaded.colorHistory.front() == RGB(190, 50, 105),
               "color history round trip");
  ok &= Expect(loaded.hotkeyRepeatLast == L"Ctrl+Alt+PrtSc" && loaded.hotkeyOcr == L"Ctrl+Alt+O" &&
               loaded.hotkeyRecord == L"Ctrl+Alt+R" && loaded.hotkeyPinClipboard == L"Ctrl+Alt+V" &&
               loaded.hotkeyToggleGhostPins == L"Ctrl+Alt+G" &&
               loaded.hotkeyHistoryGallery == L"Ctrl+Alt+H" &&
               loaded.hotkeyColorPicker == L"Ctrl+Alt+C", "all 12 hotkey slots round trip");
  ok &= Expect(loaded.aiVisionPromptCustom == L"Extract JSON schema", "custom vision prompt round trip");
  ok &= Expect(loaded.captureDirectory == config.captureDirectory, "Unicode directory preserved");

  // Unknown INI preservation + SavePinGroupsAtomic
  ok &= Expect(WritePrivateProfileStringW(L"future", L"unknown", L"preserved", ini.c_str()) != FALSE,
      "seed unknown setting");
  WritePrivateProfileStringW(nullptr, nullptr, nullptr, ini.c_str());
  ok &= Expect(Config::SavePinGroupsAtomic(L"0:Design|1:Specs", directory.path),
               "atomic pin group save");
  const Config afterPinGroups = Config::LoadFrom(directory.path);
  ok &= Expect(afterPinGroups.pinGroups == L"0:Design|1:Specs", "pin groups persisted atomically");
  ok &= Expect(afterPinGroups.aiEndpoint == config.aiEndpoint, "pin groups save preserved other fields");

  config.aiModel = L"updated-model";
  config.pinGroups = L"0:Design|1:Specs";
  ok &= Expect(config.SaveWithApiKey(L"", directory.path) == ConfigSaveResult::Saved,
      "blank key saves settings");
  ok &= Expect(ReadBytes(secret) == originalKey, "blank key preserves encrypted bytes");
  wchar_t unknown[32]{};
  GetPrivateProfileStringW(L"future", L"unknown", L"", unknown, 32, ini.c_str());
  ok &= Expect(std::wstring(unknown) == L"preserved", "unknown INI field preserved");

  // Legacy first-run non-destructive migration test
  const fs::path migratedDir = directory.path / L"migrated-jjj";
  ok &= Expect(Config::MigrateLegacyDirectory(migratedDir, directory.path),
               "first-run migration copies settings.ini and secret.bin");
  ok &= Expect(fs::exists(migratedDir / L"settings.ini") && fs::exists(migratedDir / L"secret.bin"),
               "migrated files exist");
  ok &= Expect(fs::exists(ini) && fs::exists(secret), "migration is non-destructive");
  ok &= Expect(!Config::MigrateLegacyDirectory(migratedDir, directory.path),
               "migration does not overwrite existing settings.ini");

  // Atomic rollback tests under locked files
  const auto originalIni = ReadBytes(ini);
  Config changed = config;
  changed.aiEndpoint = L"https://changed.example/v1/chat/completions";
  {
    FileLock locked(secret);
    ok &= Expect(locked.handle != INVALID_HANDLE_VALUE, "lock encrypted key");
    ok &= Expect(changed.SaveWithApiKey(L"test-replacement-key", directory.path) ==
        ConfigSaveResult::ApiKeyWriteFailed, "locked key causes rollback");
    ok &= Expect(ReadBytes(ini) == originalIni, "failed key save restores original INI bytes");
    ok &= Expect(ReadBytes(secret) == originalKey, "failed key save preserves original key bytes");
  }
  {
    FileLock locked(ini);
    ok &= Expect(locked.handle != INVALID_HANDLE_VALUE, "lock INI");
    ok &= Expect(changed.SaveWithApiKey(L"test-replacement-key", directory.path) ==
        ConfigSaveResult::ConfigWriteFailed, "locked INI fails before key replacement");
    ok &= Expect(ReadBytes(ini) == originalIni && ReadBytes(secret) == originalKey,
        "failed INI save preserves both files");
  }
  const fs::path firstSave = directory.path / L"first-save";
  fs::create_directory(firstSave);
  fs::copy_file(secret, firstSave / L"secret.bin");
  {
    FileLock locked(firstSave / L"secret.bin");
    ok &= Expect(locked.handle != INVALID_HANDLE_VALUE, "lock pre-existing key without INI");
    ok &= Expect(changed.SaveWithApiKey(L"test-replacement-key", firstSave) ==
        ConfigSaveResult::ApiKeyWriteFailed, "first INI save also rolls back");
    ok &= Expect(!fs::exists(firstSave / L"settings.ini"), "rollback removes newly created INI");
  }
  ok &= Expect(changed.SaveWithApiKey(L"test-replacement-key", directory.path) ==
      ConfigSaveResult::Saved, "replacement succeeds after releasing locks");
  ok &= Expect(KeyEquals(secret, L"test-replacement-key"), "new encrypted key persisted");
  size_t temporaryFiles = 0;
  for (const auto& entry : fs::recursive_directory_iterator(directory.path))
    if (entry.path().extension() == L".tmp") ++temporaryFiles;
  ok &= Expect(temporaryFiles == 0, "staged files cleaned after success and failure");
  return ok ? 0 : 1;
}
