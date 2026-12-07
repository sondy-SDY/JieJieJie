#include "beautifier_window.h"
#include "glass_ui.h"
#include "i18n.h"
#include "theme.h"

#include <array>
#include <cmath>

namespace feather {
namespace {

constexpr wchar_t kStudioClassName[] = L"JJJ.BeautifierStudio";
constexpr int kDefaultLogicalW = 960;
constexpr int kDefaultLogicalH = 640;
constexpr int kMinLogicalW = 780;
constexpr int kMinLogicalH = 520;
constexpr int kInspectorLogicalW = 304;
constexpr int kBottomBarLogicalH = 58;

constexpr UINT_PTR kDebounceTimerId = 101;
constexpr UINT_PTR kToastTimerId = 102;
constexpr int kEditTitleId = 201;
constexpr int kEditWatermarkId = 202;

enum class ControlKind : uint8_t {
  None,
  ZoomFit,
  Zoom100,
  PresetTile,
  AspectPill,
  ChromePill,
  SliderPadding,
  SliderRadius,
  SliderInset,
  SliderShadow,
  WatermarkToggle,
  WatermarkCornerPill,
  SliderWatermarkOpacity,
  BtnReset,
  BtnSaveDefault,
  BtnPin,
  BtnSaveAs,
  BtnCopy,
  ScrollbarThumb
};

struct HitTarget {
  ControlKind kind{ControlKind::None};
  int index{0};
  Gdiplus::RectF rect{};
};

struct StudioState {
  HINSTANCE instance{};
  HWND owner{};
  HWND window{};
  HWND editTitle{};
  HWND editWatermark{};
  HFONT editFont{};
  HBRUSH editBgBrush{};
  HICON bigIcon{};
  HICON smallIcon{};

  Image source;
  Image rendered;
  BeautifySettings settings;
  BeautifySettings initialSettings;
  BeautifierCallbacks callbacks;

  float scale{1.0f};
  int logicalW{kDefaultLogicalW};
  int logicalH{kDefaultLogicalH};

  // Preview stage zoom & pan
  bool zoom100{false};
  float panX{0.0f};
  float panY{0.0f};
  bool panning{false};
  POINT panAnchor{};
  float panStartX{0.0f};
  float panStartY{0.0f};

  // Inspector scrolling
  float scrollY{0.0f};
  float contentHeight{720.0f};
  bool draggingScroll{false};
  float scrollDragAnchorY{0.0f};
  float scrollDragStartY{0.0f};

  // Hit targets & active interaction
  std::vector<HitTarget> hits;
  ControlKind hoverKind{ControlKind::None};
  int hoverIndex{-1};
  ControlKind activeSlider{ControlKind::None};
  Gdiplus::RectF activeSliderTrack{};

  // Status feedback
  bool previewDirty{false};
  bool updatingControls{false};
  std::wstring inlineToast;
  COLORREF customColors[16]{};

