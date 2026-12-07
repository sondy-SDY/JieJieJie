#include "translation_overlay.h"
#include "i18n.h"
#include "theme.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>
#include <vector>

namespace feather {
namespace {

using Bgr = std::array<uint8_t, 3>;

struct RenderBlockStyle {
  RECT bounds{};
  Bgr background{};
  Bgr foreground{};
  std::wstring text;
  int lineCount{1};
  float averageLineHeight{0.0f};
};

RECT ClampToImage(RECT rect, const Image& image) {
  rect.left = std::clamp<LONG>(rect.left, 0, image.width);
  rect.top = std::clamp<LONG>(rect.top, 0, image.height);
  rect.right = std::clamp<LONG>(rect.right, 0, image.width);
  rect.bottom = std::clamp<LONG>(rect.bottom, 0, image.height);
  return rect;
}

bool PointInRect(int x, int y, const RECT& r) {
  return x >= r.left && x < r.right && y >= r.top && y < r.bottom;
}

bool PointInAnyRect(int x, int y, const std::vector<RECT>& rects, size_t skipIndex) {
  for (size_t i = 0; i < rects.size(); ++i) {
    if (i == skipIndex) continue;
    if (PointInRect(x, y, rects[i])) return true;
  }
  return false;
}

int ColorManhattan(const Bgr& a, const Bgr& b) {
  return std::abs(static_cast<int>(a[0]) - static_cast<int>(b[0])) +
         std::abs(static_cast<int>(a[1]) - static_cast<int>(b[1])) +
         std::abs(static_cast<int>(a[2]) - static_cast<int>(b[2]));
}

Gdiplus::Color ToGdipColor(const Bgr& bgr, uint8_t alpha = 255) {
  return Gdiplus::Color(alpha, bgr[2], bgr[1], bgr[0]);
}

double WcagContrast(const Bgr& fg, const Bgr& bg) {
  return ContrastRatio(ToGdipColor(fg), ToGdipColor(bg));
}

bool IsCjkChar(wchar_t ch) {
  return (ch >= 0x3000 && ch <= 0x303F) ||  // CJK punctuation
         (ch >= 0x3040 && ch <= 0x30FF) ||  // Hiragana / Katakana
         (ch >= 0x3400 && ch <= 0x4DBF) ||  // CJK Extension A
         (ch >= 0x4E00 && ch <= 0x9FFF) ||  // CJK Unified Ideographs
         (ch >= 0xAC00 && ch <= 0xD7AF) ||  // Hangul
         (ch >= 0xFF00 && ch <= 0xFFEF);    // Fullwidth forms
}

bool ContainsCjk(std::wstring_view text) {
  for (wchar_t ch : text) {
    if (IsCjkChar(ch)) return true;
  }
  return false;
}

std::wstring JoinParagraphText(std::wstring_view a, std::wstring_view b) {
  auto trimView = [](std::wstring_view v) {
    const size_t s = v.find_first_not_of(L" \t\r\n");
    if (s == std::wstring_view::npos) return std::wstring_view{};
    const size_t e = v.find_last_not_of(L" \t\r\n");
    return v.substr(s, e - s + 1);
  };
  const std::wstring_view left = trimView(a);
  const std::wstring_view right = trimView(b);
  if (left.empty()) return std::wstring(right);
  if (right.empty()) return std::wstring(left);

  const wchar_t lastCh = left.back();
  const wchar_t firstCh = right.front();
  // Hyphenated English line break: "inter-\nnational" -> "international"
  if (lastCh == L'-' && left.size() >= 2 && std::iswalpha(left[left.size() - 2]) &&
      std::iswalpha(firstCh)) {
    std::wstring out(left.substr(0, left.size() - 1));
    out += right;
    return out;
  }
  // CJK-to-CJK joins naturally without inserting an awkward ASCII space.
  if (IsCjkChar(lastCh) && IsCjkChar(firstCh)) {
    std::wstring out(left);
    out += right;
    return out;
  }
  std::wstring out(left);
  out.push_back(L' ');
  out += right;
  return out;
}

Bgr TrimmedMedianColor(std::vector<Bgr>& samples) {
  if (samples.empty()) return {255, 255, 255};
  if (samples.size() <= 4) {
    uint32_t b = 0, g = 0, r = 0;
    for (const auto& s : samples) { b += s[0]; g += s[1]; r += s[2]; }
    const uint32_t n = static_cast<uint32_t>(samples.size());
    return {static_cast<uint8_t>(b / n), static_cast<uint8_t>(g / n), static_cast<uint8_t>(r / n)};
  }

  // Dominant 3D quantized cluster + 3x3x3 neighborhood to reject stray glyph strokes.
  struct Bucket { uint32_t count{}, b{}, g{}, r{}; };
  std::array<Bucket, 512> buckets{};
  for (const auto& s : samples) {
    const size_t key = static_cast<size_t>(s[0] >> 5) * 64 +
                       static_cast<size_t>(s[1] >> 5) * 8 +
                       static_cast<size_t>(s[2] >> 5);
    auto& bucket = buckets[key];
    ++bucket.count;
    bucket.b += s[0];
    bucket.g += s[1];
    bucket.r += s[2];
  }

  size_t bestKey = 0;
  uint32_t bestNeighborhood = 0;
  for (size_t b = 0; b < 8; ++b) {
    for (size_t g = 0; g < 8; ++g) {
      for (size_t r = 0; r < 8; ++r) {
        const size_t key = b * 64 + g * 8 + r;
        if (!buckets[key].count) continue;
        uint32_t sum = 0;
        for (int db = -1; db <= 1; ++db) {
          const int nb = static_cast<int>(b) + db;
          if (nb < 0 || nb >= 8) continue;
          for (int dg = -1; dg <= 1; ++dg) {
            const int ng = static_cast<int>(g) + dg;
            if (ng < 0 || ng >= 8) continue;
            for (int dr = -1; dr <= 1; ++dr) {
              const int nr = static_cast<int>(r) + dr;
              if (nr < 0 || nr >= 8) continue;
              sum += buckets[static_cast<size_t>(nb) * 64 +
                             static_cast<size_t>(ng) * 8 +
                             static_cast<size_t>(nr)].count;
            }
          }
        }
        if (sum > bestNeighborhood) {
          bestNeighborhood = sum;
          bestKey = key;
        }
      }
    }
  }

  const Bgr centroid{
      static_cast<uint8_t>(buckets[bestKey].b / buckets[bestKey].count),
      static_cast<uint8_t>(buckets[bestKey].g / buckets[bestKey].count),
      static_cast<uint8_t>(buckets[bestKey].r / buckets[bestKey].count)};

  std::vector<uint8_t> bs, gs, rs;
  bs.reserve(samples.size());
  gs.reserve(samples.size());
  rs.reserve(samples.size());
  for (const auto& s : samples) {
    if (ColorManhattan(s, centroid) <= 96) {
      bs.push_back(s[0]);
      gs.push_back(s[1]);
      rs.push_back(s[2]);
    }
  }
  if (bs.size() < samples.size() / 4) {
    bs.clear(); gs.clear(); rs.clear();
    for (const auto& s : samples) {
      bs.push_back(s[0]);
      gs.push_back(s[1]);
      rs.push_back(s[2]);
    }
  }

  auto trimmedMean = [](std::vector<uint8_t>& values) -> uint8_t {
    std::sort(values.begin(), values.end());
    const size_t n = values.size();
    const size_t lo = n / 4;
    const size_t hi = std::max(lo + 1, n - lo);
    uint32_t sum = 0;
    for (size_t i = lo; i < hi; ++i) sum += values[i];
    return static_cast<uint8_t>(sum / static_cast<uint32_t>(hi - lo));
  };

  return {trimmedMean(bs), trimmedMean(gs), trimmedMean(rs)};
}

Bgr SampleBorderRing(const Image& source, const RECT& rawBounds,
                     const std::vector<RECT>& excludeRects, size_t skipIndex) {
  if (source.empty()) return {255, 255, 255};
  const RECT bounds = ClampToImage(rawBounds, source);
  const RECT outer = ClampToImage(
      RECT{bounds.left - 5, bounds.top - 5, bounds.right + 5, bounds.bottom + 5}, source);
  const RECT inner = ClampToImage(
      RECT{bounds.left - 1, bounds.top - 1, bounds.right + 1, bounds.bottom + 1}, source);

  std::vector<Bgr> samples;
  samples.reserve(256);
  for (int y = outer.top; y < outer.bottom; ++y) {
    const uint8_t* row = source.row(y);
    for (int x = outer.left; x < outer.right; ++x) {
      if (PointInRect(x, y, inner)) continue;
      if (PointInAnyRect(x, y, excludeRects, skipIndex)) continue;
      const uint8_t* px = row + static_cast<size_t>(x) * 4;
      samples.push_back({px[0], px[1], px[2]});
    }
  }
  if (samples.empty()) {
    // Fallback to immediate 1px outer ring without exclusions.
    const RECT fallbackOuter = ClampToImage(
        RECT{bounds.left - 2, bounds.top - 2, bounds.right + 2, bounds.bottom + 2}, source);
    for (int y = fallbackOuter.top; y < fallbackOuter.bottom; ++y) {
      const uint8_t* row = source.row(y);
      for (int x = fallbackOuter.left; x < fallbackOuter.right; ++x) {
        if (PointInRect(x, y, bounds)) continue;
        const uint8_t* px = row + static_cast<size_t>(x) * 4;
        samples.push_back({px[0], px[1], px[2]});
      }
    }
  }
  if (samples.empty()) {
    const int x = std::clamp<LONG>(bounds.left, 0, source.width - 1);
    const int y = std::clamp<LONG>(bounds.top, 0, source.height - 1);
    const uint8_t* px = source.row(y) + static_cast<size_t>(x) * 4;
    return {px[0], px[1], px[2]};
  }
  return TrimmedMedianColor(samples);
}

bool HasHorizontalDividerBetween(const Image& source, const RECT& upper,
                                 const RECT& lower, const Bgr& bg) {
  const int gap = lower.top - upper.bottom;
  if (gap < 4) return false;
  const int left = std::max(upper.left, lower.left);
  const int right = std::min(upper.right, lower.right);
  if (right - left < 12) return false;
  const int yStart = std::clamp<int>(upper.bottom + 1, 0, source.height - 1);
  const int yEnd = std::clamp<int>(lower.top - 1, 0, source.height - 1);
  for (int y = yStart; y <= yEnd; ++y) {
    const uint8_t* row = source.row(y);
    int different = 0;
    const int span = right - left;
    for (int x = left; x < right; ++x) {
      const uint8_t* px = row + static_cast<size_t>(x) * 4;
      const Bgr color{px[0], px[1], px[2]};
      if (ColorManhattan(color, bg) > 48) ++different;
    }
    if (different * 100 >= span * 58) return true;
  }
  return false;
}

Bgr MedianOfSmall(std::vector<Bgr>& list, const Bgr& fallback) {
  if (list.empty()) return fallback;
  std::vector<uint8_t> b, g, r;
  b.reserve(list.size());
  g.reserve(list.size());
  r.reserve(list.size());
  for (const auto& c : list) {
    b.push_back(c[0]);
    g.push_back(c[1]);
    r.push_back(c[2]);
  }
  std::sort(b.begin(), b.end());
  std::sort(g.begin(), g.end());
  std::sort(r.begin(), r.end());
  const size_t mid = b.size() / 2;
  return {b[mid], g[mid], r[mid]};
}

void SmoothProfile(std::vector<std::array<float, 3>>& profile) {
  if (profile.size() < 3) return;
  const auto copy = profile;
  const int n = static_cast<int>(profile.size());
  for (int i = 0; i < n; ++i) {
    float sb = 0.0f, sg = 0.0f, sr = 0.0f;
    int count = 0;
    for (int k = std::max(0, i - 2); k <= std::min(n - 1, i + 2); ++k) {
      sb += copy[static_cast<size_t>(k)][0];
      sg += copy[static_cast<size_t>(k)][1];
      sr += copy[static_cast<size_t>(k)][2];
      ++count;
    }
    profile[static_cast<size_t>(i)] = {sb / count, sg / count, sr / count};
  }
}

void InpaintBlockFeathered(Image& target, const Image& source, const RECT& rawBounds,
                           const Bgr& baseBg, const std::vector<RECT>& allRects,
                           size_t skipIndex, Bgr& sampledCenterOut,
                           Bgr& worstCaseContrastBgOut) {
  const RECT bounds = ClampToImage(rawBounds, source);
  const RECT core = ClampToImage(
      RECT{bounds.left - 2, bounds.top - 2, bounds.right + 2, bounds.bottom + 2}, source);
  const int coreW = RectWidth(core);
  const int coreH = RectHeight(core);
  if (coreW <= 0 || coreH <= 0) {
    sampledCenterOut = baseBg;
    worstCaseContrastBgOut = baseBg;
    return;
  }

  const int feather = std::clamp(std::min(coreW, coreH) / 3, 1, 3);
  const RECT outer = ClampToImage(
      RECT{core.left - feather, core.top - feather,
           core.right + feather, core.bottom + feather}, source);
  const int outerW = RectWidth(outer);
  const int outerH = RectHeight(outer);

  // Sample 4 clean edge profiles from the unmodified source image using local medians
  // outside the core box to accurately reproduce smooth gradients while rejecting stray strokes.
  std::vector<std::array<float, 3>> topEdge(static_cast<size_t>(outerW));
  std::vector<std::array<float, 3>> bottomEdge(static_cast<size_t>(outerW));
  std::vector<std::array<float, 3>> leftEdge(static_cast<size_t>(outerH));
  std::vector<std::array<float, 3>> rightEdge(static_cast<size_t>(outerH));
  std::vector<bool> hasTop(static_cast<size_t>(outerW), false);
  std::vector<bool> hasBottom(static_cast<size_t>(outerW), false);
  std::vector<bool> hasLeft(static_cast<size_t>(outerH), false);
  std::vector<bool> hasRight(static_cast<size_t>(outerH), false);

  auto sampleWindow = [&](int x0, int y0, int x1, int y1, bool& found) -> Bgr {
    std::vector<Bgr> local;
    local.reserve(20);
    const int cx0 = std::clamp(x0, 0, source.width);
    const int cx1 = std::clamp(x1, 0, source.width);
    const int cy0 = std::clamp(y0, 0, source.height);
    const int cy1 = std::clamp(y1, 0, source.height);
    for (int y = cy0; y < cy1; ++y) {
      const uint8_t* row = source.row(y);
      for (int x = cx0; x < cx1; ++x) {
        if (PointInRect(x, y, core)) continue;
        if (PointInAnyRect(x, y, allRects, skipIndex)) continue;
        const uint8_t* px = row + static_cast<size_t>(x) * 4;
        local.push_back({px[0], px[1], px[2]});
      }
    }
    found = !local.empty();
    return MedianOfSmall(local, baseBg);
  };

  for (int i = 0; i < outerW; ++i) {
    const int x = outer.left + i;
    bool okT = false, okB = false;
    const Bgr t = sampleWindow(x - 2, core.top - 4, x + 3, core.top - 1, okT);
    const Bgr b = sampleWindow(x - 2, core.bottom + 1, x + 3, core.bottom + 4, okB);
    hasTop[static_cast<size_t>(i)] = okT;
    hasBottom[static_cast<size_t>(i)] = okB;
    topEdge[static_cast<size_t>(i)] = {static_cast<float>(t[0]), static_cast<float>(t[1]),
                                       static_cast<float>(t[2])};
    bottomEdge[static_cast<size_t>(i)] = {static_cast<float>(b[0]), static_cast<float>(b[1]),
                                          static_cast<float>(b[2])};
  }
  for (int i = 0; i < outerH; ++i) {
    const int y = outer.top + i;
    bool okL = false, okR = false;
    const Bgr l = sampleWindow(core.left - 4, y - 2, core.left - 1, y + 3, okL);
    const Bgr r = sampleWindow(core.right + 1, y - 2, core.right + 4, y + 3, okR);
    hasLeft[static_cast<size_t>(i)] = okL;
    hasRight[static_cast<size_t>(i)] = okR;
    leftEdge[static_cast<size_t>(i)] = {static_cast<float>(l[0]), static_cast<float>(l[1]),
                                        static_cast<float>(l[2])};
    rightEdge[static_cast<size_t>(i)] = {static_cast<float>(r[0]), static_cast<float>(r[1]),
                                         static_cast<float>(r[2])};
  }

  // Mirror opposite edge if one edge hit the image boundary cleanly.
  for (int i = 0; i < outerW; ++i) {
    const size_t idx = static_cast<size_t>(i);
    if (!hasTop[idx] && hasBottom[idx]) topEdge[idx] = bottomEdge[idx];
    else if (!hasBottom[idx] && hasTop[idx]) bottomEdge[idx] = topEdge[idx];
  }
  for (int i = 0; i < outerH; ++i) {
    const size_t idx = static_cast<size_t>(i);
    if (!hasLeft[idx] && hasRight[idx]) leftEdge[idx] = rightEdge[idx];
    else if (!hasRight[idx] && hasLeft[idx]) rightEdge[idx] = leftEdge[idx];
  }

  // Reject isolated high-contrast edge spikes (e.g. a nearby dark icon next to one edge)
  // while preserving smooth multi-color gradients.
  auto dampSpikes = [&](std::vector<std::array<float, 3>>& edge) {
    if (edge.size() < 5) return;
    std::vector<Bgr> raw;
    raw.reserve(edge.size());
    for (const auto& e : edge) {
      raw.push_back({static_cast<uint8_t>(std::clamp(e[0], 0.0f, 255.0f)),
                     static_cast<uint8_t>(std::clamp(e[1], 0.0f, 255.0f)),
                     static_cast<uint8_t>(std::clamp(e[2], 0.0f, 255.0f))});
    }
    const Bgr edgeMedian = TrimmedMedianColor(raw);
    for (size_t i = 0; i < edge.size(); ++i) {
      const float dist = std::fabs(edge[i][0] - edgeMedian[0]) +
                         std::fabs(edge[i][1] - edgeMedian[1]) +
                         std::fabs(edge[i][2] - edgeMedian[2]);
      if (dist > 140.0f) {
        edge[i] = {static_cast<float>(edgeMedian[0]),
                   static_cast<float>(edgeMedian[1]),
                   static_cast<float>(edgeMedian[2])};
      }
    }
    SmoothProfile(edge);
  };

  dampSpikes(topEdge);
  dampSpikes(bottomEdge);
  dampSpikes(leftEdge);
  dampSpikes(rightEdge);

  auto avgCorner = [](const std::array<float, 3>& a, const std::array<float, 3>& b) {
    return std::array<float, 3>{0.5f * (a[0] + b[0]), 0.5f * (a[1] + b[1]), 0.5f * (a[2] + b[2])};
  };
  const auto tl = avgCorner(topEdge.front(), leftEdge.front());
  const auto tr = avgCorner(topEdge.back(), rightEdge.front());
  const auto bl = avgCorner(bottomEdge.front(), leftEdge.back());
  const auto br = avgCorner(bottomEdge.back(), rightEdge.back());

  const float denomX = static_cast<float>(std::max(1, outerW - 1));
  const float denomY = static_cast<float>(std::max(1, outerH - 1));

  auto evalPatch = [&](int x, int y) -> Bgr {
    const int ix = std::clamp<int>(static_cast<int>(x - outer.left), 0, outerW - 1);
    const int iy = std::clamp<int>(static_cast<int>(y - outer.top), 0, outerH - 1);
    const float u = static_cast<float>(ix) / denomX;
    const float v = static_cast<float>(iy) / denomY;
    Bgr out{};
    for (int c = 0; c < 3; ++c) {
      const float horiz = (1.0f - u) * leftEdge[static_cast<size_t>(iy)][c] +
                          u * rightEdge[static_cast<size_t>(iy)][c];
      const float vert = (1.0f - v) * topEdge[static_cast<size_t>(ix)][c] +
                         v * bottomEdge[static_cast<size_t>(ix)][c];
      const float corner = (1.0f - u) * (1.0f - v) * tl[c] +
                           u * (1.0f - v) * tr[c] +
                           (1.0f - u) * v * bl[c] +
                           u * v * br[c];
      const float val = std::clamp(horiz + vert - corner, 0.0f, 255.0f);
      out[static_cast<size_t>(c)] = static_cast<uint8_t>(std::lround(val));
    }
    return out;
  };

  for (int y = outer.top; y < outer.bottom; ++y) {
    uint8_t* dstRow = target.row(y);
    const uint8_t* srcRow = source.row(y);
    const float dy = y < core.top ? static_cast<float>(core.top - y)
                                  : (y >= core.bottom ? static_cast<float>(y - core.bottom + 1) : 0.0f);
    for (int x = outer.left; x < outer.right; ++x) {
      const float dx = x < core.left ? static_cast<float>(core.left - x)
                                     : (x >= core.right ? static_cast<float>(x - core.right + 1) : 0.0f);
      const float dist = std::sqrt(dx * dx + dy * dy);
      float alpha = 1.0f;
      if (dist > 0.0f) {
        const float t = std::clamp(1.0f - dist / static_cast<float>(feather + 1), 0.0f, 1.0f);
        alpha = t * t * (3.0f - 2.0f * t);  // smoothstep
      }
      if (alpha <= 0.0f) continue;

      const Bgr patch = evalPatch(x, y);
      uint8_t* dst = dstRow + static_cast<size_t>(x) * 4;
      const uint8_t* src = srcRow + static_cast<size_t>(x) * 4;
      if (alpha >= 0.999f) {
        dst[0] = patch[0];
        dst[1] = patch[1];
        dst[2] = patch[2];
        dst[3] = 255;
      } else {
        const float inv = 1.0f - alpha;
        dst[0] = static_cast<uint8_t>(std::lround(src[0] * inv + patch[0] * alpha));
        dst[1] = static_cast<uint8_t>(std::lround(src[1] * inv + patch[1] * alpha));
        dst[2] = static_cast<uint8_t>(std::lround(src[2] * inv + patch[2] * alpha));
        dst[3] = 255;
      }
    }
  }

  sampledCenterOut = evalPatch((core.left + core.right) / 2, (core.top + core.bottom) / 2);
  // Find the most challenging mid-luminance background sample across the box
  // so foreground selection guarantees high contrast across the whole gradient.
  const std::array<Bgr, 5> probes = {
      sampledCenterOut,
      evalPatch(core.left, core.top),
      evalPatch(core.right - 1, core.top),
      evalPatch(core.left, core.bottom - 1),
      evalPatch(core.right - 1, core.bottom - 1)
  };
  worstCaseContrastBgOut = sampledCenterOut;
  double smallestPeakContrast = 100.0;
  for (const auto& p : probes) {
    const double peak = std::max(WcagContrast({0, 0, 0}, p), WcagContrast({255, 255, 255}, p));
    if (peak < smallestPeakContrast) {
      smallestPeakContrast = peak;
      worstCaseContrastBgOut = p;
    }
  }
}

Bgr AdjustTowardLegibleContrast(const Bgr& candidate, const Bgr& bg, bool darken) {
  Bgr current = candidate;
  for (int step = 1; step <= 8; ++step) {
    const float t = static_cast<float>(step) / 8.0f;
    for (size_t c = 0; c < 3; ++c) {
      const float target = darken ? 14.0f : 248.0f;
      current[c] = static_cast<uint8_t>(
          std::lround(candidate[c] * (1.0f - t) + target * t));
    }
    if (WcagContrast(current, bg) >= 4.6) return current;
  }
  return darken ? Bgr{20, 16, 14} : Bgr{252, 248, 246};
}

std::unique_ptr<Gdiplus::Font> MakeBestFont(const wchar_t* preferredFamily, float sizePx,
                                            INT styleFlags) {
  auto font = std::make_unique<Gdiplus::Font>(preferredFamily, sizePx, styleFlags,
                                              Gdiplus::UnitPixel);
  if (font && font->GetLastStatus() == Gdiplus::Ok) return font;
  return std::make_unique<Gdiplus::Font>(L"Microsoft YaHei UI", sizePx, styleFlags,
                                         Gdiplus::UnitPixel);
}

void DrawBlock(Gdiplus::Graphics& graphics, const RenderBlockStyle& style) {
  const float rawWidth = static_cast<float>(RectWidth(style.bounds));
  const float rawHeight = static_cast<float>(RectHeight(style.bounds));
  if (rawWidth < 3.0f || rawHeight < 3.0f || style.text.empty()) return;

  const float padX = rawWidth > 28.0f ? 3.0f : (rawWidth > 14.0f ? 1.5f : 0.0f);
  const float padY = rawHeight > 28.0f ? 2.0f : 0.0f;
  const float width = std::max(2.0f, rawWidth - padX * 2.0f);
  const float height = std::max(2.0f, rawHeight - padY * 2.0f);

  const wchar_t* fontFamily = ContainsCjk(style.text) ? L"Microsoft YaHei UI" : UiFontFamily();
  const bool multiLineParagraph = style.lineCount > 1 || rawHeight >= 38.0f;
  const bool narrowSingleLabel = !multiLineParagraph && rawWidth <= rawHeight * 3.0f;

  Gdiplus::StringFormat format;
  format.SetAlignment(narrowSingleLabel ? Gdiplus::StringAlignmentCenter
                                        : Gdiplus::StringAlignmentNear);
  format.SetLineAlignment(multiLineParagraph ? Gdiplus::StringAlignmentNear
                                             : Gdiplus::StringAlignmentCenter);
  format.SetTrimming(multiLineParagraph ? Gdiplus::StringTrimmingEllipsisWord
                                        : Gdiplus::StringTrimmingEllipsisCharacter);

  const Gdiplus::RectF layout(static_cast<float>(style.bounds.left) + padX,
                              static_cast<float>(style.bounds.top) + padY,
                              width, height);

  std::unique_ptr<Gdiplus::Font> bestFont;
  float measuredHeight = height;

  if (multiLineParagraph) {
    const float lineHint = style.averageLineHeight > 6.0f
                               ? style.averageLineHeight
                               : rawHeight / static_cast<float>(std::max(2, style.lineCount));
    float fontSize = std::clamp(lineHint * 0.78f, 9.5f, 36.0f);
    for (; fontSize >= 8.0f; fontSize -= 0.5f) {
      auto candidate = MakeBestFont(fontFamily, fontSize, Gdiplus::FontStyleRegular);
      Gdiplus::RectF measured;
      graphics.MeasureString(style.text.c_str(), static_cast<INT>(style.text.size()),
                             candidate.get(), Gdiplus::RectF(0.0f, 0.0f, width, height * 4.0f),
                             &format, &measured);
      bestFont = std::move(candidate);
      measuredHeight = measured.Height;
      if (measured.Width <= width + 1.5f && measured.Height <= height + 1.5f) break;
    }
    if (measuredHeight < height * 0.85f) {
      format.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    }
  } else {
    // Try crisp single-line fit first; gracefully wrap to multi-line if box is tall enough.
    Gdiplus::StringFormat singleFormat;
    singleFormat.SetAlignment(narrowSingleLabel ? Gdiplus::StringAlignmentCenter
                                                : Gdiplus::StringAlignmentNear);
    singleFormat.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    singleFormat.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
    singleFormat.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

    float fontSize = std::clamp(height * 0.74f, 9.0f, 44.0f);
    const float singleMinFont = rawHeight >= 26.0f ? std::max(10.5f, height * 0.44f) : 8.0f;
    bool fitSingle = false;
    for (; fontSize >= singleMinFont; fontSize -= 0.5f) {
      auto candidate = MakeBestFont(fontFamily, fontSize, Gdiplus::FontStyleRegular);
      Gdiplus::RectF measured;
      graphics.MeasureString(style.text.c_str(), static_cast<INT>(style.text.size()),
                             candidate.get(), Gdiplus::RectF(0.0f, 0.0f, width * 4.0f, height * 2.0f),
                             &singleFormat, &measured);
      bestFont = std::move(candidate);
      if (measured.Width <= width + 1.5f && measured.Height <= height + 1.5f) {
        fitSingle = true;
        break;
      }
    }

    if (fitSingle) {
      format.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
    } else if (rawHeight >= 26.0f) {
      format.SetTrimming(Gdiplus::StringTrimmingEllipsisWord);
      float wrapSize = std::clamp(height * 0.44f, 9.5f, 22.0f);
      for (; wrapSize >= 8.0f; wrapSize -= 0.5f) {
        auto candidate = MakeBestFont(fontFamily, wrapSize, Gdiplus::FontStyleRegular);
        Gdiplus::RectF measured;
        graphics.MeasureString(style.text.c_str(), static_cast<INT>(style.text.size()),
                               candidate.get(), Gdiplus::RectF(0.0f, 0.0f, width, height * 4.0f),
                               &format, &measured);
        bestFont = std::move(candidate);
        if (measured.Width <= width + 1.5f && measured.Height <= height + 1.5f) break;
      }
    } else {
      format.SetFormatFlags(Gdiplus::StringFormatFlagsLineLimit);
    }
  }

  Gdiplus::SolidBrush brush(ToGdipColor(style.foreground));
  graphics.DrawString(style.text.c_str(), static_cast<INT>(style.text.size()),
                      bestFont.get(), layout, &format, &brush);
}

}  // namespace

Bgr SampleBlockBackgroundBgr(const Image& source, const RECT& bounds) {
  static const std::vector<RECT> kNoExclusions;
  return SampleBorderRing(source, bounds, kNoExclusions, 0);
}

Bgr SelectHighContrastForegroundBgr(const Image& source, const RECT& rawBounds,
                                    const Bgr& backgroundBgr) {
  const Bgr crispDark{26, 20, 18};     // RGB(18, 20, 26)
  const Bgr crispLight{252, 248, 246}; // RGB(246, 248, 252)
  const Bgr pureBlack{0, 0, 0};
  const Bgr pureWhite{255, 255, 255};

  auto fallbackHighContrast = [&]() -> Bgr {
    const double darkC = WcagContrast(crispDark, backgroundBgr);
    const double lightC = WcagContrast(crispLight, backgroundBgr);
    if (darkC >= lightC) {
      return darkC >= 4.5 ? crispDark : pureBlack;
    }
    return lightC >= 4.5 ? crispLight : pureWhite;
  };

  if (source.empty()) return fallbackHighContrast();
  const RECT bounds = ClampToImage(rawBounds, source);
  if (!IsUsefulRect(bounds)) return fallbackHighContrast();

  struct InkPixel { int dist; Bgr color; };
  std::vector<InkPixel> inkPixels;
  const size_t area = static_cast<size_t>(RectWidth(bounds)) * static_cast<size_t>(RectHeight(bounds));
  inkPixels.reserve(std::min<size_t>(area, 4096));

  const int step = area > 65536 ? 2 : 1;
  for (int y = bounds.top; y < bounds.bottom; y += step) {
    const uint8_t* row = source.row(y);
    for (int x = bounds.left; x < bounds.right; x += step) {
      const uint8_t* px = row + static_cast<size_t>(x) * 4;
      const Bgr c{px[0], px[1], px[2]};
      const int dist = ColorManhattan(c, backgroundBgr);
      if (dist >= 85) inkPixels.push_back({dist, c});
    }
  }

  if (inkPixels.empty()) return fallbackHighContrast();

  // Keep the strongest 40% ink pixels (core glyph strokes, ignoring anti-aliased edge halos).
  std::sort(inkPixels.begin(), inkPixels.end(),
            [](const InkPixel& a, const InkPixel& b) { return a.dist > b.dist; });
  const size_t keep = std::max<size_t>(1, (inkPixels.size() * 2) / 5);
  uint64_t sb = 0, sg = 0, sr = 0;
  for (size_t i = 0; i < keep; ++i) {
    sb += inkPixels[i].color[0];
    sg += inkPixels[i].color[1];
    sr += inkPixels[i].color[2];
  }
  const Bgr sampledInk{static_cast<uint8_t>(sb / keep),
                       static_cast<uint8_t>(sg / keep),
                       static_cast<uint8_t>(sr / keep)};

  if (WcagContrast(sampledInk, backgroundBgr) >= 4.5) return sampledInk;

  // Preserve subtle hue while nudging luminance to pass WCAG AA (>= 4.5:1).
  const bool preferDark = WcagContrast(pureBlack, backgroundBgr) >=
                          WcagContrast(pureWhite, backgroundBgr);
  const Bgr adjusted = AdjustTowardLegibleContrast(sampledInk, backgroundBgr, preferDark);
  if (WcagContrast(adjusted, backgroundBgr) >= 4.5) return adjusted;
  return fallbackHighContrast();
}

std::vector<GroupedTranslationBlock> GroupTranslationBlocks(
    const Image& source,
    const std::vector<TranslationBlock>& blocks) {
  struct LineItem {
    RECT bounds{};
    std::wstring sourceText;
    std::wstring translatedText;
    Bgr bg{};
  };

  std::vector<LineItem> items;
  items.reserve(blocks.size());
  std::vector<RECT> allRects;
  allRects.reserve(blocks.size());
  for (const auto& block : blocks) {
    if (block.translatedText.empty()) continue;
    const RECT clamped = source.empty() ? block.bounds : ClampToImage(block.bounds, source);
    if (!IsUsefulRect(clamped)) continue;
    allRects.push_back(clamped);
  }

  size_t rectIdx = 0;
  for (const auto& block : blocks) {
    if (block.translatedText.empty()) continue;
    const RECT clamped = source.empty() ? block.bounds : ClampToImage(block.bounds, source);
    if (!IsUsefulRect(clamped)) continue;
    LineItem item;
    item.bounds = clamped;
    item.sourceText = block.sourceText;
    item.translatedText = block.translatedText;
    item.bg = source.empty() ? Bgr{255, 255, 255}
                             : SampleBorderRing(source, clamped, allRects, rectIdx);
    items.push_back(std::move(item));
    ++rectIdx;
  }

  std::stable_sort(items.begin(), items.end(), [](const LineItem& a, const LineItem& b) {
    if (a.bounds.top != b.bounds.top) return a.bounds.top < b.bounds.top;
    return a.bounds.left < b.bounds.left;
  });

  struct ParagraphBuilder {
    RECT bounds{};
    RECT lastBounds{};
    std::wstring sourceText;
    std::wstring translatedText;
    Bgr bg{};
    int lineCount{1};
    float heightSum{0.0f};
  };

  std::vector<ParagraphBuilder> groups;
  groups.reserve(items.size());

  for (const auto& item : items) {
    const float hB = static_cast<float>(RectHeight(item.bounds));
    const float wB = static_cast<float>(RectWidth(item.bounds));
    const float centerB = 0.5f * static_cast<float>(item.bounds.left + item.bounds.right);

    int bestGroup = -1;
    float bestGap = 1e9f;

    for (size_t gi = 0; gi < groups.size(); ++gi) {
      const auto& g = groups[gi];
      const float hLast = static_cast<float>(RectHeight(g.lastBounds));
      const float hAvg = g.heightSum / static_cast<float>(g.lineCount);
      const float hMin = std::min(hLast, hB);
      const float hMax = std::max(hLast, hB);

      // 1. Similar font size / line height.
      if (hMax > hMin * 1.45f) continue;
      if (std::max(hAvg, hB) > std::min(hAvg, hB) * 1.50f) continue;

      // 2. Vertically adjacent (not same row, not separated by large paragraph gap).
      const float gap = static_cast<float>(item.bounds.top - g.lastBounds.bottom);
      if (gap < -hMin * 0.30f || gap > hMax * 0.90f) continue;

      // 3. Horizontally coherent column & alignment.
      const int overlapX = std::min(g.bounds.right, item.bounds.right) -
                           std::max(g.bounds.left, item.bounds.left);
      const float wGroup = static_cast<float>(RectWidth(g.bounds));
      const float wLast = static_cast<float>(RectWidth(g.lastBounds));
      const float minW = std::min(wGroup, wB);
      if (overlapX <= 0 || static_cast<float>(overlapX) < minW * 0.35f) continue;

      const float leftDelta = std::fabs(static_cast<float>(item.bounds.left - g.bounds.left));
      const float centerG = 0.5f * static_cast<float>(g.bounds.left + g.bounds.right);
      const float centerDelta = std::fabs(centerB - centerG);
      const bool leftAligned = leftDelta <= std::max(18.0f, hMax * 2.0f);
      const bool centerAligned = centerDelta <= std::max(16.0f, hMax * 1.2f);
      if (!leftAligned && !centerAligned) continue;

      // Keep short headings above wide body paragraphs separate.
      if (g.lineCount == 1 && wLast < wB * 0.45f) continue;
      // Keep new paragraph below a clearly short final line of a previous multi-line paragraph.
      if (g.lineCount >= 2 && wLast < wGroup * 0.60f) continue;
      // Keep stacked narrow standalone UI buttons/labels separate when spaced apart.
      if (wLast < hMax * 4.2f && wB < hMax * 4.2f && gap > hMax * 0.35f) continue;

      // 4. Matching background color (keep badges, cards, dark buttons separate).
      if (ColorManhattan(g.bg, item.bg) > 60) continue;

      // 5. No horizontal divider/border separating the two lines.
      if (!source.empty() && HasHorizontalDividerBetween(source, g.lastBounds, item.bounds, g.bg)) {
        continue;
      }

      if (gap < bestGap) {
        bestGap = gap;
        bestGroup = static_cast<int>(gi);
      }
    }

    if (bestGroup >= 0) {
      auto& g = groups[static_cast<size_t>(bestGroup)];
      g.bounds.left = std::min(g.bounds.left, item.bounds.left);
      g.bounds.top = std::min(g.bounds.top, item.bounds.top);
      g.bounds.right = std::max(g.bounds.right, item.bounds.right);
      g.bounds.bottom = std::max(g.bounds.bottom, item.bounds.bottom);
      g.lastBounds = item.bounds;
      g.sourceText = JoinParagraphText(g.sourceText, item.sourceText);
      g.translatedText = JoinParagraphText(g.translatedText, item.translatedText);
      g.heightSum += hB;
      ++g.lineCount;
    } else {
      ParagraphBuilder builder;
      builder.bounds = item.bounds;
      builder.lastBounds = item.bounds;
      builder.sourceText = item.sourceText;
      builder.translatedText = item.translatedText;
      builder.bg = item.bg;
      builder.lineCount = 1;
      builder.heightSum = hB;
      groups.push_back(std::move(builder));
    }
  }

  std::vector<GroupedTranslationBlock> result;
  result.reserve(groups.size());
  for (auto& g : groups) {
    GroupedTranslationBlock out;
    out.bounds = g.bounds;
    out.sourceText = std::move(g.sourceText);
    out.translatedText = std::move(g.translatedText);
    out.lineCount = g.lineCount;
    out.averageLineHeight = g.heightSum / static_cast<float>(std::max(1, g.lineCount));
    result.push_back(std::move(out));
  }
  return result;
}

Image RenderTranslationOverlay(const Image& source,
                               const std::vector<TranslationBlock>& blocks) {
  if (source.empty() || blocks.empty()) return source;
  const auto grouped = GroupTranslationBlocks(source, blocks);
  if (grouped.empty()) return source;

  Image result = source;
  std::vector<RECT> allRects;
  allRects.reserve(grouped.size());
  for (const auto& g : grouped) allRects.push_back(g.bounds);

  std::vector<RenderBlockStyle> styles;
  styles.reserve(grouped.size());

  for (size_t i = 0; i < grouped.size(); ++i) {
    const auto& block = grouped[i];
    const RECT bounds = ClampToImage(block.bounds, source);
    if (!IsUsefulRect(bounds) || block.translatedText.empty()) continue;

    const Bgr baseBg = SampleBorderRing(source, bounds, allRects, i);
    Bgr centerBg = baseBg;
    Bgr contrastBg = baseBg;
    InpaintBlockFeathered(result, source, bounds, baseBg, allRects, i, centerBg, contrastBg);

    RenderBlockStyle style;
    style.bounds = bounds;
    style.background = centerBg;
    style.foreground = SelectHighContrastForegroundBgr(source, bounds, contrastBg);
    // Double-check against centerBg as well in case of strong gradient.
    if (WcagContrast(style.foreground, centerBg) < 4.5) {
      const Bgr dark{20, 16, 14};
      const Bgr light{252, 248, 246};
      const double minDark = std::min(WcagContrast(dark, centerBg), WcagContrast(dark, contrastBg));
      const double minLight = std::min(WcagContrast(light, centerBg), WcagContrast(light, contrastBg));
      style.foreground = minDark >= minLight ? dark : light;
      if (std::min(WcagContrast(style.foreground, centerBg),
                   WcagContrast(style.foreground, contrastBg)) < 4.5) {
        style.foreground = minDark >= minLight ? Bgr{0, 0, 0} : Bgr{255, 255, 255};
      }
    }
    style.text = block.translatedText;
    style.lineCount = block.lineCount;
    style.averageLineHeight = block.averageLineHeight;
    styles.push_back(std::move(style));
  }

  Gdiplus::Bitmap bitmap(result.width, result.height, result.stride(),
                         PixelFormat32bppARGB, result.pixels.data());
  Gdiplus::Graphics graphics(&bitmap);
  graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
  graphics.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
  for (const auto& style : styles) DrawBlock(graphics, style);
  graphics.Flush(Gdiplus::FlushIntentionSync);
  return result;
}

Image RenderVisionTranslationOverlay(const Image& source,
                                     std::wstring_view translatedText) {
  if (source.empty() || translatedText.empty()) return source;
  Image result = source;
  Gdiplus::Bitmap bitmap(result.width, result.height, result.stride(),
                         PixelFormat32bppARGB, result.pixels.data());
  Gdiplus::Graphics graphics(&bitmap);
  graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
  graphics.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);

