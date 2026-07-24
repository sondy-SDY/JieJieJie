#include "pin_window.h"

namespace feather {
namespace {
constexpr wchar_t kPinClass[] = L"FeatherShot.PinWindow";
constexpr UINT kMenuCopy = 1, kMenuSave = 2, kMenuOpacity = 3, kMenuClose = 4;
}

PinWindow::PinWindow(HINSTANCE instance, Image image, RECT screenRect)
    : instance_(instance), image_(std::move(image)), screenRect_(screenRect) {}

PinWindow::~PinWindow() { if (bitmap_) DeleteObject(bitmap_); }

bool PinWindow::Create(HINSTANCE instance, Image image, const RECT& screenRect) {
  if (image.empty()) return false;
  auto* pin = new PinWindow(instance, std::move(image), screenRect);
  if (!pin->Show()) { delete pin; return false; }
  return true;
}

bool PinWindow::Show() {
  WNDCLASSEXW cls{sizeof(cls)};
  cls.style = CS_DBLCLKS;
  cls.hInstance = instance_;
  cls.lpfnWndProc = WindowProc;
  cls.lpszClassName = kPinClass;
  cls.hCursor = LoadCursorW(nullptr, IDC_SIZEALL);
  RegisterClassExW(&cls);
  bitmap_ = CreateBitmap(image_);
  const int width = image_.width;
  const int height = image_.height;
  const int x = screenRect_.left;
  const int y = screenRect_.top;
  window_ = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED,
      kPinClass, L"捷截桀 贴屏", WS_POPUP, x, y, width, height,
      nullptr, nullptr, instance_, this);
  if (!window_) return false;
  SetLayeredWindowAttributes(window_, 0, opacity_, LWA_ALPHA);
  ShowWindow(window_, SW_SHOWNOACTIVATE);
  UpdateWindow(window_);
  return true;
}

void PinWindow::Paint() {
  PAINTSTRUCT paint{};
  HDC target = BeginPaint(window_, &paint);
  RECT client{}; GetClientRect(window_, &client);
  const int width = RectWidth(client), height = RectHeight(client);
  HDC buffer = CreateCompatibleDC(target);
  HBITMAP bufferBitmap = CreateCompatibleBitmap(target, width, height);
  HGDIOBJ oldBuffer = SelectObject(buffer, bufferBitmap);
  HDC source = CreateCompatibleDC(target);
  HGDIOBJ old = SelectObject(source, bitmap_);
  PatBlt(buffer, 0, 0, width, height, BLACKNESS);
  SetStretchBltMode(buffer, HALFTONE);
  SetBrushOrgEx(buffer, 0, 0, nullptr);
  StretchBlt(buffer, 1, 1, width - 2, height - 2,
             source, 0, 0, image_.width, image_.height, SRCCOPY);
  SelectObject(source, old);
  DeleteDC(source);
  FrameRect(buffer, &client, static_cast<HBRUSH>(GetStockObject(DKGRAY_BRUSH)));
  BitBlt(target, 0, 0, width, height, buffer, 0, 0, SRCCOPY);
  SelectObject(buffer, oldBuffer);
  DeleteObject(bufferBitmap);
  DeleteDC(buffer);
  EndPaint(window_, &paint);
}

void PinWindow::ResizeBy(double factor, POINT anchor) {
  RECT window{}; GetWindowRect(window_, &window);
  const int oldWidth = RectWidth(window), oldHeight = RectHeight(window);
  zoom_ = std::clamp(zoom_ * factor, 0.15, 8.0);
  const int width = std::max(40, static_cast<int>(std::lround(image_.width * zoom_)));
  const int height = std::max(30, static_cast<int>(std::lround(image_.height * zoom_)));
  const double relativeX = oldWidth > 0 ? static_cast<double>(anchor.x - window.left) / oldWidth : 0.5;
  const double relativeY = oldHeight > 0 ? static_cast<double>(anchor.y - window.top) / oldHeight : 0.5;
  const int x = anchor.x - static_cast<int>(std::lround(relativeX * width));
  const int y = anchor.y - static_cast<int>(std::lround(relativeY * height));
  SetWindowPos(window_, HWND_TOPMOST, x, y, width, height,
               SWP_NOACTIVATE | SWP_NOCOPYBITS);
  RedrawWindow(window_, nullptr, nullptr,
               RDW_INVALIDATE | RDW_FRAME | RDW_UPDATENOW | RDW_ALLCHILDREN);
}

