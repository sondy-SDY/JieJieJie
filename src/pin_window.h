#pragma once
#include "image.h"
#include "image_edit.h"

namespace feather {

struct PinTranslation {
  Image originalImage;
  std::wstring sourceText;
  std::wstring translatedText;
};

class PinWindow final {
 public:
  static bool Create(HINSTANCE instance, Image image, const RECT& screenRect,
                     fs::path captureDirectory = {},
                     std::optional<PinTranslation> translation = std::nullopt);
  static void ConfigureGroups(std::wstring_view serialized,
                              std::function<void(std::wstring)> changed = {});
  static size_t Count();
  static bool ToggleAll();
  static void ArrangeAll();
  static void CloseAll();

 private:
  enum class EditTool : uint8_t { Pen, Rectangle, Arrow, Mosaic };

  PinWindow(HINSTANCE instance, Image image, RECT screenRect, fs::path captureDirectory,
            std::optional<PinTranslation> translation);
  ~PinWindow();
  bool Show();
  void Paint();
  void ResizeBy(double factor, POINT anchor);
  void ShowMenu(POINT screen);
  void ExecuteMenuCommand(UINT command);
  void RefreshBitmap();
  const Image& ActiveDisplayImage() const;
  void SetEditTool(EditTool tool);
  void PushUndo();
  void Undo();
  POINT ImagePoint(POINT client) const;
  void UpdateEdit(POINT client);
  void RotateClockwise();
  void SetGroup(int group);
  static void ToggleGroup(int group);
  static void ArrangeGroup(int group);
  static void CloseGroup(int group);
  static LRESULT CALLBACK WindowProc(HWND, UINT, WPARAM, LPARAM);
  LRESULT Handle(UINT, WPARAM, LPARAM);

  HINSTANCE instance_{};
  HWND window_{};
  Image image_;
  RECT screenRect_{};
  fs::path captureDirectory_;
  std::optional<PinTranslation> translation_;
  bool showingOriginal_{false};
  HBITMAP bitmap_{};
  BYTE opacity_{255};
  double zoom_{1.0};
  int group_{-1};
  bool editing_{};
  bool editDragging_{};
  EditTool editTool_{EditTool::Pen};
  POINT editStart_{};
  POINT editLast_{};
  Image editBase_;
  std::vector<Image> undo_;

  static std::vector<PinWindow*> pins_;
};

}  // namespace feather
