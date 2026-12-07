#include "ocr.h"
#include "config.h"
#include "i18n.h"

#include <unknwn.h>
#include <wincrypt.h>
#include <winrt/base.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Globalization.h>
#include <winrt/Windows.Graphics.Imaging.h>
#include <winrt/Windows.Media.Ocr.h>
#include <winrt/Windows.Storage.Streams.h>

#include <array>
#include <numeric>

namespace feather {
namespace {

bool IsCjkCodePoint(wchar_t ch) {
  return (ch >= 0x3000 && ch <= 0x303F) ||
         (ch >= 0x3040 && ch <= 0x30FF) ||
         (ch >= 0x3400 && ch <= 0x4DBF) ||
         (ch >= 0x4E00 && ch <= 0x9FFF) ||
         (ch >= 0xF900 && ch <= 0xFAFF) ||
         (ch >= 0xFF00 && ch <= 0xFFEF);
}

std::wstring TrimWhitespace(std::wstring_view text) {
  const size_t first = text.find_first_not_of(L" \t\r\n");
  if (first == std::wstring_view::npos) return {};
  const size_t last = text.find_last_not_of(L" \t\r\n");
  return std::wstring(text.substr(first, last - first + 1));
}

// Windows OCR inserts ASCII spaces between CJK characters in Chinese lines.
// Collapse spaces strictly bounded by CJK characters while keeping Latin spacing intact.
std::wstring CleanOcrText(std::wstring_view raw) {
  std::wstring trimmed = TrimWhitespace(raw);
  if (trimmed.size() < 3) return trimmed;
  std::wstring out;
  out.reserve(trimmed.size());
  for (size_t i = 0; i < trimmed.size(); ++i) {
    const wchar_t ch = trimmed[i];
    if (ch == L' ' && !out.empty() && i + 1 < trimmed.size()) {
      size_t next = i + 1;
      while (next < trimmed.size() && trimmed[next] == L' ') ++next;
      if (next < trimmed.size() && IsCjkCodePoint(out.back()) && IsCjkCodePoint(trimmed[next])) {
        i = next - 1;
        continue;
      }
    }
    out.push_back(ch);
  }
  return out;
}

std::wstring JoinWordsSmart(const std::vector<OcrWord>& words) {
  std::wstring out;
  for (const auto& word : words) {
    std::wstring piece = TrimWhitespace(word.text);
    if (piece.empty()) continue;
    if (!out.empty()) {
      const bool bothCjk = IsCjkCodePoint(out.back()) && IsCjkCodePoint(piece.front());
      if (!bothCjk) out.push_back(L' ');
    }
    out += piece;
  }
  return out;
}

int DisplayColumns(std::wstring_view text) {
  int cols = 0;
  for (wchar_t ch : text) {
    cols += IsCjkCodePoint(ch) ? 2 : 1;
  }
  return std::max(1, cols);
}

std::wstring ToLowerAscii(std::wstring_view value) {
  std::wstring result(value);
  for (wchar_t& ch : result) {
    if (ch >= L'A' && ch <= L'Z') ch = static_cast<wchar_t>(ch - L'A' + L'a');
    else if (ch == L'_') ch = L'-';
  }
  return result;
}

bool TagMatchesPrefix(std::wstring_view candidate, std::wstring_view requested) {
  const std::wstring cand = ToLowerAscii(candidate);
  const std::wstring req = ToLowerAscii(requested);
  if (cand == req) return true;
  if (cand.size() > req.size() && cand.rfind(req, 0) == 0 && cand[req.size()] == L'-') return true;
  if (req.size() > cand.size() && req.rfind(cand, 0) == 0 && req[cand.size()] == L'-') return true;
  return false;
}

// Runs a WinRT operation on a clean short-lived MTA thread so the caller's COM
// apartment (STA UI thread, MTA worker, or uninitialized) never hits
// RPC_E_CHANGED_MODE or RO_E_BLOCKING_CALL_ON_STA.
template <typename Fn>
auto RunInMtaThread(Fn&& fn) {
  using ResultT = std::invoke_result_t<Fn>;
  ResultT result{};
  std::thread worker([&]() {
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    struct UninitGuard {
      ~UninitGuard() { winrt::uninit_apartment(); }
    } guard;
    result = fn();
  });
  worker.join();
  return result;
}

winrt::Windows::Media::Ocr::OcrEngine CreateWinRtEngine(std::wstring_view requestedTag) {
  using winrt::Windows::Globalization::Language;
  using winrt::Windows::Media::Ocr::OcrEngine;

  const std::wstring normalized = NormalizeOcrLanguageTag(requestedTag);
  auto available = OcrEngine::AvailableRecognizerLanguages();

  if (!normalized.empty()) {
    try {
      if (Language::IsWellFormed(normalized)) {
        Language lang(normalized);
        if (OcrEngine::IsLanguageSupported(lang)) {
          if (auto engine = OcrEngine::TryCreateFromLanguage(lang)) return engine;
        }
      }
    } catch (...) {
    }

    // Match normalized tag (e.g. "zh-Hans" or "en") against installed packs ("zh-Hans-CN", "en-US").
    for (const auto& lang : available) {
      const std::wstring tag(lang.LanguageTag().c_str());
      if (TagMatchesPrefix(tag, normalized)) {
        if (auto engine = OcrEngine::TryCreateFromLanguage(lang)) return engine;
      }
    }

    // Match primary language subtag (e.g. "zh-Hant" -> "zh" fallback if only one Chinese pack exists).
    const size_t dash = normalized.find(L'-');
    const std::wstring primary = dash == std::wstring::npos ? normalized : normalized.substr(0, dash);
    if (!primary.empty()) {
      for (const auto& lang : available) {
        const std::wstring tag(lang.LanguageTag().c_str());
        if (TagMatchesPrefix(tag, primary)) {
          if (auto engine = OcrEngine::TryCreateFromLanguage(lang)) return engine;
        }
      }
    }
  }

  if (auto engine = OcrEngine::TryCreateFromUserProfileLanguages()) return engine;

  // Deterministic preference if user profile has no OCR language: en-US -> zh-Hans -> any installed.
  for (std::wstring_view preferred : {std::wstring_view(L"en-US"), std::wstring_view(L"zh-Hans")}) {
    for (const auto& lang : available) {
      const std::wstring tag(lang.LanguageTag().c_str());
      if (TagMatchesPrefix(tag, preferred)) {
        if (auto engine = OcrEngine::TryCreateFromLanguage(lang)) return engine;
      }
    }
  }
  for (const auto& lang : available) {
    if (auto engine = OcrEngine::TryCreateFromLanguage(lang)) return engine;
  }
  return nullptr;
}

winrt::Windows::Graphics::Imaging::SoftwareBitmap ImageToSoftwareBitmap(const Image& image) {
  using winrt::Windows::Graphics::Imaging::BitmapAlphaMode;
  using winrt::Windows::Graphics::Imaging::BitmapPixelFormat;
  using winrt::Windows::Graphics::Imaging::SoftwareBitmap;
  using winrt::Windows::Storage::Streams::Buffer;

  const uint32_t byteCount = static_cast<uint32_t>(image.pixels.size());
  Buffer buffer(byteCount);
  buffer.Length(byteCount);
  uint8_t* dst = buffer.data();
  const uint8_t* src = image.pixels.data();
  for (size_t i = 0; i + 3 < image.pixels.size(); i += 4) {
    const unsigned alpha = src[i + 3];
    if (alpha == 255u) {
      dst[i + 0] = src[i + 0];
      dst[i + 1] = src[i + 1];
      dst[i + 2] = src[i + 2];
      dst[i + 3] = 255u;
    } else if (alpha == 0u) {
      dst[i + 0] = 0;
      dst[i + 1] = 0;
      dst[i + 2] = 0;
      dst[i + 3] = 0;
    } else {
      dst[i + 0] = static_cast<uint8_t>((src[i + 0] * alpha + 127u) / 255u);
      dst[i + 1] = static_cast<uint8_t>((src[i + 1] * alpha + 127u) / 255u);
      dst[i + 2] = static_cast<uint8_t>((src[i + 2] * alpha + 127u) / 255u);
      dst[i + 3] = static_cast<uint8_t>(alpha);
    }
  }

  return SoftwareBitmap::CreateCopyFromBuffer(
      buffer, BitmapPixelFormat::Bgra8, image.width, image.height, BitmapAlphaMode::Premultiplied);
}

void SortLinesReadingOrder(std::vector<OcrLine>& lines) {
  if (lines.size() <= 1) return;
  std::vector<int> heights;
  heights.reserve(lines.size());
  for (const auto& line : lines) heights.push_back(std::max(1, RectHeight(line.bounds)));
  std::sort(heights.begin(), heights.end());
  const int medianHeight = heights[heights.size() / 2];
  const int rowTolerance = std::max(4, medianHeight / 2);

  std::sort(lines.begin(), lines.end(), [rowTolerance](const OcrLine& a, const OcrLine& b) {
    const int cyA = (a.bounds.top + a.bounds.bottom) / 2;
    const int cyB = (b.bounds.top + b.bounds.bottom) / 2;
    if (std::abs(cyA - cyB) <= rowTolerance) {
      return a.bounds.left < b.bounds.left;
    }
    return cyA < cyB;
  });
}

OcrResult RunWinRtOcrInternal(const Image& image, std::wstring_view languageTag) {
  return RunInMtaThread([&]() -> OcrResult {
    OcrResult out;
    try {
      using winrt::Windows::Media::Ocr::OcrEngine;

      auto engine = CreateWinRtEngine(languageTag);
      if (!engine) {
        out.error = std::wstring(TrDual(
            L"No Windows OCR language pack is installed.",
            L"当前系统未安装可用的 Windows OCR 语言包。"));
        return out;
      }

      const uint32_t maxDim = OcrEngine::MaxImageDimension();
      double scaleBackX = 1.0;
      double scaleBackY = 1.0;
      Image scaled;
      const Image* target = &image;
      if (maxDim > 0 &&
          (static_cast<uint32_t>(image.width) > maxDim ||
           static_cast<uint32_t>(image.height) > maxDim)) {
        const double factor = static_cast<double>(maxDim) /
            static_cast<double>(std::max(image.width, image.height));
        const int newW = std::max(1, static_cast<int>(std::floor(image.width * factor)));
        const int newH = std::max(1, static_cast<int>(std::floor(image.height * factor)));
        scaled = ResizeImageBicubic(image, newW, newH);
        if (!scaled.empty()) {
          scaleBackX = static_cast<double>(image.width) / static_cast<double>(scaled.width);
          scaleBackY = static_cast<double>(image.height) / static_cast<double>(scaled.height);
          target = &scaled;
        }
      }

      auto bitmap = ImageToSoftwareBitmap(*target);
      auto winResult = engine.RecognizeAsync(bitmap).get();

      out.language = engine.RecognizerLanguage().LanguageTag().c_str();
      const double angle = winResult.TextAngle() ? winResult.TextAngle().Value() : 0.0;

      for (const auto& winLine : winResult.Lines()) {
        OcrLine line;
        line.angleDegrees = angle;

        LONG minL = (std::numeric_limits<LONG>::max)();
        LONG minT = (std::numeric_limits<LONG>::max)();
        LONG maxR = (std::numeric_limits<LONG>::min)();
        LONG maxB = (std::numeric_limits<LONG>::min)();

        for (const auto& winWord : winLine.Words()) {
          const auto br = winWord.BoundingRect();
          const LONG left = std::clamp(
              static_cast<LONG>(std::floor(br.X * scaleBackX)), 0L, static_cast<LONG>(image.width));
          const LONG top = std::clamp(
              static_cast<LONG>(std::floor(br.Y * scaleBackY)), 0L, static_cast<LONG>(image.height));
          const LONG right = std::clamp(
              static_cast<LONG>(std::ceil((br.X + br.Width) * scaleBackX)), left + 1,
              static_cast<LONG>(image.width));
          const LONG bottom = std::clamp(
              static_cast<LONG>(std::ceil((br.Y + br.Height) * scaleBackY)), top + 1,
              static_cast<LONG>(image.height));

          std::wstring wordText = TrimWhitespace(winWord.Text().c_str());
          if (wordText.empty()) continue;

          OcrWord word;
          word.bounds = RECT{left, top, right, bottom};
          word.text = std::move(wordText);
          minL = std::min(minL, left);
          minT = std::min(minT, top);
          maxR = std::max(maxR, right);
          maxB = std::max(maxB, bottom);
          line.words.push_back(std::move(word));
        }

        if (line.words.empty()) continue;
        std::sort(line.words.begin(), line.words.end(),
                  [](const OcrWord& a, const OcrWord& b) { return a.bounds.left < b.bounds.left; });
        line.bounds = RECT{minL, minT, maxR, maxB};
        line.text = CleanOcrText(winLine.Text().c_str());
        if (line.text.empty()) line.text = JoinWordsSmart(line.words);
        if (!line.text.empty()) out.lines.push_back(std::move(line));
      }

      SortLinesReadingOrder(out.lines);
      out.text = FormatOcrPlain(out);
      out.ok = true;
      out.usedWinRt = true;
      return out;
    } catch (const winrt::hresult_error& err) {
      out.error = err.message().c_str();
      if (out.error.empty()) {
        wchar_t buf[64]{};
        swprintf_s(buf, L"WinRT OCR failed (0x%08X)", static_cast<unsigned>(err.code().value));
        out.error = buf;
      }
      return out;
    } catch (const std::exception& err) {
      out.error = Utf8ToWide(err.what());
      return out;
    } catch (...) {
      out.error = L"WinRT OCR encountered an unexpected error.";
      return out;
    }
  });
}

// ---------------------------------------------------------------------------
// PowerShell fallback (scripts/windows-ocr.ps1) when WinRT runtime fails
// ---------------------------------------------------------------------------

fs::path FindOcrScriptPath() {
  fs::path dir = ExecutableDirectoryPath();
  for (int depth = 0; depth < 6 && !dir.empty(); ++depth) {
    fs::path candidate = dir / L"scripts" / L"windows-ocr.ps1";
    std::error_code ec;
    if (fs::exists(candidate, ec)) return candidate;
    const fs::path parent = dir.parent_path();
    if (parent == dir) break;
    dir = parent;
  }
  return {};
}

std::wstring DecodeBase64Utf8(std::string_view encoded) {
  if (encoded.empty()) return {};
  DWORD size = 0;
  if (!CryptStringToBinaryA(encoded.data(), static_cast<DWORD>(encoded.size()),
                            CRYPT_STRING_BASE64, nullptr, &size, nullptr, nullptr) || !size) {
    return {};
  }
  std::vector<uint8_t> bytes(size);
  if (!CryptStringToBinaryA(encoded.data(), static_cast<DWORD>(encoded.size()),
                            CRYPT_STRING_BASE64, bytes.data(), &size, nullptr, nullptr)) {
    return {};
  }
  return Utf8ToWide(std::string_view(reinterpret_cast<const char*>(bytes.data()), size));
}

void PopulateApproximateWords(OcrLine& line) {
  if (line.text.empty()) return;
  const int totalWidth = std::max(1, RectWidth(line.bounds));
  const int totalCols = DisplayColumns(line.text);
  size_t pos = 0;
  int colOffset = 0;
  while (pos < line.text.size()) {
    while (pos < line.text.size() && std::iswspace(line.text[pos])) {
      colOffset += 1;
      ++pos;
    }
    if (pos >= line.text.size()) break;
    size_t end = pos;
    int tokenCols = 0;
    while (end < line.text.size() && !std::iswspace(line.text[end])) {
      tokenCols += IsCjkCodePoint(line.text[end]) ? 2 : 1;
      ++end;
    }
    const LONG wl = line.bounds.left + static_cast<LONG>(
        std::lround(static_cast<double>(colOffset) * totalWidth / totalCols));
    const LONG wr = std::max(wl + 1, line.bounds.left + static_cast<LONG>(
        std::lround(static_cast<double>(colOffset + tokenCols) * totalWidth / totalCols)));
    line.words.push_back(OcrWord{RECT{wl, line.bounds.top, std::min(wr, line.bounds.right),
                                      line.bounds.bottom},
                                 line.text.substr(pos, end - pos)});
    colOffset += tokenCols;
    pos = end;
  }
}

OcrResult RunPs1OcrFallback(const Image& image, std::wstring_view languageTag) {
  OcrResult result;
  const fs::path script = FindOcrScriptPath();
  if (script.empty()) {
    result.error = L"scripts/windows-ocr.ps1 not found";
    return result;
  }

  std::error_code dirEc;
  const fs::path tempDir = Config::DataDirectory();
  fs::create_directories(tempDir, dirEc);
  const fs::path tempPath = tempDir / (L"ocr-fallback-" + std::to_wstring(GetCurrentProcessId()) +
                                       L"-" + std::to_wstring(GetTickCount64()) + L".png");
  if (!SavePng(image, tempPath)) {
    result.error = L"Failed to write OCR temp image";
    return result;
  }

  SECURITY_ATTRIBUTES security{sizeof(security), nullptr, TRUE};
  HANDLE readPipe{}, writePipe{};
  if (!CreatePipe(&readPipe, &writePipe, &security, 0)) {
    std::error_code ignored;
    fs::remove(tempPath, ignored);
    result.error = GetLastErrorText();
    return result;
  }
  SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);