  // Subtle dark frosted scrim for crisp legibility over arbitrary imagery.
  Gdiplus::SolidBrush scrim(Gdiplus::Color(224, 15, 19, 29));
  graphics.FillRectangle(&scrim, 0, 0, result.width, result.height);

  const float margin = std::clamp(std::min(result.width, result.height) * 0.05f, 6.0f, 18.0f);
  const Gdiplus::RectF card(margin, margin,
                            std::max(24.0f, static_cast<float>(result.width) - margin * 2.0f),
                            std::max(24.0f, static_cast<float>(result.height) - margin * 2.0f));
  if (card.Width > 60.0f && card.Height > 40.0f) {
    auto cardPath = CreateThemePath(card, 10.0f, false);
    if (cardPath) {
      Gdiplus::SolidBrush cardFill(Gdiplus::Color(210, 22, 27, 42));
      Gdiplus::Pen cardRim(Gdiplus::Color(70, 255, 255, 255), 1.0f);
      graphics.FillPath(&cardFill, cardPath.get());
      graphics.DrawPath(&cardRim, cardPath.get());
    }
  }

  const float innerPad = std::clamp(std::min(card.Width, card.Height) * 0.06f, 8.0f, 20.0f);
  const float availW = std::max(20.0f, card.Width - innerPad * 2.0f);
  const float availH = std::max(20.0f, card.Height - innerPad * 2.0f);
  const Gdiplus::RectF layout(card.X + innerPad, card.Y + innerPad, availW, availH);