void PinWindow::ShowMenu(POINT screen) {
  HMENU menu = CreatePopupMenu();
  AppendMenuW(menu, MF_STRING, kMenuCopy, L"复制到剪贴板");
  AppendMenuW(menu, MF_STRING, kMenuSave, L"另存为…");
  AppendMenuW(menu, MF_STRING, kMenuOpacity, opacity_ == 255 ? L"半透明" : L"不透明");
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(menu, MF_STRING, kMenuClose, L"关闭贴图");
  SetForegroundWindow(window_);
  const UINT command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON,
                                      screen.x, screen.y, 0, window_, nullptr);
  DestroyMenu(menu);
  if (command == kMenuCopy) {
    const fs::path bridge = SaveClipboardBridge(image_);
    CopyImageToClipboard(window_, image_, bridge.empty() ? std::wstring{} : WslPathForWindowsPath(bridge));
  }
  else if (command == kMenuSave) {
    wchar_t file[MAX_PATH] = L"捷截桀.png";
    OPENFILENAMEW dialog{sizeof(dialog)};
    dialog.hwndOwner = window_;
    dialog.lpstrFilter = L"PNG 图片\0*.png\0\0";
    dialog.lpstrFile = file;
    dialog.nMaxFile = MAX_PATH;
    dialog.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    dialog.lpstrDefExt = L"png";
    if (GetSaveFileNameW(&dialog)) SavePng(image_, file);
  } else if (command == kMenuOpacity) {
    opacity_ = opacity_ == 255 ? 170 : 255;
    SetLayeredWindowAttributes(window_, 0, opacity_, LWA_ALPHA);
  } else if (command == kMenuClose) DestroyWindow(window_);
}

LRESULT CALLBACK PinWindow::WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
  auto* self = reinterpret_cast<PinWindow*>(GetWindowLongPtrW(window, GWLP_USERDATA));
  if (message == WM_NCCREATE) {
    self = static_cast<PinWindow*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
    self->window_ = window;
    SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
  }
  if (!self) return DefWindowProcW(window, message, wParam, lParam);
  LRESULT result = self->Handle(message, wParam, lParam);
  if (message == WM_NCDESTROY) {
    SetWindowLongPtrW(window, GWLP_USERDATA, 0);
    delete self;
  }
  return result;
}

LRESULT PinWindow::Handle(UINT message, WPARAM wParam, LPARAM lParam) {
  switch (message) {
    case WM_PAINT: Paint(); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_NCHITTEST: return HTCAPTION;
    case WM_MOUSEWHEEL: {
      POINT anchor{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
      ResizeBy(GET_WHEEL_DELTA_WPARAM(wParam) > 0 ? 1.1 : (1.0 / 1.1), anchor);
      return 0;
    }
    case WM_RBUTTONUP: {
      POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
      ClientToScreen(window_, &point);
      ShowMenu(point);
      return 0;
    }
    case WM_NCRBUTTONUP: {
      POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
      ShowMenu(point);
      return 0;
    }
    case WM_LBUTTONDBLCLK: DestroyWindow(window_); return 0;
    case WM_NCLBUTTONDBLCLK: DestroyWindow(window_); return 0;
    case WM_KEYDOWN: if (wParam == VK_ESCAPE) DestroyWindow(window_); return 0;
    case WM_NCDESTROY: return DefWindowProcW(window_, message, wParam, lParam);
  }
  return DefWindowProcW(window_, message, wParam, lParam);
}

}  // namespace feather