  const std::wstring normalizedLang = NormalizeOcrLanguageTag(languageTag);
  std::wstring command =
      L"powershell.exe -NoLogo -NoProfile -NonInteractive -ExecutionPolicy Bypass -File " +
      QuoteArg(script.wstring()) + L" -ImagePath " + QuoteArg(tempPath.wstring());
  if (!normalizedLang.empty()) command += L" -Language " + QuoteArg(normalizedLang);

  STARTUPINFOW startup{sizeof(startup)};
  startup.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
  startup.wShowWindow = SW_HIDE;
  startup.hStdOutput = writePipe;
  startup.hStdError = writePipe;
  startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);

  PROCESS_INFORMATION process{};
  BOOL created = CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE,
                                CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process);
  CloseHandle(writePipe);

  std::string output;
  if (created) {
    char buffer[4096];
    const ULONGLONG deadline = GetTickCount64() + 15000;
    for (;;) {
      DWORD available = 0;
      if (PeekNamedPipe(readPipe, nullptr, 0, nullptr, &available, nullptr) && available) {
        DWORD read = 0;
        if (ReadFile(readPipe, buffer, std::min<DWORD>(sizeof(buffer), available), &read, nullptr) && read) {
          output.append(buffer, read);
        }
      }
      if (WaitForSingleObject(process.hProcess, 20) == WAIT_OBJECT_0) {
        while (PeekNamedPipe(readPipe, nullptr, 0, nullptr, &available, nullptr) && available) {
          DWORD read = 0;
          if (!ReadFile(readPipe, buffer, std::min<DWORD>(sizeof(buffer), available), &read, nullptr) || !read) {
            break;
          }
          output.append(buffer, read);
        }
        break;
      }
      if (GetTickCount64() >= deadline) {
        TerminateProcess(process.hProcess, 1);
        result.error = L"PowerShell OCR fallback timed out";
        break;
      }
    }
    DWORD exitCode = 1;
    GetExitCodeProcess(process.hProcess, &exitCode);
    if (exitCode != 0 && result.error.empty()) {
      result.error = Utf8ToWide(output);
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
  } else {
    result.error = L"Failed to launch PowerShell OCR fallback: " + GetLastErrorText();
  }
  CloseHandle(readPipe);
  std::error_code ignored;
  fs::remove(tempPath, ignored);

  if (!result.error.empty()) return result;

  size_t start = 0;
  while (start < output.size()) {
    const size_t end = output.find('\n', start);
    std::string_view lineView = output.substr(
        start, end == std::string_view::npos ? output.size() - start : end - start);
    if (!lineView.empty() && lineView.back() == '\r') lineView.remove_suffix(1);
    std::array<std::string_view, 5> fields{};
    size_t fieldStart = 0;
    bool valid = true;
    for (size_t i = 0; i < 4; ++i) {
      const size_t tab = lineView.find('\t', fieldStart);
      if (tab == std::string_view::npos) {
        valid = false;
        break;
      }
      fields[i] = lineView.substr(fieldStart, tab - fieldStart);
      fieldStart = tab + 1;
    }
    if (valid) {
      fields[4] = lineView.substr(fieldStart);
      try {
        OcrLine line;
        line.bounds.left = std::stoi(std::string(fields[0]));
        line.bounds.top = std::stoi(std::string(fields[1]));
        line.bounds.right = line.bounds.left + std::stoi(std::string(fields[2]));
        line.bounds.bottom = line.bounds.top + std::stoi(std::string(fields[3]));
        line.text = CleanOcrText(DecodeBase64Utf8(fields[4]));
        if (IsUsefulRect(line.bounds) && !line.text.empty()) {
          PopulateApproximateWords(line);
          result.lines.push_back(std::move(line));
        }
      } catch (...) {
      }
    }
    if (end == std::string_view::npos) break;
    start = end + 1;
  }

  SortLinesReadingOrder(result.lines);
  result.language = normalizedLang.empty() ? L"auto" : normalizedLang;
  result.text = FormatOcrPlain(result);
  result.ok = true;
  result.usedWinRt = false;
  return result;
}