  // Cached logical edit rects (inside inspector viewport)
  Gdiplus::RectF titleEditLogical{};
  Gdiplus::RectF watermarkEditLogical{};
  bool titleEditVisible{false};
  bool watermarkEditVisible{false};
};

HWND g_studioHwnd = nullptr;

int Scaled(float logical, float scale) {
  return static_cast<int>(std::lround(logical * scale));
}

bool PointInRectF(float x, float y, const Gdiplus::RectF& r) {
  return x >= r.X && x <= r.GetRight() && y >= r.Y && y <= r.GetBottom();
}

std::unique_ptr<Gdiplus::GraphicsPath> MakeRoundRect(const Gdiplus::RectF& r, float radius) {
  auto p = std::make_unique<Gdiplus::GraphicsPath>();
  const float rr = std::clamp(radius, 0.0f, std::min(r.Width, r.Height) * 0.5f);
  if (rr < 0.5f) {
    p->AddRectangle(r);
    return p;
  }
  const float d = rr * 2.0f;
  p->AddArc(r.X, r.Y, d, d, 180.0f, 90.0f);
  p->AddArc(r.GetRight() - d, r.Y, d, d, 270.0f, 90.0f);
  p->AddArc(r.GetRight() - d, r.GetBottom() - d, d, d, 0.0f, 90.0f);
  p->AddArc(r.X, r.GetBottom() - d, d, d, 90.0f, 90.0f);
  p->CloseFigure();
  return p;
}

void DrawTextLabel(Gdiplus::Graphics& g, std::wstring_view text, const Gdiplus::RectF& rect,
                   float pxSize, Gdiplus::Color color,
                   Gdiplus::FontStyle style = Gdiplus::FontStyleRegular,
                   Gdiplus::StringAlignment align = Gdiplus::StringAlignmentNear,
                   const wchar_t* fontFamily = nullptr) {
  Gdiplus::Font font(fontFamily ? fontFamily : UiFontFamily(), pxSize, style, Gdiplus::UnitPixel);
  Gdiplus::StringFormat fmt;
  fmt.SetAlignment(align);
  fmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);
  fmt.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
  fmt.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
  std::wstring copy(text);
  Gdiplus::SolidBrush brush(color);
  g.DrawString(copy.c_str(), static_cast<INT>(copy.size()), &font, rect, &fmt, &brush);
}

void DrawCheckerboard(Gdiplus::Graphics& g, const Gdiplus::RectF& rect, float cellSize, bool light) {
  const Gdiplus::Color c1 = light ? Gdiplus::Color(255, 226, 232, 240)
                                  : Gdiplus::Color(255, 36, 42, 56);
  const Gdiplus::Color c2 = light ? Gdiplus::Color(255, 248, 250, 252)
                                  : Gdiplus::Color(255, 50, 58, 76);
  Gdiplus::SolidBrush b1(c1);
  Gdiplus::SolidBrush b2(c2);
  const Gdiplus::GraphicsState saved = g.Save();
  g.SetClip(rect, Gdiplus::CombineModeIntersect);
  g.FillRectangle(&b1, rect);
  const int cols = static_cast<int>(std::ceil(rect.Width / cellSize));
  const int rows = static_cast<int>(std::ceil(rect.Height / cellSize));
  for (int r = 0; r < rows; ++r) {
    for (int c = (r & 1); c < cols; c += 2) {
      g.FillRectangle(&b2, rect.X + static_cast<float>(c) * cellSize,
                      rect.Y + static_cast<float>(r) * cellSize, cellSize, cellSize);
    }
  }
  g.Restore(saved);
}

void DrawPresetTile(Gdiplus::Graphics& g, const Gdiplus::RectF& rect, const BeautifyPreset& preset,
                    const BeautifySettings& settings, bool selected, bool hovered,
                    const Theme& theme) {
  auto clipPath = MakeRoundRect(rect, 8.0f);
  const Gdiplus::GraphicsState saved = g.Save();
  g.SetClip(clipPath.get(), Gdiplus::CombineModeIntersect);

  if (preset.kind == BeautifyBackdropKind::Transparent) {
    DrawCheckerboard(g, rect, 7.0f, theme.isLight);
  } else if (preset.kind == BeautifyBackdropKind::Solid) {
    const Gdiplus::Color solid =
        (preset.id == L"custom_solid") ? settings.customSolidColor : preset.colorA;
    Gdiplus::SolidBrush b(Gdiplus::Color(255, solid.GetR(), solid.GetG(), solid.GetB()));
    g.FillRectangle(&b, rect);
    if (preset.id == L"custom_solid") {
      const Gdiplus::Color iconInk =
          RelativeLuminance(solid) > 0.45 ? Gdiplus::Color(220, 20, 26, 38)
                                          : Gdiplus::Color(235, 248, 251, 255);
      DrawUiIcon(g, UiIcon::Palette,
                 Gdiplus::RectF(rect.X + rect.Width * 0.5f - 8.0f,
                                rect.Y + rect.Height * 0.5f - 8.0f, 16.0f, 16.0f),
                 iconInk, 1.4f);
    }
  } else {
    Gdiplus::LinearGradientBrush grad(
        Gdiplus::PointF(rect.X, rect.Y), Gdiplus::PointF(rect.GetRight(), rect.GetBottom()),
        preset.colorA, preset.colorC);
    Gdiplus::Color cols[3] = {preset.colorA, preset.colorB, preset.colorC};
    Gdiplus::REAL pos[3] = {0.0f, 0.5f, 1.0f};
    grad.SetInterpolationColors(cols, pos, 3);
    g.FillRectangle(&grad, rect);
    if (preset.kind == BeautifyBackdropKind::Mesh) {
      Gdiplus::GraphicsPath orb;
      orb.AddEllipse(rect.X - rect.Width * 0.1f, rect.Y - rect.Height * 0.1f,
                     rect.Width * 0.7f, rect.Height * 0.8f);
      Gdiplus::PathGradientBrush pgb(&orb);
      pgb.SetCenterColor(Gdiplus::Color(150, preset.colorA.GetR(), preset.colorA.GetG(), preset.colorA.GetB()));
      Gdiplus::Color surr(0, preset.colorA.GetR(), preset.colorA.GetG(), preset.colorA.GetB());
      INT cnt = 1;
      pgb.SetSurroundColors(&surr, &cnt);
      g.FillPath(&pgb, &orb);
    }
  }
  g.Restore(saved);

  const Gdiplus::Color borderCol =
      selected ? theme.accentPrimary : (hovered ? theme.borderStrong : theme.borderSubtle);
  Gdiplus::Pen border(borderCol, selected ? 2.0f : 1.0f);
  g.DrawPath(&border, clipPath.get());

  if (selected) {
    const Gdiplus::RectF badge(rect.GetRight() - 16.0f, rect.Y + 4.0f, 12.0f, 12.0f);
    Gdiplus::SolidBrush bb(theme.accentPrimary);
    g.FillEllipse(&bb, badge);
    DrawUiIcon(g, UiIcon::Check,
               Gdiplus::RectF(badge.X + 2.0f, badge.Y + 2.0f, 8.0f, 8.0f),
               theme.textOnAccent, 1.6f);
  }
}

void DrawPillButton(Gdiplus::Graphics& g, const Gdiplus::RectF& rect, std::wstring_view label,
                    bool active, bool hovered, const Theme& theme,
                    std::optional<UiIcon> icon = std::nullopt, bool primaryCta = false) {
  auto path = MakeRoundRect(rect, std::min(8.0f, rect.Height * 0.35f));
  if (primaryCta) {
    Gdiplus::LinearGradientBrush bg(
        Gdiplus::PointF(rect.X, rect.Y), Gdiplus::PointF(rect.GetRight(), rect.GetBottom()),
        hovered ? theme.accentPrimary : theme.accentGradStart,
        hovered ? theme.accentSecondary : theme.accentGradEnd);
    g.FillPath(&bg, path.get());
    Gdiplus::Pen border(theme.accentBorder, 1.0f);
    g.DrawPath(&border, path.get());
  } else if (active) {
    Gdiplus::SolidBrush bg(theme.surfaceActive);
    g.FillPath(&bg, path.get());
    Gdiplus::Pen border(theme.accentPrimary, 1.25f);
    g.DrawPath(&border, path.get());
  } else {
    Gdiplus::SolidBrush bg(hovered ? theme.surfaceHover : theme.surfaceCard);
    g.FillPath(&bg, path.get());
    Gdiplus::Pen border(hovered ? theme.borderStrong : theme.borderSubtle, 1.0f);
    g.DrawPath(&border, path.get());
  }

  const Gdiplus::Color ink =
      primaryCta ? theme.textOnAccent : (active ? theme.textPrimary : theme.textSecondary);
  if (icon.has_value()) {
    const float iconSize = 14.0f;
    const float iconX = rect.X + 12.0f;
    const float iconY = rect.Y + (rect.Height - iconSize) * 0.5f;
    DrawUiIcon(g, *icon, Gdiplus::RectF(iconX, iconY, iconSize, iconSize), ink, 1.5f);
    DrawTextLabel(g, label,
                  Gdiplus::RectF(iconX + iconSize + 6.0f, rect.Y,
                                 std::max(10.0f, rect.Width - (iconSize + 24.0f)), rect.Height),
                  12.0f, ink, primaryCta ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular,
                  Gdiplus::StringAlignmentCenter);
  } else {
    DrawTextLabel(g, label, rect, 11.5f, ink,
                  (active || primaryCta) ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular,
                  Gdiplus::StringAlignmentCenter);
  }
}

void DrawFluentSlider(Gdiplus::Graphics& g, const Gdiplus::RectF& rowRect, std::wstring_view label,
                      const std::wstring& valueText, int value, int minVal, int maxVal,
                      bool hovered, bool dragging, const Theme& theme,
                      Gdiplus::RectF& outTrackRect) {
  DrawTextLabel(g, label, Gdiplus::RectF(rowRect.X, rowRect.Y, rowRect.Width - 62.0f, 18.0f),
                11.5f, theme.textSecondary);
  DrawTextLabel(g, valueText,
                Gdiplus::RectF(rowRect.GetRight() - 60.0f, rowRect.Y, 60.0f, 18.0f),
                11.0f, theme.textAccent, Gdiplus::FontStyleBold, Gdiplus::StringAlignmentFar,
                MonoFontFamily());

  const float trackY = rowRect.Y + 29.0f;
  const float trackH = 4.0f;
  const Gdiplus::RectF track(rowRect.X + 6.0f, trackY - trackH * 0.5f, rowRect.Width - 12.0f, trackH);
  outTrackRect = Gdiplus::RectF(rowRect.X, rowRect.Y + 18.0f, rowRect.Width, 24.0f);

  const float t = (maxVal > minVal)
                      ? std::clamp(static_cast<float>(value - minVal) / static_cast<float>(maxVal - minVal),
                                   0.0f, 1.0f)
                      : 0.0f;

  auto bgTrack = MakeRoundRect(track, 2.0f);
  Gdiplus::SolidBrush trackBg(theme.borderSubtle);
  g.FillPath(&trackBg, bgTrack.get());

  if (t > 0.005f) {
    Gdiplus::RectF fillRect(track.X, track.Y, std::max(4.0f, track.Width * t), track.Height);
    auto fillPath = MakeRoundRect(fillRect, 2.0f);
    Gdiplus::LinearGradientBrush fillBrush(
        Gdiplus::PointF(track.X, track.Y), Gdiplus::PointF(track.GetRight(), track.Y),
        theme.accentPrimary, theme.accentSecondary);
    g.FillPath(&fillBrush, fillPath.get());
  }

  const float thumbX = track.X + track.Width * t;
  const float thumbR = (dragging || hovered) ? 7.0f : 6.0f;
  Gdiplus::SolidBrush thumbOuter(theme.accentPrimary);
  Gdiplus::SolidBrush thumbInner(theme.isLight ? Gdiplus::Color(255, 255, 255, 255)
                                               : Gdiplus::Color(255, 244, 248, 255));
  g.FillEllipse(&thumbOuter, thumbX - thumbR, trackY - thumbR, thumbR * 2.0f, thumbR * 2.0f);
  const float innerR = thumbR - 2.2f;
  g.FillEllipse(&thumbInner, thumbX - innerR, trackY - innerR, innerR * 2.0f, innerR * 2.0f);
}

void DrawFluentToggle(Gdiplus::Graphics& g, const Gdiplus::RectF& rect, bool checked,
                      bool hovered, const Theme& theme) {
  auto track = MakeRoundRect(rect, rect.Height * 0.5f);
  if (checked) {
    Gdiplus::SolidBrush fill(theme.accentPrimary);
    g.FillPath(&fill, track.get());
  } else {
    Gdiplus::SolidBrush fill(hovered ? theme.surfaceHover : theme.surfaceCard);
    g.FillPath(&fill, track.get());
    Gdiplus::Pen border(hovered ? theme.borderStrong : theme.borderSubtle, 1.0f);
    g.DrawPath(&border, track.get());
  }
  const float pad = 3.0f;
  const float knobD = rect.Height - pad * 2.0f;
  const float knobX = checked ? (rect.GetRight() - pad - knobD) : (rect.X + pad);
  Gdiplus::SolidBrush knob(checked ? theme.textOnAccent : theme.textSecondary);
  g.FillEllipse(&knob, knobX, rect.Y + pad, knobD, knobD);
}

void RebuildPreviewNow(StudioState& state) {
  state.previewDirty = false;
  if (state.window) KillTimer(state.window, kDebounceTimerId);
  if (!state.source.empty()) {
    state.rendered = RenderBeautified(state.source, state.settings);
  }
  if (state.window) InvalidateRect(state.window, nullptr, FALSE);
}

void SchedulePreviewRebuild(StudioState& state) {
  state.previewDirty = true;
  if (state.window) {
    SetTimer(state.window, kDebounceTimerId, 32, nullptr);
  }
}

void EnsureRenderedUpToDate(StudioState& state) {
  if (state.previewDirty || state.rendered.empty()) {
    RebuildPreviewNow(state);
  }
}

void ShowInlineToast(StudioState& state, std::wstring text) {
  state.inlineToast = std::move(text);
  if (state.window) {
    SetTimer(state.window, kToastTimerId, 2200, nullptr);
    InvalidateRect(state.window, nullptr, FALSE);
  }
}

void RecreateThemeResources(StudioState& state) {
  const auto& theme = CurrentTheme();
  if (state.editBgBrush) {
    DeleteObject(state.editBgBrush);
    state.editBgBrush = nullptr;
  }
  state.editBgBrush = CreateSolidBrush(theme.win32EditBg);

  if (state.editFont) {
    DeleteObject(state.editFont);
    state.editFont = nullptr;
  }
  state.editFont = CreateFontW(-Scaled(12.5f, state.scale), 0, 0, 0, FW_NORMAL, FALSE, FALSE,
                               FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                               CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, UiFontFamily());
  if (state.editTitle) SendMessageW(state.editTitle, WM_SETFONT, reinterpret_cast<WPARAM>(state.editFont), TRUE);
  if (state.editWatermark) SendMessageW(state.editWatermark, WM_SETFONT, reinterpret_cast<WPARAM>(state.editFont), TRUE);

  if (state.window) {
    if (state.bigIcon) DestroyIcon(state.bigIcon);
    if (state.smallIcon) DestroyIcon(state.smallIcon);
    state.bigIcon = CreateBrandIcon(32, theme);
    state.smallIcon = CreateBrandIcon(16, theme);
    SendMessageW(state.window, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(state.bigIcon));
    SendMessageW(state.window, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(state.smallIcon));
    ApplyWindowCornerPreference(state.window, WindowCornerStyle::Round);
    ApplyWindowBackdrop(state.window, WindowBackdrop::Mica, !theme.isLight);
    SetWindowTextW(state.window,
                   FormatWindowTitle(TrDual(L"Beautifier Studio", L"美化工作室")).c_str());
  }
}

void SyncEditControlValues(StudioState& state) {
  state.updatingControls = true;
  if (state.editTitle) SetWindowTextW(state.editTitle, state.settings.windowTitle.c_str());
  if (state.editWatermark) SetWindowTextW(state.editWatermark, state.settings.watermarkText.c_str());
  state.updatingControls = false;
}

void PositionChildEdits(StudioState& state) {
  const float viewTop = 4.0f;
  const float viewBottom = static_cast<float>(state.logicalH - kBottomBarLogicalH) - 4.0f;

  auto place = [&](HWND edit, const Gdiplus::RectF& r, bool logicalVisible) {
    if (!edit) return;
    const bool inView = logicalVisible && r.Y >= viewTop && r.GetBottom() <= viewBottom;
    if (!inView) {
      if (IsWindowVisible(edit)) ShowWindow(edit, SW_HIDE);
      return;
    }
    const int x = Scaled(r.X + 8.0f, state.scale);
    const int y = Scaled(r.Y + 4.0f, state.scale);
    const int w = std::max(20, Scaled(r.Width - 16.0f, state.scale));
    const int h = std::max(14, Scaled(r.Height - 8.0f, state.scale));
    SetWindowPos(edit, nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
    if (!IsWindowVisible(edit)) ShowWindow(edit, SW_SHOW);
  };

  place(state.editTitle, state.titleEditLogical, state.titleEditVisible);
  place(state.editWatermark, state.watermarkEditLogical, state.watermarkEditVisible);
}

void PaintStudio(StudioState& state, Gdiplus::Graphics& g) {
  const auto& theme = CurrentTheme();
  const float w = static_cast<float>(state.logicalW);
  const float h = static_cast<float>(state.logicalH);
  const float bodyH = std::max(120.0f, h - static_cast<float>(kBottomBarLogicalH));
  const float inspW = static_cast<float>(kInspectorLogicalW);
  const float stageW = std::max(240.0f, w - inspW);

  state.hits.clear();
  g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
  g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
  g.ScaleTransform(state.scale, state.scale);

  // Full window base backdrop
  Gdiplus::LinearGradientBrush rootBg(
      Gdiplus::PointF(0.0f, 0.0f), Gdiplus::PointF(w, h),
      Gdiplus::Color(255, theme.bgGradientStart.GetR(), theme.bgGradientStart.GetG(), theme.bgGradientStart.GetB()),
      Gdiplus::Color(255, theme.bgGradientEnd.GetR(), theme.bgGradientEnd.GetG(), theme.bgGradientEnd.GetB()));
  g.FillRectangle(&rootBg, 0.0f, 0.0f, w, h);

  // -------------------------------------------------------------------------
  // Left 68%: Live Preview Stage
  // -------------------------------------------------------------------------
  const Gdiplus::RectF stageRect(0.0f, 0.0f, stageW, bodyH);
  Gdiplus::SolidBrush stageMatte(
      theme.isLight ? Gdiplus::Color(255, 229, 234, 243) : Gdiplus::Color(255, 13, 16, 26));
  g.FillRectangle(&stageMatte, stageRect);

  const Gdiplus::RectF previewViewport(20.0f, 54.0f, std::max(60.0f, stageW - 40.0f),
                                       std::max(60.0f, bodyH - 74.0f));
  const Image& img = state.rendered.empty() ? state.source : state.rendered;
  const SIZE outSz = ComputeBeautifiedSize(state.source.width, state.source.height, state.settings);
  const BeautifyPreset* activePreset = FindBeautifyBackground(state.settings.backgroundId);
  const bool isTransparent =
      activePreset && activePreset->kind == BeautifyBackdropKind::Transparent;

  float displayScale = 1.0f;
  if (!img.empty()) {
    const float imgW = static_cast<float>(img.width);
    const float imgH = static_cast<float>(img.height);
    if (state.zoom100) {
      displayScale = 1.0f;
    } else {
      displayScale = std::min(1.0f, std::min(previewViewport.Width / imgW, previewViewport.Height / imgH));
    }
    const float drawW = imgW * displayScale;
    const float drawH = imgH * displayScale;
    float drawX = previewViewport.X + (previewViewport.Width - drawW) * 0.5f;
    float drawY = previewViewport.Y + (previewViewport.Height - drawH) * 0.5f;
    if (state.zoom100) {
      const float maxPanX = std::max(0.0f, (drawW - previewViewport.Width) * 0.5f + 24.0f);
      const float maxPanY = std::max(0.0f, (drawH - previewViewport.Height) * 0.5f + 24.0f);
      state.panX = std::clamp(state.panX, -maxPanX, maxPanX);
      state.panY = std::clamp(state.panY, -maxPanY, maxPanY);
      drawX += state.panX;
      drawY += state.panY;
    } else {
      state.panX = 0.0f;
      state.panY = 0.0f;
    }

    const Gdiplus::RectF drawRect(drawX, drawY, drawW, drawH);
    const Gdiplus::GraphicsState savedStage = g.Save();
    g.SetClip(previewViewport, Gdiplus::CombineModeIntersect);

    if (isTransparent) {
      DrawCheckerboard(g, drawRect, 10.0f, theme.isLight);
    }

    Gdiplus::Bitmap bmp(img.width, img.height, img.stride(), PixelFormat32bppARGB,
                        const_cast<uint8_t*>(img.pixels.data()));
    g.SetInterpolationMode(state.zoom100 ? Gdiplus::InterpolationModeNearestNeighbor
                                         : Gdiplus::InterpolationModeHighQualityBicubic);
    g.DrawImage(&bmp, drawRect);

    Gdiplus::Pen framePen(theme.borderSubtle, 1.0f);
    g.DrawRectangle(&framePen, drawRect);
    g.Restore(savedStage);
  }

  // Stage top HUD: Dimension pill (left) + Fit / 100% segmented toggle (right)
  {
    const std::wstring dimText =
        std::to_wstring(outSz.cx) + L" \u00D7 " + std::to_wstring(outSz.cy) + L" px  \u00B7  " +
        std::to_wstring(static_cast<int>(std::lround(displayScale * 100.0f))) + L"%";
    const Gdiplus::RectF dimPill(18.0f, 14.0f, 196.0f, 28.0f);
    auto dp = MakeRoundRect(dimPill, 14.0f);
    Gdiplus::SolidBrush dpBg(theme.surfaceElevated);
    Gdiplus::Pen dpBorder(theme.borderSubtle, 1.0f);
    g.FillPath(&dpBg, dp.get());
    g.DrawPath(&dpBorder, dp.get());
    DrawTextLabel(g, dimText, dimPill, 11.0f, theme.textSecondary, Gdiplus::FontStyleRegular,
                  Gdiplus::StringAlignmentCenter, MonoFontFamily());

    const Gdiplus::RectF zoomGroup(stageW - 134.0f, 14.0f, 116.0f, 28.0f);
    auto zg = MakeRoundRect(zoomGroup, 14.0f);
    g.FillPath(&dpBg, zg.get());
    g.DrawPath(&dpBorder, zg.get());

    const Gdiplus::RectF fitRect(zoomGroup.X + 3.0f, zoomGroup.Y + 3.0f, 54.0f, 22.0f);
    const Gdiplus::RectF fullRect(zoomGroup.X + 59.0f, zoomGroup.Y + 3.0f, 54.0f, 22.0f);
    DrawPillButton(g, fitRect, TrDual(L"Fit", L"适应"), !state.zoom100,
                   state.hoverKind == ControlKind::ZoomFit, theme);
    DrawPillButton(g, fullRect, L"100%", state.zoom100,
                   state.hoverKind == ControlKind::Zoom100, theme);
    state.hits.push_back({ControlKind::ZoomFit, 0, fitRect});
    state.hits.push_back({ControlKind::Zoom100, 0, fullRect});
  }

  // -------------------------------------------------------------------------
  // Right 304px: Scrollable Glass Inspector
  // -------------------------------------------------------------------------
  const Gdiplus::RectF inspRect(stageW, 0.0f, inspW, bodyH);
  Gdiplus::SolidBrush inspBg(theme.surfaceElevated);
  g.FillRectangle(&inspBg, inspRect);
  Gdiplus::Pen sepPen(theme.borderSubtle, 1.0f);
  g.DrawLine(&sepPen, stageW + 0.5f, 0.0f, stageW + 0.5f, bodyH);

  const float maxScroll = std::max(0.0f, state.contentHeight - bodyH);
  state.scrollY = std::clamp(state.scrollY, 0.0f, maxScroll);

  {
    const Gdiplus::GraphicsState savedInsp = g.Save();
    g.SetClip(inspRect, Gdiplus::CombineModeIntersect);

    const float x0 = stageW + 16.0f;
    const float innerW = inspW - 36.0f;  // 268px (leaves room for scrollbar)
    float y = 14.0f - state.scrollY;

    // Section 1: 12-Tile Background Grid
    const auto& presets = GetBeautifyBackgrounds();
    std::wstring_view activePresetName = L"";
    if (activePreset) {
      activePresetName = IsChinese() ? activePreset->nameZh : activePreset->nameEn;
    }
    DrawTextLabel(g, TrDual(L"Background", L"背景预设"),
                  Gdiplus::RectF(x0, y, 130.0f, 18.0f), 12.0f, theme.textPrimary, Gdiplus::FontStyleBold);
    DrawTextLabel(g, activePresetName,
                  Gdiplus::RectF(x0 + 130.0f, y, innerW - 130.0f, 18.0f), 11.0f, theme.textMuted,
                  Gdiplus::FontStyleRegular, Gdiplus::StringAlignmentFar);
    y += 24.0f;

    const float tileGap = 7.0f;
    const float tileW = (innerW - tileGap * 3.0f) / 4.0f;
    const float tileH = 38.0f;
    for (size_t i = 0; i < presets.size(); ++i) {
      const int row = static_cast<int>(i / 4);
      const int col = static_cast<int>(i % 4);
      const Gdiplus::RectF tr(x0 + static_cast<float>(col) * (tileW + tileGap),
                              y + static_cast<float>(row) * (tileH + tileGap), tileW, tileH);
      const bool sel = (activePreset && activePreset->id == presets[i].id);
      const bool hov = (state.hoverKind == ControlKind::PresetTile && state.hoverIndex == static_cast<int>(i));
      DrawPresetTile(g, tr, presets[i], state.settings, sel, hov, theme);
      if (tr.GetBottom() > 0.0f && tr.Y < bodyH) {
        state.hits.push_back({ControlKind::PresetTile, static_cast<int>(i), tr});
      }
    }
    const int gridRows = static_cast<int>((presets.size() + 3) / 4);
    y += static_cast<float>(gridRows) * (tileH + tileGap) + 10.0f;

    // Section 2: Aspect Ratio Pills
    DrawTextLabel(g, TrDual(L"Aspect Ratio", L"画布比例"),
                  Gdiplus::RectF(x0, y, innerW, 18.0f), 12.0f, theme.textPrimary, Gdiplus::FontStyleBold);
    y += 24.0f;

    struct AspectItem {
      BeautifyAspectRatio ratio;
      const wchar_t* labelEn;
      const wchar_t* labelZh;
    };
    const std::array<AspectItem, 6> aspects = {{
        {BeautifyAspectRatio::Auto, L"Auto", L"自适应"},
        {BeautifyAspectRatio::Ratio16x9, L"16:9", L"16:9"},
        {BeautifyAspectRatio::Ratio4x3, L"4:3", L"4:3"},
        {BeautifyAspectRatio::Ratio1x1, L"1:1", L"1:1"},
        {BeautifyAspectRatio::Ratio3x2, L"3:2", L"3:2"},
        {BeautifyAspectRatio::Ratio9x16, L"9:16", L"9:16"},
    }};
    const float aspGap = 6.0f;
    const float aspW = (innerW - aspGap * 2.0f) / 3.0f;
    const float aspH = 26.0f;
    for (size_t i = 0; i < aspects.size(); ++i) {
      const int row = static_cast<int>(i / 3);
      const int col = static_cast<int>(i % 3);
      const Gdiplus::RectF ar(x0 + static_cast<float>(col) * (aspW + aspGap),
                              y + static_cast<float>(row) * (aspH + aspGap), aspW, aspH);
      const bool active = (state.settings.aspectRatio == aspects[i].ratio);
      const bool hov = (state.hoverKind == ControlKind::AspectPill && state.hoverIndex == static_cast<int>(i));
      DrawPillButton(g, ar, TrDual(aspects[i].labelEn, aspects[i].labelZh), active, hov, theme);
      if (ar.GetBottom() > 0.0f && ar.Y < bodyH) {
        state.hits.push_back({ControlKind::AspectPill, static_cast<int>(i), ar});
      }
    }
    y += 2.0f * (aspH + aspGap) + 10.0f;

    // Section 3: Window Frame / Chrome
    DrawTextLabel(g, TrDual(L"Window Frame", L"窗口样式"),
                  Gdiplus::RectF(x0, y, innerW, 18.0f), 12.0f, theme.textPrimary, Gdiplus::FontStyleBold);
    y += 24.0f;

    struct ChromeItem {
      BeautifyChromeStyle style;
      const wchar_t* labelEn;
      const wchar_t* labelZh;
    };
    const std::array<ChromeItem, 4> chromes = {{
        {BeautifyChromeStyle::None, L"None", L"无框"},
        {BeautifyChromeStyle::MacOs, L"macOS", L"macOS"},
        {BeautifyChromeStyle::Win11, L"Win11", L"Win11"},
        {BeautifyChromeStyle::Glass, L"Glass", L"玻璃"},
    }};
    const float chGap = 6.0f;
    const float chW = (innerW - chGap * 3.0f) / 4.0f;
    const float chH = 26.0f;
    for (size_t i = 0; i < chromes.size(); ++i) {
      const Gdiplus::RectF cr(x0 + static_cast<float>(i) * (chW + chGap), y, chW, chH);
      const bool active = (state.settings.chrome == chromes[i].style);
      const bool hov = (state.hoverKind == ControlKind::ChromePill && state.hoverIndex == static_cast<int>(i));
      DrawPillButton(g, cr, TrDual(chromes[i].labelEn, chromes[i].labelZh), active, hov, theme);
      if (cr.GetBottom() > 0.0f && cr.Y < bodyH) {
        state.hits.push_back({ControlKind::ChromePill, static_cast<int>(i), cr});
      }
    }
    y += chH + 8.0f;

    // Optional Window Title input
    state.titleEditVisible = (state.settings.chrome != BeautifyChromeStyle::None);
    if (state.titleEditVisible) {
      DrawTextLabel(g, TrDual(L"Window Title (Optional)", L"窗口标题（可选）"),
                    Gdiplus::RectF(x0, y, innerW, 16.0f), 10.5f, theme.textMuted);
      y += 18.0f;
      const Gdiplus::RectF er(x0, y, innerW, 26.0f);
      state.titleEditLogical = er;
      auto ep = MakeRoundRect(er, 6.0f);
      Gdiplus::SolidBrush eb(theme.surfaceInput);
      Gdiplus::Pen ePen(theme.borderSubtle, 1.0f);
      g.FillPath(&eb, ep.get());
      g.DrawPath(&ePen, ep.get());
      y += 34.0f;
    } else {
      state.titleEditLogical = {};
      y += 4.0f;
    }

    // Section 4: Fluent Sliders (Padding, Corner Radius, Auto-Inset, Shadow)
    DrawTextLabel(g, TrDual(L"Layout & Shadow", L"间距与阴影"),
                  Gdiplus::RectF(x0, y, innerW, 18.0f), 12.0f, theme.textPrimary, Gdiplus::FontStyleBold);
    y += 22.0f;

    auto addSlider = [&](ControlKind kind, std::wstring_view label, int val, int mn, int mx,
                         const wchar_t* unit) {
      const Gdiplus::RectF row(x0, y, innerW, 42.0f);
      Gdiplus::RectF trackHit{};
      DrawFluentSlider(g, row, label, std::to_wstring(val) + unit, val, mn, mx,
                       state.hoverKind == kind, state.activeSlider == kind, theme, trackHit);
      if (row.GetBottom() > 0.0f && row.Y < bodyH) {
        state.hits.push_back({kind, 0, trackHit});
      }
      y += 44.0f;
    };

    addSlider(ControlKind::SliderPadding, TrDual(L"Padding", L"外边距"),
              state.settings.padding, 0, 160, L" px");
    addSlider(ControlKind::SliderRadius, TrDual(L"Corner Radius", L"圆角半径"),
              state.settings.cornerRadius, 0, 32, L" px");
    addSlider(ControlKind::SliderInset, TrDual(L"Auto-Inset", L"自动内衬"),
              state.settings.autoInset, 0, 24, L" px");
    addSlider(ControlKind::SliderShadow, TrDual(L"Shadow", L"柔和阴影"),
              state.settings.shadowIntensity, 0, 100, L"%");
    y += 6.0f;

    // Section 5: Watermark
    DrawTextLabel(g, TrDual(L"Watermark", L"角标水印"),
                  Gdiplus::RectF(x0, y, innerW - 44.0f, 22.0f), 12.0f, theme.textPrimary,
                  Gdiplus::FontStyleBold);
    const Gdiplus::RectF toggleRect(x0 + innerW - 38.0f, y + 1.0f, 38.0f, 20.0f);
    DrawFluentToggle(g, toggleRect, state.settings.watermarkEnabled,
                     state.hoverKind == ControlKind::WatermarkToggle, theme);
    if (toggleRect.GetBottom() > 0.0f && toggleRect.Y < bodyH) {
      state.hits.push_back({ControlKind::WatermarkToggle, 0, toggleRect});
    }
    y += 28.0f;

    state.watermarkEditVisible = state.settings.watermarkEnabled;
    if (state.settings.watermarkEnabled) {
      const Gdiplus::RectF wer(x0, y, innerW, 26.0f);
      state.watermarkEditLogical = wer;
      auto wep = MakeRoundRect(wer, 6.0f);
      Gdiplus::SolidBrush eb(theme.surfaceInput);
      Gdiplus::Pen ePen(theme.borderSubtle, 1.0f);
      g.FillPath(&eb, wep.get());
      g.DrawPath(&ePen, wep.get());
      y += 34.0f;

      const std::array<std::pair<const wchar_t*, const wchar_t*>, 4> corners = {{
          {L"TL", L"左上"},
          {L"TR", L"右上"},
          {L"BL", L"左下"},
          {L"BR", L"右下"},
      }};
      const float cGap = 6.0f;
      const float cW = (innerW - cGap * 3.0f) / 4.0f;
      for (int i = 0; i < 4; ++i) {
        const Gdiplus::RectF cr(x0 + static_cast<float>(i) * (cW + cGap), y, cW, 24.0f);
        const bool active = (static_cast<int>(state.settings.watermarkCorner) == i);
        const bool hov = (state.hoverKind == ControlKind::WatermarkCornerPill && state.hoverIndex == i);
        DrawPillButton(g, cr, TrDual(corners[static_cast<size_t>(i)].first,
                                     corners[static_cast<size_t>(i)].second),
                       active, hov, theme);
        if (cr.GetBottom() > 0.0f && cr.Y < bodyH) {
          state.hits.push_back({ControlKind::WatermarkCornerPill, i, cr});
        }
      }
      y += 32.0f;

      addSlider(ControlKind::SliderWatermarkOpacity, TrDual(L"Opacity", L"水印透明度"),
                state.settings.watermarkOpacity, 5, 100, L"%");
    } else {
      state.watermarkEditLogical = {};
    }

    state.contentHeight = (y + state.scrollY) + 14.0f;

    // Sleek vertical scrollbar thumb when content exceeds inspector height
    const float updatedMaxScroll = std::max(0.0f, state.contentHeight - bodyH);
    if (updatedMaxScroll > 1.0f) {
      const float trackH = bodyH - 16.0f;
      const float thumbH = std::max(32.0f, trackH * (bodyH / state.contentHeight));
      const float thumbY = 8.0f + (trackH - thumbH) * (state.scrollY / updatedMaxScroll);
      const Gdiplus::RectF thumbRect(w - 9.0f, thumbY, 5.0f, thumbH);
      auto tp = MakeRoundRect(thumbRect, 2.5f);
      Gdiplus::SolidBrush tb(
          (state.draggingScroll || state.hoverKind == ControlKind::ScrollbarThumb)
              ? theme.accentPrimary
              : theme.borderStrong);
      g.FillPath(&tb, tp.get());
      state.hits.push_back({ControlKind::ScrollbarThumb, 0,
                            Gdiplus::RectF(w - 14.0f, thumbY, 12.0f, thumbH)});
    }

    g.Restore(savedInsp);
  }

  // -------------------------------------------------------------------------
  // Bottom Action Bar
  // -------------------------------------------------------------------------
  const float barY = bodyH;
  const Gdiplus::RectF barRect(0.0f, barY, w, static_cast<float>(kBottomBarLogicalH));
  Gdiplus::SolidBrush barBg(theme.surfaceCard);
  g.FillRectangle(&barBg, barRect);
  g.DrawLine(&sepPen, 0.0f, barY + 0.5f, w, barY + 0.5f);

  const float btnY = barY + 12.0f;
  const float btnH = 34.0f;

  // Left: Reset + Save as Default + inline toast
  const Gdiplus::RectF resetRect(16.0f, btnY, 88.0f, btnH);
  const Gdiplus::RectF saveDefRect(112.0f, btnY, 134.0f, btnH);
  DrawPillButton(g, resetRect, Tr(StrId::ActionReset), false,
                 state.hoverKind == ControlKind::BtnReset, theme);
  DrawPillButton(g, saveDefRect, Tr(StrId::ActionSaveDefault), false,
                 state.hoverKind == ControlKind::BtnSaveDefault, theme);
  state.hits.push_back({ControlKind::BtnReset, 0, resetRect});
  state.hits.push_back({ControlKind::BtnSaveDefault, 0, saveDefRect});

  if (!state.inlineToast.empty()) {
    DrawTextLabel(g, state.inlineToast,
                  Gdiplus::RectF(258.0f, btnY, std::max(80.0f, w - 620.0f), btnH),
                  11.5f, theme.semanticSuccess, Gdiplus::FontStyleBold);
  }

  // Right: Pin + Save As + Primary Copy Image
  const Gdiplus::RectF copyRect(w - 146.0f, btnY, 130.0f, btnH);
  const Gdiplus::RectF saveAsRect(copyRect.X - 112.0f, btnY, 104.0f, btnH);
  const Gdiplus::RectF pinRect(saveAsRect.X - 96.0f, btnY, 88.0f, btnH);

  DrawPillButton(g, pinRect, Tr(StrId::ActionPin), false,
                 state.hoverKind == ControlKind::BtnPin, theme, UiIcon::Pin);
  DrawPillButton(g, saveAsRect, Tr(StrId::ActionSaveAs), false,
                 state.hoverKind == ControlKind::BtnSaveAs, theme, UiIcon::Save);
  DrawPillButton(g, copyRect, Tr(StrId::ActionCopyImage), false,
                 state.hoverKind == ControlKind::BtnCopy, theme, UiIcon::Copy, true);

  state.hits.push_back({ControlKind::BtnPin, 0, pinRect});
  state.hits.push_back({ControlKind::BtnSaveAs, 0, saveAsRect});
  state.hits.push_back({ControlKind::BtnCopy, 0, copyRect});

  PositionChildEdits(state);
}

void ApplySliderAtX(StudioState& state, ControlKind slider, float logicalX,
                    const Gdiplus::RectF& trackRect) {
  const float x0 = trackRect.X + 6.0f;
  const float span = std::max(1.0f, trackRect.Width - 12.0f);
  const float t = std::clamp((logicalX - x0) / span, 0.0f, 1.0f);

  bool changed = false;
  auto setInt = [&](int& field, int mn, int mx) {
    const int next = mn + static_cast<int>(std::lround(t * static_cast<float>(mx - mn)));
    if (field != next) {
      field = next;
      changed = true;
    }
  };

  switch (slider) {
    case ControlKind::SliderPadding:
      setInt(state.settings.padding, 0, 160);
      break;
    case ControlKind::SliderRadius:
      setInt(state.settings.cornerRadius, 0, 32);
      break;
    case ControlKind::SliderInset:
      setInt(state.settings.autoInset, 0, 24);
      break;
    case ControlKind::SliderShadow:
      setInt(state.settings.shadowIntensity, 0, 100);
      break;
    case ControlKind::SliderWatermarkOpacity:
      setInt(state.settings.watermarkOpacity, 5, 100);
      break;
    default:
      break;
  }

  if (changed) {
    SchedulePreviewRebuild(state);
    if (state.window) InvalidateRect(state.window, nullptr, FALSE);
  }
}

void TriggerCopy(StudioState& state) {
  EnsureRenderedUpToDate(state);
  if (state.rendered.empty()) return;
  if (state.callbacks.onCopy) {
    state.callbacks.onCopy(state.rendered);
  } else {
    CopyImageToClipboard(state.window, state.rendered);
  }
  ShowInlineToast(state, std::wstring(Tr(StrId::PreviewImageCopied)));
}

void TriggerSaveAs(StudioState& state) {
  EnsureRenderedUpToDate(state);
  if (state.rendered.empty()) return;
  if (state.callbacks.onSaveAs) {
    state.callbacks.onSaveAs(state.rendered);
    return;
  }
  wchar_t fileBuf[MAX_PATH]{};
  const std::wstring suggested = TimestampFileName(ImageFormat::Png);
  wcsncpy_s(fileBuf, suggested.c_str(), _TRUNCATE);
  OPENFILENAMEW ofn{sizeof(ofn)};
  ofn.hwndOwner = state.window;
  ofn.lpstrFilter =
      L"PNG Image (*.png)\0*.png\0JPEG Image (*.jpg;*.jpeg)\0*.jpg;*.jpeg\0"
      L"BMP Image (*.bmp)\0*.bmp\0TIFF Image (*.tif;*.tiff)\0*.tif;*.tiff\0";
  ofn.nFilterIndex = 1;
  ofn.lpstrFile = fileBuf;
  ofn.nMaxFile = MAX_PATH;
  ofn.lpstrDefExt = L"png";
  ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
  if (GetSaveFileNameW(&ofn)) {
    if (SaveImageByExtension(state.rendered, fs::path(fileBuf), 92)) {
      ShowInlineToast(state, std::wstring(TrDual(L"Saved successfully", L"保存成功")));
    } else {
      ShowInlineToast(state, std::wstring(Tr(StrId::PreviewSaveFailed)));
    }
  }
}

void TriggerPin(StudioState& state) {
  EnsureRenderedUpToDate(state);
  if (state.rendered.empty()) return;
  if (state.callbacks.onPin) {
    state.callbacks.onPin(state.rendered);
    ShowInlineToast(state, std::wstring(TrDual(L"Pinned to screen", L"已贴图到桌面")));
  }
}

bool PickCustomSolidColor(StudioState& state) {
  CHOOSECOLORW cc{sizeof(cc)};
  cc.hwndOwner = state.window;
  cc.rgbResult = RGB(state.settings.customSolidColor.GetR(),
                     state.settings.customSolidColor.GetG(),
                     state.settings.customSolidColor.GetB());
  cc.lpCustColors = state.customColors;
  cc.Flags = CC_FULLOPEN | CC_RGBINIT;
  if (!ChooseColorW(&cc)) return false;
  state.settings.customSolidColor =
      Gdiplus::Color(255, GetRValue(cc.rgbResult), GetGValue(cc.rgbResult), GetBValue(cc.rgbResult));
  return true;
}

const HitTarget* FindHit(const StudioState& state, float lx, float ly) {
  for (auto it = state.hits.rbegin(); it != state.hits.rend(); ++it) {
    if (PointInRectF(lx, ly, it->rect)) return &(*it);
  }
  return nullptr;
}

LRESULT CALLBACK StudioWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
  StudioState* state = reinterpret_cast<StudioState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));

  switch (msg) {
    case WM_NCCREATE: {
      auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
      auto* st = static_cast<StudioState*>(cs->lpCreateParams);
      st->window = hwnd;
      SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
      return TRUE;
    }

    case WM_CREATE: {
      if (!state) return -1;
      state->editTitle = CreateWindowExW(
          0, L"EDIT", state->settings.windowTitle.c_str(),
          WS_CHILD | WS_TABSTOP | ES_AUTOHSCROLL, 0, 0, 100, 22, hwnd,
          reinterpret_cast<HMENU>(static_cast<INT_PTR>(kEditTitleId)), state->instance, nullptr);
      state->editWatermark = CreateWindowExW(
          0, L"EDIT", state->settings.watermarkText.c_str(),
          WS_CHILD | WS_TABSTOP | ES_AUTOHSCROLL, 0, 0, 100, 22, hwnd,
          reinterpret_cast<HMENU>(static_cast<INT_PTR>(kEditWatermarkId)), state->instance, nullptr);
      RecreateThemeResources(*state);
      RebuildPreviewNow(*state);
      return 0;
    }

    case WM_GETMINMAXINFO: {
      if (state) {
        auto* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
        mmi->ptMinTrackSize.x = Scaled(static_cast<float>(kMinLogicalW), state->scale);
        mmi->ptMinTrackSize.y = Scaled(static_cast<float>(kMinLogicalH), state->scale);
        return 0;
      }
      break;
    }

    case WM_SIZE: {
      if (state) {
        const int cw = LOWORD(lParam);
        const int ch = HIWORD(lParam);
        state->logicalW = std::max(1, static_cast<int>(std::lround(static_cast<float>(cw) / state->scale)));
        state->logicalH = std::max(1, static_cast<int>(std::lround(static_cast<float>(ch) / state->scale)));
        InvalidateRect(hwnd, nullptr, FALSE);
      }
      return 0;
    }

    case WM_DPICHANGED: {
      if (state) {
        const UINT newDpi = HIWORD(wParam);
        state->scale = std::max(1.0f, static_cast<float>(newDpi) / 96.0f);
        RecreateThemeResources(*state);
        const auto* suggested = reinterpret_cast<const RECT*>(lParam);
        if (suggested) {
          SetWindowPos(hwnd, nullptr, suggested->left, suggested->top,
                       RectWidth(*suggested), RectHeight(*suggested),
                       SWP_NOZORDER | SWP_NOACTIVATE);
        }
        InvalidateRect(hwnd, nullptr, FALSE);
      }
      return 0;
    }

    case WM_ERASEBKGND:
      return 1;

    case WM_PAINT: {
      if (!state) break;
      PAINTSTRUCT ps{};
      HDC dc = BeginPaint(hwnd, &ps);
      RECT client{};
      GetClientRect(hwnd, &client);
      const int cw = RectWidth(client);
      const int ch = RectHeight(client);
      if (cw > 0 && ch > 0) {
        HDC memDc = CreateCompatibleDC(dc);
        HBITMAP bmp = CreateCompatibleBitmap(dc, cw, ch);
        HGDIOBJ old = SelectObject(memDc, bmp);
        {
          Gdiplus::Graphics g(memDc);
          PaintStudio(*state, g);
        }
        BitBlt(dc, 0, 0, cw, ch, memDc, 0, 0, SRCCOPY);
        SelectObject(memDc, old);
        DeleteObject(bmp);
        DeleteDC(memDc);
      }
      EndPaint(hwnd, &ps);
      return 0;
    }

    case WM_CTLCOLOREDIT: {
      if (state && state->editBgBrush) {
        const auto& theme = CurrentTheme();
        HDC hdc = reinterpret_cast<HDC>(wParam);
        SetTextColor(hdc, theme.win32EditText);
        SetBkColor(hdc, theme.win32EditBg);
        return reinterpret_cast<LRESULT>(state->editBgBrush);
      }
      break;
    }

    case WM_COMMAND: {
      if (!state || state->updatingControls) break;
      const int id = LOWORD(wParam);
      const int code = HIWORD(wParam);
      if (code == EN_CHANGE && (id == kEditTitleId || id == kEditWatermarkId)) {
        HWND edit = (id == kEditTitleId) ? state->editTitle : state->editWatermark;
        const int len = GetWindowTextLengthW(edit);
        std::wstring text(static_cast<size_t>(std::max(0, len)), L'\0');
        if (len > 0) GetWindowTextW(edit, text.data(), len + 1);
        if (id == kEditTitleId) {
          state->settings.windowTitle = std::move(text);
        } else {
          state->settings.watermarkText = std::move(text);
        }
        SchedulePreviewRebuild(*state);
        return 0;
      }
      break;
    }

    case WM_TIMER: {
      if (!state) break;
      if (wParam == kDebounceTimerId) {
        RebuildPreviewNow(*state);
        return 0;
      }
      if (wParam == kToastTimerId) {
        KillTimer(hwnd, kToastTimerId);
        state->inlineToast.clear();
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
      }
      break;
    }

    case WM_MOUSEMOVE: {
      if (!state) break;
      const float lx = static_cast<float>(GET_X_LPARAM(lParam)) / state->scale;
      const float ly = static_cast<float>(GET_Y_LPARAM(lParam)) / state->scale;

      if (state->activeSlider != ControlKind::None) {
        ApplySliderAtX(*state, state->activeSlider, lx, state->activeSliderTrack);
        return 0;
      }
      if (state->draggingScroll) {
        const float bodyH = std::max(120.0f, static_cast<float>(state->logicalH - kBottomBarLogicalH));
        const float maxScroll = std::max(1.0f, state->contentHeight - bodyH);
        const float trackH = std::max(1.0f, bodyH - 16.0f);
        const float thumbH = std::max(32.0f, trackH * (bodyH / std::max(bodyH, state->contentHeight)));
        const float usable = std::max(1.0f, trackH - thumbH);
        state->scrollY = std::clamp(
            state->scrollDragStartY + (ly - state->scrollDragAnchorY) * (maxScroll / usable),
            0.0f, maxScroll);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
      }
      if (state->panning) {
        const float dx = static_cast<float>(GET_X_LPARAM(lParam) - state->panAnchor.x) / state->scale;
        const float dy = static_cast<float>(GET_Y_LPARAM(lParam) - state->panAnchor.y) / state->scale;
        state->panX = state->panStartX + dx;
        state->panY = state->panStartY + dy;
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
      }

      const HitTarget* hit = FindHit(*state, lx, ly);
      const ControlKind nextKind = hit ? hit->kind : ControlKind::None;
      const int nextIdx = hit ? hit->index : -1;
      if (nextKind != state->hoverKind || nextIdx != state->hoverIndex) {
        state->hoverKind = nextKind;
        state->hoverIndex = nextIdx;
        InvalidateRect(hwnd, nullptr, FALSE);
      }
      return 0;
    }

    case WM_LBUTTONDOWN: {
      if (!state) break;
      SetFocus(hwnd);
      const float lx = static_cast<float>(GET_X_LPARAM(lParam)) / state->scale;
      const float ly = static_cast<float>(GET_Y_LPARAM(lParam)) / state->scale;
      const HitTarget* hit = FindHit(*state, lx, ly);

      if (!hit) {
        const float stageW = static_cast<float>(state->logicalW - kInspectorLogicalW);
        const float bodyH = static_cast<float>(state->logicalH - kBottomBarLogicalH);
        if (state->zoom100 && lx < stageW && ly < bodyH) {
          state->panning = true;
          state->panAnchor = POINT{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
          state->panStartX = state->panX;
          state->panStartY = state->panY;
          SetCapture(hwnd);
        }
        return 0;
      }

      switch (hit->kind) {
        case ControlKind::ZoomFit:
          state->zoom100 = false;
          state->panX = state->panY = 0.0f;
          InvalidateRect(hwnd, nullptr, FALSE);
          return 0;

        case ControlKind::Zoom100:
          state->zoom100 = true;
          InvalidateRect(hwnd, nullptr, FALSE);
          return 0;

        case ControlKind::PresetTile: {
          const auto& presets = GetBeautifyBackgrounds();
          if (hit->index >= 0 && static_cast<size_t>(hit->index) < presets.size()) {
            const auto& preset = presets[static_cast<size_t>(hit->index)];
            state->settings.backgroundId = preset.id;
            if (preset.id == L"custom_solid") {
              PickCustomSolidColor(*state);
            }
            RebuildPreviewNow(*state);
          }
          return 0;
        }

        case ControlKind::AspectPill: {
          constexpr std::array<BeautifyAspectRatio, 6> kMap = {
              BeautifyAspectRatio::Auto,      BeautifyAspectRatio::Ratio16x9,
              BeautifyAspectRatio::Ratio4x3,  BeautifyAspectRatio::Ratio1x1,
              BeautifyAspectRatio::Ratio3x2,  BeautifyAspectRatio::Ratio9x16,
          };
          if (hit->index >= 0 && static_cast<size_t>(hit->index) < kMap.size()) {
            state->settings.aspectRatio = kMap[static_cast<size_t>(hit->index)];
            RebuildPreviewNow(*state);
          }
          return 0;
        }

        case ControlKind::ChromePill: {
          constexpr std::array<BeautifyChromeStyle, 4> kMap = {
              BeautifyChromeStyle::None,
              BeautifyChromeStyle::MacOs,
              BeautifyChromeStyle::Win11,
              BeautifyChromeStyle::Glass,
          };
          if (hit->index >= 0 && static_cast<size_t>(hit->index) < kMap.size()) {
            state->settings.chrome = kMap[static_cast<size_t>(hit->index)];
            RebuildPreviewNow(*state);
          }
          return 0;
        }

        case ControlKind::SliderPadding:
        case ControlKind::SliderRadius:
        case ControlKind::SliderInset:
        case ControlKind::SliderShadow:
        case ControlKind::SliderWatermarkOpacity:
          state->activeSlider = hit->kind;
          state->activeSliderTrack = hit->rect;
          SetCapture(hwnd);
          ApplySliderAtX(*state, hit->kind, lx, hit->rect);
          return 0;

        case ControlKind::WatermarkToggle:
          state->settings.watermarkEnabled = !state->settings.watermarkEnabled;
          RebuildPreviewNow(*state);
          return 0;

        case ControlKind::WatermarkCornerPill:
          if (hit->index >= 0 && hit->index <= 3) {
            state->settings.watermarkCorner = static_cast<WatermarkCorner>(hit->index);
            RebuildPreviewNow(*state);
          }
          return 0;

        case ControlKind::ScrollbarThumb:
          state->draggingScroll = true;
          state->scrollDragAnchorY = ly;
          state->scrollDragStartY = state->scrollY;
          SetCapture(hwnd);
          return 0;

        case ControlKind::BtnReset:
          state->settings = BeautifySettings{};
          SyncEditControlValues(*state);
          RebuildPreviewNow(*state);
          ShowInlineToast(*state, std::wstring(TrDual(L"Reset to defaults", L"已重置为默认参数")));
          return 0;

        case ControlKind::BtnSaveDefault:
          if (state->callbacks.onSaveDefault) {
            state->callbacks.onSaveDefault(state->settings);
          }
          ShowInlineToast(*state, std::wstring(TrDual(L"Saved as default", L"已保存为默认样式")));
          return 0;

        case ControlKind::BtnPin:
          TriggerPin(*state);
          return 0;

        case ControlKind::BtnSaveAs:
          TriggerSaveAs(*state);
          return 0;

        case ControlKind::BtnCopy:
          TriggerCopy(*state);
          return 0;

        case ControlKind::None:
          break;
      }
      return 0;
    }

    case WM_LBUTTONUP: {
      if (state) {
        const bool wasSlider = (state->activeSlider != ControlKind::None);
        state->activeSlider = ControlKind::None;
        state->draggingScroll = false;
        state->panning = false;
        if (GetCapture() == hwnd) ReleaseCapture();
        if (wasSlider) RebuildPreviewNow(*state);
      }
      return 0;
    }

    case WM_LBUTTONDBLCLK: {
      if (state) {
        const float lx = static_cast<float>(GET_X_LPARAM(lParam)) / state->scale;
        const float ly = static_cast<float>(GET_Y_LPARAM(lParam)) / state->scale;
        const float stageW = static_cast<float>(state->logicalW - kInspectorLogicalW);
        const float bodyH = static_cast<float>(state->logicalH - kBottomBarLogicalH);
        if (lx < stageW && ly > 48.0f && ly < bodyH) {
          state->zoom100 = !state->zoom100;
          if (!state->zoom100) state->panX = state->panY = 0.0f;
          InvalidateRect(hwnd, nullptr, FALSE);
          return 0;
        }
      }
      break;
    }

    case WM_MOUSEWHEEL: {
      if (!state) break;
      POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
      ScreenToClient(hwnd, &pt);
      const float lx = static_cast<float>(pt.x) / state->scale;
      const float stageW = static_cast<float>(state->logicalW - kInspectorLogicalW);
      const short delta = GET_WHEEL_DELTA_WPARAM(wParam);
      if (lx >= stageW) {
        const float bodyH = std::max(120.0f, static_cast<float>(state->logicalH - kBottomBarLogicalH));
        const float maxScroll = std::max(0.0f, state->contentHeight - bodyH);
        state->scrollY = std::clamp(state->scrollY - static_cast<float>(delta) * 0.35f, 0.0f, maxScroll);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
      }
      break;
    }

    case WM_KEYDOWN: {
      if (!state) break;
      const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
      if (wParam == VK_ESCAPE) {
        DestroyWindow(hwnd);
        return 0;
      }
      if ((ctrl && wParam == 'C') || wParam == VK_RETURN) {
        TriggerCopy(*state);
        return 0;
      }
      if (ctrl && wParam == 'S') {
        TriggerSaveAs(*state);
        return 0;
      }
      if (ctrl && wParam == 'P') {
        TriggerPin(*state);
        return 0;
      }
      break;
    }

    case kThemeChangedMessage:
    case kLanguageChangedMessage: {
      if (state) {
        RecreateThemeResources(*state);
        InvalidateRect(hwnd, nullptr, FALSE);
      }
      return 0;
    }

    case WM_CLOSE:
      DestroyWindow(hwnd);
      return 0;

    case WM_NCDESTROY: {
      if (state) {
        KillTimer(hwnd, kDebounceTimerId);
        KillTimer(hwnd, kToastTimerId);
        if (state->editBgBrush) DeleteObject(state->editBgBrush);
        if (state->editFont) DeleteObject(state->editFont);
        if (state->bigIcon) DestroyIcon(state->bigIcon);
        if (state->smallIcon) DestroyIcon(state->smallIcon);
        auto onClose = std::move(state->callbacks.onClose);
        if (g_studioHwnd == hwnd) g_studioHwnd = nullptr;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        delete state;
        if (onClose) onClose();
      }
      return 0;
    }

    default:
      break;
  }
  return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void RegisterStudioClass(HINSTANCE instance) {
  static bool registered = false;
  if (registered) return;
  WNDCLASSEXW cls{sizeof(cls)};
  cls.style = CS_DBLCLKS;
  cls.hInstance = instance;
  cls.lpfnWndProc = StudioWndProc;
  cls.lpszClassName = kStudioClassName;
  cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  cls.hbrBackground = nullptr;
  if (RegisterClassExW(&cls) || GetLastError() == ERROR_CLASS_ALREADY_EXISTS) {
    registered = true;
  }
}

}  // namespace

