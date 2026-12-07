#include "scroll_capture.h"
#include "glass_ui.h"
#include "i18n.h"
#include "theme.h"

#include <array>
#include <cmath>
#include <cstdio>

namespace feather {
namespace {

constexpr wchar_t kScrollHudClass[] = L"FeatherShot.ScrollHud";
constexpr UINT kScrollHudUpdateMsg = WM_APP + 91;
constexpr UINT kScrollHudCloseMsg = WM_APP + 92;

double RegionErrorShifted(const Image& a, int ay, const Image& b, int by,
                          int rows, int horizontalShift) {
  if (a.width != b.width || rows <= 0) return 255.0;
  const int xMargin = std::min(a.width / 10, 40) + std::abs(horizontalShift);
  if (a.width - xMargin * 2 <= 0) return 255.0;
  const int xStep = std::max(2, (a.width - xMargin * 2) / 72);
  const int yStep = std::max(1, rows / 72);
  uint64_t difference = 0, samples = 0;
  for (int y = 0; y < rows; y += yStep) {
    const uint8_t* ar = a.row(ay + y);
    const uint8_t* br = b.row(by + y);
    for (int x = xMargin; x < a.width - xMargin; x += xStep) {
      const int aOffset = x * 4;
      const int bOffset = (x + horizontalShift) * 4;
      difference += std::abs(int(ar[aOffset]) - int(br[bOffset]));
      difference += std::abs(int(ar[aOffset + 1]) - int(br[bOffset + 1]));
      difference += std::abs(int(ar[aOffset + 2]) - int(br[bOffset + 2]));
      samples += 3;
    }
  }
  return samples ? static_cast<double>(difference) / samples : 255.0;
}

double RegionError(const Image& a, int ay, const Image& b, int by, int rows) {
  double best = 255.0;
  for (int shift = -2; shift <= 2; ++shift) {
    best = std::min(best, RegionErrorShifted(a, ay, b, by, rows, shift));
  }
  return best;
}

double WholeFrameError(const Image& a, const Image& b) {
  if (a.width != b.width || a.height != b.height) return 255.0;
  return RegionError(a, 0, b, 0, a.height);
}

double RowError(const Image& a, int ay, const Image& b, int by) {
  if (a.width != b.width || ay < 0 || by < 0 || ay >= a.height || by >= b.height) return 255.0;
  const int margin = std::min(std::max(8, a.width / 20), a.width / 3);
  const int usable = a.width - margin * 2 - 4;
  if (usable <= 0) return 255.0;
  const int step = std::max(1, (a.width - margin * 2) / 180);
  double best = 255.0;
  for (int shift = -2; shift <= 2; ++shift) {
    uint64_t difference = 0, samples = 0;
    const uint8_t* ar = a.row(ay);
    const uint8_t* br = b.row(by);
    for (int x = margin + 2; x < a.width - margin - 2; x += step) {
      const int aOffset = x * 4;
      const int bOffset = (x + shift) * 4;
      difference += std::abs(int(ar[aOffset]) - int(br[bOffset]));
      difference += std::abs(int(ar[aOffset + 1]) - int(br[bOffset + 1]));
      difference += std::abs(int(ar[aOffset + 2]) - int(br[bOffset + 2]));
      samples += 3;
    }
    if (samples) {
      const double shiftedErr = static_cast<double>(difference) / samples + 0.1 * std::abs(shift);
      best = std::min(best, shiftedErr);
    }
  }
  return best;
}

bool HasChromeStructure(const Image& img, int startRow, int endRow, int adjacentRow) {
  if (endRow - startRow < 4) return false;
  const int sampleStep = std::max(1, (endRow - startRow) / 16);
  for (int y = startRow + sampleStep; y < endRow; y += sampleStep) {
    if (RowError(img, startRow, img, y) > 3.0) return true;
  }
  if (adjacentRow >= 0 && adjacentRow < img.height) {
    const int edgeRow = (adjacentRow < startRow) ? startRow : (endRow - 1);
    if (RowError(img, edgeRow, img, adjacentRow) > 5.0) return true;
  }
  return false;
}

int DetectStableTopChrome(const Image& previous, const Image& next) {
  if (previous.empty() || next.empty() || previous.width != next.width) return 0;
  const int limit = std::min({previous.height, next.height,
                              std::clamp(next.height / 2, 8, 260)});
  int stableRows = 0;
  for (int y = 0; y < limit; ++y) {
    if (RowError(previous, y, next, y) <= 5.0) {
      stableRows = y + 1;
    } else {
      break;
    }
  }
  if (stableRows < 4) return 0;
  if (!HasChromeStructure(previous, 0, stableRows, stableRows) ||
      !HasChromeStructure(next, 0, stableRows, stableRows)) {
    return 0;
  }
  return stableRows;
}

int DetectStableBottomChrome(const Image& previous, const Image& next) {
  if (previous.empty() || next.empty() || previous.width != next.width) return 0;
  const int limit = std::min({previous.height, next.height,
                              std::clamp(next.height / 3, 8, 220)});
  int stableRows = 0;
  for (int offset = 1; offset <= limit; ++offset) {
    if (RowError(previous, previous.height - offset, next, next.height - offset) <= 5.0) {
      stableRows = offset;
    } else {
      break;
    }
  }
  if (stableRows < 4) return 0;
  const int prevStart = previous.height - stableRows;
  const int nextStart = next.height - stableRows;
  if (!HasChromeStructure(previous, prevStart, previous.height, prevStart - 1) ||
      !HasChromeStructure(next, nextStart, next.height, nextStart - 1)) {
    return 0;
  }
  return stableRows;
}

ScrollAppendMatch ScanScrollAppendWithBounds(const Image& result, const Image& next,
                                             int stickyTop, int ignoreBottom,
                                             int detectedBottom) {
  ScrollAppendMatch best;
  best.stickyTop = stickyTop;
  best.stickyBottom = detectedBottom;

  const int resultAnchor = result.height - ignoreBottom - 1;
  const int scanBottom = next.height - ignoreBottom - 1;
  if (resultAnchor < stickyTop || scanBottom < stickyTop) return best;

  const int scrollableHeight = std::max(12, scanBottom - stickyTop + 1);
  const int matchLimit = std::max(12, std::min(scrollableHeight, next.height / 2 + 32));

  for (int nextY = scanBottom; nextY >= stickyTop; --nextY) {
    int count = 0;
    double error = 0.0;
    int toleratedMisses = 0;
    while (count < matchLimit &&
           resultAnchor - count >= stickyTop &&
           nextY - count >= stickyTop) {
      const double rowError = RowError(result, resultAnchor - count, next, nextY - count);
      if (rowError > 6.0) {
        if (++toleratedMisses > std::max(1, count / 18)) break;
        error += 12.0;
      } else {
        error += rowError;
      }
      ++count;
    }
    const double avgError = count ? (error / count) : 255.0;
    if (count > best.matchedRows ||
        (count == best.matchedRows && count > 0 && avgError < best.error - 1e-9)) {
      best.previousTrim = ignoreBottom;
      best.nextStart = nextY + 1;
      best.matchedRows = count;
      best.error = avgError;
    }
  }

  const int minFromScrollable = std::clamp(scrollableHeight / 16, 6, 24);
  const int minimumRows = std::min(minFromScrollable, std::clamp(next.height / 24, 6, 24));
  best.reliable = best.matchedRows >= minimumRows &&
                  best.nextStart > stickyTop &&
                  best.nextStart < next.height - 2;
  return best;
}

OverlapMatch FindVerticalOverlapInBands(const Image& result, int resultBottomTrim,
                                        const Image& next, int nextTopTrim,
                                        int nextBottomTrim) {
  OverlapMatch best;
  const int prevContentH = result.height - resultBottomTrim;
  const int nextContentH = next.height - nextTopTrim - nextBottomTrim;
  if (prevContentH <= 24 || nextContentH <= 24 || result.width != next.width) return best;

  const int maxRows = std::min(prevContentH, nextContentH) - 8;
  const int minRows = std::max(16, std::min(prevContentH, nextContentH) / 16);
  if (maxRows <= minRows) return best;

  const int coarseStep = std::max(2, (maxRows - minRows) / 120);
  for (int rows = minRows; rows <= maxRows; rows += coarseStep) {
    const double error = RegionError(result, prevContentH - rows, next, nextTopTrim, rows);
    if (error < best.error - 0.05 || (std::abs(error - best.error) < 0.05 && rows > best.rows)) {
      best = {rows, error, false};
    }
  }
  const int from = std::max(minRows, best.rows - coarseStep * 2);
  const int to = std::min(maxRows, best.rows + coarseStep * 2);
  for (int rows = from; rows <= to; ++rows) {
    const double error = RegionError(result, prevContentH - rows, next, nextTopTrim, rows);
    if (error < best.error - 0.02 || (std::abs(error - best.error) < 0.02 && rows > best.rows)) {
      best.rows = rows;
      best.error = error;
    }
  }
  best.reliable = best.error <= 14.0;
  return best;
}

bool SendWheelStep(HWND target, int clicks) {
  INPUT input{};
  input.type = INPUT_MOUSE;
  input.mi.dwFlags = MOUSEEVENTF_WHEEL;
  input.mi.mouseData = static_cast<DWORD>(-WHEEL_DELTA * clicks);
  if (SendInput(1, &input, sizeof(input)) == 1) return true;
  if (!target) return false;
  SendMessageW(target, WM_VSCROLL, SB_PAGEDOWN, 0);
  return true;
}

void ReverseWheelStep(int clicks) {
  INPUT input{};
  input.type = INPUT_MOUSE;
  input.mi.dwFlags = MOUSEEVENTF_WHEEL;
  input.mi.mouseData = static_cast<DWORD>(WHEEL_DELTA * clicks);
  SendInput(1, &input, sizeof(input));
}

Image CaptureSettled(const RECT& rect, int delayMs, bool includeCursor,
                     const std::function<bool()>& shouldStop) {
  const int chunks = std::max(1, delayMs / 30);
  for (int i = 0; i < chunks; ++i) {
    if (shouldStop && shouldStop()) return {};
    Sleep(static_cast<DWORD>(delayMs / chunks));
  }
  Image current = CaptureScreenRect(rect, includeCursor);
  if (current.empty()) return {};
  for (int attempt = 0; attempt < 2; ++attempt) {
    if (shouldStop && shouldStop()) break;
    Sleep(static_cast<DWORD>(std::clamp(delayMs / 4, 35, 120)));
    Image next = CaptureScreenRect(rect, includeCursor);
    if (next.empty()) break;
    const bool settled = AreScrollFramesEquivalent(current, next);
    current = std::move(next);
    if (settled) break;
  }
  return current;
}

bool IsDesktopSizedNoise(const RECT& r) {
  return RectWidth(r) < 80 || RectHeight(r) < 80 ||
         RectWidth(r) > GetSystemMetrics(SM_CXVIRTUALSCREEN) + 16 ||
         RectHeight(r) > GetSystemMetrics(SM_CYVIRTUALSCREEN) + 16;
}

struct WindowSearch { POINT point; HWND found{}; };

BOOL CALLBACK FindUnderlyingWindow(HWND window, LPARAM raw) {
  auto& search = *reinterpret_cast<WindowSearch*>(raw);
  if (!IsWindowVisible(window) || IsIconic(window)) return TRUE;
  wchar_t cls[128]{};
  GetClassNameW(window, cls, _countof(cls));
  if (std::wstring_view(cls).rfind(L"FeatherShot.", 0) == 0) return TRUE;
  RECT rect{};
  if (GetWindowRect(window, &rect) && PtInRect(&rect, search.point)) {
    search.found = window;
    return FALSE;
  }
  return TRUE;
}

// ---------------------------------------------------------------------------
// Scroll Capture v2 Docked Live Preview Strip + HUD (WDA_EXCLUDEFROMCAPTURE)
// ---------------------------------------------------------------------------

void DrawHudText(Gdiplus::Graphics& g, std::wstring_view text, const Gdiplus::RectF& box,
                 float px, Gdiplus::Color color, Gdiplus::FontStyle style = Gdiplus::FontStyleRegular,
                 Gdiplus::StringAlignment align = Gdiplus::StringAlignmentNear,
                 const wchar_t* fontFamily = nullptr) {
  Gdiplus::Font font(fontFamily ? fontFamily : UiFontFamily(), px, style, Gdiplus::UnitPixel);
  Gdiplus::StringFormat fmt;
  fmt.SetAlignment(align);
  fmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);
  fmt.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
  fmt.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
  std::wstring s(text);
  Gdiplus::SolidBrush brush(color);
  g.DrawString(s.c_str(), static_cast<INT>(s.size()), &font, box, &fmt, &brush);
}

class ScrollHudController final {
 public:
  ScrollHudController(HINSTANCE instance, RECT captureRect, int maxFrames,
                      std::atomic_bool& manualAssist, std::atomic_bool& stopRequested)
      : instance_(instance ? instance : GetModuleHandleW(nullptr)),
        captureRect_(captureRect),
        maxFrames_(maxFrames),
        manualAssist_(manualAssist),
        stopRequested_(stopRequested) {}

