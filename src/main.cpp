#include "app.h"
#include <gdiplus.h>

using namespace feather;

namespace {

bool StartsWithInsensitive(std::wstring_view text, std::wstring_view prefix) {
  if (text.size() < prefix.size()) return false;
  return _wcsnicmp(text.data(), prefix.data(), prefix.size()) == 0;
}

std::wstring ToLowerWide(std::wstring_view value) {
  std::wstring out;
  out.reserve(value.size());
  for (wchar_t ch : value) out.push_back(static_cast<wchar_t>(std::towlower(ch)));
  return out;
}

bool IsValidCaptureModeArg(std::wstring_view arg) {
  const std::wstring m = ToLowerWide(arg);
  return m == L"region" || m == L"window" || m == L"fullscreen" || m == L"full" ||
         m == L"scroll" || m == L"pin" || m == L"translate" || m == L"ocr" ||
         m == L"record" || m == L"freehand" || m == L"ellipse";
}

std::wstring UrlEncodeQueryValue(std::wstring_view value) {
  const std::string utf8 = WideToUtf8(value);
  std::wstring out;
  out.reserve(utf8.size());
  constexpr wchar_t kHex[] = L"0123456789ABCDEF";
  for (unsigned char ch : utf8) {
    const bool safe = (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
                      (ch >= '0' && ch <= '9') || ch == '-' || ch == '_' ||
                      ch == '.' || ch == '~';
    if (safe) {
      out.push_back(static_cast<wchar_t>(ch));
    } else {
      out.push_back(L'%');
      out.push_back(kHex[(ch >> 4) & 0xF]);
      out.push_back(kHex[ch & 0xF]);
    }
  }
  return out;
}

int ParseDelaySeconds(std::wstring_view raw) {
  if (raw.empty() || raw.size() > 6) return 0;
  int val = 0;
  for (wchar_t ch : raw) {
    if (ch < L'0' || ch > L'9') return 0;
    val = val * 10 + (ch - L'0');
    if (val > 30) return 30;
  }
  return std::clamp(val, 0, 30);
}

std::vector<std::wstring> ParseCommandLineToUrls(int argc, LPWSTR* argv) {
  std::vector<std::wstring> commands;
  bool wantsCapture = false;
  std::wstring captureMode = L"region";
  bool temporary = false;
  bool editStage = false;
  int delaySeconds = 0;

  auto consumeValue = [&](int& i, std::wstring_view arg, std::wstring_view flagPrefix)
      -> std::optional<std::wstring> {
    if (arg.size() > flagPrefix.size() && arg[flagPrefix.size()] == L'=') {
      return std::wstring(arg.substr(flagPrefix.size() + 1));
    }
    if (i + 1 < argc) {
      std::wstring_view next(argv[i + 1]);
      if (!next.empty() && next.rfind(L"--", 0) != 0) {
        ++i;
        return std::wstring(next);
      }
    }
    return std::nullopt;
  };

  for (int i = 1; i < argc; ++i) {
    const std::wstring_view raw(argv[i]);
    if (raw.empty()) continue;

    if (StartsWithInsensitive(raw, L"jjj://") ||
        StartsWithInsensitive(raw, L"feathershot://")) {
      commands.emplace_back(raw);
      continue;
    }

    const std::wstring lower = ToLowerWide(raw);

    if (lower == L"--background" || lower == L"-b") {
      continue;
    }

    if (lower == L"--capture" || lower.rfind(L"--capture=", 0) == 0) {
      wantsCapture = true;
      if (auto val = consumeValue(i, raw, L"--capture")) {
        if (IsValidCaptureModeArg(*val)) {
          captureMode = ToLowerWide(*val);
        } else if (lower == L"--capture") {
          // Not a valid mode token; do not eat an unrelated argument.
          --i;
        }
      }
      continue;
    }

    if (lower == L"--temporary" || lower == L"--copy-only" || lower == L"--copy_only") {
      wantsCapture = true;
      temporary = true;
      continue;
    }

    if (lower == L"--edit") {
      wantsCapture = true;
      editStage = true;
      continue;
    }

    if (lower == L"--delay" || lower.rfind(L"--delay=", 0) == 0) {
      wantsCapture = true;
      if (auto val = consumeValue(i, raw, L"--delay")) {
        delaySeconds = ParseDelaySeconds(*val);
      }
      continue;
    }

    if (lower == L"--ocr") {
      wantsCapture = true;
      captureMode = L"ocr";
      temporary = true;
      continue;
    }

    if (lower == L"--repeat" || lower == L"--repeat-last" || lower == L"--repeat_last") {
      commands.emplace_back(L"jjj://repeat");
      continue;
    }

    if (lower == L"--pin-clipboard" || lower == L"--pin_clipboard") {
      commands.emplace_back(L"jjj://pin-clipboard");
      continue;
    }

    if (lower == L"--history") {
      commands.emplace_back(L"jjj://history");
      continue;
    }

    if (lower == L"--settings") {
      commands.emplace_back(L"jjj://settings");
      continue;
    }

    if (lower == L"--lang" || lower.rfind(L"--lang=", 0) == 0) {
      if (auto val = consumeValue(i, raw, L"--lang"); val && !val->empty()) {
        commands.push_back(L"jjj://lang?value=" + UrlEncodeQueryValue(*val));
      }
      continue;
    }

    if (lower == L"--theme" || lower.rfind(L"--theme=", 0) == 0) {
      if (auto val = consumeValue(i, raw, L"--theme"); val && !val->empty()) {
        commands.push_back(L"jjj://theme?id=" + UrlEncodeQueryValue(*val));
      }
      continue;
    }
  }

  if (wantsCapture) {
    if (captureMode == L"ocr" && !editStage && delaySeconds == 0) {
      commands.emplace_back(L"jjj://ocr");
    } else {
      std::wstring url = L"jjj://capture?mode=" + captureMode;
      if (temporary) url += L"&temporary=1";
      if (editStage) url += L"&edit=1";
      if (delaySeconds > 0) url += L"&delay=" + std::to_wstring(delaySeconds);
      commands.push_back(std::move(url));
    }
  }

  return commands;
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  Gdiplus::GdiplusStartupInput startupInput;
  ULONG_PTR gdiplusToken{};
  Gdiplus::GdiplusStartup(&gdiplusToken, &startupInput, nullptr);

  int argc = 0;
  LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
  const std::vector<std::wstring> commands = argv ? ParseCommandLineToUrls(argc, argv)
                                                  : std::vector<std::wstring>{};
  if (argv) LocalFree(argv);

  HANDLE mutex = CreateMutexW(nullptr, FALSE, kSingleInstanceMutex);
  if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
    HWND existing = nullptr;
    for (int i = 0; i < 20 && !existing; ++i) {
      existing = FindWindowW(kMainWindowClass, kAppName);
      if (!existing) existing = FindWindowW(kMainWindowClass, nullptr);
      if (!existing) Sleep(50);
    }
    if (existing) {
      if (commands.empty()) {
        constexpr wchar_t kPingCmd[] = L"jjj://ping";
        COPYDATASTRUCT data{
            1,
            static_cast<DWORD>(sizeof(kPingCmd)),
            const_cast<wchar_t*>(kPingCmd)
        };
        SendMessageW(existing, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&data));
      } else {
        for (const auto& cmd : commands) {
          if (cmd.empty()) continue;
          COPYDATASTRUCT data{
              1,
              static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t)),
              const_cast<wchar_t*>(cmd.c_str())
          };
          SendMessageW(existing, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&data));
        }
      }
    }
    if (mutex) CloseHandle(mutex);
    Gdiplus::GdiplusShutdown(gdiplusToken);
    if (SUCCEEDED(com)) CoUninitialize();
    return 0;
  }

  int result = 1;
  {
    App app(instance);
    if (app.Initialize()) {
      for (const auto& cmd : commands) {
        app.HandleExternalUrl(cmd);
      }
      result = app.Run();
    }
  }
  if (mutex) CloseHandle(mutex);
  Gdiplus::GdiplusShutdown(gdiplusToken);
  if (SUCCEEDED(com)) CoUninitialize();
  return result;
}
