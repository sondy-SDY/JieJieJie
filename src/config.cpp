#include "config.h"
#include <dpapi.h>
#include <fstream>
#include <iomanip>
#include <random>

namespace feather {
namespace {

std::wstring ReadIni(const wchar_t* section, const wchar_t* key,
                     const wchar_t* fallback, const fs::path& path) {
  std::vector<wchar_t> buffer(4096);
  GetPrivateProfileStringW(section, key, fallback, buffer.data(),
                           static_cast<DWORD>(buffer.size()), path.c_str());
  return buffer.data();
}

bool ReadBool(const wchar_t* section, const wchar_t* key, bool fallback,
              const fs::path& path) {
  return GetPrivateProfileIntW(section, key, fallback ? 1 : 0, path.c_str()) != 0;
}

int ReadInt(const wchar_t* section, const wchar_t* key, int fallback,
            const fs::path& path) {
  return static_cast<int>(GetPrivateProfileIntW(section, key, fallback, path.c_str()));
}

bool WriteIni(const wchar_t* section, const wchar_t* key,
              std::wstring_view value, const fs::path& path) {
  std::wstring copy(value);
  return WritePrivateProfileStringW(section, key, copy.c_str(), path.c_str()) != FALSE;
}

struct TemporaryFile {
  fs::path path;
  ~TemporaryFile() { if (!path.empty()) DeleteFileW(path.c_str()); }
};

std::mutex& PersistenceMutex() {
  static std::mutex mutex;
  return mutex;
}

bool CreateTemporaryFile(const fs::path& directory, TemporaryFile& file) {
  GUID id{};
  wchar_t name[40]{};
  if (FAILED(CoCreateGuid(&id)) || !StringFromGUID2(id, name, 40)) return false;
  file.path = directory / (std::wstring(L".jiejiejie-") + name + L".tmp");
  HANDLE handle = CreateFileW(file.path.c_str(), GENERIC_WRITE, 0, nullptr,
      CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (handle == INVALID_HANDLE_VALUE) { file.path.clear(); return false; }
  return CloseHandle(handle) != FALSE;
}

bool WriteBytes(const fs::path& path, const BYTE* bytes, DWORD size) {
  HANDLE handle = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr,
      CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (handle == INVALID_HANDLE_VALUE) return false;
  DWORD written = 0;
  const bool ok = WriteFile(handle, bytes, size, &written, nullptr) &&
      written == size && FlushFileBuffers(handle);
  const bool closed = CloseHandle(handle) != FALSE;
  return ok && closed;
}

bool FlushFile(const fs::path& path) {
  HANDLE handle = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ,
      nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (handle == INVALID_HANDLE_VALUE) return false;
  const bool ok = FlushFileBuffers(handle) != FALSE;
  const bool closed = CloseHandle(handle) != FALSE;
  return ok && closed;
}

bool ReplaceAtomically(const fs::path& staged, const fs::path& destination) {
  return MoveFileExW(staged.c_str(), destination.c_str(),
      MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE;
}

bool StageApiKey(std::wstring_view key, const fs::path& directory, TemporaryFile& staged) {
  if (key.size() > MAXDWORD / sizeof(wchar_t)) return false;
  DATA_BLOB in{static_cast<DWORD>(key.size() * sizeof(wchar_t)),
               reinterpret_cast<BYTE*>(const_cast<wchar_t*>(key.data()))};
  DATA_BLOB out{};
  if (!CryptProtectData(&in, L"捷截桀 API key", nullptr, nullptr, nullptr,
                        CRYPTPROTECT_UI_FORBIDDEN, &out)) return false;
  const bool ok = CreateTemporaryFile(directory, staged) &&
      WriteBytes(staged.path, out.pbData, out.cbData);
  LocalFree(out.pbData);
  return ok;
}

std::wstring RandomToken() {
  std::random_device random;
  std::wostringstream value;
  for (int i = 0; i < 4; ++i) {
    value << std::hex << std::setw(8) << std::setfill(L'0') << random();
  }
  return value.str();
}

fs::path ExecutablePath() {
  std::vector<wchar_t> buffer(32768);
  DWORD size = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
  return fs::path(std::wstring(buffer.data(), size));
}

}  // namespace

fs::path Config::DataDirectory() {
  PWSTR raw = nullptr;
  fs::path result;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_CREATE, nullptr, &raw))) {
    const fs::path base(raw);
    result = base / kAppName;
    const fs::path legacy = base / L"FeatherShot";
    std::error_code migrationError;
    if (!fs::exists(result, migrationError) && fs::exists(legacy, migrationError)) {
      fs::create_directories(result, migrationError);
      for (const wchar_t* name : {L"settings.ini", L"secret.bin"}) {
        const fs::path source = legacy / name;
        if (fs::exists(source, migrationError)) {
          fs::copy_file(source, result / name, fs::copy_options::skip_existing, migrationError);
        }
      }
    }
    CoTaskMemFree(raw);
  } else {
    result = fs::temp_directory_path() / kAppName;
  }
  std::error_code ignored;
  fs::create_directories(result, ignored);
  return result;
}