// ---------------------------------------------------------------------------
// Smart Spatial Clustering for Layout, TSV & Markdown Tables
// ---------------------------------------------------------------------------

struct CellFragment {
  RECT bounds{};
  std::wstring text;
};

struct RowBand {
  LONG top{};
  LONG bottom{};
  double centerY{};
  std::vector<CellFragment> cells;
};

double EstimateCharWidth(const OcrResult& result) {
  double totalPx = 0.0;
  double totalCols = 0.0;
  for (const auto& line : result.lines) {
    if (!line.words.empty()) {
      for (const auto& word : line.words) {
        if (word.text.empty()) continue;
        const int w = RectWidth(word.bounds);
        if (w <= 0) continue;
        totalPx += static_cast<double>(w);
        totalCols += static_cast<double>(DisplayColumns(word.text));
      }
    } else if (!line.text.empty()) {
      const int w = RectWidth(line.bounds);
      if (w > 0) {
        totalPx += static_cast<double>(w);
        totalCols += static_cast<double>(DisplayColumns(line.text));
      }
    }
  }
  if (totalCols <= 0.0) return 8.0;
  return std::clamp(totalPx / totalCols, 4.0, 48.0);
}

std::vector<CellFragment> DecomposeIntoCellFragments(const OcrResult& result, double charWidth) {
  std::vector<CellFragment> fragments;
  for (const auto& line : result.lines) {
    if (line.words.empty()) {
      std::wstring t = TrimWhitespace(line.text);
      if (!t.empty()) fragments.push_back(CellFragment{line.bounds, std::move(t)});
      continue;
    }

    std::vector<OcrWord> words = line.words;
    std::sort(words.begin(), words.end(),
              [](const OcrWord& a, const OcrWord& b) { return a.bounds.left < b.bounds.left; });

    const double lineH = static_cast<double>(std::max(1, RectHeight(line.bounds)));
    const double splitGap = std::max({lineH * 0.90, charWidth * 2.25, 14.0});

    std::vector<OcrWord> current;
    RECT currentBounds = words.front().bounds;
    current.push_back(words.front());

    for (size_t i = 1; i < words.size(); ++i) {
      const double gap = static_cast<double>(words[i].bounds.left - currentBounds.right);
      if (gap >= splitGap) {
        std::wstring text = JoinWordsSmart(current);
        if (!text.empty()) fragments.push_back(CellFragment{currentBounds, std::move(text)});
        current.clear();
        current.push_back(words[i]);
        currentBounds = words[i].bounds;
      } else {
        current.push_back(words[i]);
        currentBounds.left = std::min(currentBounds.left, words[i].bounds.left);
        currentBounds.top = std::min(currentBounds.top, words[i].bounds.top);
        currentBounds.right = std::max(currentBounds.right, words[i].bounds.right);
        currentBounds.bottom = std::max(currentBounds.bottom, words[i].bounds.bottom);
      }
    }
    if (!current.empty()) {
      std::wstring text = JoinWordsSmart(current);
      if (!text.empty()) fragments.push_back(CellFragment{currentBounds, std::move(text)});
    }
  }
  return fragments;
}

