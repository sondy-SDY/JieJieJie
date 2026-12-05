#pragma once
#include "image.h"

namespace feather {

struct OcrWord {
  RECT bounds{};
  std::wstring text;
};

struct OcrLine {
  RECT bounds{};
  std::wstring text;
  std::vector<OcrWord> words;
  double angleDegrees{0.0};
};

struct OcrResult {
  bool ok{false};
  bool usedWinRt{false};
  std::wstring language;
  std::wstring text;
  std::vector<OcrLine> lines;
  std::wstring error;
};

enum class OcrOutputFormat : uint8_t {
  Plain,
  Layout,
  TableTsv,
  TableMarkdown
};

// Returns true when in-process C++/WinRT Windows.Media.Ocr is available.
bool IsWinRtOcrAvailable();
std::vector<std::wstring> ListInstalledOcrLanguages();

// Runs in-process WinRT OCR (~30-80ms) with automatic scripts/windows-ocr.ps1 fallback.
// Passing an empty languageTag uses the user's Windows OCR profile / auto-detection.
OcrResult RunOcr(const Image& image, std::wstring_view languageTag = {});

std::wstring FormatOcrPlain(const OcrResult& result);
std::wstring FormatOcrLayout(const OcrResult& result);
std::wstring FormatOcrTableTsv(const OcrResult& result);
std::wstring FormatOcrTableMarkdown(const OcrResult& result);
std::wstring FormatOcr(const OcrResult& result, OcrOutputFormat format);

}  // namespace feather
