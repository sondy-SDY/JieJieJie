#include "ocr_ai_sheet.h"
#include "glass_ui.h"
#include "i18n.h"
#include "theme.h"

#include <array>
#include <dwmapi.h>

namespace feather {
namespace {

constexpr wchar_t kSheetClass[] = L"JJJ.OcrAiSheet";
constexpr DWORD kDwmwaUseImmersiveDarkMode = 20;

constexpr UINT kMsgOcrDone = WM_APP + 101;
constexpr UINT kMsgAiDone = WM_APP + 102;
constexpr UINT_PTR kQrDebounceTimer = 501;
constexpr UINT_PTR kStatusToastTimer = 502;

constexpr int kMinLogicalW = 460;
constexpr int kMinLogicalH = 380;
constexpr int kDefaultLogicalW = 560;
constexpr int kDefaultLogicalH = 470;

enum CtrlId : int {
  IdOcrEdit = 301,
  IdAiPromptEdit = 302,
  IdAiResponseEdit = 303,
  IdQrInputEdit = 304,

  IdBtnOcrCopy = 310,
  IdBtnOcrPin = 311,
  IdBtnOcrRerun = 312,
  IdBtnClose = 313,

  IdBtnAiRun = 320,
  IdBtnAiCopy = 321,
  IdBtnAiCopyCode = 322,
  IdBtnAiPin = 323,

  IdBtnQrCopyImg = 330,
  IdBtnQrSavePng = 331,
  IdBtnQrPinCard = 332,
  IdBtnQrCopyDecoded = 333,
  IdBtnQrOpenDecoded = 334,
};

struct OcrAsyncPayload {
  OcrResult ocr;
  QrDecodeResult qr;
  uint32_t elapsedMs{0};
};

struct AiAsyncPayload {
  AiResult result;
  std::wstring promptLabel;
};

std::wstring ToCrLf(std::wstring_view text) {
  std::wstring out;
  out.reserve(text.size() + 32);
  for (size_t i = 0; i < text.size(); ++i) {
    if (text[i] == L'\n' && (i == 0 || text[i - 1] != L'\r')) out.push_back(L'\r');
    out.push_back(text[i]);
  }
  return out;
}

std::wstring FromCrLf(std::wstring_view text) {
  std::wstring out;
  out.reserve(text.size());
  for (wchar_t ch : text) {
    if (ch != L'\r') out.push_back(ch);
  }
  return out;
}

std::wstring ExtractFirstCodeBlock(std::wstring_view text) {
  const size_t open = text.find(L"```");
  if (open == std::wstring_view::npos) return std::wstring(text);
  size_t lineEnd = text.find(L'\n', open + 3);
  if (lineEnd == std::wstring_view::npos) return std::wstring(text);
  const size_t close = text.find(L"```", lineEnd + 1);
  if (close == std::wstring_view::npos) return std::wstring(text.substr(lineEnd + 1));
  std::wstring_view block = text.substr(lineEnd + 1, close - (lineEnd + 1));
  while (!block.empty() && (block.back() == L'\r' || block.back() == L'\n')) block.remove_suffix(1);
  return std::wstring(block);
}

std::vector<AiVisionPreset> DefaultVisionPresets() {
  return {
    {L"explain", L"Explain", L"解释内容",
     L"Explain what is shown in this screenshot clearly and concisely.",
     L"请清晰简明地解释这张截图中的内容。", false},
    {L"summarize", L"Summarize", L"总结要点",
     L"Summarize the key points from this image as concise bullet points.",
     L"请用简洁的要点总结这张图片中的核心信息。", false},
    {L"code", L"Extract Code", L"提取代码",
     L"Extract all visible code accurately into a single fenced Markdown code block without commentary.",
     L"请准确提取图片中的所有代码，并放入单个 Markdown 代码块中，不要添加多余解释。", true},
    {L"table", L"Markdown Table", L"转 Markdown 表格",
     L"Convert the tabular data in this image into a clean GitHub-flavored Markdown table.",
     L"请将图片中的表格数据整理为规范的 Markdown 表格。", true},
    {L"latex", L"LaTeX", L"公式转 LaTeX",
     L"Transcribe the mathematical formulas in this image into clean LaTeX wrapped in a code block.",
     L"请将图片中的数学公式准确转换为 LaTeX，并放入代码块中。", true},
    {L"translate", L"Translate", L"流畅翻译",
     L"Translate the visible text in this image into natural English (or Chinese if already English).",
     L"请将图片中的文字自然流畅地翻译为简体中文（如已是中文则翻译为英文）。", false},
  };
}

Gdiplus::Color OpaqueColor(Gdiplus::Color c) {
  return Gdiplus::Color(255, c.GetR(), c.GetG(), c.GetB());
}

void DrawTextLabel(Gdiplus::Graphics& g, std::wstring_view text, const Gdiplus::RectF& rect,
                   float pxSize, Gdiplus::Color color,
                   Gdiplus::FontStyle style = Gdiplus::FontStyleRegular,
                   Gdiplus::StringAlignment align = Gdiplus::StringAlignmentNear,
                   const wchar_t* family = nullptr) {
  Gdiplus::Font font(family ? family : UiFontFamily(), pxSize, style, Gdiplus::UnitPixel);
  Gdiplus::StringFormat fmt;
  fmt.SetAlignment(align);
  fmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);
  fmt.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
  fmt.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
  std::wstring copy(text);
  Gdiplus::SolidBrush brush(color);
  g.DrawString(copy.c_str(), static_cast<INT>(copy.size()), &font, rect, &fmt, &brush);
}

std::wstring GetEditText(HWND edit) {
  if (!edit || !IsWindow(edit)) return {};
  const int len = GetWindowTextLengthW(edit);
  if (len <= 0) return {};
  std::wstring buf(static_cast<size_t>(len) + 1, L'\0');
  const int copied = GetWindowTextW(edit, buf.data(), len + 1);
  buf.resize(static_cast<size_t>(std::max(0, copied)));
  return FromCrLf(buf);
}

struct SheetInstance {
  HINSTANCE instance{};
  HWND window{};
  Image image;
  OcrAiSheetOptions options;
  OcrAiSheetCallbacks callbacks;
  std::vector<AiVisionPreset> presets;

  OcrAiTab activeTab{OcrAiTab::OcrText};
  OcrOutputFormat ocrFormat{OcrOutputFormat::Plain};
  OcrResult ocrResult;
  QrDecodeResult decodedQr;
  bool ocrRunning{false};
  bool aiRunning{false};
  uint32_t ocrLatencyMs{0};

  Image generatedQr;
  HBITMAP qrBitmap{};
  QrEcLevel qrEc{QrEcLevel::Medium};

  std::wstring statusText;
  std::wstring transientStatus;
  std::shared_ptr<std::atomic<bool>> alive{std::make_shared<std::atomic<bool>>(true)};

  // Child Win32 controls
  HWND ocrEdit{};
  HWND aiPromptEdit{};
  HWND aiResponseEdit{};
  HWND qrInputEdit{};

  HWND btnOcrCopy{};
  HWND btnOcrPin{};
  HWND btnOcrRerun{};
  HWND btnAiRun{};
  HWND btnAiCopy{};
  HWND btnAiCopyCode{};
  HWND btnAiPin{};
  HWND btnQrCopyImg{};
  HWND btnQrSavePng{};
  HWND btnQrPinCard{};
  HWND btnQrCopyDecoded{};
  HWND btnQrOpenDecoded{};
  HWND btnClose{};

  // GDI resources
  HFONT uiFont{};
  HFONT monoFont{};
  HFONT boldFont{};
  HBRUSH editBrush{};
  COLORREF editBrushColor{0};
  float scale{1.0f};

  // Interactive custom-painted hit regions (client pixels)
  std::array<RECT, 3> tabRects{};
  std::array<RECT, 4> formatRects{};
  std::vector<RECT> chipRects;
  std::array<RECT, 3> ecRects{};
  RECT ocrQrBannerRect{};
  RECT ocrQrCopyRect{};
  RECT ocrQrOpenRect{};
  RECT qrPreviewRect{};

  int hoverTab{-1};
  int hoverFormat{-1};
  int hoverChip{-1};
  int hoverEc{-1};
  int selectedChip{-1};