fs::path Config::IniPath() { return DataDirectory() / L"settings.ini"; }

Config Config::Load() {
  Config config;
  auto path = IniPath();
  config.theme = ResolveThemeId(ReadIni(L"general", L"theme", L"ripple_glass", path));
  SetCurrentTheme(config.theme);
  config.launchAtLogin = ReadBool(L"general", L"launch_at_login", true, path);
  config.saveByDefault = ReadBool(L"capture", L"save_by_default", true, path);
  config.playSound = ReadBool(L"capture", L"play_sound", false, path);
  config.showCursor = ReadBool(L"capture", L"show_cursor", false, path);
  config.captureDirectory = ReadIni(L"capture", L"directory", L"", path);
  const int scrollEngineVersion = ReadInt(L"scroll", L"engine_version", 0, path);
  int scrollPages = ReadInt(L"scroll", L"max_pages", 50, path);
  // Version 1 wrote 12 as the default, which was too short for long pages.
  // Upgrade that untouched default once while preserving other user choices.
  if (scrollEngineVersion < 2 && scrollPages == 12) scrollPages = 50;
  config.scrollPages = std::clamp(scrollPages, 2, 500);
  config.scrollDelayMs = std::clamp(ReadInt(L"scroll", L"delay_ms", 220, path), 80, 2000);
  config.scrollWheelClicks = std::clamp(ReadInt(L"scroll", L"wheel_clicks", 6, path), 1, 20);
  config.localApiEnabled = ReadBool(L"api", L"enabled", true, path);
  config.apiPort = std::clamp(ReadInt(L"api", L"port", 37219, path), 1025, 65535);
  config.apiToken = ReadIni(L"api", L"token", L"", path);
  if (config.apiToken.empty()) config.apiToken = RandomToken();
  config.aiEndpoint = ReadIni(L"ai", L"endpoint", config.aiEndpoint.c_str(), path);
  config.aiProvider = ReadIni(L"ai", L"provider", L"custom", path);
  config.aiModel = ReadIni(L"ai", L"model", config.aiModel.c_str(), path);
  config.targetLanguage = ReadIni(L"ai", L"target_language", config.targetLanguage.c_str(), path);
  if (config.targetLanguage.find_first_not_of(L" \t\r\n") == std::wstring::npos)
    config.targetLanguage = L"简体中文";
  config.sourceLanguage = ReadIni(L"ai", L"source_language", L"auto", path);
  config.preferLocalOcr = ReadBool(L"ai", L"prefer_local_ocr", true, path);
  // Translation pins need OCR coordinates in order to erase and replace text
  // in-place. Keep reading the legacy flag, then migrate it to the layout-aware path.
  config.preferLocalOcr = true;
  config.ocrLanguage = NormalizeOcrLanguageTag(ReadIni(L"ai", L"ocr_language", L"", path));
  config.hotkeyRegion = ReadIni(L"hotkeys", L"region", L"PrtSc", path);
  config.hotkeyCopy = ReadIni(L"hotkeys", L"copy_only", L"Shift+PrtSc", path);
  config.hotkeyScroll = ReadIni(L"hotkeys", L"scroll", L"Ctrl+PrtSc", path);
  config.hotkeyWindow = ReadIni(L"hotkeys", L"window", L"Alt+PrtSc", path);
  config.hotkeyPin = ReadIni(L"hotkeys", L"pin", L"Ctrl+Shift+PrtSc", path);
  config.pinGroups = ReadIni(L"pins", L"groups", L"", path);
  config.Save();
  return config;
}

bool Config::Save() const {
  return SaveWithApiKey(L"") == ConfigSaveResult::Saved;
}

