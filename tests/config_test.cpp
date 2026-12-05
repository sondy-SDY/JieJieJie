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
      (L"JieJieJie-config-test-" + std::to_wstring(GetCurrentProcessId()) +
       L"-" + std::to_wstring(GetTickCount64()));
  ~TestDirectory() { std::error_code error; fs::remove_all(path, error); }
};

struct FileLock {
  HANDLE handle;
  explicit FileLock(const fs::path& path) : handle(CreateFileW(path.c_str(),
      GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr)) {}
  ~FileLock() { if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle); }
};
}

int wmain() {
  TestDirectory directory;
  // Every operation receives this disposable path; no default Config I/O is used.
  const fs::path ini = directory.path / L"settings.ini";
  const fs::path secret = directory.path / L"secret.bin";
  Config config;
  config.aiEndpoint = L"https://original.example/v1/chat/completions";
  config.captureDirectory = L"C:\\截图测试";
  bool ok = Expect(config.SaveWithApiKey(L"test-original-key", directory.path) ==
      ConfigSaveResult::Saved, "initial combined save");
  if (!ok) return 1;
  ok &= Expect(KeyEquals(secret, L"test-original-key"), "encrypted key round trip");
  const auto originalKey = ReadBytes(secret);
  const auto initialIni = ReadBytes(ini);
  ok &= Expect(initialIni.size() > 2 && initialIni[0] == 0xff && initialIni[1] == 0xfe,
      "new INI uses UTF-16 for Unicode paths");
  wchar_t unicodePath[256]{};
  GetPrivateProfileStringW(L"capture", L"directory", L"", unicodePath, 256, ini.c_str());
  ok &= Expect(config.captureDirectory == unicodePath, "Unicode directory preserved");
  ok &= Expect(WritePrivateProfileStringW(L"future", L"unknown", L"preserved", ini.c_str()) != FALSE,
      "seed unknown setting");
  WritePrivateProfileStringW(nullptr, nullptr, nullptr, ini.c_str());
  config.aiModel = L"updated-model";
  ok &= Expect(config.SaveWithApiKey(L"", directory.path) == ConfigSaveResult::Saved,
      "blank key saves settings");
  ok &= Expect(ReadBytes(secret) == originalKey, "blank key preserves encrypted bytes");
  wchar_t unknown[32]{};
  GetPrivateProfileStringW(L"future", L"unknown", L"", unknown, 32, ini.c_str());
  ok &= Expect(std::wstring(unknown) == L"preserved", "unknown INI field preserved");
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