std::vector<RowBand> ClusterRows(std::vector<CellFragment> fragments) {
  if (fragments.empty()) return {};
  std::sort(fragments.begin(), fragments.end(), [](const CellFragment& a, const CellFragment& b) {
    const int cyA = (a.bounds.top + a.bounds.bottom) / 2;
    const int cyB = (b.bounds.top + b.bounds.bottom) / 2;
    if (cyA != cyB) return cyA < cyB;
    return a.bounds.left < b.bounds.left;
  });

  std::vector<RowBand> rows;
  for (auto& frag : fragments) {
    const double fragCy = 0.5 * static_cast<double>(frag.bounds.top + frag.bounds.bottom);
    const int fragH = std::max(1, RectHeight(frag.bounds));

    int bestRow = -1;
    double bestDist = 1e9;
    for (size_t i = 0; i < rows.size(); ++i) {
      const int rowH = std::max(1, static_cast<int>(rows[i].bottom - rows[i].top));
      const int overlap = std::min(rows[i].bottom, frag.bounds.bottom) -
                          std::max(rows[i].top, frag.bounds.top);
      const double minH = static_cast<double>(std::min(rowH, fragH));
      const double maxH = static_cast<double>(std::max(rowH, fragH));
      const double dist = std::abs(fragCy - rows[i].centerY);
      const bool sameRow = (overlap >= minH * 0.35) || (dist <= maxH * 0.52);
      if (sameRow && dist < bestDist) {
        bestDist = dist;
        bestRow = static_cast<int>(i);
      }
    }

    if (bestRow < 0) {
      RowBand band;
      band.top = frag.bounds.top;
      band.bottom = frag.bounds.bottom;
      band.centerY = fragCy;
      band.cells.push_back(std::move(frag));
      rows.push_back(std::move(band));
    } else {
      RowBand& band = rows[static_cast<size_t>(bestRow)];
      band.top = std::min(band.top, frag.bounds.top);
      band.bottom = std::max(band.bottom, frag.bounds.bottom);
      band.cells.push_back(std::move(frag));
      double sumCy = 0.0;
      for (const auto& c : band.cells) sumCy += 0.5 * static_cast<double>(c.bounds.top + c.bounds.bottom);
      band.centerY = sumCy / static_cast<double>(band.cells.size());
    }
  }

  std::sort(rows.begin(), rows.end(), [](const RowBand& a, const RowBand& b) {
    return a.centerY < b.centerY;
  });
  for (auto& row : rows) {
    std::sort(row.cells.begin(), row.cells.end(), [](const CellFragment& a, const CellFragment& b) {
      return a.bounds.left < b.bounds.left;
    });
  }
  return rows;
}