ConfigSaveResult Config::SaveWithApiKey(std::wstring_view key) const {
  return SaveWithApiKey(key, DataDirectory());
}

ConfigSaveResult Config::SaveWithApiKey(std::wstring_view key, const fs::path& saveDirectory) const {
  const std::lock_guard lock(PersistenceMutex());
  std::error_code error;
  const fs::path directory = fs::absolute(saveDirectory, error);
  if (error) return ConfigSaveResult::ConfigWriteFailed;
  fs::create_directories(directory, error);
  if (error) return ConfigSaveResult::ConfigWriteFailed;
  const fs::path path = directory / L"settings.ini";
  const DWORD attributes = GetFileAttributesW(path.c_str());
  const DWORD attributeError = attributes == INVALID_FILE_ATTRIBUTES ? GetLastError() : ERROR_SUCCESS;
  const bool existed = attributes != INVALID_FILE_ATTRIBUTES;
  if (!existed && attributeError != ERROR_FILE_NOT_FOUND && attributeError != ERROR_PATH_NOT_FOUND)
    return ConfigSaveResult::ConfigWriteFailed;
  TemporaryFile staged, previous, encrypted;
  if (!CreateTemporaryFile(directory, staged)) return ConfigSaveResult::ConfigWriteFailed;
  if (existed) {
    // Preserve comments and unknown keys when editing a configuration written by
    // a different version; never expose a partially rewritten live INI.
    if (!CopyFileW(path.c_str(), staged.path.c_str(), FALSE)) return ConfigSaveResult::ConfigWriteFailed;
  } else {
    const BYTE bom[]{0xff, 0xfe};
    if (!WriteBytes(staged.path, bom, sizeof(bom))) return ConfigSaveResult::ConfigWriteFailed;
  }
  if (!WriteIniFile(staged.path)) return ConfigSaveResult::ConfigWriteFailed;
  if (!key.empty()) {
    if (!StageApiKey(key, directory, encrypted)) return ConfigSaveResult::ApiKeyWriteFailed;
    if (existed && (!CreateTemporaryFile(directory, previous) ||
        !CopyFileW(path.c_str(), previous.path.c_str(), FALSE) || !FlushFile(previous.path)))
      return ConfigSaveResult::ConfigWriteFailed;
  }
  if (!ReplaceAtomically(staged.path, path)) return ConfigSaveResult::ConfigWriteFailed;
  if (key.empty() || ReplaceAtomically(encrypted.path, directory / L"secret.bin"))
    return ConfigSaveResult::Saved;

  // A failed key replacement leaves the old encrypted key intact. Restore the
  // matching INI before returning failure, so an old key cannot use a new host.
  const bool restored = existed ? ReplaceAtomically(previous.path, path)
      : DeleteFileW(path.c_str()) != FALSE;
  if (!restored) {
    // Retain the encrypted-free INI snapshot for manual recovery.
    previous.path.clear();
    return ConfigSaveResult::RollbackFailed;
  }
  return ConfigSaveResult::ApiKeyWriteFailed;
}

bool Config::WriteIniFile(const fs::path& path) const {
  bool ok = true;
  auto wb = [&](const wchar_t* s, const wchar_t* k, bool v) {
    ok &= WriteIni(s, k, v ? L"1" : L"0", path);
  };
  auto wi = [&](const wchar_t* s, const wchar_t* k, int v) {
    ok &= WriteIni(s, k, std::to_wstring(v), path);
  };
  ok &= WriteIni(L"general", L"theme", theme.empty() ? L"ripple_glass" : theme, path);
  wb(L"general", L"launch_at_login", launchAtLogin);
  wb(L"capture", L"save_by_default", saveByDefault);
  wb(L"capture", L"play_sound", playSound);
  wb(L"capture", L"show_cursor", showCursor);
  ok &= WriteIni(L"capture", L"directory", captureDirectory, path);
  wi(L"scroll", L"max_pages", scrollPages);
  wi(L"scroll", L"engine_version", 2);
  wi(L"scroll", L"delay_ms", scrollDelayMs);
  wi(L"scroll", L"wheel_clicks", scrollWheelClicks);
  wb(L"api", L"enabled", localApiEnabled);
  wi(L"api", L"port", apiPort);
  ok &= WriteIni(L"api", L"token", apiToken, path);
  ok &= WriteIni(L"ai", L"endpoint", aiEndpoint, path);
  ok &= WriteIni(L"ai", L"provider", aiProvider, path);
  ok &= WriteIni(L"ai", L"model", aiModel, path);
  ok &= WriteIni(L"ai", L"target_language", targetLanguage, path);
  ok &= WriteIni(L"ai", L"source_language", sourceLanguage, path);
  wb(L"ai", L"prefer_local_ocr", preferLocalOcr);
  ok &= WriteIni(L"ai", L"ocr_language", ocrLanguage, path);
  ok &= WriteIni(L"hotkeys", L"region", hotkeyRegion, path);
  ok &= WriteIni(L"hotkeys", L"copy_only", hotkeyCopy, path);
  ok &= WriteIni(L"hotkeys", L"scroll", hotkeyScroll, path);
  ok &= WriteIni(L"hotkeys", L"window", hotkeyWindow, path);
  ok &= WriteIni(L"hotkeys", L"pin", hotkeyPin, path);
  ok &= WriteIni(L"pins", L"groups", pinGroups, path);
  // A profile-cache flush returns zero even on success; validate the individual
  // writes above and the actual file flush instead.
  WritePrivateProfileStringW(nullptr, nullptr, nullptr, path.c_str());
  return ok && FlushFile(path);
}

