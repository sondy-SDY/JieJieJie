#include "config.h"
#include "i18n.h"
#include <dpapi.h>
#include <cstdio>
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
  file.path = directory / (std::wstring(L".jjj-") + name + L".tmp");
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
  if (!CryptProtectData(&in, L"JJJ API key", nullptr, nullptr, nullptr,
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

std::wstring SerializeColorHistory(const std::vector<COLORREF>& colors) {
  std::wstring out;
  const size_t limit = std::min<size_t>(colors.size(), 16);
  for (size_t i = 0; i < limit; ++i) {
    if (i) out.push_back(L',');
    wchar_t hex[16]{};
    swprintf_s(hex, L"#%02X%02X%02X",
               GetRValue(colors[i]), GetGValue(colors[i]), GetBValue(colors[i]));
    out += hex;
  }
  return out;
}

std::vector<COLORREF> ParseColorHistory(std::wstring_view serialized) {
  std::vector<COLORREF> result;
  size_t pos = 0;
  while (pos < serialized.size() && result.size() < 16) {
    const size_t comma = serialized.find(L',', pos);
    std::wstring_view part = serialized.substr(
        pos, comma == std::wstring_view::npos ? serialized.size() - pos : comma - pos);
    while (!part.empty() && std::iswspace(part.front())) part.remove_prefix(1);
    while (!part.empty() && std::iswspace(part.back())) part.remove_suffix(1);
    if (!part.empty() && part.front() == L'#') part.remove_prefix(1);
    if (part.size() == 6) {
      unsigned int rgb = 0;
      std::wstring copy(part);
      if (swscanf_s(copy.c_str(), L"%x", &rgb) == 1) {
        result.push_back(RGB((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF));
      }
    }
    if (comma == std::wstring_view::npos) break;
    pos = comma + 1;
  }
  return result;
}

bool RegisterSingleProtocol(const std::wstring& scheme, const wchar_t* description) {
  HKEY key{};
  const std::wstring root = L"Software\\Classes\\" + scheme;
  if (RegCreateKeyExW(HKEY_CURRENT_USER, root.c_str(), 0, nullptr, 0,
                      KEY_WRITE, nullptr, &key, nullptr) != ERROR_SUCCESS) return false;
  const wchar_t empty[] = L"";
  RegSetValueExW(key, nullptr, 0, REG_SZ,
                 reinterpret_cast<const BYTE*>(description),
                 static_cast<DWORD>((wcslen(description) + 1) * sizeof(wchar_t)));
  RegSetValueExW(key, L"URL Protocol", 0, REG_SZ,
                 reinterpret_cast<const BYTE*>(empty), sizeof(empty));
  RegCloseKey(key);
  const std::wstring commandKey = root + L"\\shell\\open\\command";
  if (RegCreateKeyExW(HKEY_CURRENT_USER, commandKey.c_str(), 0, nullptr, 0,
                      KEY_WRITE, nullptr, &key, nullptr) != ERROR_SUCCESS) return false;
  const std::wstring command = QuoteArg(ExecutableFilePath().wstring()) + L" \"%1\"";
  const LSTATUS status = RegSetValueExW(key, nullptr, 0, REG_SZ,
      reinterpret_cast<const BYTE*>(command.c_str()),
      static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t)));
  RegCloseKey(key);
  return status == ERROR_SUCCESS;
}

std::wstring NormalizeExportFormat(std::wstring value) {
  std::transform(value.begin(), value.end(), value.begin(),
                 [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
  if (value == L"jpeg" || value == L"jpg") return L"jpg";
  if (value == L"bmp") return L"bmp";
  if (value == L"tif" || value == L"tiff") return L"tiff";
  return L"png";
}

std::wstring NormalizeRecordFormat(std::wstring value) {
  std::transform(value.begin(), value.end(), value.begin(),
                 [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
  return value == L"mp4" ? L"mp4" : L"gif";
}

}  // namespace

void Config::AddColorToHistory(COLORREF color) {
  colorHistory.erase(std::remove(colorHistory.begin(), colorHistory.end(), color),
                     colorHistory.end());
  colorHistory.insert(colorHistory.begin(), color);
  if (colorHistory.size() > 16) colorHistory.resize(16);
}

std::wstring Config::EffectiveThemeId() const {
  return ResolveThemeId(theme, themeFollowSystem);
}

bool Config::EffectiveReducedMotion() const {
  return reducedMotion || IsSystemReducedMotionEnabled();
}

bool Config::MigrateLegacyDirectory(const fs::path& targetDir, const fs::path& legacyDir) {
  std::error_code ec;
  if (fs::exists(targetDir / L"settings.ini", ec)) return false;
  if (!fs::exists(legacyDir, ec)) return false;
  fs::create_directories(targetDir, ec);
  if (ec) return false;
  bool migratedAny = false;
  for (const wchar_t* name : {L"settings.ini", L"secret.bin"}) {
    const fs::path source = legacyDir / name;
    if (fs::exists(source, ec)) {
      if (fs::copy_file(source, targetDir / name, fs::copy_options::skip_existing, ec)) {
        migratedAny = true;
      }
      ec.clear();
    }
  }
  return migratedAny;
}

fs::path Config::DataDirectory() {
  PWSTR raw = nullptr;
  fs::path result;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_CREATE, nullptr, &raw))) {
    const fs::path base(raw);
    result = base / kAppName;
    // Non-destructive first-run migration: prefer 捷截桀 (v0.5), then FeatherShot (v0.3/0.4).
    if (!MigrateLegacyDirectory(result, base / kLegacyAppName)) {
      MigrateLegacyDirectory(result, base / L"FeatherShot");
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

Config Config::LoadFrom(const fs::path& directory) {
  Config config;
  const fs::path path = directory / L"settings.ini";

  // General & Appearance
  config.language = FormatLangCode(ParseLangCode(ReadIni(L"general", L"language", L"auto", path)));
  config.themeFollowSystem = ReadBool(L"general", L"theme_follow_system", false, path);
  config.theme = ResolveThemeId(ReadIni(L"general", L"theme", L"aurora_purple", path));
  config.launchAtLogin = ReadBool(L"general", L"launch_at_login", true, path);
  config.reducedMotion = ReadBool(L"general", L"reduced_motion", false, path);

  // Capture & Export
  config.saveByDefault = ReadBool(L"capture", L"save_by_default", true, path);
  config.playSound = ReadBool(L"capture", L"play_sound", false, path);
  config.showCursor = ReadBool(L"capture", L"show_cursor", false, path);
  config.defaultEditStage = ReadBool(L"capture", L"default_edit_stage", false, path);
  config.captureDirectory = ReadIni(L"capture", L"directory", L"", path);
  config.exportFormat = NormalizeExportFormat(ReadIni(L"capture", L"export_format", L"png", path));
  config.jpegQuality = std::clamp(ReadInt(L"capture", L"jpeg_quality", 92, path), 1, 100);
  config.filenameTemplate = ReadIni(L"capture", L"filename_template",
                                    L"JJJ_{yyyy}-{MM}-{dd}_{HH}-{mm}-{ss}", path);
  if (config.filenameTemplate.empty()) {
    config.filenameTemplate = L"JJJ_{yyyy}-{MM}-{dd}_{HH}-{mm}-{ss}";
  }
  config.delaySeconds = std::clamp(ReadInt(L"capture", L"delay_seconds", 3, path), 1, 30);

  // Scroll Capture
  const int scrollEngineVersion = ReadInt(L"scroll", L"engine_version", 0, path);
  int scrollPages = ReadInt(L"scroll", L"max_pages", 50, path);
  if (scrollEngineVersion < 2 && scrollPages == 12) scrollPages = 50;
  config.scrollPages = std::clamp(scrollPages, 2, 500);
  config.scrollDelayMs = std::clamp(ReadInt(L"scroll", L"delay_ms", 220, path), 80, 2000);
  config.scrollWheelClicks = std::clamp(ReadInt(L"scroll", L"wheel_clicks", 6, path), 1, 20);

  // Recording
  config.recordFormat = NormalizeRecordFormat(ReadIni(L"recording", L"format", L"gif", path));
  config.recordFps = std::clamp(ReadInt(L"recording", L"fps", 15, path), 5, 30);
  config.recordIncludeCursor = ReadBool(L"recording", L"include_cursor", true, path);
  config.recordMaxSeconds = std::clamp(ReadInt(L"recording", L"max_seconds", 60, path), 5, 600);

  // Local API
  config.localApiEnabled = ReadBool(L"api", L"enabled", true, path);
  config.apiPort = std::clamp(ReadInt(L"api", L"port", 37219, path), 1025, 65535);
  config.apiToken = ReadIni(L"api", L"token", L"", path);
  if (config.apiToken.empty()) config.apiToken = RandomToken();

  // AI & OCR
  config.aiEndpoint = ReadIni(L"ai", L"endpoint", config.aiEndpoint.c_str(), path);
  config.aiProvider = ReadIni(L"ai", L"provider", L"custom", path);
  config.aiModel = ReadIni(L"ai", L"model", config.aiModel.c_str(), path);
  config.targetLanguage = ReadIni(L"ai", L"target_language", config.targetLanguage.c_str(), path);
  if (config.targetLanguage.find_first_not_of(L" \t\r\n") == std::wstring::npos) {
    config.targetLanguage = L"简体中文";
  }
  config.sourceLanguage = ReadIni(L"ai", L"source_language", L"auto", path);
  config.preferLocalOcr = ReadBool(L"ai", L"prefer_local_ocr", true, path);
  config.preferLocalOcr = true;
  config.ocrLanguage = NormalizeOcrLanguageTag(ReadIni(L"ai", L"ocr_language", L"", path));
  config.aiVisionPromptCustom = ReadIni(L"ai", L"vision_prompt_custom", L"", path);
  config.aiVisionPresetsSerialized = ReadIni(L"ai", L"vision_presets", L"", path);

  // History
  config.historyEnabled = ReadBool(L"history", L"enabled", true, path);
  config.historyIncognito = ReadBool(L"history", L"incognito", false, path);
  config.historyMaxItems = std::clamp(ReadInt(L"history", L"max_items", 200, path), 10, 5000);
  config.historyRetentionDays = std::clamp(ReadInt(L"history", L"retention_days", 30, path), 0, 3650);

  // Pinboard
  config.pinGroups = ReadIni(L"pins", L"groups", L"", path);
  config.pinRestoreSession = ReadBool(L"pins", L"restore_session", false, path);
  config.pinShowHoverBar = ReadBool(L"pins", L"show_hover_bar", true, path);
  config.pinDefaultShadow = ReadBool(L"pins", L"default_shadow", true, path);

  // Beautifier
  config.beautifyBackgroundId = ReadIni(L"beautifier", L"background_id", L"aurora_mesh", path);
  config.beautifyPadding = std::clamp(ReadInt(L"beautifier", L"padding", 48, path), 0, 160);
  config.beautifyCornerRadius = std::clamp(ReadInt(L"beautifier", L"corner_radius", 14, path), 0, 32);
  config.beautifyShadowIntensity = std::clamp(ReadInt(L"beautifier", L"shadow_intensity", 65, path), 0, 100);
  config.beautifyInset = std::clamp(ReadInt(L"beautifier", L"inset", 0, path), 0, 24);
  config.beautifyChrome = ReadIni(L"beautifier", L"chrome", L"macos", path);
  config.beautifyAspectRatio = ReadIni(L"beautifier", L"aspect_ratio", L"auto", path);
  config.beautifyWatermarkEnabled = ReadBool(L"beautifier", L"watermark_enabled", false, path);
  config.beautifyWatermarkText = ReadIni(L"beautifier", L"watermark_text", L"JJJ", path);
  config.beautifyWatermarkOpacity = std::clamp(ReadInt(L"beautifier", L"watermark_opacity", 35, path), 5, 100);
  config.beautifyWatermarkCorner = std::clamp(ReadInt(L"beautifier", L"watermark_corner", 3, path), 0, 3);

  // Annotation / Color palette
  config.colorHistory = ParseColorHistory(ReadIni(L"annotation", L"color_history", L"", path));

  // Hotkeys
  config.hotkeyRegion = ReadIni(L"hotkeys", L"region", L"PrtSc", path);
  config.hotkeyCopy = ReadIni(L"hotkeys", L"copy_only", L"Shift+PrtSc", path);
  config.hotkeyScroll = ReadIni(L"hotkeys", L"scroll", L"Ctrl+PrtSc", path);
  config.hotkeyWindow = ReadIni(L"hotkeys", L"window", L"Alt+PrtSc", path);
  config.hotkeyPin = ReadIni(L"hotkeys", L"pin", L"Ctrl+Shift+PrtSc", path);
  config.hotkeyRepeatLast = ReadIni(L"hotkeys", L"repeat_last", L"Ctrl+Alt+PrtSc", path);
  config.hotkeyOcr = ReadIni(L"hotkeys", L"ocr", L"", path);
  config.hotkeyRecord = ReadIni(L"hotkeys", L"record", L"", path);
  config.hotkeyPinClipboard = ReadIni(L"hotkeys", L"pin_clipboard", L"", path);
  config.hotkeyToggleGhostPins = ReadIni(L"hotkeys", L"toggle_ghost_pins", L"", path);
  config.hotkeyHistoryGallery = ReadIni(L"hotkeys", L"history_gallery", L"", path);
  config.hotkeyColorPicker = ReadIni(L"hotkeys", L"color_picker", L"", path);

  return config;
}

Config Config::Load() {
  Config config = LoadFrom(DataDirectory());
  SetLanguage(config.language);
  SetCurrentTheme(config.EffectiveThemeId());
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

  const bool restored = existed ? ReplaceAtomically(previous.path, path)
      : DeleteFileW(path.c_str()) != FALSE;
  if (!restored) {
    previous.path.clear();
    return ConfigSaveResult::RollbackFailed;
  }
  return ConfigSaveResult::ApiKeyWriteFailed;
}

bool Config::SavePinGroupsAtomic(std::wstring_view serializedGroups, const fs::path& directory) {
  const std::lock_guard lock(PersistenceMutex());
  std::error_code error;
  const fs::path targetDir = fs::absolute(directory.empty() ? DataDirectory() : directory, error);
  if (error) return false;
  fs::create_directories(targetDir, error);
  if (error) return false;
  const fs::path path = targetDir / L"settings.ini";
  const DWORD attributes = GetFileAttributesW(path.c_str());
  const bool existed = attributes != INVALID_FILE_ATTRIBUTES;
  TemporaryFile staged;
  if (!CreateTemporaryFile(targetDir, staged)) return false;
  if (existed) {
    if (!CopyFileW(path.c_str(), staged.path.c_str(), FALSE)) return false;
  } else {
    const BYTE bom[]{0xff, 0xfe};
    if (!WriteBytes(staged.path, bom, sizeof(bom))) return false;
  }
  if (!WriteIni(L"pins", L"groups", serializedGroups, staged.path)) return false;
  WritePrivateProfileStringW(nullptr, nullptr, nullptr, staged.path.c_str());
  if (!FlushFile(staged.path)) return false;
  return ReplaceAtomically(staged.path, path);
}

bool Config::WriteIniFile(const fs::path& path) const {
  bool ok = true;
  auto wb = [&](const wchar_t* s, const wchar_t* k, bool v) {
    ok &= WriteIni(s, k, v ? L"1" : L"0", path);
  };
  auto wi = [&](const wchar_t* s, const wchar_t* k, int v) {
    ok &= WriteIni(s, k, std::to_wstring(v), path);
  };

  // General & Appearance
  ok &= WriteIni(L"general", L"language", language.empty() ? L"auto" : language, path);
  ok &= WriteIni(L"general", L"theme", theme.empty() ? L"aurora_purple" : theme, path);
  wb(L"general", L"theme_follow_system", themeFollowSystem);
  wb(L"general", L"launch_at_login", launchAtLogin);
  wb(L"general", L"reduced_motion", reducedMotion);

  // Capture & Export
  wb(L"capture", L"save_by_default", saveByDefault);
  wb(L"capture", L"play_sound", playSound);
  wb(L"capture", L"show_cursor", showCursor);
  wb(L"capture", L"default_edit_stage", defaultEditStage);
  ok &= WriteIni(L"capture", L"directory", captureDirectory, path);
  ok &= WriteIni(L"capture", L"export_format", exportFormat.empty() ? L"png" : exportFormat, path);
  wi(L"capture", L"jpeg_quality", std::clamp(jpegQuality, 1, 100));
  ok &= WriteIni(L"capture", L"filename_template",
                 filenameTemplate.empty() ? L"JJJ_{yyyy}-{MM}-{dd}_{HH}-{mm}-{ss}" : filenameTemplate, path);
  wi(L"capture", L"delay_seconds", std::clamp(delaySeconds, 1, 30));

  // Scroll
  wi(L"scroll", L"max_pages", scrollPages);
  wi(L"scroll", L"engine_version", 2);
  wi(L"scroll", L"delay_ms", scrollDelayMs);
  wi(L"scroll", L"wheel_clicks", scrollWheelClicks);

  // Recording
  ok &= WriteIni(L"recording", L"format", recordFormat.empty() ? L"gif" : recordFormat, path);
  wi(L"recording", L"fps", std::clamp(recordFps, 5, 30));
  wb(L"recording", L"include_cursor", recordIncludeCursor);
  wi(L"recording", L"max_seconds", std::clamp(recordMaxSeconds, 5, 600));

  // Local API
  wb(L"api", L"enabled", localApiEnabled);
  wi(L"api", L"port", apiPort);
  ok &= WriteIni(L"api", L"token", apiToken, path);

  // AI & OCR
  ok &= WriteIni(L"ai", L"endpoint", aiEndpoint, path);
  ok &= WriteIni(L"ai", L"provider", aiProvider, path);
  ok &= WriteIni(L"ai", L"model", aiModel, path);
  ok &= WriteIni(L"ai", L"target_language", targetLanguage, path);
  ok &= WriteIni(L"ai", L"source_language", sourceLanguage, path);
  wb(L"ai", L"prefer_local_ocr", preferLocalOcr);
  ok &= WriteIni(L"ai", L"ocr_language", ocrLanguage, path);
  ok &= WriteIni(L"ai", L"vision_prompt_custom", aiVisionPromptCustom, path);
  ok &= WriteIni(L"ai", L"vision_presets", aiVisionPresetsSerialized, path);

  // History
  wb(L"history", L"enabled", historyEnabled);
  wb(L"history", L"incognito", historyIncognito);
  wi(L"history", L"max_items", std::clamp(historyMaxItems, 10, 5000));
  wi(L"history", L"retention_days", std::clamp(historyRetentionDays, 0, 3650));

  // Pinboard
  ok &= WriteIni(L"pins", L"groups", pinGroups, path);
  wb(L"pins", L"restore_session", pinRestoreSession);
  wb(L"pins", L"show_hover_bar", pinShowHoverBar);
  wb(L"pins", L"default_shadow", pinDefaultShadow);

  // Beautifier
  ok &= WriteIni(L"beautifier", L"background_id", beautifyBackgroundId, path);
  wi(L"beautifier", L"padding", std::clamp(beautifyPadding, 0, 160));
  wi(L"beautifier", L"corner_radius", std::clamp(beautifyCornerRadius, 0, 32));
  wi(L"beautifier", L"shadow_intensity", std::clamp(beautifyShadowIntensity, 0, 100));
  wi(L"beautifier", L"inset", std::clamp(beautifyInset, 0, 24));
  ok &= WriteIni(L"beautifier", L"chrome", beautifyChrome, path);
  ok &= WriteIni(L"beautifier", L"aspect_ratio", beautifyAspectRatio, path);
  wb(L"beautifier", L"watermark_enabled", beautifyWatermarkEnabled);
  ok &= WriteIni(L"beautifier", L"watermark_text", beautifyWatermarkText, path);
  wi(L"beautifier", L"watermark_opacity", std::clamp(beautifyWatermarkOpacity, 5, 100));
  wi(L"beautifier", L"watermark_corner", std::clamp(beautifyWatermarkCorner, 0, 3));

  // Annotation
  ok &= WriteIni(L"annotation", L"color_history", SerializeColorHistory(colorHistory), path);

  // Hotkeys
  ok &= WriteIni(L"hotkeys", L"region", hotkeyRegion, path);
  ok &= WriteIni(L"hotkeys", L"copy_only", hotkeyCopy, path);
  ok &= WriteIni(L"hotkeys", L"scroll", hotkeyScroll, path);
  ok &= WriteIni(L"hotkeys", L"window", hotkeyWindow, path);
  ok &= WriteIni(L"hotkeys", L"pin", hotkeyPin, path);
  ok &= WriteIni(L"hotkeys", L"repeat_last", hotkeyRepeatLast, path);
  ok &= WriteIni(L"hotkeys", L"ocr", hotkeyOcr, path);
  ok &= WriteIni(L"hotkeys", L"record", hotkeyRecord, path);
  ok &= WriteIni(L"hotkeys", L"pin_clipboard", hotkeyPinClipboard, path);
  ok &= WriteIni(L"hotkeys", L"toggle_ghost_pins", hotkeyToggleGhostPins, path);
  ok &= WriteIni(L"hotkeys", L"history_gallery", hotkeyHistoryGallery, path);
  ok &= WriteIni(L"hotkeys", L"color_picker", hotkeyColorPicker, path);

  WritePrivateProfileStringW(nullptr, nullptr, nullptr, path.c_str());
  return ok && FlushFile(path);
}

std::wstring Config::LoadApiKey(const fs::path& directory) const {
  const fs::path path = directory / L"secret.bin";
  std::ifstream input(path, std::ios::binary);
  if (!input) return {};
  std::vector<uint8_t> encrypted((std::istreambuf_iterator<char>(input)), {});
  if (encrypted.empty()) return {};
  DATA_BLOB in{static_cast<DWORD>(encrypted.size()), encrypted.data()};
  DATA_BLOB out{};
  if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr,
                          CRYPTPROTECT_UI_FORBIDDEN, &out)) return {};
  std::wstring result(reinterpret_cast<wchar_t*>(out.pbData), out.cbData / sizeof(wchar_t));
  SecureZeroMemory(out.pbData, out.cbData);
  LocalFree(out.pbData);
  return result;
}

std::wstring Config::LoadApiKey() const {
  return LoadApiKey(DataDirectory());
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
  const std::wstring command = QuoteArg(ExecutableFilePath().wstring()) + L" --background";
  LSTATUS status = enabled
    ? RegSetValueExW(key, kAppName, 0, REG_SZ,
        reinterpret_cast<const BYTE*>(command.c_str()),
        static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t)))
    : RegDeleteValueW(key, kAppName);
  RegDeleteValueW(key, kLegacyAppName);
  RegDeleteValueW(key, L"FeatherShot");
  RegCloseKey(key);
  return status == ERROR_SUCCESS || (!enabled && status == ERROR_FILE_NOT_FOUND);
}

bool Config::RegisterUrlProtocol() const {
  const bool jjjOk = RegisterSingleProtocol(L"jjj", L"URL:JJJ Protocol");
  const bool legacyOk = RegisterSingleProtocol(L"feathershot", L"URL:JJJ Legacy Protocol");
  return jjjOk && legacyOk;
}

}  // namespace feather
