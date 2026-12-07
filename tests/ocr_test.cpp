#include "ocr.h"
#include <objbase.h>
#include <iostream>

using namespace feather;

namespace {

bool Check(bool cond, const char* msg) {
  if (!cond) std::cerr << "FAIL: " << msg << '\n';
  return cond;
}

Image CreateWhiteCanvas(int width, int height) {
  Image img;
  img.width = width;
  img.height = height;
  img.pixels.assign(static_cast<size_t>(width) * static_cast<size_t>(height) * 4, 255u);
  return img;
}

void DrawTextOnImage(Image& img, const wchar_t* text, float x, float y,
                     float fontSize = 36.0f, const wchar_t* family = L"Segoe UI") {
  Gdiplus::Bitmap bmp(img.width, img.height, img.stride(), PixelFormat32bppARGB, img.pixels.data());
  Gdiplus::Graphics g(&bmp);
  g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
  Gdiplus::Font font(family, fontSize, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
  Gdiplus::SolidBrush black(Gdiplus::Color(255, 0, 0, 0));
  g.DrawString(text, -1, &font, Gdiplus::PointF(x, y), &black);
}

bool ContainsCI(std::wstring_view haystack, std::wstring_view needle) {
  auto lower = [](std::wstring_view s) {
    std::wstring r(s);
    for (wchar_t& ch : r) ch = static_cast<wchar_t>(std::towlower(ch));
    return r;
  };
  return lower(haystack).find(lower(needle)) != std::wstring::npos;
}

}  // namespace

int wmain() {
  Gdiplus::GdiplusStartupInput gdipInput;
  ULONG_PTR gdipToken = 0;
  if (Gdiplus::GdiplusStartup(&gdipToken, &gdipInput, nullptr) != Gdiplus::Ok) {
    std::cerr << "FAIL: GdiplusStartup failed\n";
    return 1;
  }

  // Initialize caller thread as STA (just like a Win32 UI thread) to verify
  // RunOcr / IsWinRtOcrAvailable NEVER hit RPC_E_CHANGED_MODE or RO_E_BLOCKING_CALL_ON_STA.
  const HRESULT hrCo = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

  bool ok = true;

  ok &= Check(IsWinRtOcrAvailable(), "IsWinRtOcrAvailable() must be true on Windows host");
  const auto langs = ListInstalledOcrLanguages();
  ok &= Check(!langs.empty(), "ListInstalledOcrLanguages() must return installed packs");

  // 1. Empty image fails cleanly
  {
    const OcrResult emptyRes = RunOcr(Image{});
    ok &= Check(!emptyRes.ok, "Empty image returns ok == false");
  }

  // 2. Crisp synthetic English multi-line bitmap -> WinRT OCR words & rects
  {
    Image img = CreateWhiteCanvas(920, 260);
    DrawTextOnImage(img, L"HELLO WORLD 2026", 48.0f, 44.0f, 44.0f, L"Segoe UI");
    DrawTextOnImage(img, L"CAPTURE PIN OCR", 48.0f, 140.0f, 44.0f, L"Segoe UI");

    const OcrResult res = RunOcr(img, L"en-US");
    ok &= Check(res.ok, "RunOcr succeeded on synthetic English bitmap");
    ok &= Check(res.usedWinRt, "RunOcr used native in-process C++/WinRT");
    ok &= Check(!res.language.empty(), "RunOcr populated recognized language tag");
    ok &= Check(res.lines.size() >= 2, "RunOcr extracted at least 2 lines");

    const std::wstring plain = FormatOcrPlain(res);
    ok &= Check(ContainsCI(plain, L"HELLO"), "Extracted word HELLO");
    ok &= Check(ContainsCI(plain, L"WORLD"), "Extracted word WORLD");
    ok &= Check(ContainsCI(plain, L"2026"), "Extracted word 2026");
    ok &= Check(ContainsCI(plain, L"CAPTURE"), "Extracted word CAPTURE");
    ok &= Check(ContainsCI(plain, L"PIN"), "Extracted word PIN");
    ok &= Check(ContainsCI(plain, L"OCR"), "Extracted word OCR");

    size_t totalWords = 0;
    for (const auto& line : res.lines) {
      ok &= Check(IsUsefulRect(line.bounds), "OcrLine bounds are useful");
      ok &= Check(line.bounds.left >= 0 && line.bounds.top >= 0 &&
                  line.bounds.right <= img.width && line.bounds.bottom <= img.height,
                  "OcrLine bounds lie within image");
      for (const auto& word : line.words) {
        ok &= Check(IsUsefulRect(word.bounds), "OcrWord bounds are useful");
        ok &= Check(word.bounds.left >= 0 && word.bounds.top >= 0 &&
                    word.bounds.right <= img.width && word.bounds.bottom <= img.height,
                    "OcrWord bounds lie within image");
        ++totalWords;
      }
    }
    ok &= Check(totalWords >= 6, "Extracted at least 6 OcrWords with bounding rects");
  }

  // 3. Multi-column synthetic table bitmap -> Layout, Table TSV, Markdown Table
  {
    Image tableImg = CreateWhiteCanvas(960, 290);
    // Column anchors at x=48, x=360, x=700 (clean visual gutters)
    DrawTextOnImage(tableImg, L"Name", 48.0f, 36.0f, 34.0f, L"Consolas");
    DrawTextOnImage(tableImg, L"Role", 360.0f, 36.0f, 34.0f, L"Consolas");
    DrawTextOnImage(tableImg, L"Score", 700.0f, 36.0f, 34.0f, L"Consolas");

    DrawTextOnImage(tableImg, L"Alice", 48.0f, 118.0f, 34.0f, L"Consolas");
    DrawTextOnImage(tableImg, L"Engineer", 360.0f, 118.0f, 34.0f, L"Consolas");
    DrawTextOnImage(tableImg, L"98", 700.0f, 118.0f, 34.0f, L"Consolas");

    DrawTextOnImage(tableImg, L"Bob", 48.0f, 200.0f, 34.0f, L"Consolas");
    DrawTextOnImage(tableImg, L"Designer", 360.0f, 200.0f, 34.0f, L"Consolas");
    DrawTextOnImage(tableImg, L"95", 700.0f, 200.0f, 34.0f, L"Consolas");

    const OcrResult tableRes = RunOcr(tableImg, L"en-US");
    ok &= Check(tableRes.ok && tableRes.usedWinRt, "WinRT OCR succeeded on synthetic table");

    const std::wstring layout = FormatOcrLayout(tableRes);
    const std::wstring tsv = FormatOcrTableTsv(tableRes);
    const std::wstring md = FormatOcrTableMarkdown(tableRes);

    ok &= Check(FormatOcr(tableRes, OcrOutputFormat::Plain) == FormatOcrPlain(tableRes),
                "FormatOcr dispatches Plain");
    ok &= Check(FormatOcr(tableRes, OcrOutputFormat::Layout) == layout,
                "FormatOcr dispatches Layout");
    ok &= Check(FormatOcr(tableRes, OcrOutputFormat::TableTsv) == tsv,
                "FormatOcr dispatches TableTsv");
    ok &= Check(FormatOcr(tableRes, OcrOutputFormat::TableMarkdown) == md,
                "FormatOcr dispatches TableMarkdown");

    ok &= Check(ContainsCI(tsv, L"Name\tRole\tScore"), "TSV extracted header row");
    ok &= Check(ContainsCI(tsv, L"Alice\tEngineer\t98"), "TSV extracted row 1");
    ok &= Check(ContainsCI(tsv, L"Bob\tDesigner\t95"), "TSV extracted row 2");

    ok &= Check(ContainsCI(md, L"| Name | Role | Score |"), "Markdown extracted header row");
    ok &= Check(md.find(L"| --- | --- | --- |") != std::wstring::npos, "Markdown has separator row");
    ok &= Check(ContainsCI(md, L"| Alice | Engineer | 98 |"), "Markdown extracted row 1");
    ok &= Check(ContainsCI(md, L"| Bob | Designer | 95 |"), "Markdown extracted row 2");
    ok &= Check(layout.find(L"   ") != std::wstring::npos, "Layout preserves column spacing");
  }

  // 4. Deterministic synthetic OcrResult formatter edge cases (sparse cells & pipe escaping)
  {
    OcrResult synthetic;
    synthetic.ok = true;
    synthetic.usedWinRt = true;

    OcrLine r0;
    r0.bounds = RECT{10, 10, 460, 34};
    r0.text = L"Key Value|Note";
    r0.words = {
      {RECT{10, 10, 80, 34}, L"Key"},
      {RECT{240, 10, 460, 34}, L"Value|Note"}
    };

    OcrLine r1;
    r1.bounds = RECT{240, 50, 380, 74};
    r1.text = L"OnlyCol2";
    r1.words = {{RECT{240, 50, 380, 74}, L"OnlyCol2"}};

    synthetic.lines = {r0, r1};
    const std::wstring tsv = FormatOcrTableTsv(synthetic);
    const std::wstring md = FormatOcrTableMarkdown(synthetic);
    ok &= Check(tsv == L"Key\tValue|Note\n\tOnlyCol2", "TSV preserves sparse empty first column");
    ok &= Check(md == L"| Key | Value\\|Note |\n| --- | --- |\n|  | OnlyCol2 |",
                "Markdown escapes pipe and preserves sparse column alignment");
  }

  if (SUCCEEDED(hrCo)) CoUninitialize();
  Gdiplus::GdiplusShutdown(gdipToken);

  if (ok) std::cout << "ocr_test passed\n";
  return ok ? 0 : 1;
}