BeautifySettings BeautifySettingsFromConfig(const Config& config) {
  BeautifySettings s;
  s.backgroundId = config.beautifyBackgroundId.empty() ? L"aurora_mesh" : config.beautifyBackgroundId;
  s.padding = std::clamp(config.beautifyPadding, 0, 160);
  s.cornerRadius = std::clamp(config.beautifyCornerRadius, 0, 32);
  s.autoInset = std::clamp(config.beautifyInset, 0, 24);
  s.shadowIntensity = std::clamp(config.beautifyShadowIntensity, 0, 100);
  s.chrome = ParseBeautifyChrome(config.beautifyChrome);
  s.aspectRatio = ParseBeautifyAspectRatio(config.beautifyAspectRatio);
  s.watermarkEnabled = config.beautifyWatermarkEnabled;
  s.watermarkText = config.beautifyWatermarkText;
  s.watermarkOpacity = std::clamp(config.beautifyWatermarkOpacity, 5, 100);
  s.watermarkCorner =
      static_cast<WatermarkCorner>(std::clamp(config.beautifyWatermarkCorner, 0, 3));
  return s;
}

void ApplyBeautifySettingsToConfig(const BeautifySettings& settings, Config& config) {
  config.beautifyBackgroundId = settings.backgroundId;
  config.beautifyPadding = std::clamp(settings.padding, 0, 160);
  config.beautifyCornerRadius = std::clamp(settings.cornerRadius, 0, 32);
  config.beautifyInset = std::clamp(settings.autoInset, 0, 24);
  config.beautifyShadowIntensity = std::clamp(settings.shadowIntensity, 0, 100);
  config.beautifyChrome = FormatBeautifyChrome(settings.chrome);
  config.beautifyAspectRatio = FormatBeautifyAspectRatio(settings.aspectRatio);
  config.beautifyWatermarkEnabled = settings.watermarkEnabled;
  config.beautifyWatermarkText = settings.watermarkText;
  config.beautifyWatermarkOpacity = std::clamp(settings.watermarkOpacity, 5, 100);
  config.beautifyWatermarkCorner = static_cast<int>(settings.watermarkCorner);
}