std::wstring Config::LoadApiKey() const {
  const fs::path path = DataDirectory() / L"secret.bin";
  std::ifstream input(path, std::ios::binary);
  if (!input) return {};
  std::vector<uint8_t> encrypted((std::istreambuf_iterator<char>(input)), {});
  if (encrypted.empty()) return {};
  DATA_BLOB in{static_cast<DWORD>(encrypted.size()), encrypted.data()};
  DATA_BLOB out{};
  if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr,
                          CRYPTPROTECT_UI_FORBIDDEN, &out)) return {};
  std::wstring result(reinterpret_cast<wchar_t*>(out.pbData), out.cbData / sizeof(wchar_t));
  LocalFree(out.pbData);
  return result;
}

bool Config::SaveApiKey(std::wstring_view key) const {
  const std::lock_guard lock(PersistenceMutex());
  const fs::path directory = DataDirectory();
  TemporaryFile staged;
  return StageApiKey(key, directory, staged) &&
      ReplaceAtomically(staged.path, directory / L"secret.bin");
}

bool Config::ApplyAutorun(bool enabled) const {
  HKEY key{};
  if (RegCreateKeyExW(HKEY_CURRENT_USER,
      L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, nullptr, 0,
      KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS) return false;
  const std::wstring command = QuoteArg(ExecutablePath().wstring()) + L" --background";
  LSTATUS status = enabled
    ? RegSetValueExW(key, kAppName, 0, REG_SZ,
        reinterpret_cast<const BYTE*>(command.c_str()),
        static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t)))
    : RegDeleteValueW(key, kAppName);
  RegDeleteValueW(key, L"FeatherShot");
  RegCloseKey(key);
  return status == ERROR_SUCCESS || (!enabled && status == ERROR_FILE_NOT_FOUND);
}

bool Config::RegisterUrlProtocol() const {
  HKEY key{};
  const std::wstring root = L"Software\\Classes\\feathershot";
  if (RegCreateKeyExW(HKEY_CURRENT_USER, root.c_str(), 0, nullptr, 0,
                      KEY_WRITE, nullptr, &key, nullptr) != ERROR_SUCCESS) return false;
  const wchar_t description[] = L"URL:捷截桀 Protocol";
  const wchar_t empty[] = L"";
  RegSetValueExW(key, nullptr, 0, REG_SZ, reinterpret_cast<const BYTE*>(description), sizeof(description));
  RegSetValueExW(key, L"URL Protocol", 0, REG_SZ, reinterpret_cast<const BYTE*>(empty), sizeof(empty));
  RegCloseKey(key);
  const std::wstring commandKey = root + L"\\shell\\open\\command";
  if (RegCreateKeyExW(HKEY_CURRENT_USER, commandKey.c_str(), 0, nullptr, 0,
                      KEY_WRITE, nullptr, &key, nullptr) != ERROR_SUCCESS) return false;
  const std::wstring command = QuoteArg(ExecutablePath().wstring()) + L" \"%1\"";
  const LSTATUS status = RegSetValueExW(key, nullptr, 0, REG_SZ,
      reinterpret_cast<const BYTE*>(command.c_str()),
      static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t)));
  RegCloseKey(key);
  return status == ERROR_SUCCESS;
}

}  // namespace feather