struct ColumnBand {
  LONG left{};
  LONG right{};
};

std::vector<ColumnBand> BuildColumnBandsFromRows(const std::vector<RowBand>& rows,
                                                 bool multiCellRowsOnly) {
  std::vector<ColumnBand> intervals;
  for (const auto& row : rows) {
    if (multiCellRowsOnly && row.cells.size() < 2) continue;
    for (const auto& cell : row.cells) {
      const LONG pad = std::min<LONG>(2, std::max<LONG>(0, RectWidth(cell.bounds) / 6));
      intervals.push_back(ColumnBand{cell.bounds.left + pad,
                                     std::max(cell.bounds.left + pad + 1, cell.bounds.right - pad)});
    }
  }
  if (intervals.empty()) return {};
  std::sort(intervals.begin(), intervals.end(), [](const ColumnBand& a, const ColumnBand& b) {
    return a.left < b.left;
  });

  std::vector<ColumnBand> merged;
  for (const auto& iv : intervals) {
    if (merged.empty() || iv.left > merged.back().right) {
      merged.push_back(iv);
    } else {
      merged.back().right = std::max(merged.back().right, iv.right);
    }
  }
  return merged;
}

std::vector<std::vector<std::wstring>> BuildTableGrid(const OcrResult& result) {
  if (result.lines.empty()) return {};
  const double charWidth = EstimateCharWidth(result);
  auto fragments = DecomposeIntoCellFragments(result, charWidth);
  auto rows = ClusterRows(std::move(fragments));
  if (rows.empty()) return {};

  size_t maxRowCells = 1;
  for (const auto& row : rows) maxRowCells = std::max(maxRowCells, row.cells.size());

  std::vector<ColumnBand> columns = BuildColumnBandsFromRows(rows, false);
  if (columns.size() < maxRowCells) {
    auto multiCols = BuildColumnBandsFromRows(rows, true);
    if (multiCols.size() > columns.size()) columns = std::move(multiCols);
  }

  // Fallback: if columns still collapsed below maxRowCells (e.g. wide staggered cells),
  // use left-edge clusters from the densest rows.
  if (columns.size() < maxRowCells && maxRowCells > 1) {
    std::vector<ColumnBand> densest;
    for (const auto& row : rows) {
      if (row.cells.size() == maxRowCells) {
        for (const auto& cell : row.cells) {
          densest.push_back(ColumnBand{cell.bounds.left, cell.bounds.right});
        }
        break;
      }
    }
    if (!densest.empty()) columns = std::move(densest);
  }

  if (columns.empty()) {
    columns.push_back(ColumnBand{0, 1});
  }

  const size_t colCount = columns.size();
  std::vector<std::vector<std::wstring>> grid;
  grid.reserve(rows.size());

  for (const auto& row : rows) {
    std::vector<std::wstring> gridRow(colCount);
    for (const auto& cell : row.cells) {
      size_t bestCol = 0;
      LONG bestOverlap = -1;
      double bestDist = 1e12;
      const double cellCenter = 0.5 * static_cast<double>(cell.bounds.left + cell.bounds.right);

      for (size_t c = 0; c < colCount; ++c) {
        const LONG ov = std::min(cell.bounds.right, columns[c].right) -
                        std::max(cell.bounds.left, columns[c].left);
        if (ov > bestOverlap) {
          bestOverlap = ov;
          bestCol = c;
        }
        const double colCenter = 0.5 * static_cast<double>(columns[c].left + columns[c].right);
        const double dist = std::abs(cellCenter - colCenter);
        if (bestOverlap <= 0 && dist < bestDist) {
          bestDist = dist;
          bestCol = c;
        }
      }

      if (!gridRow[bestCol].empty()) gridRow[bestCol].push_back(L' ');
      gridRow[bestCol] += cell.text;
    }
    grid.push_back(std::move(gridRow));
  }

  // Trim trailing completely empty columns.
  size_t activeCols = colCount;
  while (activeCols > 1) {
    bool allEmpty = true;
    for (const auto& r : grid) {
      if (!r[activeCols - 1].empty()) {
        allEmpty = false;
        break;
      }
    }
    if (!allEmpty) break;
    --activeCols;
  }
  if (activeCols < colCount) {
    for (auto& r : grid) r.resize(activeCols);
  }
  return grid;
}