  ~ScrollHudController() { Close(); }

  void Start() {
    thread_ = std::thread([this] { ThreadMain(); });
  }

  void Update(const Image& stitched, int frameCount, int stickyTop, int stickyBottom) {
    if (stitched.empty()) return;
    // Build compact preview thumbnail of the tail of the stitched image.
    constexpr int kThumbMaxW = 160;
    constexpr int kThumbMaxH = 216;
    const int srcH = stitched.height;
    const int tailH = std::min(srcH, std::max(stitched.width * 2, 720));
    const Image slice = (srcH > tailH)
        ? CropImage(stitched, RECT{0, srcH - tailH, stitched.width, srcH})
        : stitched;
    const double scaleW = static_cast<double>(kThumbMaxW) / std::max(1, slice.width);
    const double scaleH = static_cast<double>(kThumbMaxH) / std::max(1, slice.height);
    const double s = std::min({1.0, scaleW, scaleH});
    const int tw = std::max(1, static_cast<int>(std::lround(slice.width * s)));
    const int th = std::max(1, static_cast<int>(std::lround(slice.height * s)));
    Image thumb = ResizeImageBicubic(slice, tw, th);

    {
      std::lock_guard<std::mutex> lock(mutex_);
      preview_ = std::move(thumb);
      frameCount_ = frameCount;
      totalWidth_ = stitched.width;
      totalHeight_ = stitched.height;
      stickyTop_ = stickyTop;
      stickyBottom_ = stickyBottom;
    }
    HWND w = hwnd_.load();
    if (w && IsWindow(w)) PostMessageW(w, kScrollHudUpdateMsg, 0, 0);
  }