  ~SheetInstance() {
    alive->store(false);
    if (qrBitmap) DeleteObject(qrBitmap);
    if (uiFont) DeleteObject(uiFont);
    if (monoFont) DeleteObject(monoFont);
    if (boldFont) DeleteObject(boldFont);
    if (editBrush) DeleteObject(editBrush);
  }

  int S(int logicalPx) const {
    return static_cast<int>(std::lround(logicalPx * scale));
  }

  void RecreateFonts() {
    if (uiFont) DeleteObject(uiFont);
    if (monoFont) DeleteObject(monoFont);
    if (boldFont) DeleteObject(boldFont);
    uiFont = CreateFontW(-S(13), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                         DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                         CLEARTYPE_QUALITY, DEFAULT_PITCH, UiFontFamily());
    monoFont = CreateFontW(-S(12), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                           DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                           CLEARTYPE_QUALITY, FIXED_PITCH, MonoFontFamily());
    boldFont = CreateFontW(-S(12), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                           DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                           CLEARTYPE_QUALITY, DEFAULT_PITCH, UiFontFamily());
  }

  void SetTransientStatus(std::wstring msg) {
    transientStatus = std::move(msg);
    KillTimer(window, kStatusToastTimer);
    SetTimer(window, kStatusToastTimer, 2400, nullptr);
    InvalidateRect(window, nullptr, FALSE);
  }