  Gdiplus::StringFormat format;
  format.SetAlignment(Gdiplus::StringAlignmentNear);
  format.SetLineAlignment(Gdiplus::StringAlignmentNear);
  format.SetTrimming(Gdiplus::StringTrimmingEllipsisWord);

  const std::wstring text(translatedText);
  const wchar_t* fontFamily = ContainsCjk(text) ? L"Microsoft YaHei UI" : UiFontFamily();
  float fontSize = std::clamp(availH * 0.14f, 11.0f, 22.0f);
  std::unique_ptr<Gdiplus::Font> font;
  for (; fontSize >= 9.5f; fontSize -= 0.5f) {
    auto candidate = MakeBestFont(fontFamily, fontSize, Gdiplus::FontStyleRegular);
    Gdiplus::RectF measured;
    graphics.MeasureString(text.c_str(), static_cast<INT>(text.size()),
                           candidate.get(), Gdiplus::RectF(0.0f, 0.0f, availW, availH * 3.0f),
                           &format, &measured);
    font = std::move(candidate);
    if (measured.Height <= availH + 2.0f) break;
  }

  Gdiplus::SolidBrush brush(Gdiplus::Color(255, 244, 248, 255));
  graphics.DrawString(text.c_str(), static_cast<INT>(text.size()),
                      font.get(), layout, &format, &brush);
  graphics.Flush(Gdiplus::FlushIntentionSync);
  return result;
}

}  // namespace feather