  void Close() {
    closing_.store(true);
    HWND w = hwnd_.load();
    if (w && IsWindow(w)) PostMessageW(w, kScrollHudCloseMsg, 0, 0);
    if (thread_.joinable()) thread_.join();
  }

 private:
  static constexpr int kLogicalW = 192;
  static constexpr int kLogicalH = 368;

  void ThreadMain() {
    WNDCLASSEXW cls{sizeof(cls)};
    cls.hInstance = instance_;
    cls.lpfnWndProc = WindowProc;
    cls.lpszClassName = kScrollHudClass;
    cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassExW(&cls);

    const POINT anchor{(captureRect_.left + captureRect_.right) / 2,
                       (captureRect_.top + captureRect_.bottom) / 2};
    HMONITOR mon = MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(mon, &mi);
    scale_ = static_cast<float>(EffectiveMonitorDpi(mon)) / 96.0f;

    const int w = static_cast<int>(std::lround(kLogicalW * scale_));
    const int h = static_cast<int>(std::lround(kLogicalH * scale_));
    const int gap = static_cast<int>(std::lround(12.0f * scale_));

    int x = captureRect_.right + gap;
    if (x + w > mi.rcWork.right - 8) {
      x = captureRect_.left - gap - w;
    }
    if (x < mi.rcWork.left + 8) {
      x = mi.rcWork.right - w - 12;
    }
    int y = std::clamp(static_cast<int>(captureRect_.top),
                       static_cast<int>(mi.rcWork.top + 8),
                       std::max(static_cast<int>(mi.rcWork.top + 8),
                                static_cast<int>(mi.rcWork.bottom - h - 8)));

    const auto& theme = CurrentTheme();
    layered_ = theme.chamfered || !IsWindows11OrLater();
    DWORD exStyle = WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
    if (layered_) exStyle |= WS_EX_LAYERED;

    HWND wnd = CreateWindowExW(exStyle, kScrollHudClass, kAppName, WS_POPUP,
                               x, y, w, h, nullptr, nullptr, instance_, this);
    if (!wnd) return;
    hwnd_.store(wnd);

    SetWindowExcludeFromCapture(wnd, true);
    if (!layered_) {
      ApplyWindowCornerPreference(wnd, WindowCornerStyle::Round);
      ApplyWindowBackdrop(wnd, WindowBackdrop::Acrylic, !theme.isLight);
    }

    if (closing_.load()) {
      DestroyWindow(wnd);
      hwnd_.store(nullptr);
      return;
    }

    ShowWindow(wnd, SW_SHOWNOACTIVATE);
    Repaint(wnd);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
      TranslateMessage(&msg);
      DispatchMessageW(&msg);
    }
    hwnd_.store(nullptr);
  }

  RECT ManualBtnRect() const { return RECT{12, 290, kLogicalW - 12, 320}; }
  RECT StopBtnRect() const { return RECT{12, 326, kLogicalW - 12, 356}; }