std::wstring SanitizeTsvCell(std::wstring_view cell) {
  std::wstring out;
  out.reserve(cell.size());
  for (wchar_t ch : cell) {
    if (ch == L'\t' || ch == L'\r' || ch == L'\n') out.push_back(L' ');
    else out.push_back(ch);
  }
  return TrimWhitespace(out);
}

std::wstring SanitizeMarkdownCell(std::wstring_view cell) {
  std::wstring out;
  out.reserve(cell.size() + 4);
  for (wchar_t ch : cell) {
    if (ch == L'|') {
      out += L"\\|";
    } else if (ch == L'\r' || ch == L'\n' || ch == L'\t') {
      out.push_back(L' ');
    } else {
      out.push_back(ch);
    }
  }
  return TrimWhitespace(out);
}

}  // namespace

bool IsWinRtOcrAvailable() {
  return RunInMtaThread([]() -> bool {
    try {
      auto langs = winrt::Windows::Media::Ocr::OcrEngine::AvailableRecognizerLanguages();
      return langs.Size() > 0;
    } catch (...) {
      return false;
    }
  });
}

std::vector<std::wstring> ListInstalledOcrLanguages() {
  return RunInMtaThread([]() -> std::vector<std::wstring> {
    std::vector<std::wstring> tags;
    try {
      auto langs = winrt::Windows::Media::Ocr::OcrEngine::AvailableRecognizerLanguages();
      tags.reserve(langs.Size());
      for (const auto& lang : langs) {
        tags.emplace_back(lang.LanguageTag().c_str());
      }
    } catch (...) {
    }
    return tags;
  });
}

