#pragma once
#include "ai.h"
#include "image.h"
#include "ocr.h"
#include "qr.h"

namespace feather {

enum class OcrAiTab : uint8_t {
  OcrText,
  AiVision,
  QrCode
};

struct OcrAiSheetCallbacks {
  // Invoked on a background worker thread by OcrAiSheet so the UI remains responsive.
  std::function<AiResult(const Image& image, std::wstring_view prompt,
                         std::wstring_view ocrContext)> onRunAiPrompt;
  std::function<void(std::wstring_view text, std::wstring_view title)> onPinText;
  std::function<void(const Image& image, std::wstring_view title)> onPinImage;
  std::function<void(std::wstring_view url)> onOpenUrl;
  std::function<void()> onClose;
};

struct OcrAiSheetOptions {
  OcrAiTab initialTab{OcrAiTab::OcrText};
  std::wstring ocrLanguage;
  std::optional<OcrResult> precomputedOcr;
  std::optional<QrDecodeResult> precomputedQr;
  std::wstring initialQrInput;
  std::vector<AiVisionPreset> visionPresets;
  fs::path saveDirectory;
  std::wstring windowTitle;
};

// Resizable (min 460x380 logical px) Win11 Mica/Glass OCR, AI Vision & QR Studio sheet.
class OcrAiSheet final {
 public:
  static bool Show(HINSTANCE instance, HWND owner, Image image,
                   OcrAiSheetOptions options = {},
                   OcrAiSheetCallbacks callbacks = {});

  static bool ShowQrGenerator(HINSTANCE instance, HWND owner,
                              std::wstring initialText = {},
                              fs::path saveDirectory = {},
                              OcrAiSheetCallbacks callbacks = {});

  static bool HandleMessage(MSG* message);
  static bool IsOpen();
  static void CloseAll();

 private:
  struct Impl;
  OcrAiSheet() = delete;
};

}  // namespace feather