  void OpenUrlSafe(std::wstring_view url) {
    if (!IsQrUrl(url)) return;
    if (callbacks.onOpenUrl) {
      callbacks.onOpenUrl(url);
    } else {
      std::wstring copy(url);
      ShellExecuteW(window, L"open", copy.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
  }

  void UpdateOcrDisplay() {
    if (!ocrEdit) return;
    const bool useMono = ocrFormat != OcrOutputFormat::Plain;
    SendMessageW(ocrEdit, WM_SETFONT,
                 reinterpret_cast<WPARAM>(useMono ? monoFont : uiFont), TRUE);
    if (ocrRunning) {
      SetWindowTextW(ocrEdit, std::wstring(TrDual(
          L"Recognizing text with Windows OCR...",
          L"正在使用 Windows OCR 识别文字…")).c_str());
      return;
    }
    if (image.empty()) {
      SetWindowTextW(ocrEdit, std::wstring(TrDual(
          L"No image attached. Switch to QR Code to generate a QR card.",
          L"未附加图片，可切换到「二维码」标签页生成二维码卡片。")).c_str());
      return;
    }
    if (!ocrResult.ok) {
      const std::wstring msg = ocrResult.error.empty()
          ? std::wstring(TrDual(L"OCR did not succeed.", L"OCR 识别失败。"))
          : ocrResult.error;
      SetWindowTextW(ocrEdit, ToCrLf(msg).c_str());
      return;
    }
    const std::wstring formatted = FormatOcr(ocrResult, ocrFormat);
    if (formatted.empty()) {
      SetWindowTextW(ocrEdit, std::wstring(TrDual(
          L"(No text detected in this image.)",
          L"（未在图片中检测到文字。）")).c_str());
    } else {
      SetWindowTextW(ocrEdit, ToCrLf(formatted).c_str());
    }
  }

  void RefreshQrPreview() {
    if (qrBitmap) {
      DeleteObject(qrBitmap);
      qrBitmap = nullptr;
    }
    generatedQr = {};
    const std::wstring input = GetEditText(qrInputEdit);
    const std::wstring trimmed = [&]() -> std::wstring {
      const size_t a = input.find_first_not_of(L" \t\r\n");
      if (a == std::wstring::npos) return {};
      const size_t b = input.find_last_not_of(L" \t\r\n");
      return input.substr(a, b - a + 1);
    }();
    if (!trimmed.empty()) {
      generatedQr = EncodeQrImage(WideToUtf8(trimmed), 6, 4, qrEc);
      if (!generatedQr.empty()) {
        qrBitmap = CreateBitmap(generatedQr);
      }
    }
    const bool hasQr = !generatedQr.empty();
    if (btnQrCopyImg) EnableWindow(btnQrCopyImg, hasQr ? TRUE : FALSE);
    if (btnQrSavePng) EnableWindow(btnQrSavePng, hasQr ? TRUE : FALSE);
    if (btnQrPinCard) EnableWindow(btnQrPinCard, hasQr ? TRUE : FALSE);
    InvalidateRect(window, nullptr, FALSE);
  }

  void StartOcrWorker() {
    if (image.empty() || ocrRunning) return;
    ocrRunning = true;
    statusText = std::wstring(TrDual(L"Scanning...", L"正在识别…"));
    UpdateOcrDisplay();
    InvalidateRect(window, nullptr, FALSE);

    Image imgCopy = image;
    std::wstring lang = options.ocrLanguage;
    HWND target = window;
    auto aliveFlag = alive;
    const bool needQr = !options.precomputedQr.has_value();

    std::thread([img = std::move(imgCopy), lang = std::move(lang),
                 target, aliveFlag, needQr]() {
      const ULONGLONG t0 = GetTickCount64();
      auto* payload = new OcrAsyncPayload;
      payload->ocr = RunOcr(img, lang);
      if (needQr) payload->qr = DecodeQr(img);
      payload->elapsedMs = static_cast<uint32_t>(GetTickCount64() - t0);
      if (!aliveFlag->load() || !IsWindow(target) ||
          !PostMessageW(target, kMsgOcrDone, 0, reinterpret_cast<LPARAM>(payload))) {
        delete payload;
      }
    }).detach();
  }

  void StartAiPrompt(std::wstring prompt, std::wstring label) {
    if (aiRunning) return;
    if (prompt.empty()) {
      SetTransientStatus(std::wstring(TrDual(L"Enter a prompt first", L"请先输入提问内容")));
      return;
    }
    if (!callbacks.onRunAiPrompt) {
      SetWindowTextW(aiResponseEdit, ToCrLf(TrDual(
          L"AI Vision backend is not connected. Configure an AI provider in Settings -> AI & OCR.",
          L"尚未连接 AI 视觉服务，请在「设置 -> AI 与 OCR」中配置接口。")).c_str());
      return;
    }
    if (image.empty()) {
      SetTransientStatus(std::wstring(TrDual(L"No image to analyze", L"没有可分析的图片")));
      return;
    }

    aiRunning = true;
    if (btnAiRun) EnableWindow(btnAiRun, FALSE);
    statusText = std::wstring(TrDual(L"AI analyzing...", L"AI 分析中…"));
    SetWindowTextW(aiResponseEdit, std::wstring(TrDual(
        L"Sending image to AI Vision...", L"正在请求 AI 视觉分析…")).c_str());
    InvalidateRect(window, nullptr, FALSE);

    Image imgCopy = image;
    std::wstring ocrCtx = ocrResult.ok ? FormatOcrPlain(ocrResult) : std::wstring{};
    auto runner = callbacks.onRunAiPrompt;
    HWND target = window;
    auto aliveFlag = alive;

    std::thread([img = std::move(imgCopy), prompt = std::move(prompt),
                 ocrCtx = std::move(ocrCtx), label = std::move(label),
                 runner = std::move(runner), target, aliveFlag]() {
      auto* payload = new AiAsyncPayload;
      payload->promptLabel = label;
      payload->result = runner(img, prompt, ocrCtx);
      if (!aliveFlag->load() || !IsWindow(target) ||
          !PostMessageW(target, kMsgAiDone, 0, reinterpret_cast<LPARAM>(payload))) {
        delete payload;
      }
    }).detach();
  }

  void SetActiveTab(OcrAiTab tab) {
    activeTab = tab;
    UpdateControlVisibility();
    Layout();
    InvalidateRect(window, nullptr, FALSE);
  }

  void UpdateControlVisibility() {
    const int showOcr = (activeTab == OcrAiTab::OcrText) ? SW_SHOW : SW_HIDE;
    const int showAi = (activeTab == OcrAiTab::AiVision) ? SW_SHOW : SW_HIDE;
    const int showQr = (activeTab == OcrAiTab::QrCode) ? SW_SHOW : SW_HIDE;
    const int showQrDecoded = (activeTab == OcrAiTab::QrCode && decodedQr.ok) ? SW_SHOW : SW_HIDE;

    ShowWindow(ocrEdit, showOcr);
    ShowWindow(btnOcrCopy, showOcr);
    ShowWindow(btnOcrPin, showOcr);
    ShowWindow(btnOcrRerun, showOcr);

    ShowWindow(aiPromptEdit, showAi);
    ShowWindow(aiResponseEdit, showAi);
    ShowWindow(btnAiRun, showAi);
    ShowWindow(btnAiCopy, showAi);
    ShowWindow(btnAiCopyCode, showAi);
    ShowWindow(btnAiPin, showAi);

    ShowWindow(qrInputEdit, showQr);
    ShowWindow(btnQrCopyImg, showQr);
    ShowWindow(btnQrSavePng, showQr);
    ShowWindow(btnQrPinCard, showQr);
    ShowWindow(btnQrCopyDecoded, showQrDecoded);
    ShowWindow(btnQrOpenDecoded, (showQrDecoded == SW_SHOW && decodedQr.isUrl) ? SW_SHOW : SW_HIDE);
  }

  void Layout() {
    RECT rc{};
    GetClientRect(window, &rc);
    const int w = RectWidth(rc);
    const int h = RectHeight(rc);
    if (w <= 0 || h <= 0) return;

    const int pad = S(16);
    const int headerH = S(46);
    const int footerH = S(48);

    // Tab pills in header
    const int tabY = S(10);
    const int tabH = S(28);
    int tx = pad + S(30);
    const int tabW = S(96);
    for (int i = 0; i < 3; ++i) {
      tabRects[static_cast<size_t>(i)] = RECT{tx, tabY, tx + tabW, tabY + tabH};
      tx += tabW + S(6);
    }

    const int contentTop = headerH + S(8);
    const int contentBottom = h - footerH - S(8);
    const int contentW = std::max(S(100), w - pad * 2);

    // Footer close button
    const int btnH = S(30);
    const int btnY = h - footerH + S(9);
    const int closeW = S(76);
    MoveWindow(btnClose, w - pad - closeW, btnY, closeW, btnH, TRUE);

    // Tab 1: OCR Text layout
    const int segH = S(28);
    const int segW = std::min(S(102), (contentW - S(12)) / 4);
    int sx = pad;
    for (int i = 0; i < 4; ++i) {
      formatRects[static_cast<size_t>(i)] = RECT{sx, contentTop, sx + segW, contentTop + segH};
      sx += segW + S(4);
    }
    int ocrEditTop = contentTop + segH + S(10);
    ocrQrBannerRect = {};
    ocrQrCopyRect = {};
    ocrQrOpenRect = {};
    if (decodedQr.ok) {
      const int bannerH = S(30);
      ocrQrBannerRect = RECT{pad, ocrEditTop, w - pad, ocrEditTop + bannerH};
      int rx = ocrQrBannerRect.right - S(6);
      if (decodedQr.isUrl) {
        ocrQrOpenRect = RECT{rx - S(68), ocrEditTop + S(4), rx, ocrEditTop + bannerH - S(4)};
        rx -= S(74);
      }
      ocrQrCopyRect = RECT{rx - S(58), ocrEditTop + S(4), rx, ocrEditTop + bannerH - S(4)};
      ocrEditTop += bannerH + S(8);
    }
    MoveWindow(ocrEdit, pad, ocrEditTop, contentW, std::max(S(60), contentBottom - ocrEditTop), TRUE);

    int fx = pad;
    MoveWindow(btnOcrCopy, fx, btnY, S(96), btnH, TRUE); fx += S(104);
    MoveWindow(btnOcrPin, fx, btnY, S(106), btnH, TRUE); fx += S(114);
    MoveWindow(btnOcrRerun, fx, btnY, S(86), btnH, TRUE);

    // Tab 2: AI Vision layout (6 preset chips in 2 rows of 3)
    chipRects.resize(presets.size());
    const int cols = 3;
    const int chipGap = S(6);
    const int chipH = S(28);
    const int chipW = (contentW - chipGap * (cols - 1)) / cols;
    int chipBottom = contentTop;
    for (size_t i = 0; i < presets.size(); ++i) {
      const int row = static_cast<int>(i) / cols;
      const int col = static_cast<int>(i) % cols;
      const int cx = pad + col * (chipW + chipGap);
      const int cy = contentTop + row * (chipH + S(6));
      chipRects[i] = RECT{cx, cy, cx + chipW, cy + chipH};
      chipBottom = std::max(chipBottom, cy + chipH);
    }
    const int promptY = chipBottom + S(10);
    const int promptH = S(30);
    const int runBtnW = S(78);
    MoveWindow(aiPromptEdit, pad, promptY, std::max(S(100), contentW - runBtnW - S(8)), promptH, TRUE);
    MoveWindow(btnAiRun, w - pad - runBtnW, promptY, runBtnW, promptH, TRUE);
    const int respY = promptY + promptH + S(8);
    MoveWindow(aiResponseEdit, pad, respY, contentW, std::max(S(60), contentBottom - respY), TRUE);

    fx = pad;
    MoveWindow(btnAiCopy, fx, btnY, S(84), btnH, TRUE); fx += S(92);
    MoveWindow(btnAiCopyCode, fx, btnY, S(102), btnH, TRUE); fx += S(110);
    MoveWindow(btnAiPin, fx, btnY, S(96), btnH, TRUE);

    // Tab 3: QR Code layout
    int qrTop = contentTop;
    if (decodedQr.ok) {
      const int bannerH = S(54);
      int rx = w - pad - S(10);
      if (decodedQr.isUrl) {
        MoveWindow(btnQrOpenDecoded, rx - S(82), qrTop + S(13), S(82), S(28), TRUE);
        rx -= S(90);
      }
      MoveWindow(btnQrCopyDecoded, rx - S(72), qrTop + S(13), S(72), S(28), TRUE);
      qrTop += bannerH + S(10);
    }

    const int inputLabelH = S(20);
    const int inputH = S(30);
    MoveWindow(qrInputEdit, pad, qrTop + inputLabelH, contentW - S(124), inputH, TRUE);

    // EC level pills (M / Q / H) to right of input
    const int ecW = S(36);
    int ecx = w - pad - ecW * 3 - S(8);
    for (int i = 0; i < 3; ++i) {
      ecRects[static_cast<size_t>(i)] = RECT{ecx, qrTop + inputLabelH, ecx + ecW, qrTop + inputLabelH + inputH};
      ecx += ecW + S(4);
    }

    const int previewTop = qrTop + inputLabelH + inputH + S(12);
    qrPreviewRect = RECT{pad, previewTop, w - pad, std::max(previewTop + S(80), contentBottom)};

    fx = pad;
    MoveWindow(btnQrCopyImg, fx, btnY, S(98), btnH, TRUE); fx += S(106);
    MoveWindow(btnQrSavePng, fx, btnY, S(92), btnH, TRUE); fx += S(100);
    MoveWindow(btnQrPinCard, fx, btnY, S(104), btnH, TRUE);
  }

  void Paint() {
    PAINTSTRUCT ps{};
    HDC target = BeginPaint(window, &ps);
    RECT client{};
    GetClientRect(window, &client);
    const int w = RectWidth(client);
    const int h = RectHeight(client);
    if (w <= 0 || h <= 0) {
      EndPaint(window, &ps);
      return;
    }

    HDC mem = CreateCompatibleDC(target);
    HBITMAP bmp = CreateCompatibleBitmap(target, w, h);
    HGDIOBJ old = SelectObject(mem, bmp);

    {
      Gdiplus::Graphics g(mem);
      g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
      g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);

      const Theme& theme = CurrentTheme();
      Gdiplus::LinearGradientBrush bg(
          Gdiplus::PointF(0.0f, 0.0f),
          Gdiplus::PointF(static_cast<float>(w), static_cast<float>(h)),
          OpaqueColor(theme.bgGradientStart), OpaqueColor(theme.bgGradientEnd));
      g.FillRectangle(&bg, 0, 0, w, h);

      // Header bar separator & brand prism
      const int headerH = S(46);
      DrawBrandMark(g, Gdiplus::RectF(static_cast<float>(S(16)), static_cast<float>(S(12)),
                                      static_cast<float>(S(22)), static_cast<float>(S(22))), theme);
      Gdiplus::Pen sep(theme.borderSubtle, 1.0f);
      g.DrawLine(&sep, static_cast<float>(S(16)), static_cast<float>(headerH),
                 static_cast<float>(w - S(16)), static_cast<float>(headerH));

      // Draw 3 glass tabs
      const std::array<std::wstring_view, 3> tabLabels = {
        TrDual(L"OCR Text", L"OCR 文字"),
        TrDual(L"AI Vision", L"AI 视觉"),
        TrDual(L"QR Code", L"二维码")
      };
      const std::array<UiIcon, 3> tabIcons = {UiIcon::Ocr, UiIcon::Sparkles, UiIcon::QrCode};
      for (int i = 0; i < 3; ++i) {
        const RECT& r = tabRects[static_cast<size_t>(i)];
        const bool active = static_cast<int>(activeTab) == i;
        const bool hovered = hoverTab == i;
        Gdiplus::RectF rf(static_cast<float>(r.left), static_cast<float>(r.top),
                          static_cast<float>(RectWidth(r)), static_cast<float>(RectHeight(r)));
        if (active || hovered) {
          auto path = CreateThemePath(rf, theme.buttonRadius * scale, theme.chamfered);
          Gdiplus::SolidBrush fill(active ? theme.accentPrimary : theme.surfaceHover);
          g.FillPath(&fill, path.get());
        }
        const Gdiplus::Color fg = active ? theme.textOnAccent : theme.textPrimary;
        DrawUiIcon(g, tabIcons[static_cast<size_t>(i)],
                   Gdiplus::RectF(rf.X + S(10), rf.Y + (rf.Height - S(14)) * 0.5f,
                                  static_cast<float>(S(14)), static_cast<float>(S(14))),
                   fg, 1.4f);
        DrawTextLabel(g, tabLabels[static_cast<size_t>(i)],
                      Gdiplus::RectF(rf.X + S(27), rf.Y, rf.Width - S(32), rf.Height),
                      12.0f * scale, fg,
                      active ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular);
      }

      // Status pill on right side of header
      const std::wstring& badge = !transientStatus.empty() ? transientStatus : statusText;
      if (!badge.empty()) {
        const int pillLeft = tabRects[2].right + S(8);
        const int pillW = w - S(16) - pillLeft;
        if (pillW > S(56)) {
          DrawTextLabel(g, badge,
                        Gdiplus::RectF(static_cast<float>(pillLeft), static_cast<float>(S(10)),
                                       static_cast<float>(pillW), static_cast<float>(S(28))),
                        10.5f * scale,
                        !transientStatus.empty() ? theme.semanticSuccess : theme.textMuted,
                        Gdiplus::FontStyleRegular, Gdiplus::StringAlignmentFar, MonoFontFamily());
        }
      }

      // Tab-specific custom chrome
      if (activeTab == OcrAiTab::OcrText) {
        const std::array<std::wstring_view, 4> fmtLabels = {
          TrDual(L"Plain", L"纯文本"),
          TrDual(L"Layout", L"保留排版"),
          TrDual(L"Table TSV", L"表格 TSV"),
          TrDual(L"Markdown", L"Markdown")
        };
        for (int i = 0; i < 4; ++i) {
          const RECT& r = formatRects[static_cast<size_t>(i)];
          const bool active = static_cast<int>(ocrFormat) == i;
          const bool hovered = hoverFormat == i;
          Gdiplus::RectF rf(static_cast<float>(r.left), static_cast<float>(r.top),
                            static_cast<float>(RectWidth(r)), static_cast<float>(RectHeight(r)));
          auto path = CreateThemePath(rf, theme.buttonRadius * scale, theme.chamfered);
          Gdiplus::SolidBrush bgBrush(active ? theme.surfaceActive
                                             : (hovered ? theme.surfaceHover : theme.surfaceCard));
          g.FillPath(&bgBrush, path.get());
          Gdiplus::Pen rim(active ? theme.accentBorder : theme.borderSubtle, 1.0f);
          g.DrawPath(&rim, path.get());
          DrawTextLabel(g, fmtLabels[static_cast<size_t>(i)], rf, 11.5f * scale,
                        active ? theme.textAccent : theme.textSecondary,
                        active ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular,
                        Gdiplus::StringAlignmentCenter);
        }

        if (decodedQr.ok && IsUsefulRect(ocrQrBannerRect)) {
          Gdiplus::RectF br(static_cast<float>(ocrQrBannerRect.left), static_cast<float>(ocrQrBannerRect.top),
                            static_cast<float>(RectWidth(ocrQrBannerRect)), static_cast<float>(RectHeight(ocrQrBannerRect)));
          auto bp = CreateThemePath(br, theme.buttonRadius * scale, theme.chamfered);
          Gdiplus::SolidBrush fill(theme.surfaceHover);
          g.FillPath(&fill, bp.get());
          Gdiplus::Pen border(theme.accentBorder, 1.0f);
          g.DrawPath(&border, bp.get());
          DrawUiIcon(g, UiIcon::QrCode,
                     Gdiplus::RectF(br.X + S(8), br.Y + (br.Height - S(14)) * 0.5f,
                                    static_cast<float>(S(14)), static_cast<float>(S(14))),
                     theme.textAccent, 1.4f);
          const float textRight = static_cast<float>(ocrQrCopyRect.left - S(8));
          DrawTextLabel(g, decodedQr.text,
                        Gdiplus::RectF(br.X + S(28), br.Y, std::max(20.0f, textRight - (br.X + S(28))), br.Height),
                        11.0f * scale, theme.textPrimary, Gdiplus::FontStyleRegular,
                        Gdiplus::StringAlignmentNear, MonoFontFamily());

          const auto drawBannerBtn = [&](const RECT& r, std::wstring_view lbl, bool accent) {
            Gdiplus::RectF cr(static_cast<float>(r.left), static_cast<float>(r.top),
                              static_cast<float>(RectWidth(r)), static_cast<float>(RectHeight(r)));
            auto cp = CreateThemePath(cr, 5.0f * scale, theme.chamfered);
            Gdiplus::SolidBrush cb(accent ? theme.accentPrimary : theme.surfaceElevated);
            g.FillPath(&cb, cp.get());
            DrawTextLabel(g, lbl, cr, 10.5f * scale,
                          accent ? theme.textOnAccent : theme.textPrimary,
                          Gdiplus::FontStyleBold, Gdiplus::StringAlignmentCenter);
          };
          drawBannerBtn(ocrQrCopyRect, Tr(StrId::ActionCopy), false);
          if (decodedQr.isUrl && IsUsefulRect(ocrQrOpenRect)) {
            drawBannerBtn(ocrQrOpenRect, Tr(StrId::PreviewOpenUrl), true);
          }
        }
      } else if (activeTab == OcrAiTab::AiVision) {
        for (size_t i = 0; i < presets.size() && i < chipRects.size(); ++i) {
          const RECT& r = chipRects[i];
          const bool sel = selectedChip == static_cast<int>(i);
          const bool hov = hoverChip == static_cast<int>(i);
          Gdiplus::RectF rf(static_cast<float>(r.left), static_cast<float>(r.top),
                            static_cast<float>(RectWidth(r)), static_cast<float>(RectHeight(r)));
          auto path = CreateThemePath(rf, theme.buttonRadius * scale, theme.chamfered);
          Gdiplus::SolidBrush fill(sel ? theme.surfaceActive
                                       : (hov ? theme.surfaceHover : theme.surfaceCard));
          g.FillPath(&fill, path.get());
          Gdiplus::Pen rim(sel ? theme.accentBorder : theme.borderSubtle, 1.0f);
          g.DrawPath(&rim, path.get());
          const std::wstring& chipName = IsChinese() ? presets[i].nameZh : presets[i].nameEn;
          DrawTextLabel(g, chipName, rf, 11.5f * scale,
                        sel ? theme.textAccent : theme.textPrimary,
                        sel ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular,
                        Gdiplus::StringAlignmentCenter);
        }
      } else if (activeTab == OcrAiTab::QrCode) {
        const int pad = S(16);
        int qrTop = headerH + S(8);
        if (decodedQr.ok) {
          const int bannerH = S(54);
          Gdiplus::RectF br(static_cast<float>(pad), static_cast<float>(qrTop),
                            static_cast<float>(w - pad * 2), static_cast<float>(bannerH));
          auto bp = CreateThemePath(br, theme.buttonRadius * scale, theme.chamfered);
          Gdiplus::SolidBrush fill(theme.surfaceCard);
          g.FillPath(&fill, bp.get());
          Gdiplus::Pen rim(theme.accentBorder, 1.0f);
          g.DrawPath(&rim, bp.get());
          DrawUiIcon(g, UiIcon::QrCode,
                     Gdiplus::RectF(br.X + S(12), br.Y + S(16), static_cast<float>(S(20)), static_cast<float>(S(20))),
                     theme.textAccent, 1.5f);
          const float btnReserve = decodedQr.isUrl ? static_cast<float>(S(182)) : static_cast<float>(S(94));
          DrawTextLabel(g, TrDual(L"Decoded QR Payload", L"已识别二维码内容"),
                        Gdiplus::RectF(br.X + S(40), br.Y + S(6), br.Width - S(48) - btnReserve, static_cast<float>(S(18))),
                        11.0f * scale, theme.textAccent, Gdiplus::FontStyleBold);
          DrawTextLabel(g, decodedQr.text,
                        Gdiplus::RectF(br.X + S(40), br.Y + S(25), br.Width - S(48) - btnReserve, static_cast<float>(S(22))),
                        11.5f * scale, theme.textPrimary, Gdiplus::FontStyleRegular,
                        Gdiplus::StringAlignmentNear, MonoFontFamily());
          qrTop += bannerH + S(10);
        }

        DrawTextLabel(g, TrDual(L"Generate QR Code (text or URL):", L"生成二维码（输入文字或网址）："),
                      Gdiplus::RectF(static_cast<float>(pad), static_cast<float>(qrTop),
                                     static_cast<float>(w - pad * 2), static_cast<float>(S(18))),
                      11.5f * scale, theme.textSecondary);

        static constexpr std::array<const wchar_t*, 3> kEcNames = {L"M", L"Q", L"H"};
        static constexpr std::array<QrEcLevel, 3> kEcVals = {QrEcLevel::Medium, QrEcLevel::Quartile, QrEcLevel::High};
        for (int i = 0; i < 3; ++i) {
          const RECT& r = ecRects[static_cast<size_t>(i)];
          const bool active = qrEc == kEcVals[static_cast<size_t>(i)];
          const bool hovered = hoverEc == i;
          Gdiplus::RectF rf(static_cast<float>(r.left), static_cast<float>(r.top),
                            static_cast<float>(RectWidth(r)), static_cast<float>(RectHeight(r)));
          auto p = CreateThemePath(rf, theme.buttonRadius * scale, theme.chamfered);
          Gdiplus::SolidBrush fill(active ? theme.accentPrimary : (hovered ? theme.surfaceHover : theme.surfaceCard));
          g.FillPath(&fill, p.get());
          DrawTextLabel(g, kEcNames[static_cast<size_t>(i)], rf, 11.0f * scale,
                        active ? theme.textOnAccent : theme.textSecondary,
                        Gdiplus::FontStyleBold, Gdiplus::StringAlignmentCenter, MonoFontFamily());
        }

        // Crisp live QR preview card
        Gdiplus::RectF stage(static_cast<float>(qrPreviewRect.left), static_cast<float>(qrPreviewRect.top),
                             static_cast<float>(RectWidth(qrPreviewRect)), static_cast<float>(RectHeight(qrPreviewRect)));
        auto sp = CreateThemePath(stage, theme.buttonRadius * scale, theme.chamfered);
        Gdiplus::SolidBrush stageFill(theme.surfaceCard);
        g.FillPath(&stageFill, sp.get());
        Gdiplus::Pen stageRim(theme.borderSubtle, 1.0f);
        g.DrawPath(&stageRim, sp.get());

        if (qrBitmap && !generatedQr.empty()) {
          const int avail = std::max(S(48), std::min(RectWidth(qrPreviewRect), RectHeight(qrPreviewRect)) - S(24));
          const int plateDim = avail;
          const int px = qrPreviewRect.left + (RectWidth(qrPreviewRect) - plateDim) / 2;
          const int py = qrPreviewRect.top + (RectHeight(qrPreviewRect) - plateDim) / 2;
          auto whitePlate = CreateThemePath(
              Gdiplus::RectF(static_cast<float>(px), static_cast<float>(py),
                             static_cast<float>(plateDim), static_cast<float>(plateDim)),
              8.0f * scale, false);
          Gdiplus::SolidBrush wb(Gdiplus::Color(255, 255, 255, 255));
          g.FillPath(&wb, whitePlate.get());

          const int inset = S(6);
          const int qrDim = std::max(S(32), plateDim - inset * 2);
          Gdiplus::Bitmap bmpObj(qrBitmap, nullptr);
          g.SetInterpolationMode(Gdiplus::InterpolationModeNearestNeighbor);
          g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
          g.DrawImage(&bmpObj, px + inset, py + inset, qrDim, qrDim);
        } else {
          DrawTextLabel(g, TrDual(L"Type text or URL above for live QR preview",
                                  L"在上方输入文字或链接以实时生成二维码"),
                        stage, 12.0f * scale, theme.textMuted,
                        Gdiplus::FontStyleRegular, Gdiplus::StringAlignmentCenter);
        }
      }

      // Footer hairline
      const int footerTop = h - S(48);
      g.DrawLine(&sep, static_cast<float>(S(16)), static_cast<float>(footerTop),
                 static_cast<float>(w - S(16)), static_cast<float>(footerTop));
    }

    BitBlt(target, 0, 0, w, h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
    EndPaint(window, &ps);
  }

  void DrawOwnerButton(const DRAWITEMSTRUCT& item) {
    const Theme& theme = CurrentTheme();
    Gdiplus::Graphics g(item.hDC);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);

    const bool primary = (item.CtlID == IdBtnOcrCopy || item.CtlID == IdBtnAiRun ||
                          item.CtlID == IdBtnQrCopyImg || item.CtlID == IdBtnQrOpenDecoded);
    const bool pressed = (item.itemState & ODS_SELECTED) != 0;
    const bool disabled = (item.itemState & ODS_DISABLED) != 0;
    const int w = RectWidth(item.rcItem);
    const int h = RectHeight(item.rcItem);
    g.Clear(OpaqueColor(theme.bgGradientEnd));

    Gdiplus::RectF box(1.0f, 1.0f, static_cast<float>(w - 2), static_cast<float>(h - 2));
    auto path = CreateThemePath(box, theme.buttonRadius * scale, theme.chamfered);

    Gdiplus::Color fill = primary ? theme.accentPrimary : theme.surfaceElevated;
    if (disabled) {
      fill = theme.surfaceCard;
    } else if (pressed) {
      fill = primary ? theme.accentSecondary : theme.surfaceActive;
    }
    Gdiplus::SolidBrush fillBrush(fill);
    g.FillPath(&fillBrush, path.get());

    Gdiplus::Pen border(primary ? theme.accentBorder : theme.borderSubtle, 1.0f);
    g.DrawPath(&border, path.get());

    wchar_t text[128]{};
    GetWindowTextW(item.hwndItem, text, _countof(text));
    const Gdiplus::Color fg = disabled ? theme.textMuted
        : (primary ? theme.textOnAccent : theme.textPrimary);
    DrawTextLabel(g, text, box, 12.0f * scale, fg,
                  primary ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular,
                  Gdiplus::StringAlignmentCenter);
  }

  void HandleCommand(UINT id, UINT notify) {
    if (id == IdQrInputEdit && notify == EN_CHANGE) {
      KillTimer(window, kQrDebounceTimer);
      SetTimer(window, kQrDebounceTimer, 80, nullptr);
      return;
    }

    switch (id) {
      case IdBtnOcrCopy: {
        const std::wstring text = GetEditText(ocrEdit);
        if (!text.empty() && CopyTextToClipboard(window, text)) {
          SetTransientStatus(std::wstring(Tr(StrId::CopiedToast)));
        }
        break;
      }
      case IdBtnOcrPin: {
        const std::wstring text = GetEditText(ocrEdit);
        if (!text.empty() && callbacks.onPinText) {
          callbacks.onPinText(text, TrDual(L"OCR Note", L"OCR 笔记"));
          SetTransientStatus(std::wstring(TrDual(L"Pinned", L"已贴屏")));
        }
        break;
      }
      case IdBtnOcrRerun:
        StartOcrWorker();
        break;
      case IdBtnAiRun: {
        const std::wstring prompt = GetEditText(aiPromptEdit);
        StartAiPrompt(prompt, std::wstring(TrDual(L"Custom", L"自定义")));
        break;
      }
      case IdBtnAiCopy: {
        const std::wstring text = GetEditText(aiResponseEdit);
        if (!text.empty() && CopyTextToClipboard(window, text)) {
          SetTransientStatus(std::wstring(Tr(StrId::CopiedToast)));
        }
        break;
      }
      case IdBtnAiCopyCode: {
        const std::wstring code = ExtractFirstCodeBlock(GetEditText(aiResponseEdit));
        if (!code.empty() && CopyTextToClipboard(window, code)) {
          SetTransientStatus(std::wstring(TrDual(L"Code copied", L"代码已复制")));
        }
        break;
      }
      case IdBtnAiPin: {
        const std::wstring text = GetEditText(aiResponseEdit);
        if (!text.empty() && callbacks.onPinText) {
          callbacks.onPinText(text, TrDual(L"AI Vision Note", L"AI 视觉笔记"));
          SetTransientStatus(std::wstring(TrDual(L"Pinned", L"已贴屏")));
        }
        break;
      }
      case IdBtnQrCopyImg:
        if (!generatedQr.empty() && CopyImageToClipboard(window, generatedQr)) {
          SetTransientStatus(std::wstring(Tr(StrId::PreviewImageCopied)));
        }
        break;
      case IdBtnQrSavePng: {
        if (generatedQr.empty()) break;
        const std::wstring inputText = GetEditText(qrInputEdit);
        Image card = RenderQrCard(inputText, 400);
        const Image& toSave = card.empty() ? generatedQr : card;
        FilenameContext ctx;
        ctx.mode = L"qr";
        ctx.width = toSave.width;
        ctx.height = toSave.height;
        ctx.format = ImageFormat::Png;
        const std::wstring suggested = FormatCaptureFilename(L"JJJ_QR_{yyyy}-{MM}-{dd}_{HH}-{mm}-{ss}", ctx);
        wchar_t file[MAX_PATH]{};
        wcsncpy_s(file, suggested.c_str(), _TRUNCATE);
        OPENFILENAMEW dlg{sizeof(dlg)};
        dlg.hwndOwner = window;
        dlg.lpstrFilter = L"PNG (*.png)\0*.png\0\0";
        dlg.lpstrFile = file;
        dlg.nMaxFile = _countof(file);
        const fs::path dir = options.saveDirectory.empty() ? DefaultCaptureDirectory() : options.saveDirectory;
        dlg.lpstrInitialDir = dir.c_str();
        dlg.lpstrDefExt = L"png";
        dlg.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (GetSaveFileNameW(&dlg) && SavePng(toSave, file)) {
          SetTransientStatus(std::wstring(TrDual(L"Saved PNG", L"已保存 PNG")));
        }
        break;
      }
      case IdBtnQrPinCard: {
        const std::wstring inputText = GetEditText(qrInputEdit);
        if (inputText.empty()) break;
        Image card = RenderQrCard(inputText, 360);
        if (!card.empty() && callbacks.onPinImage) {
          callbacks.onPinImage(card, TrDual(L"QR Card", L"二维码卡片"));
          SetTransientStatus(std::wstring(TrDual(L"Pinned QR", L"已贴屏二维码")));
        }
        break;
      }
      case IdBtnQrCopyDecoded:
        if (decodedQr.ok && CopyTextToClipboard(window, decodedQr.text)) {
          SetTransientStatus(std::wstring(Tr(StrId::PreviewQrCopied)));
        }
        break;
      case IdBtnQrOpenDecoded:
        if (decodedQr.ok && decodedQr.isUrl) OpenUrlSafe(decodedQr.text);
        break;
      case IdBtnClose:
        DestroyWindow(window);
        break;
      default:
        break;
    }
  }
};

std::vector<HWND> g_openSheets;

LRESULT CALLBACK SheetProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
  auto* self = reinterpret_cast<SheetInstance*>(GetWindowLongPtrW(window, GWLP_USERDATA));
  if (message == WM_NCCREATE) {
    self = static_cast<SheetInstance*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
    self->window = window;
    SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
  }
  if (!self) return DefWindowProcW(window, message, wParam, lParam);