void ShowBeautifierWindow(HINSTANCE instance, HWND owner, const Image& source,
                          const BeautifySettings& initialSettings,
                          BeautifierCallbacks callbacks) {
  if (source.empty()) return;
  RegisterStudioClass(instance);

  // Reuse existing Beautifier Studio window if already open.
  if (g_studioHwnd && IsWindow(g_studioHwnd)) {
    auto* state = reinterpret_cast<StudioState*>(GetWindowLongPtrW(g_studioHwnd, GWLP_USERDATA));
    if (state) {
      state->source = source;
      state->settings = initialSettings;
      state->initialSettings = initialSettings;
      state->callbacks = std::move(callbacks);
      state->zoom100 = false;
      state->panX = state->panY = 0.0f;
      SyncEditControlValues(*state);
      RebuildPreviewNow(*state);
    }
    if (IsIconic(g_studioHwnd)) ShowWindow(g_studioHwnd, SW_RESTORE);
    SetForegroundWindow(g_studioHwnd);
    return;
  }

  POINT cursor{};
  GetCursorPos(&cursor);
  HMONITOR monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
  MONITORINFO mi{sizeof(mi)};
  GetMonitorInfoW(monitor, &mi);
  const float scale = std::max(1.0f, static_cast<float>(EffectiveMonitorDpi(monitor)) / 96.0f);

  auto* state = new StudioState();
  state->instance = instance;
  state->owner = owner;
  state->source = source;
  state->settings = initialSettings;
  state->initialSettings = initialSettings;
  state->callbacks = std::move(callbacks);
  state->scale = scale;

  const DWORD style = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
  RECT rc{0, 0, Scaled(static_cast<float>(kDefaultLogicalW), scale),
          Scaled(static_cast<float>(kDefaultLogicalH), scale)};
  AdjustWindowRectEx(&rc, style, FALSE, 0);
  const int winW = std::min(RectWidth(rc), RectWidth(mi.rcWork) - 24);
  const int winH = std::min(RectHeight(rc), RectHeight(mi.rcWork) - 24);
  const int winX = mi.rcWork.left + (RectWidth(mi.rcWork) - winW) / 2;
  const int winY = mi.rcWork.top + (RectHeight(mi.rcWork) - winH) / 2;

  const std::wstring title = FormatWindowTitle(TrDual(L"Beautifier Studio", L"美化工作室"));
  HWND hwnd = CreateWindowExW(
      0, kStudioClassName, title.c_str(), style, winX, winY, winW, winH,
      owner, nullptr, instance, state);
  if (!hwnd) {
    delete state;
    return;
  }
  g_studioHwnd = hwnd;
  ShowWindow(hwnd, SW_SHOW);
  UpdateWindow(hwnd);
  SetForegroundWindow(hwnd);
}

bool IsBeautifierWindowOpen() {
  return g_studioHwnd != nullptr && IsWindow(g_studioHwnd) != FALSE;
}

void CloseBeautifierWindow() {
  if (g_studioHwnd && IsWindow(g_studioHwnd)) {
    DestroyWindow(g_studioHwnd);
  }
}

void RefreshBeautifierTheme() {
  if (g_studioHwnd && IsWindow(g_studioHwnd)) {
    SendMessageW(g_studioHwnd, kThemeChangedMessage, 0, 0);
  }
}

bool HandleBeautifierMessage(MSG* message) {
  if (!message || !g_studioHwnd || !IsWindow(g_studioHwnd)) return false;
  if (message->hwnd != g_studioHwnd && !IsChild(g_studioHwnd, message->hwnd)) return false;
  if (message->message == WM_KEYDOWN && message->wParam == VK_ESCAPE) {
    CloseBeautifierWindow();
    return true;
  }
  return IsDialogMessageW(g_studioHwnd, message) != FALSE;
}

}  // namespace feather
