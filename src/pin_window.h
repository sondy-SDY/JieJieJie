#pragma once
#include "image.h"

namespace feather {

class PinWindow final {
 public:
  static bool Create(HINSTANCE instance, Image image, const RECT& screenRect);

 private:
  PinWindow(HINSTANCE instance, Image image, RECT screenRect);
  ~PinWindow();
  bool Show();
  void Paint();
  void ResizeBy(double factor, POINT anchor);
  void ShowMenu(POINT screen);
  static LRESULT CALLBACK WindowProc(HWND, UINT, WPARAM, LPARAM);
  LRESULT Handle(UINT, WPARAM, LPARAM);

  HINSTANCE instance_{};
  HWND window_{};
  Image image_;
  RECT screenRect_{};
  HBITMAP bitmap_{};
  BYTE opacity_{255};
  double zoom_{1.0};
};

}  // namespace feather