  switch (message) {
    case WM_ERASEBKGND:
      return 1;
    case WM_PAINT:
      self->Paint();
      return 0;
    case WM_SIZE:
      self->Layout();
      InvalidateRect(window, nullptr, FALSE);
      return 0;
    case WM_GETMINMAXINFO: {
      auto* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
      mmi->ptMinTrackSize.x = self->S(kMinLogicalW);
      mmi->ptMinTrackSize.y = self->S(kMinLogicalH);
      return 0;
    }
    case WM_DPICHANGED: {
      const UINT dpi = HIWORD(wParam);
      self->scale = std::max(1.0f, static_cast<float>(dpi) / 96.0f);
      self->RecreateFonts();
      if (const auto* suggested = reinterpret_cast<const RECT*>(lParam)) {
        SetWindowPos(window, nullptr, suggested->left, suggested->top,
                     RectWidth(*suggested), RectHeight(*suggested),
                     SWP_NOZORDER | SWP_NOACTIVATE);
      }
      self->UpdateOcrDisplay();
      self->Layout();
      InvalidateRect(window, nullptr, FALSE);
      return 0;
    }
    case WM_CTLCOLOREDIT: {
      HDC dc = reinterpret_cast<HDC>(wParam);
      const Theme& theme = CurrentTheme();
      SetTextColor(dc, theme.win32EditText);
      SetBkColor(dc, theme.win32EditBg);
      if (!self->editBrush || self->editBrushColor != theme.win32EditBg) {
        if (self->editBrush) DeleteObject(self->editBrush);
        self->editBrushColor = theme.win32EditBg;
        self->editBrush = CreateSolidBrush(self->editBrushColor);
      }
      return reinterpret_cast<LRESULT>(self->editBrush);
    }
    case WM_DRAWITEM:
      self->DrawOwnerButton(*reinterpret_cast<const DRAWITEMSTRUCT*>(lParam));
      return TRUE;
    case WM_COMMAND:
      self->HandleCommand(LOWORD(wParam), HIWORD(wParam));
      return 0;
    case WM_MOUSEMOVE: {
      POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
      int hTab = -1, hFmt = -1, hChip = -1, hEc = -1;
      for (int i = 0; i < 3; ++i) {
        if (PtInRect(&self->tabRects[static_cast<size_t>(i)], pt)) hTab = i;
      }
      if (self->activeTab == OcrAiTab::OcrText) {
        for (int i = 0; i < 4; ++i) {
          if (PtInRect(&self->formatRects[static_cast<size_t>(i)], pt)) hFmt = i;
        }
      } else if (self->activeTab == OcrAiTab::AiVision) {
        for (size_t i = 0; i < self->chipRects.size(); ++i) {
          if (PtInRect(&self->chipRects[i], pt)) hChip = static_cast<int>(i);
        }
      } else if (self->activeTab == OcrAiTab::QrCode) {
        for (int i = 0; i < 3; ++i) {
          if (PtInRect(&self->ecRects[static_cast<size_t>(i)], pt)) hEc = i;
        }
      }
      if (hTab != self->hoverTab || hFmt != self->hoverFormat ||
          hChip != self->hoverChip || hEc != self->hoverEc) {
        self->hoverTab = hTab;
        self->hoverFormat = hFmt;
        self->hoverChip = hChip;
        self->hoverEc = hEc;
        InvalidateRect(window, nullptr, FALSE);
      }
      TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, window, 0};
      TrackMouseEvent(&tme);
      return 0;
    }
    case WM_MOUSELEAVE:
      if (self->hoverTab != -1 || self->hoverFormat != -1 ||
          self->hoverChip != -1 || self->hoverEc != -1) {
        self->hoverTab = self->hoverFormat = self->hoverChip = self->hoverEc = -1;
        InvalidateRect(window, nullptr, FALSE);
      }
      return 0;
    case WM_LBUTTONUP: {
      POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
      for (int i = 0; i < 3; ++i) {
        if (PtInRect(&self->tabRects[static_cast<size_t>(i)], pt)) {
          self->SetActiveTab(static_cast<OcrAiTab>(i));
          return 0;
        }
      }
      if (self->activeTab == OcrAiTab::OcrText) {
        for (int i = 0; i < 4; ++i) {
          if (PtInRect(&self->formatRects[static_cast<size_t>(i)], pt)) {
            self->ocrFormat = static_cast<OcrOutputFormat>(i);
            self->UpdateOcrDisplay();
            InvalidateRect(window, nullptr, FALSE);
            return 0;
          }
        }
        if (self->decodedQr.ok) {
          if (self->decodedQr.isUrl && PtInRect(&self->ocrQrOpenRect, pt)) {
            self->OpenUrlSafe(self->decodedQr.text);
            return 0;
          }
          if (PtInRect(&self->ocrQrCopyRect, pt)) {
            if (CopyTextToClipboard(window, self->decodedQr.text)) {
              self->SetTransientStatus(std::wstring(Tr(StrId::PreviewQrCopied)));
            }
            return 0;
          }
        }
      } else if (self->activeTab == OcrAiTab::AiVision) {
        for (size_t i = 0; i < self->chipRects.size() && i < self->presets.size(); ++i) {
          if (PtInRect(&self->chipRects[i], pt)) {
            self->selectedChip = static_cast<int>(i);
            const auto& preset = self->presets[i];
            const std::wstring& prompt = IsChinese() ? preset.promptZh : preset.promptEn;
            const std::wstring& label = IsChinese() ? preset.nameZh : preset.nameEn;
            SetWindowTextW(self->aiPromptEdit, prompt.c_str());
            self->StartAiPrompt(prompt, label);
            return 0;
          }
        }
      } else if (self->activeTab == OcrAiTab::QrCode) {
        static constexpr std::array<QrEcLevel, 3> kEcVals = {QrEcLevel::Medium, QrEcLevel::Quartile, QrEcLevel::High};
        for (int i = 0; i < 3; ++i) {
          if (PtInRect(&self->ecRects[static_cast<size_t>(i)], pt)) {
            self->qrEc = kEcVals[static_cast<size_t>(i)];
            self->RefreshQrPreview();
            return 0;
          }
        }
      }
      return 0;
    }
    case WM_TIMER:
      if (wParam == kQrDebounceTimer) {
        KillTimer(window, kQrDebounceTimer);
        self->RefreshQrPreview();
      } else if (wParam == kStatusToastTimer) {
        KillTimer(window, kStatusToastTimer);
        self->transientStatus.clear();
        InvalidateRect(window, nullptr, FALSE);
      }
      return 0;
    case kMsgOcrDone: {
      std::unique_ptr<OcrAsyncPayload> payload(reinterpret_cast<OcrAsyncPayload*>(lParam));
      self->ocrRunning = false;
      if (payload) {
        self->ocrResult = std::move(payload->ocr);
        self->ocrLatencyMs = payload->elapsedMs;
        if (!self->decodedQr.ok && payload->qr.ok) {
          self->decodedQr = std::move(payload->qr);
          if (GetEditText(self->qrInputEdit).empty()) {
            SetWindowTextW(self->qrInputEdit, self->decodedQr.text.c_str());
            self->RefreshQrPreview();
          }
        }
        if (self->ocrResult.ok) {
          self->statusText = (self->ocrResult.usedWinRt ? L"WinRT · " : L"PS1 · ") +
                             std::to_wstring(self->ocrLatencyMs) + L"ms" +
                             (self->ocrResult.language.empty() ? L"" : L" · " + self->ocrResult.language);
        } else {
          self->statusText = std::wstring(TrDual(L"OCR error", L"OCR 失败"));
        }
      }
      self->UpdateControlVisibility();
      self->Layout();
      self->UpdateOcrDisplay();
      InvalidateRect(window, nullptr, FALSE);
      return 0;
    }
    case kMsgAiDone: {
      std::unique_ptr<AiAsyncPayload> payload(reinterpret_cast<AiAsyncPayload*>(lParam));
      self->aiRunning = false;
      if (self->btnAiRun) EnableWindow(self->btnAiRun, TRUE);
      if (payload) {
        if (payload->result.ok) {
          SetWindowTextW(self->aiResponseEdit, ToCrLf(payload->result.text).c_str());
          self->statusText = L"AI · " + std::to_wstring(payload->result.latencyMs) + L"ms";
        } else {
          const std::wstring err = payload->result.error.empty()
              ? std::wstring(TrDual(L"AI request failed.", L"AI 请求失败。"))
              : payload->result.error;
          SetWindowTextW(self->aiResponseEdit, ToCrLf(err).c_str());
          self->statusText = std::wstring(TrDual(L"AI failed", L"AI 请求失败"));
        }
      }
      InvalidateRect(window, nullptr, FALSE);
      return 0;
    }
    case WM_KEYDOWN:
      if (wParam == VK_ESCAPE) {
        DestroyWindow(window);
        return 0;
      }
      break;
    case WM_CLOSE:
      DestroyWindow(window);
      return 0;
    case WM_NCDESTROY: {
      auto onClose = std::move(self->callbacks.onClose);
      g_openSheets.erase(std::remove(g_openSheets.begin(), g_openSheets.end(), window),
                         g_openSheets.end());
      SetWindowLongPtrW(window, GWLP_USERDATA, 0);
      delete self;
      if (onClose) onClose();
      return DefWindowProcW(window, message, wParam, lParam);
    }
  }
  return DefWindowProcW(window, message, wParam, lParam);
}