OcrResult RunOcr(const Image& image, std::wstring_view languageTag) {
  if (image.empty()) {
    OcrResult empty;
    empty.error = std::wstring(TrDual(L"Empty image provided to OCR.", L"OCR 输入图片为空。"));
    return empty;
  }

  OcrResult result = RunWinRtOcrInternal(image, languageTag);
  if (result.ok) return result;

  // Graceful fallback to scripts/windows-ocr.ps1 only if WinRT runtime fails.
  OcrResult fallback = RunPs1OcrFallback(image, languageTag);
  if (fallback.ok) return fallback;

  if (result.error.empty()) result.error = fallback.error;
  return result;
}

std::wstring FormatOcrPlain(const OcrResult& result) {
  if (result.lines.empty()) return result.text;
  std::wstring out;
  for (const auto& line : result.lines) {
    std::wstring text = TrimWhitespace(line.text);
    if (text.empty()) continue;
    if (!out.empty()) out.push_back(L'\n');
    out += text;
  }
  return out;
}

std::wstring FormatOcrLayout(const OcrResult& result) {
  if (result.lines.empty()) return result.text;
  const double charWidth = EstimateCharWidth(result);
  auto fragments = DecomposeIntoCellFragments(result, charWidth);
  auto rows = ClusterRows(std::move(fragments));
  if (rows.empty()) return FormatOcrPlain(result);

  LONG minLeft = (std::numeric_limits<LONG>::max)();
  std::vector<int> rowHeights;
  rowHeights.reserve(rows.size());
  for (const auto& row : rows) {
    rowHeights.push_back(std::max(1, static_cast<int>(row.bottom - row.top)));
    for (const auto& cell : row.cells) {
      minLeft = std::min(minLeft, cell.bounds.left);
    }
  }
  std::sort(rowHeights.begin(), rowHeights.end());
  const int medianHeight = rowHeights[rowHeights.size() / 2];

  std::wstring out;
  for (size_t r = 0; r < rows.size(); ++r) {
    if (r > 0) {
      out.push_back(L'\n');
      const int gapY = static_cast<int>(rows[r].top - rows[r - 1].bottom);
      if (gapY > static_cast<int>(medianHeight * 1.7)) {
        out.push_back(L'\n');
      }
    }

    int cursorCol = 0;
    for (size_t c = 0; c < rows[r].cells.size(); ++c) {
      const auto& cell = rows[r].cells[c];
      const int targetCol = std::max(0, static_cast<int>(
          std::lround(static_cast<double>(cell.bounds.left - minLeft) / charWidth)));
      int spaces = targetCol - cursorCol;
      if (c > 0) spaces = std::max(2, spaces);
      else spaces = std::max(0, spaces);
      if (spaces > 0) {
        out.append(static_cast<size_t>(spaces), L' ');
        cursorCol += spaces;
      }
      out += cell.text;
      cursorCol += DisplayColumns(cell.text);
    }
  }
  return out;
}

