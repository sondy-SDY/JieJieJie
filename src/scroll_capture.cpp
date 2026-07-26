#include "scroll_capture.h"
#include <array>
#include <cmath>

namespace feather {
namespace {

double RegionErrorShifted(const Image& a, int ay, const Image& b, int by,
                          int rows, int horizontalShift) {
  if (a.width != b.width || rows <= 0) return 255.0;
  const int xMargin = std::min(a.width / 10, 40) + std::abs(horizontalShift);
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
  // Browser scrollbars, fractional DPI and compositor rounding can move the
  // content by one or two physical pixels between frames.  ShareX-style
  // scrolling needs to tolerate that without blurring the output itself.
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
    if (samples) best = std::min(best, static_cast<double>(difference) / samples);
  }
  return best;
}

int DetectBottomChrome(const Image& result, const Image& next) {
  const int limit = std::clamp(next.height / 3, 8, 180);
  int stableRows = 0;
  int misses = 0;
  for (int offset = 1; offset <= limit && offset <= result.height; ++offset) {
    if (RowError(result, result.height - offset, next, next.height - offset) <= 5.0) {
      stableRows = offset;
      misses = 0;
    } else if (++misses >= 2) {
      break;
    }
  }
  if (stableRows >= 4) return stableRows;
  return std::clamp(std::max(8, next.height / 10), 8,
                    std::max(8, next.height / 3));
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

Image CaptureSettled(const RECT& rect, int delayMs,
                     const std::function<bool()>& shouldCancel) {
  Sleep(static_cast<DWORD>(delayMs));
  Image current = CaptureScreenRect(rect);
  if (current.empty()) return {};
  for (int attempt = 0; attempt < 2; ++attempt) {
    if (shouldCancel && shouldCancel()) break;
    Sleep(static_cast<DWORD>(std::clamp(delayMs / 4, 35, 120)));
    Image next = CaptureScreenRect(rect);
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

}  // namespace

OverlapMatch FindVerticalOverlap(const Image& previous, const Image& next) {
  OverlapMatch best;
  if (previous.empty() || next.empty() || previous.width != next.width) return best;
  if (AreScrollFramesEquivalent(previous, next)) {
    return {previous.height, 0.0, true};
  }
  const int maxRows = std::min(previous.height, next.height) - 12;
  const int minRows = std::max(24, std::min(previous.height, next.height) / 16);
  if (maxRows <= minRows) return best;

  // Coarse scan, then refine around the best candidate. Larger overlaps win ties.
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

ScrollAppendMatch FindScrollAppend(const Image& result, const Image& next) {
  ScrollAppendMatch best;
  if (result.empty() || next.empty() || result.width != next.width) return best;
  if (result.height == next.height && AreScrollFramesEquivalent(result, next)) {
    return {0, next.height, next.height, 0.0, true};
  }

  // Match a stable row near the bottom of the accumulated image against every
  // candidate row in the new frame. Trimming the bottom band avoids sticky
  // status bars and animated browser chrome without assuming a specific app.
  const int ignoreBottom = DetectBottomChrome(result, next);
  const int resultAnchor = result.height - ignoreBottom - 1;
  const int scanBottom = next.height - ignoreBottom - 1;
  const int matchLimit = std::max(12, next.height / 2);
  for (int nextY = scanBottom; nextY >= 0; --nextY) {
    int count = 0;
    double error = 0.0;
    int toleratedMisses = 0;
    while (count < matchLimit && resultAnchor - count >= 0 && nextY - count >= 0) {
      const double rowError = RowError(result, resultAnchor - count, next, nextY - count);
      if (rowError > 6.0) {
        if (++toleratedMisses > std::max(1, count / 18)) break;
        error += 12.0;
      } else {
        error += rowError;
      }
      ++count;
    }
    if (count > best.matchedRows) {
      best = {ignoreBottom, nextY + 1, count,
              count ? error / count : 255.0, false};
    }
  }
  const int minimumRows = std::clamp(next.height / 24, 6, 24);
  best.reliable = best.matchedRows >= minimumRows && best.nextStart < next.height - 2;
  if (best.reliable) return best;

  // A classic top-to-bottom overlap remains useful for content without fixed
  // chrome and for scaled/antialiased applications where exact rows drift.
  const OverlapMatch overlap = FindVerticalOverlap(result, next);
  if (overlap.reliable && overlap.rows < next.height - 2) {
    return {0, overlap.rows, overlap.rows, overlap.error, true};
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

  // A whole-frame average alone hides real scrolling on sparse pages: large
  // white margins dilute a few changed text rows below the average threshold.
  // Treat changes spread through several horizontal bands as motion, while
  // still ignoring a small animated badge, caret or clock at the true bottom.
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

Image CaptureScrolling(const RECT& screenRect, const Config& config,
                       const std::function<void(int, int)>& progress,
                       const std::function<bool()>& shouldCancel) {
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

  Image previous = CaptureScreenRect(screenRect);
  if (previous.empty()) return {};
  Image result = previous;
  const int maxHeight = std::max(previous.height,
      std::min(60000, 100000000 / std::max(1, previous.width)));
  int capturedFrames = 1;
  int wheelClicks = config.scrollWheelClicks;
  int unchangedAttempts = 0;
  int attempts = 0;
  const int maxAttempts = config.scrollPages + 4;

  while (capturedFrames < config.scrollPages && result.height < maxHeight &&
         attempts++ < maxAttempts) {
    if ((shouldCancel && shouldCancel()) || (GetAsyncKeyState(VK_ESCAPE) & 0x8000)) break;
    if (!SendWheelStep(target, wheelClicks)) break;
    Image next = CaptureSettled(screenRect, config.scrollDelayMs, shouldCancel);
    if (next.empty()) break;
    if (AreScrollFramesEquivalent(previous, next)) {
      // A wheel event can occasionally be ignored while focus settles. Require
      // two unchanged attempts before treating the document as fully scrolled.
      if (++unchangedAttempts >= 2) break;
      continue;
    }
    unchangedAttempts = 0;
    ScrollAppendMatch match = FindScrollAppend(result, next);
    if (!match.reliable && wheelClicks > 1) {
      // Large wheel steps can leave no overlap in compact lists.  Return to the
      // last known position, halve the step, and retry before giving up.
      ReverseWheelStep(wheelClicks);
      Sleep(static_cast<DWORD>(config.scrollDelayMs));
      wheelClicks = std::max(1, wheelClicks / 2);
      if (!SendWheelStep(target, wheelClicks)) break;
      next = CaptureSettled(screenRect, config.scrollDelayMs, shouldCancel);
      if (next.empty() || AreScrollFramesEquivalent(previous, next)) break;
      match = FindScrollAppend(result, next);
    }
    if (!match.reliable) break;
    Image combined = AppendScrollFrame(result, next, match);
    if (combined.empty() || combined.height <= result.height + 2 || combined.height > maxHeight) break;
    result = std::move(combined);
    previous = std::move(next);
    ++capturedFrames;
    if (progress) progress(capturedFrames, config.scrollPages);
  }
  return capturedFrames > 1 ? result : Image{};
}

}  // namespace feather