HWND MakeOwnerBtn(HWND parent, HINSTANCE inst, int id, std::wstring_view label, HFONT font) {
  std::wstring text(label);
  HWND btn = CreateWindowExW(0, L"BUTTON", text.c_str(),
                             WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                             0, 0, 80, 28, parent,
                             reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), inst, nullptr);
  if (btn && font) SendMessageW(btn, WM_SETFONT, reinterpret_cast<WPARAM>(font), FALSE);
  return btn;
}

}  // namespace

bool OcrAiSheet::Show(HINSTANCE instance, HWND owner, Image image,
                      OcrAiSheetOptions options, OcrAiSheetCallbacks callbacks) {
  WNDCLASSEXW cls{sizeof(cls)};
  cls.style = CS_DBLCLKS;
  cls.hInstance = instance;
  cls.lpfnWndProc = SheetProc;
  cls.lpszClassName = kSheetClass;
  cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  cls.hIcon = CreateBrandIcon(32);
  cls.hIconSm = CreateBrandIcon(16);
  RegisterClassExW(&cls);

  auto* sheet = new SheetInstance;
  sheet->instance = instance;
  sheet->image = std::move(image);
  sheet->options = std::move(options);
  sheet->callbacks = std::move(callbacks);
  sheet->activeTab = sheet->options.initialTab;
  sheet->presets = sheet->options.visionPresets.empty()
      ? DefaultVisionPresets()
      : sheet->options.visionPresets;
  if (sheet->options.precomputedOcr) {
    sheet->ocrResult = *sheet->options.precomputedOcr;
    sheet->statusText = (sheet->ocrResult.usedWinRt ? L"WinRT" : L"PS1") +
                        (sheet->ocrResult.language.empty() ? L"" : L" · " + sheet->ocrResult.language);
  }
  if (sheet->options.precomputedQr) {
    sheet->decodedQr = *sheet->options.precomputedQr;
  }

  POINT cursor{};
  GetCursorPos(&cursor);
  HMONITOR hmon = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
  MONITORINFO mi{sizeof(mi)};
  GetMonitorInfoW(hmon, &mi);
  sheet->scale = std::max(1.0f, static_cast<float>(EffectiveMonitorDpi(hmon)) / 96.0f);

  const int w = sheet->S(kDefaultLogicalW);
  const int h = sheet->S(kDefaultLogicalH);
  const int x = mi.rcWork.left + (RectWidth(mi.rcWork) - w) / 2;
  const int y = mi.rcWork.top + (RectHeight(mi.rcWork) - h) / 2;

  const std::wstring title = sheet->options.windowTitle.empty()
      ? FormatWindowTitle(TrDual(L"OCR · AI Vision · QR Studio", L"OCR · AI 视觉 · 二维码"))
      : sheet->options.windowTitle;

  HWND hwnd = CreateWindowExW(
      WS_EX_APPWINDOW, kSheetClass, title.c_str(),
      WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX,
      x, y, w, h, owner, nullptr, instance, sheet);
  if (!hwnd) {
    delete sheet;
    return false;
  }

  const Theme& theme = CurrentTheme();
  const BOOL dark = !theme.isLight;
  DwmSetWindowAttribute(hwnd, kDwmwaUseImmersiveDarkMode, &dark, sizeof(dark));
  ApplyWindowBackdrop(hwnd, WindowBackdrop::Mica, !theme.isLight);
  ApplyWindowCornerPreference(hwnd, WindowCornerStyle::Round);

  sheet->RecreateFonts();

  const DWORD multiEditStyle = WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL |
                               ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN;
  const DWORD singleEditStyle = WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL;

  sheet->ocrEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", multiEditStyle,
      0, 0, 100, 100, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IdOcrEdit)), instance, nullptr);
  sheet->aiPromptEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", singleEditStyle,
      0, 0, 100, 30, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IdAiPromptEdit)), instance, nullptr);
  sheet->aiResponseEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", multiEditStyle | ES_READONLY,
      0, 0, 100, 100, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IdAiResponseEdit)), instance, nullptr);
  sheet->qrInputEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", singleEditStyle,
      0, 0, 100, 30, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IdQrInputEdit)), instance, nullptr);

  SendMessageW(sheet->ocrEdit, WM_SETFONT, reinterpret_cast<WPARAM>(sheet->uiFont), FALSE);
  SendMessageW(sheet->aiPromptEdit, WM_SETFONT, reinterpret_cast<WPARAM>(sheet->uiFont), FALSE);
  SendMessageW(sheet->aiResponseEdit, WM_SETFONT, reinterpret_cast<WPARAM>(sheet->uiFont), FALSE);
  SendMessageW(sheet->qrInputEdit, WM_SETFONT, reinterpret_cast<WPARAM>(sheet->monoFont), FALSE);

  SendMessageW(sheet->aiPromptEdit, EM_SETCUEBANNER, FALSE,
               reinterpret_cast<LPARAM>(std::wstring(TrDual(
                   L"Ask AI anything about this screenshot...",
                   L"输入自定义问题让 AI 分析这张截图…")).c_str()));
  SendMessageW(sheet->qrInputEdit, EM_SETCUEBANNER, FALSE,
               reinterpret_cast<LPARAM>(std::wstring(TrDual(
                   L"https://example.com or text...",
                   L"输入链接或文字实时生成二维码…")).c_str()));

  sheet->btnOcrCopy = MakeOwnerBtn(hwnd, instance, IdBtnOcrCopy, Tr(StrId::ActionCopy), sheet->boldFont);
  sheet->btnOcrPin = MakeOwnerBtn(hwnd, instance, IdBtnOcrPin, TrDual(L"Pin as Note", L"贴屏为笔记"), sheet->uiFont);
  sheet->btnOcrRerun = MakeOwnerBtn(hwnd, instance, IdBtnOcrRerun, TrDual(L"Re-scan", L"重新识别"), sheet->uiFont);

  sheet->btnAiRun = MakeOwnerBtn(hwnd, instance, IdBtnAiRun, TrDual(L"Ask AI", L"发送"), sheet->boldFont);
  sheet->btnAiCopy = MakeOwnerBtn(hwnd, instance, IdBtnAiCopy, Tr(StrId::ActionCopy), sheet->uiFont);
  sheet->btnAiCopyCode = MakeOwnerBtn(hwnd, instance, IdBtnAiCopyCode, TrDual(L"Copy Code", L"复制代码"), sheet->uiFont);
  sheet->btnAiPin = MakeOwnerBtn(hwnd, instance, IdBtnAiPin, TrDual(L"Pin Note", L"贴屏笔记"), sheet->uiFont);

  sheet->btnQrCopyImg = MakeOwnerBtn(hwnd, instance, IdBtnQrCopyImg, Tr(StrId::ActionCopyImage), sheet->boldFont);
  sheet->btnQrSavePng = MakeOwnerBtn(hwnd, instance, IdBtnQrSavePng, TrDual(L"Save PNG", L"保存 PNG"), sheet->uiFont);
  sheet->btnQrPinCard = MakeOwnerBtn(hwnd, instance, IdBtnQrPinCard, TrDual(L"Pin QR Card", L"贴屏二维码"), sheet->uiFont);
  sheet->btnQrCopyDecoded = MakeOwnerBtn(hwnd, instance, IdBtnQrCopyDecoded, Tr(StrId::ActionCopy), sheet->uiFont);
  sheet->btnQrOpenDecoded = MakeOwnerBtn(hwnd, instance, IdBtnQrOpenDecoded, Tr(StrId::PreviewOpenUrl), sheet->boldFont);
  sheet->btnClose = MakeOwnerBtn(hwnd, instance, IdBtnClose, Tr(StrId::ActionClose), sheet->uiFont);

  // Pre-populate QR generator input if provided or decoded
  if (!sheet->options.initialQrInput.empty()) {
    SetWindowTextW(sheet->qrInputEdit, sheet->options.initialQrInput.c_str());
  } else if (sheet->decodedQr.ok) {
    SetWindowTextW(sheet->qrInputEdit, sheet->decodedQr.text.c_str());
  }

  g_openSheets.push_back(hwnd);
  sheet->UpdateControlVisibility();
  sheet->Layout();
  sheet->RefreshQrPreview();
  sheet->UpdateOcrDisplay();

  ShowWindow(hwnd, SW_SHOWNORMAL);
  SetForegroundWindow(hwnd);
  UpdateWindow(hwnd);

  if (!sheet->image.empty() && !sheet->options.precomputedOcr) {
    sheet->StartOcrWorker();
  } else if (!sheet->image.empty() && !sheet->options.precomputedQr) {
    sheet->decodedQr = DecodeQr(sheet->image);
    sheet->UpdateControlVisibility();
    sheet->Layout();
    InvalidateRect(hwnd, nullptr, FALSE);
  }
  return true;
}