  void DrawContent(Gdiplus::Graphics& g) {
    const auto& theme = CurrentTheme();
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
    g.ScaleTransform(scale_, scale_);

    const float w = static_cast<float>(kLogicalW);
    const float h = static_cast<float>(kLogicalH);
    auto panelPath = CreateThemePath(Gdiplus::RectF(0.5f, 0.5f, w - 1.0f, h - 1.0f),
                                     theme.panelRadius, theme.chamfered);
    Gdiplus::LinearGradientBrush bg(Gdiplus::PointF(0, 0), Gdiplus::PointF(w, h),
                                    theme.bgGradientStart, theme.bgGradientEnd);
    g.FillPath(&bg, panelPath.get());
    Gdiplus::Pen border(theme.borderColor, 1.0f);
    g.DrawPath(&border, panelPath.get());

    const bool manual = manualAssist_.load();
    // Header: Brand mark + title + live mode dot
    DrawBrandMark(g, Gdiplus::RectF(12.0f, 10.0f, 20.0f, 20.0f), theme,
                  manual ? theme.semanticWarning : theme.statusDotActive);
    DrawHudText(g, TrDual(L"Scroll Capture", L"滚动长截图"),
                Gdiplus::RectF(38.0f, 8.0f, 114.0f, 22.0f), 12.0f,
                theme.textPrimary, Gdiplus::FontStyleBold);

    // Mode pill badge
    Gdiplus::RectF modeBadge(138.0f, 10.0f, 42.0f, 18.0f);
    auto badgePath = CreateThemePath(modeBadge, 6.0f, theme.chamfered);
    Gdiplus::Color badgeCol = manual ? theme.semanticWarning : theme.accentPrimary;
    Gdiplus::SolidBrush badgeFill(Gdiplus::Color(48, badgeCol.GetR(), badgeCol.GetG(), badgeCol.GetB()));
    g.FillPath(&badgeFill, badgePath.get());
    DrawHudText(g, manual ? TrDual(L"MAN", L"手动") : TrDual(L"AUTO", L"自动"),
                modeBadge, 9.0f, badgeCol, Gdiplus::FontStyleBold, Gdiplus::StringAlignmentCenter);

    Image previewCopy;
    int frameCount = 0, totalW = 0, totalH = 0, stTop = 0, stBot = 0;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      previewCopy = preview_;
      frameCount = frameCount_;
      totalW = totalWidth_;
      totalH = totalHeight_;
      stTop = stickyTop_;
      stBot = stickyBottom_;
    }

    // Stats row
    wchar_t stats[96]{};
    swprintf_s(stats, L"%d/%d · %d×%d", frameCount, maxFrames_, totalW, totalH);
    DrawHudText(g, stats, Gdiplus::RectF(12.0f, 34.0f, w - 24.0f, 18.0f),
                10.5f, theme.textSecondary, Gdiplus::FontStyleRegular,
                Gdiplus::StringAlignmentNear, MonoFontFamily());

    // Live-scrolling preview strip stage
    const Gdiplus::RectF stage(12.0f, 56.0f, w - 24.0f, 224.0f);
    auto stagePath = CreateThemePath(stage, 8.0f, theme.chamfered);
    Gdiplus::SolidBrush stageFill(theme.surfaceInput);
    g.FillPath(&stageFill, stagePath.get());
    Gdiplus::Pen stageBorder(theme.borderSubtle, 1.0f);
    g.DrawPath(&stageBorder, stagePath.get());

