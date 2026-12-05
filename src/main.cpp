#include "app.h"
#include <gdiplus.h>

using namespace feather;

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  Gdiplus::GdiplusStartupInput startupInput;
  ULONG_PTR gdiplusToken{};
  Gdiplus::GdiplusStartup(&gdiplusToken, &startupInput, nullptr);

  int argc = 0;
  LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
  std::wstring externalUrl;
  for (int i = 1; i < argc; ++i) {
    if (std::wstring_view(argv[i]).rfind(L"feathershot://", 0) == 0) externalUrl = argv[i];
  }
  if (argv) LocalFree(argv);

  HANDLE mutex = CreateMutexW(nullptr, FALSE, L"Local\\FeatherShot.SingleInstance.v1");
  if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
    HWND existing = nullptr;
    for (int i = 0; i < 20 && !existing; ++i) { existing = FindWindowW(kMainWindowClass, kAppName); if (!existing) Sleep(50); }
    if (existing && !externalUrl.empty()) {
      COPYDATASTRUCT data{1, static_cast<DWORD>((externalUrl.size() + 1) * sizeof(wchar_t)), externalUrl.data()};
      SendMessageW(existing, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&data));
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
      if (!externalUrl.empty()) app.HandleExternalUrl(externalUrl);
      result = app.Run();
    }
  }
  if (mutex) CloseHandle(mutex);
  Gdiplus::GdiplusShutdown(gdiplusToken);
  if (SUCCEEDED(com)) CoUninitialize();
  return result;
}