bool OcrAiSheet::ShowQrGenerator(HINSTANCE instance, HWND owner, std::wstring initialText,
                                 fs::path saveDirectory, OcrAiSheetCallbacks callbacks) {
  OcrAiSheetOptions opts;
  opts.initialTab = OcrAiTab::QrCode;
  opts.initialQrInput = std::move(initialText);
  opts.saveDirectory = std::move(saveDirectory);
  return Show(instance, owner, Image{}, std::move(opts), std::move(callbacks));
}

bool OcrAiSheet::HandleMessage(MSG* message) {
  if (!message) return false;
  for (HWND sheetHwnd : g_openSheets) {
    if (!IsWindow(sheetHwnd)) continue;
    if (message->hwnd == sheetHwnd || IsChild(sheetHwnd, message->hwnd)) {
      if (message->message == WM_KEYDOWN && message->wParam == VK_ESCAPE) {
        DestroyWindow(sheetHwnd);
        return true;
      }
      if (message->message == WM_KEYDOWN && message->wParam == VK_RETURN) {
        auto* self = reinterpret_cast<SheetInstance*>(GetWindowLongPtrW(sheetHwnd, GWLP_USERDATA));
        if (self && message->hwnd == self->aiPromptEdit) {
          self->HandleCommand(IdBtnAiRun, BN_CLICKED);
          return true;
        }
      }
      if (IsDialogMessageW(sheetHwnd, message)) return true;
    }
  }
  return false;
}

bool OcrAiSheet::IsOpen() {
  return !g_openSheets.empty();
}

void OcrAiSheet::CloseAll() {
  auto copy = g_openSheets;
  for (HWND hwnd : copy) {
    if (IsWindow(hwnd)) DestroyWindow(hwnd);
  }
}

}  // namespace feather