    if (!previewCopy.empty()) {
      const float availW = stage.Width - 8.0f;
      const float availH = stage.Height - 8.0f;
      const float s = std::min(availW / static_cast<float>(previewCopy.width),
                               availH / static_cast<float>(previewCopy.height));
      const float dw = previewCopy.width * s;
      const float dh = previewCopy.height * s;
      const float dx = stage.X + (stage.Width - dw) * 0.5f;
      const float dy = stage.Y + (stage.Height - dh) * 0.5f;

      Gdiplus::Bitmap bmp(previewCopy.width, previewCopy.height, previewCopy.stride(),
                          PixelFormat32bppARGB, previewCopy.pixels.data());
      g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBilinear);
      g.DrawImage(&bmp, Gdiplus::RectF(dx, dy, dw, dh));
    } else {
      DrawHudText(g, TrDual(L"Capturing...", L"正在捕获首帧…"),
                  stage, 10.5f, theme.textMuted, Gdiplus::FontStyleRegular,
                  Gdiplus::StringAlignmentCenter);
    }

    if (stTop > 0 || stBot > 0) {
      wchar_t trimInfo[64]{};
      swprintf_s(trimInfo, IsChinese() ? L"去重顶%d/底%dpx" : L"Trim T:%d B:%d", stTop, stBot);
      Gdiplus::RectF pill(stage.X + 6.0f, stage.GetBottom() - 22.0f, stage.Width - 12.0f, 18.0f);
      auto pillPath = CreateThemePath(pill, 5.0f, theme.chamfered);
      Gdiplus::SolidBrush pillFill(Gdiplus::Color(200, 12, 16, 28));
      g.FillPath(&pillFill, pillPath.get());
      DrawHudText(g, trimInfo, pill, 9.0f, theme.semanticSuccess,
                  Gdiplus::FontStyleRegular, Gdiplus::StringAlignmentCenter, MonoFontFamily());
    }

    // Manual Assist Toggle Button
    const RECT mRect = ManualBtnRect();
    Gdiplus::RectF mBox(static_cast<float>(mRect.left), static_cast<float>(mRect.top),
                        static_cast<float>(RectWidth(mRect)), static_cast<float>(RectHeight(mRect)));
    auto mPath = CreateThemePath(mBox, theme.buttonRadius, theme.chamfered);
    Gdiplus::Color mFill = manual
        ? Gdiplus::Color(72, theme.semanticWarning.GetR(), theme.semanticWarning.GetG(), theme.semanticWarning.GetB())
        : (hoverBtn_ == 1 ? theme.surfaceHover : theme.surfaceCard);
    Gdiplus::SolidBrush mBrush(mFill);
    g.FillPath(&mBrush, mPath.get());
    Gdiplus::Pen mBorder(manual ? theme.semanticWarning : theme.borderColor, 1.0f);
    g.DrawPath(&mBorder, mPath.get());
    DrawHudText(g, manual
                    ? TrDual(L"Switch to Auto Scroll", L"切换为自动滚动")
                    : TrDual(L"Manual Scroll Assist", L"手动滚动辅助"),
                mBox, 11.0f, theme.textPrimary, Gdiplus::FontStyleBold,
                Gdiplus::StringAlignmentCenter);

    // Stop & Finish Button
    const RECT sRect = StopBtnRect();
    Gdiplus::RectF sBox(static_cast<float>(sRect.left), static_cast<float>(sRect.top),
                        static_cast<float>(RectWidth(sRect)), static_cast<float>(RectHeight(sRect)));
    auto sPath = CreateThemePath(sBox, theme.buttonRadius, theme.chamfered);
    Gdiplus::LinearGradientBrush sBrush(
        Gdiplus::PointF(sBox.X, sBox.Y), Gdiplus::PointF(sBox.GetRight(), sBox.GetBottom()),
        theme.accentGradStart, theme.accentGradEnd);
    g.FillPath(&sBrush, sPath.get());
    Gdiplus::Pen sBorder(theme.accentBorder, 1.0f);
    g.DrawPath(&sBorder, sPath.get());
    DrawHudText(g, TrDual(L"Stop & Finish (Esc)", L"停止并完成 (Esc)"),
                sBox, 11.0f, theme.textOnAccent, Gdiplus::FontStyleBold,
                Gdiplus::StringAlignmentCenter);
  }

  void Repaint(HWND wnd) {
    if (!wnd || !IsWindow(wnd)) return;
    if (layered_) {
      RECT rc{};
      GetWindowRect(wnd, &rc);
      const int w = RectWidth(rc), h = RectHeight(rc);
      if (w <= 0 || h <= 0) return;
      BITMAPINFO bi{};
      bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
      bi.bmiHeader.biWidth = w;
      bi.bmiHeader.biHeight = -h;
      bi.bmiHeader.biPlanes = 1;
      bi.bmiHeader.biBitCount = 32;
      bi.bmiHeader.biCompression = BI_RGB;
      void* bits = nullptr;
      HDC screen = GetDC(nullptr);
      HDC mem = CreateCompatibleDC(screen);
      HBITMAP dib = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
      HGDIOBJ old = dib ? SelectObject(mem, dib) : nullptr;
      if (dib && bits) {
        std::memset(bits, 0, static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
        {
          Gdiplus::Bitmap canvas(w, h, w * 4, PixelFormat32bppPARGB, static_cast<BYTE*>(bits));
          Gdiplus::Graphics g(&canvas);
          DrawContent(g);
        }
        SIZE sz{w, h};
        POINT src{0, 0};
        BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
        UpdateLayeredWindow(wnd, screen, nullptr, &sz, mem, &src, 0, &blend, ULW_ALPHA);
      }
      if (old) SelectObject(mem, old);
      if (dib) DeleteObject(dib);
      DeleteDC(mem);
      ReleaseDC(nullptr, screen);
    } else {
      InvalidateRect(wnd, nullptr, FALSE);
    }
  }

  POINT ToLogical(LPARAM lParam) const {
    return POINT{static_cast<LONG>(std::lround(GET_X_LPARAM(lParam) / scale_)),
                 static_cast<LONG>(std::lround(GET_Y_LPARAM(lParam) / scale_))};
  }

  int HitButton(POINT logical) const {
    const RECT m = ManualBtnRect();
    const RECT s = StopBtnRect();
    if (PtInRect(&m, logical)) return 1;
    if (PtInRect(&s, logical)) return 2;
    return 0;
  }

  static LRESULT CALLBACK WindowProc(HWND wnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* self = reinterpret_cast<ScrollHudController*>(GetWindowLongPtrW(wnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
      self = static_cast<ScrollHudController*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
      SetWindowLongPtrW(wnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    if (!self) return DefWindowProcW(wnd, msg, wp, lp);
    switch (msg) {
      case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
      case WM_ERASEBKGND:
        return 1;
      case kScrollHudUpdateMsg:
        self->Repaint(wnd);
        return 0;
      case kScrollHudCloseMsg:
        DestroyWindow(wnd);
        return 0;
      case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(wnd, &ps);
        RECT rc{};
        GetClientRect(wnd, &rc);
        const int w = RectWidth(rc), h = RectHeight(rc);
        if (w > 0 && h > 0) {
          HDC buf = CreateCompatibleDC(dc);
          HBITMAP bmp = CreateCompatibleBitmap(dc, w, h);
          HGDIOBJ old = SelectObject(buf, bmp);
          {
            Gdiplus::Graphics g(buf);
            self->DrawContent(g);
          }
          BitBlt(dc, 0, 0, w, h, buf, 0, 0, SRCCOPY);
          SelectObject(buf, old);
          DeleteObject(bmp);
          DeleteDC(buf);
        }
        EndPaint(wnd, &ps);
        return 0;
      }
      case WM_MOUSEMOVE: {
        const int nextHover = self->HitButton(self->ToLogical(lp));
        if (nextHover != self->hoverBtn_) {
          self->hoverBtn_ = nextHover;
          self->Repaint(wnd);
        }
        return 0;
      }
      case WM_LBUTTONDOWN: {
        const int btn = self->HitButton(self->ToLogical(lp));
        if (btn == 1) {
          self->manualAssist_.store(!self->manualAssist_.load());
          self->Repaint(wnd);
        } else if (btn == 2) {
          self->stopRequested_.store(true);
        }
        return 0;
      }
      case WM_SETCURSOR: {
        POINT pt{};
        GetCursorPos(&pt);
        ScreenToClient(wnd, &pt);
        const POINT logical{static_cast<LONG>(std::lround(pt.x / self->scale_)),
                            static_cast<LONG>(std::lround(pt.y / self->scale_))};
        SetCursor(LoadCursorW(nullptr, self->HitButton(logical) ? IDC_HAND : IDC_ARROW));
        return TRUE;
      }
      case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(wnd, msg, wp, lp);
  }

  HINSTANCE instance_{};
  RECT captureRect_{};
  int maxFrames_{50};
  std::atomic_bool& manualAssist_;
  std::atomic_bool& stopRequested_;
  std::atomic<HWND> hwnd_{nullptr};
  std::atomic_bool closing_{false};
  std::thread thread_;

  std::mutex mutex_;
  Image preview_;
  int frameCount_{0};
  int totalWidth_{0};
  int totalHeight_{0};
  int stickyTop_{0};
  int stickyBottom_{0};

  float scale_{1.0f};
  bool layered_{false};
  int hoverBtn_{0};
};

}  // namespace

StickyChrome DetectStickyChrome(const Image& previous, const Image& next) {
  StickyChrome chrome;
  if (previous.empty() || next.empty() || previous.width != next.width) return chrome;
  if (previous.height == next.height && AreScrollFramesEquivalent(previous, next)) return chrome;

  chrome.topRows = DetectStableTopChrome(previous, next);
  chrome.bottomRows = DetectStableBottomChrome(previous, next);
  const int maxCombined = std::max(0, next.height - 16);
  if (chrome.topRows + chrome.bottomRows > maxCombined) {
    if (chrome.topRows > maxCombined / 2) chrome.topRows = maxCombined / 2;
    chrome.bottomRows = std::max(0, maxCombined - chrome.topRows);
  }
  return chrome;
}

OverlapMatch FindVerticalOverlap(const Image& previous, const Image& next) {
  OverlapMatch best;
  if (previous.empty() || next.empty() || previous.width != next.width) return best;
  if (previous.height == next.height && AreScrollFramesEquivalent(previous, next)) {
    return {previous.height, 0.0, true};
  }
  const int maxRows = std::min(previous.height, next.height) - 12;
  const int minRows = std::max(24, std::min(previous.height, next.height) / 16);
  if (maxRows <= minRows) return best;

  const int coarseStep = std::max(2, (maxRows - minRows) / 120);
  for (int rows = minRows; rows <= maxRows; rows += coarseStep) {
    const double error = RegionError(previous, previous.height - rows, next, 0, rows);
    if (error < best.error - 0.05 || (std::abs(error - best.error) < 0.05 && rows > best.rows)) {
      best = {rows, error, false};
    }
  }
  const int from = std::max(minRows, best.rows - coarseStep * 2);
  const int to = std::min(maxRows, best.rows + coarseStep * 2);
  for (int rows = from; rows <= to; ++rows) {
    const double error = RegionError(previous, previous.height - rows, next, 0, rows);
    if (error < best.error - 0.02 || (std::abs(error - best.error) < 0.02 && rows > best.rows)) {
      best.rows = rows;
      best.error = error;
    }
  }
  best.reliable = best.error <= 14.0;
  return best;
}

Image StitchVertical(const std::vector<Image>& frames, const std::vector<int>& overlaps) {
  if (frames.empty() || frames.front().empty()) return {};
  const int width = frames.front().width;
  int height = frames.front().height;
  for (size_t i = 1; i < frames.size(); ++i) {
    if (frames[i].width != width) return {};
    const int overlap = i - 1 < overlaps.size() ?
        std::clamp(overlaps[i - 1], 0, frames[i].height) : 0;
    height += frames[i].height - overlap;
  }
  Image result{width, height, {}};
  result.pixels.resize(static_cast<size_t>(width) * height * 4);
  int targetY = 0;
  for (size_t i = 0; i < frames.size(); ++i) {
    const int overlap = i == 0 ? 0 : std::clamp(overlaps[i - 1], 0, frames[i].height);
    const int rows = frames[i].height - overlap;
    std::memcpy(result.row(targetY), frames[i].row(overlap),
                static_cast<size_t>(rows) * frames[i].stride());
    targetY += rows;
  }
  return result;
}

ScrollAppendMatch FindScrollAppend(const Image& result, const Image& next,
                                   int stickyTopHint, int stickyBottomHint) {
  ScrollAppendMatch best;
  if (result.empty() || next.empty() || result.width != next.width) return best;
  if (result.height == next.height && AreScrollFramesEquivalent(result, next)) {
    return {0, next.height, next.height, 0.0, true, 0, 0};
  }

  int stickyTop = (stickyTopHint >= 0) ? stickyTopHint : DetectStableTopChrome(result, next);
  int detectedBottom = (stickyBottomHint >= 0) ? stickyBottomHint : DetectStableBottomChrome(result, next);
  stickyTop = std::clamp(stickyTop, 0, std::max(0, next.height / 2));
  detectedBottom = std::clamp(detectedBottom, 0, std::max(0, next.height / 2));

  // When no stable sticky footer was detected, try 0-trim first for exact full-height
  // matching (e.g. sparse documents), then fall back to ignoring the bottom 10% band
  // to handle dynamic/animated footers.
  if (detectedBottom == 0) {
    ScrollAppendMatch fullMatch = ScanScrollAppendWithBounds(result, next, stickyTop, 0, 0);
    if (fullMatch.reliable && fullMatch.error <= 2.5) return fullMatch;
  }

  int ignoreBottom = (detectedBottom >= 4)
      ? detectedBottom
      : std::clamp(std::max(8, next.height / 10), 8, std::max(8, next.height / 3));
  if (stickyTop + ignoreBottom > next.height - 16) {
    ignoreBottom = std::max(0, next.height - 16 - stickyTop);
  }

  best = ScanScrollAppendWithBounds(result, next, stickyTop, ignoreBottom, detectedBottom);
  if (best.reliable) return best;

  // Retry band-cropped overlap so sticky headers/footers are never duplicated even under jitter/AA drift.
  const OverlapMatch midOverlap = FindVerticalOverlapInBands(result, detectedBottom, next, stickyTop, detectedBottom);
  if (midOverlap.reliable && stickyTop + midOverlap.rows < next.height - detectedBottom - 2) {
    return {detectedBottom, stickyTop + midOverlap.rows, midOverlap.rows,
            midOverlap.error, true, stickyTop, detectedBottom};
  }

  // Fallback for pages with blank top margin that looked like a header on a tiny scroll step.
  if (stickyTop > 0) {
    ScrollAppendMatch noTop = ScanScrollAppendWithBounds(result, next, 0, ignoreBottom, detectedBottom);
    if (noTop.reliable) return noTop;
  }

  // Final classic top-to-bottom overlap for frameless pages without sticky headers.
  if (stickyTop == 0 && detectedBottom == 0) {
    const OverlapMatch overlap = FindVerticalOverlap(result, next);
    if (overlap.reliable && overlap.rows < next.height - 2) {
      return {0, overlap.rows, overlap.rows, overlap.error, true, 0, 0};
    }
  }
  return best;
}

Image AppendScrollFrame(const Image& result, const Image& next,
                        const ScrollAppendMatch& match) {
  if (result.empty() || next.empty() || result.width != next.width || !match.reliable) return {};
  const int keepRows = result.height - std::clamp(match.previousTrim, 0, result.height);
  const int nextStart = std::clamp(match.nextStart, 0, next.height);
  const int appendRows = next.height - nextStart;
  if (keepRows <= 0 || appendRows <= 0) return {};
  Image combined{result.width, keepRows + appendRows, {}};
  combined.pixels.resize(static_cast<size_t>(combined.width) * combined.height * 4);
  std::memcpy(combined.row(0), result.row(0), static_cast<size_t>(keepRows) * result.stride());
  std::memcpy(combined.row(keepRows), next.row(nextStart),
              static_cast<size_t>(appendRows) * next.stride());
  return combined;
}

bool AreScrollFramesEquivalent(const Image& previous, const Image& next) {
  if (previous.empty() || next.empty() || previous.width != next.width ||
      previous.height != next.height) return false;
  if (WholeFrameError(previous, next) >= 1.2) return false;

  constexpr int kBands = 12;
  std::array<bool, kBands> changedBands{};
  const int rowStep = std::max(1, previous.height / 360);
  for (int y = 0; y < previous.height; y += rowStep) {
    if (RowError(previous, y, next, y) > 5.0) {
      changedBands[std::min(kBands - 1, y * kBands / previous.height)] = true;
    }
  }
  return std::count(changedBands.begin(), changedBands.end(), true) < 3;
}

ScrollStitcher::ScrollStitcher(int maxHeight) : maxHeight_(std::max(100, maxHeight)) {}

void ScrollStitcher::Reset(int maxHeight) {
  maxHeight_ = std::max(100, maxHeight);
  result_ = {};
  lastFrame_ = {};
  frameCount_ = 0;
  duplicatesSkipped_ = 0;
  stickyTop_ = 0;
  stickyBottom_ = 0;
}

ScrollFeedStatus ScrollStitcher::FeedFrame(const Image& frame) {
  if (frame.empty()) return ScrollFeedStatus::Invalid;
  if (frameCount_ == 0) {
    result_ = frame;
    lastFrame_ = frame;
    frameCount_ = 1;
    maxHeight_ = std::max(frame.height,
        std::min(maxHeight_, 100000000 / std::max(1, frame.width)));
    return ScrollFeedStatus::FirstFrame;
  }

  if (frame.width != lastFrame_.width || frame.height != lastFrame_.height) {
    return ScrollFeedStatus::Invalid;
  }

  if (AreScrollFramesEquivalent(lastFrame_, frame)) {
    ++duplicatesSkipped_;
    return ScrollFeedStatus::Duplicate;
  }

  const StickyChrome chrome = DetectStickyChrome(lastFrame_, frame);
  const int topHint = chrome.topRows;
  const int bottomHint = chrome.bottomRows;

  const ScrollAppendMatch match = FindScrollAppend(result_, frame, topHint, bottomHint);
  if (!match.reliable) {
    return ScrollFeedStatus::NoOverlap;
  }

  Image combined = AppendScrollFrame(result_, frame, match);
  if (combined.empty() || combined.height <= result_.height + 2) {
    ++duplicatesSkipped_;
    return ScrollFeedStatus::Duplicate;
  }
  if (combined.height > maxHeight_) {
    return ScrollFeedStatus::HeightLimitReached;
  }

  result_ = std::move(combined);
  lastFrame_ = frame;
  stickyTop_ = match.stickyTop;
  stickyBottom_ = match.stickyBottom;
  ++frameCount_;
  return ScrollFeedStatus::Accepted;
}

std::optional<RECT> FindScrollableRegionAt(POINT screenPoint) {
  ComPtr<IUIAutomation> automation;
  HRESULT result = CoCreateInstance(CLSID_CUIAutomation8, nullptr, CLSCTX_INPROC_SERVER,
                                    IID_PPV_ARGS(&automation));
  if (FAILED(result)) {
    result = CoCreateInstance(CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER,
                              IID_PPV_ARGS(&automation));
  }
  if (FAILED(result)) return std::nullopt;

  WindowSearch search{screenPoint};
  EnumWindows(FindUnderlyingWindow, reinterpret_cast<LPARAM>(&search));
  if (!search.found) return std::nullopt;
  ComPtr<IUIAutomationElement> root;
  if (FAILED(automation->ElementFromHandle(search.found, &root))) return std::nullopt;
  VARIANT expected{};
  expected.vt = VT_BOOL;
  expected.boolVal = VARIANT_TRUE;
  ComPtr<IUIAutomationCondition> condition;
  if (FAILED(automation->CreatePropertyCondition(UIA_IsScrollPatternAvailablePropertyId,
                                                  expected, &condition))) return std::nullopt;
  ComPtr<IUIAutomationElementArray> elements;
  if (FAILED(root->FindAll(TreeScope_Subtree, condition.Get(), &elements))) return std::nullopt;
  int length = 0;
  elements->get_Length(&length);
  std::optional<RECT> best;
  int64_t bestArea = INT64_MAX;
  for (int i = 0; i < length; ++i) {
    ComPtr<IUIAutomationElement> element;
    RECT rect{};
    if (SUCCEEDED(elements->GetElement(i, &element)) &&
        SUCCEEDED(element->get_CurrentBoundingRectangle(&rect)) &&
        PtInRect(&rect, screenPoint) && !IsDesktopSizedNoise(rect)) {
      const int64_t area = static_cast<int64_t>(RectWidth(rect)) * RectHeight(rect);
      if (area < bestArea) { best = rect; bestArea = area; }
    }
  }
  return best;
}

Image CaptureScrollingV2(const RECT& screenRect, const Config& config,
                         const ScrollCaptureOptions& options) {
  if (!IsUsefulRect(screenRect)) return {};
  const POINT originalCursor = [] { POINT p{}; GetCursorPos(&p); return p; }();
  struct CursorRestore {
    POINT point;
    ~CursorRestore() { SetCursorPos(point.x, point.y); }
  } restore{originalCursor};

  const POINT center{(screenRect.left + screenRect.right) / 2,
                     (screenRect.top + screenRect.bottom) / 2};
  SetCursorPos(center.x, center.y);
  HWND target = WindowFromPoint(center);
  if (target) {
    if (HWND root = GetAncestor(target, GA_ROOT)) SetForegroundWindow(root);
  }
  Sleep(static_cast<DWORD>(std::max(180, config.scrollDelayMs)));

  std::atomic_bool manualAssist{options.startManualAssist};
  std::atomic_bool stopRequested{false};
  const auto shouldStop = [&]() {
    return stopRequested.load() ||
           (options.shouldCancel && options.shouldCancel()) ||
           ((GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0);
  };

  std::unique_ptr<ScrollHudController> hud;
  if (options.showHud) {
    hud = std::make_unique<ScrollHudController>(
        options.instance, screenRect, config.scrollPages, manualAssist, stopRequested);
    hud->Start();
  }

  ScrollStitcher stitcher(60000);
  Image first = CaptureScreenRect(screenRect, options.includeCursor);
  if (first.empty() || stitcher.FeedFrame(first) != ScrollFeedStatus::FirstFrame) {
    if (hud) hud->Close();
    return {};
  }
  if (hud) hud->Update(stitcher.Result(), stitcher.FrameCount(), 0, 0);

  int wheelClicks = std::max(1, config.scrollWheelClicks);
  int unchangedAttempts = 0;
  int attempts = 0;
  const int maxAttempts = config.scrollPages + 6;

  while (stitcher.FrameCount() < config.scrollPages && !shouldStop()) {
    if (manualAssist.load()) {
      // Manual Scroll Assist mode: user scrolls stubborn apps manually while JJJ polls & stitches live.
      for (int slice = 0; slice < 4; ++slice) {
        if (shouldStop() || !manualAssist.load()) break;
        Sleep(30);
      }
      if (shouldStop() || !manualAssist.load()) continue;
      Image next = CaptureScreenRect(screenRect, options.includeCursor);
      if (next.empty()) continue;
      const ScrollFeedStatus status = stitcher.FeedFrame(next);
      if (status == ScrollFeedStatus::Accepted) {
        if (hud) {
          hud->Update(stitcher.Result(), stitcher.FrameCount(),
                      stitcher.DetectedStickyTop(), stitcher.DetectedStickyBottom());
        }
        if (options.progress) {
          options.progress(stitcher.FrameCount(), config.scrollPages,
                           stitcher.Result().height, true);
        }
      } else if (status == ScrollFeedStatus::HeightLimitReached) {
        break;
      }
      continue;
    }

    if (attempts++ >= maxAttempts) break;
    if (!SendWheelStep(target, wheelClicks)) break;
    Image next = CaptureSettled(screenRect, config.scrollDelayMs, options.includeCursor, shouldStop);
    if (next.empty()) break;

    ScrollFeedStatus status = stitcher.FeedFrame(next);
    if (status == ScrollFeedStatus::Duplicate) {
      if (++unchangedAttempts >= 2) break;
      continue;
    }
    unchangedAttempts = 0;

    if (status == ScrollFeedStatus::NoOverlap && wheelClicks > 1) {
      ReverseWheelStep(wheelClicks);
      Sleep(static_cast<DWORD>(config.scrollDelayMs));
      wheelClicks = std::max(1, wheelClicks / 2);
      if (!SendWheelStep(target, wheelClicks)) break;
      next = CaptureSettled(screenRect, config.scrollDelayMs, options.includeCursor, shouldStop);
      if (next.empty()) break;
      status = stitcher.FeedFrame(next);
    }

    if (status == ScrollFeedStatus::Accepted) {
      if (hud) {
        hud->Update(stitcher.Result(), stitcher.FrameCount(),
                    stitcher.DetectedStickyTop(), stitcher.DetectedStickyBottom());
      }
      if (options.progress) {
        options.progress(stitcher.FrameCount(), config.scrollPages,
                         stitcher.Result().height, false);
      }
    } else if (status == ScrollFeedStatus::HeightLimitReached ||
               status == ScrollFeedStatus::NoOverlap ||
               status == ScrollFeedStatus::Invalid) {
      break;
    }
  }

  if (hud) hud->Close();
  return stitcher.FrameCount() > 1 ? stitcher.Result() : Image{};
}

Image CaptureScrolling(const RECT& screenRect, const Config& config,
                       const std::function<void(int, int)>& progress,
                       const std::function<bool()>& shouldCancel) {
  ScrollCaptureOptions options;
  options.instance = GetModuleHandleW(nullptr);
  options.showHud = true;
  options.includeCursor = config.showCursor;
  options.shouldCancel = shouldCancel;
  if (progress) {
    options.progress = [progress](int frame, int maxFrames, int, bool) {
      progress(frame, maxFrames);
    };
  }
  return CaptureScrollingV2(screenRect, config, options);
}

}  // namespace feather