std::wstring FormatOcrTableTsv(const OcrResult& result) {
  const auto grid = BuildTableGrid(result);
  if (grid.empty()) return FormatOcrPlain(result);
  std::wstring out;
  for (size_t r = 0; r < grid.size(); ++r) {
    if (r > 0) out.push_back(L'\n');
    for (size_t c = 0; c < grid[r].size(); ++c) {
      if (c > 0) out.push_back(L'\t');
      out += SanitizeTsvCell(grid[r][c]);
    }
  }
  return out;
}

std::wstring FormatOcrTableMarkdown(const OcrResult& result) {
  const auto grid = BuildTableGrid(result);
  if (grid.empty()) return FormatOcrPlain(result);
  const size_t colCount = grid.front().size();
  std::wstring out;
  for (size_t r = 0; r < grid.size(); ++r) {
    if (r > 0) out.push_back(L'\n');
    out += L"|";
    for (size_t c = 0; c < colCount; ++c) {
      out += L" ";
      out += SanitizeMarkdownCell(grid[r][c]);
      out += L" |";
    }
    if (r == 0) {
      out += L"\n|";
      for (size_t c = 0; c < colCount; ++c) out += L" --- |";
    }
  }
  return out;
}

std::wstring FormatOcr(const OcrResult& result, OcrOutputFormat format) {
  switch (format) {
    case OcrOutputFormat::Layout: return FormatOcrLayout(result);
    case OcrOutputFormat::TableTsv: return FormatOcrTableTsv(result);
    case OcrOutputFormat::TableMarkdown: return FormatOcrTableMarkdown(result);
    case OcrOutputFormat::Plain:
    default: return FormatOcrPlain(result);
  }
}

}  // namespace feather
