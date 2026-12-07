#include "history_window.h"
#include "glass_ui.h"
#include "i18n.h"
#include "theme.h"

#include <uxtheme.h>
#include <cstdio>
#include <unordered_map>

namespace feather {
namespace {

constexpr wchar_t kHistoryWindowClass[] = L"JJJ.HistoryGallery";
constexpr int kDefaultLogicalWidth = 980;
constexpr int kDefaultLogicalHeight = 660;
constexpr int kMinLogicalWidth = 740;
constexpr int kMinLogicalHeight = 480;

constexpr float kHeaderHeight = 104.0f;
constexpr float kStatusBarHeight = 28.0f;
constexpr float kInspectorWidth = 280.0f;
constexpr float kGridPadding = 16.0f;
constexpr float kCardGap = 14.0f;
constexpr float kCardTargetWidth = 210.0f;
constexpr float kCardHeight = 194.0f;
constexpr float kCardThumbHeight = 130.0f;
constexpr float kScrollbarWidth = 10.0f;
constexpr size_t kMaxThumbCacheEntries = 180;

constexpr int kIdSearchEdit = 1001;
constexpr int kIdTagsEdit = 1002;
constexpr UINT_PTR kStatusTimerId = 51;
constexpr UINT_PTR kSearchSubclassId = 71;
constexpr UINT_PTR kTagsSubclassId = 72;

enum class FilterChipKind : uint8_t {
  All,
  Favorites,
  Region,
  Scroll,
  Pin,
  Annotated,
  Translated,
  Recordings
};

enum class HeaderBtnId : uint8_t {
  None,
  SearchClear,
  ToggleInspector,
  OpenFolder,
  ClearAll
};

enum class QuickAction : uint8_t {
  Copy = 0,
  Pin = 1,
  Edit = 2,
  Beautify = 3,
  Delete = 4,
  Count = 5
};

enum class InspectorBtnId : uint8_t {
  None,
  CloseDrawer,
  ToggleFavorite,
  CopyQr,
  OpenQr,
  CopyOcr,
  CopyImage,
  Pin,
  Annotate,
  Beautify,
  OcrAi,
  CopyAs,
  Reveal,
  Delete
};

enum ContextMenuCmd : UINT {
  CmdCopyImage = 4101,
  CmdPin,
  CmdAnnotate,
  CmdBeautify,
  CmdOcr,
  CmdAiVision,
  CmdCopyPath,
  CmdCopyWsl,
  CmdCopyMarkdown,
  CmdCopyBase64,
  CmdToggleFavorite,
  CmdReveal,
  CmdDelete
};

struct CachedBitmap {
  Image backing;
  std::unique_ptr<Gdiplus::Bitmap> bitmap;
  uint64_t lastUsedTick{0};
};

struct ChipLayout {
  FilterChipKind kind{FilterChipKind::All};
  Gdiplus::RectF rect;
  std::wstring label;
  bool hasStarIcon{false};
};

struct InspectorButton {
  InspectorBtnId id{InspectorBtnId::None};
  Gdiplus::RectF rect;
  UiIcon icon{UiIcon::Copy};
  std::wstring label;
  bool primary{false};
  bool danger{false};
};

struct HistoryWindowState {
  HINSTANCE instance{};
  HWND owner{};
  HWND window{};
  HWND searchEdit{};
  HWND tagsEdit{};
  HICON iconBig{};
  HICON iconSmall{};
  HFONT uiFont{};
  HBRUSH inputBrush{};
  COLORREF inputBrushColor{CLR_INVALID};

  HistoryStore* store{};
  HistoryWindowCallbacks callbacks;
  fs::path captureFolder;

  UINT dpi{96};
  float scale{1.0f};
  float logicalW{static_cast<float>(kDefaultLogicalWidth)};
  float logicalH{static_cast<float>(kDefaultLogicalHeight)};

  FilterChipKind activeChip{FilterChipKind::All};
  std::wstring searchQuery;
  bool inspectorOpen{true};
  bool updatingEdits{false};

  std::vector<HistoryEntry> entries;
  HistoryStats stats;
  int selectedIndex{-1};
  std::wstring selectedId;

  // Grid layout & scrolling
  Gdiplus::RectF gridViewport;
  Gdiplus::RectF scrollbarTrack;
  Gdiplus::RectF scrollbarThumb;
  int gridCols{3};
  float cardWidth{kCardTargetWidth};
  float contentHeight{0.0f};
  float scrollY{0.0f};
  float maxScrollY{0.0f};
  bool draggingScrollbar{false};
  float dragGrabOffsetY{0.0f};

  // Header & inspector geometry
  Gdiplus::RectF searchBoxRect;
  Gdiplus::RectF searchClearRect;
  Gdiplus::RectF btnToggleInspectorRect;
  Gdiplus::RectF btnOpenFolderRect;
  Gdiplus::RectF btnClearAllRect;
  std::vector<ChipLayout> chips;

  Gdiplus::RectF inspectorRect;
  Gdiplus::RectF inspCloseRect;
  Gdiplus::RectF inspStarRect;
  Gdiplus::RectF inspPreviewRect;
  Gdiplus::RectF inspTagsBoxRect;
  Gdiplus::RectF inspQrBoxRect;
  Gdiplus::RectF inspOcrBoxRect;
  std::vector<InspectorButton> inspectorButtons;
  float inspectorScrollY{0.0f};
  float inspectorMaxScrollY{0.0f};

  // Hover state
  HeaderBtnId hoverHeaderBtn{HeaderBtnId::None};
  int hoverChipIndex{-1};
  int hoverCardIndex{-1};
  bool hoverCardStar{false};
  int hoverQuickAction{-1};
  InspectorBtnId hoverInspectorBtn{InspectorBtnId::None};
  bool hoverScrollbar{false};
  bool trackingMouse{false};

  // Status feedback
  std::wstring statusText;
  bool statusIsError{false};

  // RAM-backed GDI+ image caches (zero file locks on disk!)
  std::unordered_map<std::wstring, CachedBitmap> thumbCache;
  std::wstring previewEntryId;
  CachedBitmap previewBitmap;
};

HistoryWindowState* g_historyState = nullptr;

// ---------------------------------------------------------------------------
// Utility & Drawing Helpers
// ---------------------------------------------------------------------------

int ScalePx(const HistoryWindowState& s, float logical) {
  return static_cast<int>(std::lround(logical * s.scale));
}

bool PointInRectF(const Gdiplus::RectF& r, float x, float y) {
  return x >= r.X && x <= r.GetRight() && y >= r.Y && y <= r.GetBottom();
}

COLORREF ToOpaqueColorRef(Gdiplus::Color fg, Gdiplus::Color bg) {
  const Gdiplus::Color c = AlphaCompositeOver(fg, bg);
  return RGB(c.GetR(), c.GetG(), c.GetB());
}

bool IsHttpUrl(std::wstring_view text) {
  return text.size() > 7 &&
         (_wcsnicmp(text.data(), L"http://", 7) == 0 ||
          _wcsnicmp(text.data(), L"https://", 8) == 0);
}

std::wstring TrimStr(std::wstring_view s) {
  size_t a = 0;
  while (a < s.size() && std::iswspace(s[a])) ++a;
  size_t b = s.size();
  while (b > a && std::iswspace(s[b - 1])) --b;
  return std::wstring(s.substr(a, b - a));
}

std::wstring JoinTagsComma(const std::vector<std::wstring>& tags) {
  std::wstring out;
  for (size_t i = 0; i < tags.size(); ++i) {
    if (i > 0) out += L", ";
    out += tags[i];
  }
  return out;
}

std::vector<std::wstring> SplitTagsComma(std::wstring_view text) {
  std::vector<std::wstring> out;
  size_t start = 0;
  for (size_t i = 0; i <= text.size(); ++i) {
    const bool sep = (i == text.size()) || text[i] == L',' || text[i] == L'，' || text[i] == L';';
    if (sep) {
      std::wstring item = TrimStr(text.substr(start, i - start));
      if (!item.empty()) out.push_back(std::move(item));
      start = i + 1;
    }
  }
  return out;
}

std::wstring FormatFullDateTime(int64_t timestampUnixMs) {
  if (timestampUnixMs <= 0) return L"—";
  const time_t sec = static_cast<time_t>(timestampUnixMs / 1000);
  tm local{};
  if (localtime_s(&local, &sec) != 0) return L"—";
  wchar_t buf[64]{};
  swprintf_s(buf, L"%04d-%02d-%02d %02d:%02d:%02d",
             local.tm_year + 1900, local.tm_mon + 1, local.tm_mday,
             local.tm_hour, local.tm_min, local.tm_sec);
  return buf;
}

std::wstring EntryDisplayTitle(const HistoryEntry& entry) {
  if (!entry.appName.empty()) {
    if (!entry.windowTitle.empty() && !entry.isVideo) {
      return entry.appName + L" · " + entry.windowTitle;
    }
    return entry.appName;
  }
  if (!entry.imagePath.empty()) {
    return entry.imagePath.filename().wstring();
  }
  return entry.id;
}

void DrawTextSingleLine(Gdiplus::Graphics& g,
                        std::wstring_view text,
                        const Gdiplus::RectF& rect,
                        float pxSize,
                        Gdiplus::Color color,
                        Gdiplus::FontStyle style = Gdiplus::FontStyleRegular,
                        Gdiplus::StringAlignment hAlign = Gdiplus::StringAlignmentNear,
                        const wchar_t* fontFamily = nullptr) {
  if (text.empty() || rect.Width <= 1.0f || rect.Height <= 1.0f) return;
  Gdiplus::Font font(fontFamily ? fontFamily : UiFontFamily(), pxSize, style, Gdiplus::UnitPixel);
  Gdiplus::StringFormat fmt;
  fmt.SetAlignment(hAlign);
  fmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);
  fmt.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
  fmt.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
  std::wstring copy(text);
  Gdiplus::SolidBrush brush(color);
  g.DrawString(copy.c_str(), static_cast<INT>(copy.size()), &font, rect, &fmt, &brush);
}

void DrawTextMultiline(Gdiplus::Graphics& g,
                       std::wstring_view text,
                       const Gdiplus::RectF& rect,
                       float pxSize,
                       Gdiplus::Color color,
                       const wchar_t* fontFamily = nullptr) {
  if (text.empty() || rect.Width <= 1.0f || rect.Height <= 1.0f) return;
  Gdiplus::Font font(fontFamily ? fontFamily : UiFontFamily(),
                     pxSize, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
  Gdiplus::StringFormat fmt;
  fmt.SetAlignment(Gdiplus::StringAlignmentNear);
  fmt.SetLineAlignment(Gdiplus::StringAlignmentNear);
  fmt.SetTrimming(Gdiplus::StringTrimmingEllipsisWord);
  std::wstring copy(text);
  Gdiplus::SolidBrush brush(color);
  g.DrawString(copy.c_str(), static_cast<INT>(copy.size()), &font, rect, &fmt, &brush);
}

float MeasureTextWidthPx(std::wstring_view text, float pxSize, bool bold = false) {
  float width = 0.0f;
  for (wchar_t ch : text) {
    width += (ch > 0x7Fu) ? (pxSize * 1.02f) : (pxSize * 0.58f);
  }
  return width * (bold ? 1.05f : 1.0f);
}

void DrawCheckerboard(Gdiplus::Graphics& g, const Gdiplus::RectF& bounds, bool isLight) {
  const Gdiplus::Color a = isLight ? Gdiplus::Color(255, 232, 236, 242)
                                   : Gdiplus::Color(255, 22, 26, 36);
  const Gdiplus::Color b = isLight ? Gdiplus::Color(255, 244, 247, 252)
                                   : Gdiplus::Color(255, 30, 35, 48);
  Gdiplus::SolidBrush brA(a);
  Gdiplus::SolidBrush brB(b);
  g.FillRectangle(&brA, bounds);
  const float cell = 8.0f;
  const int cols = static_cast<int>(std::ceil(bounds.Width / cell));
  const int rows = static_cast<int>(std::ceil(bounds.Height / cell));
  for (int r = 0; r < rows; ++r) {
    for (int c = (r % 2); c < cols; c += 2) {
      g.FillRectangle(&brB, bounds.X + c * cell, bounds.Y + r * cell, cell, cell);
    }
  }
}

void DrawBitmapContain(Gdiplus::Graphics& g,
                       Gdiplus::Bitmap* bmp,
                       const Gdiplus::RectF& stage,
                       float pad = 4.0f) {
  if (!bmp) return;
  const float bw = static_cast<float>(bmp->GetWidth());
  const float bh = static_cast<float>(bmp->GetHeight());
  if (bw <= 0.0f || bh <= 0.0f) return;
  const float availW = std::max(1.0f, stage.Width - pad * 2.0f);
  const float availH = std::max(1.0f, stage.Height - pad * 2.0f);
  const float fitScale = std::min(availW / bw, availH / bh);
  const float drawW = bw * fitScale;
  const float drawH = bh * fitScale;
  const float drawX = stage.X + (stage.Width - drawW) * 0.5f;
  const float drawY = stage.Y + (stage.Height - drawH) * 0.5f;
  g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
  g.DrawImage(bmp, Gdiplus::RectF(drawX, drawY, drawW, drawH));
}

bool LoadCachedBitmapFromFile(const fs::path& path, CachedBitmap& out) {
  out = {};
  if (path.empty()) return false;
  std::error_code ec;
  if (!fs::exists(path, ec)) return false;
  Image img = LoadImageFile(path);
  if (img.empty()) return false;
  out.backing = std::move(img);
  out.bitmap = std::make_unique<Gdiplus::Bitmap>(
      out.backing.width, out.backing.height, out.backing.stride(),
      PixelFormat32bppARGB, out.backing.pixels.data());
  if (!out.bitmap || out.bitmap->GetLastStatus() != Gdiplus::Ok) {
    out = {};
    return false;
  }
  out.lastUsedTick = GetTickCount64();
  return true;
}

Gdiplus::Bitmap* GetThumbnailBitmap(HistoryWindowState& state, const HistoryEntry& entry) {
  auto it = state.thumbCache.find(entry.id);
  if (it != state.thumbCache.end()) {
    it->second.lastUsedTick = GetTickCount64();
    return it->second.bitmap.get();
  }

  // Evict LRU entry if cache reaches cap.
  if (state.thumbCache.size() >= kMaxThumbCacheEntries) {
    auto oldest = state.thumbCache.begin();
    for (auto iter = state.thumbCache.begin(); iter != state.thumbCache.end(); ++iter) {
      if (iter->second.lastUsedTick < oldest->second.lastUsedTick) oldest = iter;
    }
    if (oldest != state.thumbCache.end()) state.thumbCache.erase(oldest);
  }

  CachedBitmap loaded;
  bool ok = false;
  if (!entry.thumbnailPath.empty()) {
    ok = LoadCachedBitmapFromFile(entry.thumbnailPath, loaded);
  }
  if (!ok && !entry.imagePath.empty() && !entry.isVideo) {
    ok = LoadCachedBitmapFromFile(entry.imagePath, loaded);
  }
  auto [inserted, _] = state.thumbCache.emplace(entry.id, std::move(loaded));
  return inserted->second.bitmap.get();
}

Gdiplus::Bitmap* GetInspectorPreviewBitmap(HistoryWindowState& state, const HistoryEntry& entry) {
  if (state.previewEntryId == entry.id) {
    return state.previewBitmap.bitmap.get();
  }
  state.previewEntryId = entry.id;
  state.previewBitmap = {};
  bool ok = false;
  if (!entry.imagePath.empty() && !entry.isVideo) {
    ok = LoadCachedBitmapFromFile(entry.imagePath, state.previewBitmap);
  }
  if (!ok && !entry.thumbnailPath.empty()) {
    LoadCachedBitmapFromFile(entry.thumbnailPath, state.previewBitmap);
  }
  return state.previewBitmap.bitmap.get();
}

const HistoryEntry* SelectedEntry(const HistoryWindowState& state) {
  if (state.selectedIndex < 0 ||
      state.selectedIndex >= static_cast<int>(state.entries.size())) {
    return nullptr;
  }
  return &state.entries[static_cast<size_t>(state.selectedIndex)];
}

void SetStatusMessage(HistoryWindowState& state, std::wstring message, bool isError = false) {
  state.statusText = std::move(message);
  state.statusIsError = isError;
  if (state.window && IsWindow(state.window)) {
    SetTimer(state.window, kStatusTimerId, 3200, nullptr);
    InvalidateRect(state.window, nullptr, FALSE);
  }
}

// ---------------------------------------------------------------------------
// Layout & Child Controls
// ---------------------------------------------------------------------------

Gdiplus::RectF CardRectAt(const HistoryWindowState& state, int index) {
  const int row = index / state.gridCols;
  const int col = index % state.gridCols;
  const float x = state.gridViewport.X + kGridPadding + col * (state.cardWidth + kCardGap);
  const float y = state.gridViewport.Y + kGridPadding + row * (kCardHeight + kCardGap) - state.scrollY;
  return Gdiplus::RectF(x, y, state.cardWidth, kCardHeight);
}

Gdiplus::RectF CardStarRect(const Gdiplus::RectF& card) {
  return Gdiplus::RectF(card.GetRight() - 32.0f, card.Y + 12.0f, 22.0f, 22.0f);
}

Gdiplus::RectF CardQuickActionRect(const Gdiplus::RectF& card, int actionIndex) {
  constexpr int count = static_cast<int>(QuickAction::Count);
  const float btnSize = 24.0f;
  const float gap = 4.0f;
  const float totalW = count * btnSize + (count - 1) * gap;
  const float startX = card.X + (card.Width - totalW) * 0.5f;
  const float y = card.Y + kCardThumbHeight - btnSize - 8.0f;
  return Gdiplus::RectF(startX + actionIndex * (btnSize + gap), y, btnSize, btnSize);
}

void RebuildChips(HistoryWindowState& state) {
  state.chips.clear();
  const struct ChipSpec {
    FilterChipKind kind;
    std::wstring label;
    bool star;
  } specs[] = {
      {FilterChipKind::All, std::wstring(Tr(StrId::HistoryFilterAll)), false},
      {FilterChipKind::Favorites, std::wstring(Tr(StrId::HistoryFilterFavorites)), true},
      {FilterChipKind::Region, std::wstring(Tr(StrId::ModeRegion)), false},
      {FilterChipKind::Scroll, std::wstring(Tr(StrId::ModeScroll)), false},
      {FilterChipKind::Pin, std::wstring(Tr(StrId::ModePin)), false},
      {FilterChipKind::Annotated, std::wstring(Tr(StrId::HistoryFilterAnnotated)), false},
      {FilterChipKind::Translated, std::wstring(Tr(StrId::HistoryFilterTranslated)), false},
      {FilterChipKind::Recordings, std::wstring(TrDual(L"GIF / MP4", L"GIF / 录屏")), false},
  };

  float x = 16.0f;
  const float y = 60.0f;
  const float h = 28.0f;
  for (const auto& sp : specs) {
    const float w = std::ceil(MeasureTextWidthPx(sp.label, 11.5f, true)) + (sp.star ? 34.0f : 22.0f);
    state.chips.push_back(ChipLayout{sp.kind, Gdiplus::RectF(x, y, w, h), sp.label, sp.star});
    x += w + 8.0f;
  }
}

void SyncTagsEditToSelection(HistoryWindowState& state) {
  if (!state.tagsEdit || !IsWindow(state.tagsEdit)) return;
  state.updatingEdits = true;
  if (const auto* entry = SelectedEntry(state)) {
    const std::wstring joined = JoinTagsComma(VisibleHistoryTags(*entry));
    SetWindowTextW(state.tagsEdit, joined.c_str());
  } else {
    SetWindowTextW(state.tagsEdit, L"");
  }
  state.updatingEdits = false;
}

void UpdateLayout(HistoryWindowState& state) {
  if (!state.window || !IsWindow(state.window)) return;
  RECT client{};
  GetClientRect(state.window, &client);
  state.logicalW = std::max(320.0f, static_cast<float>(RectWidth(client)) / state.scale);
  state.logicalH = std::max(320.0f, static_cast<float>(RectHeight(client)) / state.scale);

  // Header Row 1 right-to-left controls
  const float row1Y = 14.0f;
  const float btnH = 30.0f;
  float rightX = state.logicalW - 16.0f;

  const std::wstring clearLabel = std::wstring(TrDual(L"Clear", L"清空"));
  const float clearW = std::max(64.0f, std::ceil(MeasureTextWidthPx(clearLabel, 11.5f)) + 30.0f);
  rightX -= clearW;
  state.btnClearAllRect = Gdiplus::RectF(rightX, row1Y, clearW, btnH);
  rightX -= 8.0f;

  const std::wstring folderLabel = std::wstring(Tr(StrId::HistoryOpenFolder));
  const float folderW = std::max(96.0f, std::ceil(MeasureTextWidthPx(folderLabel, 11.5f)) + 34.0f);
  rightX -= folderW;
  state.btnOpenFolderRect = Gdiplus::RectF(rightX, row1Y, folderW, btnH);
  rightX -= 8.0f;

  const float inspToggleW = 34.0f;
  rightX -= inspToggleW;
  state.btnToggleInspectorRect = Gdiplus::RectF(rightX, row1Y, inspToggleW, btnH);
  rightX -= 10.0f;

  const float titleReserved = 290.0f;
  const float searchW = std::clamp(rightX - titleReserved, 160.0f, 300.0f);
  state.searchBoxRect = Gdiplus::RectF(rightX - searchW, row1Y, searchW, btnH);
  state.searchClearRect = Gdiplus::RectF(state.searchBoxRect.GetRight() - 24.0f, row1Y + 5.0f, 20.0f, 20.0f);

  RebuildChips(state);

  // Main split area
  const float bodyTop = kHeaderHeight;
  const float bodyBottom = state.logicalH - kStatusBarHeight;
  const float bodyH = std::max(100.0f, bodyBottom - bodyTop);
  const float inspW = state.inspectorOpen ? kInspectorWidth : 0.0f;
  const float gridTotalW = std::max(240.0f, state.logicalW - inspW);

  state.gridViewport = Gdiplus::RectF(0.0f, bodyTop, gridTotalW - kScrollbarWidth, bodyH);
  state.scrollbarTrack = Gdiplus::RectF(gridTotalW - kScrollbarWidth, bodyTop + 6.0f,
                                        kScrollbarWidth - 2.0f, std::max(24.0f, bodyH - 12.0f));

  const float gridInnerW = std::max(180.0f, state.gridViewport.Width - kGridPadding * 2.0f);
  state.gridCols = std::max(1, static_cast<int>((gridInnerW + kCardGap) / (kCardTargetWidth + kCardGap)));
  state.cardWidth = (gridInnerW - (state.gridCols - 1) * kCardGap) / static_cast<float>(state.gridCols);

  const int totalRows = state.entries.empty()
      ? 0
      : (static_cast<int>(state.entries.size()) + state.gridCols - 1) / state.gridCols;
  state.contentHeight = totalRows > 0
      ? kGridPadding * 2.0f + totalRows * kCardHeight + (totalRows - 1) * kCardGap
      : 0.0f;
  state.maxScrollY = std::max(0.0f, state.contentHeight - state.gridViewport.Height);
  state.scrollY = std::clamp(state.scrollY, 0.0f, state.maxScrollY);

  if (state.maxScrollY > 0.5f) {
    const float ratio = state.gridViewport.Height / state.contentHeight;
    const float thumbH = std::clamp(state.scrollbarTrack.Height * ratio, 28.0f, state.scrollbarTrack.Height);
    const float travel = state.scrollbarTrack.Height - thumbH;
    const float thumbY = state.scrollbarTrack.Y + (state.scrollY / state.maxScrollY) * travel;
    state.scrollbarThumb = Gdiplus::RectF(state.scrollbarTrack.X + 1.0f, thumbY,
                                          state.scrollbarTrack.Width - 2.0f, thumbH);
  } else {
    state.scrollbarThumb = {};
  }

  // Inspector layout
  state.inspectorButtons.clear();
  state.inspCloseRect = {};
  state.inspStarRect = {};
  state.inspPreviewRect = {};
  state.inspTagsBoxRect = {};
  state.inspQrBoxRect = {};
  state.inspOcrBoxRect = {};

  if (state.inspectorOpen) {
    state.inspectorRect = Gdiplus::RectF(gridTotalW, bodyTop, inspW, bodyH);
    const float padX = 14.0f;
    const float ix = state.inspectorRect.X + padX;
    const float iw = inspW - padX * 2.0f;

    state.inspCloseRect = Gdiplus::RectF(state.inspectorRect.GetRight() - 32.0f, bodyTop + 10.0f, 22.0f, 22.0f);
    state.inspStarRect = Gdiplus::RectF(state.inspectorRect.GetRight() - 58.0f, bodyTop + 10.0f, 22.0f, 22.0f);

    if (const auto* entry = SelectedEntry(state)) {
      float cursorY = bodyTop + 42.0f - state.inspectorScrollY;
      const float previewH = 136.0f;
      state.inspPreviewRect = Gdiplus::RectF(ix, cursorY, iw, previewH);
      cursorY += previewH + 12.0f;

      // 5 metadata rows (20px each)
      cursorY += 5.0f * 20.0f + 10.0f;

      // Editable tags section
      cursorY += 18.0f;  // "Tags" label
      state.inspTagsBoxRect = Gdiplus::RectF(ix, cursorY, iw, 28.0f);
      cursorY += 28.0f + 12.0f;

      // QR payload banner (if detected)
      const std::wstring qr = ExtractHistoryQrPayload(*entry);
      if (!qr.empty()) {
        state.inspQrBoxRect = Gdiplus::RectF(ix, cursorY, iw, 54.0f);
        if (IsHttpUrl(qr)) {
          state.inspectorButtons.push_back(InspectorButton{
              InspectorBtnId::CopyQr,
              Gdiplus::RectF(ix + iw - 114.0f, cursorY + 26.0f, 52.0f, 22.0f),
              UiIcon::Copy, std::wstring(Tr(StrId::ActionCopy)), false, false});
          state.inspectorButtons.push_back(InspectorButton{
              InspectorBtnId::OpenQr,
              Gdiplus::RectF(ix + iw - 58.0f, cursorY + 26.0f, 52.0f, 22.0f),
              UiIcon::ChevronRight, std::wstring(TrDual(L"Open", L"打开")), true, false});
        } else {
          state.inspectorButtons.push_back(InspectorButton{
              InspectorBtnId::CopyQr,
              Gdiplus::RectF(ix + iw - 66.0f, cursorY + 26.0f, 60.0f, 22.0f),
              UiIcon::Copy, std::wstring(Tr(StrId::ActionCopy)), false, false});
        }
        cursorY += 54.0f + 10.0f;
      }

      // OCR text snippet box (if present)
      if (!entry->ocrText.empty()) {
        state.inspOcrBoxRect = Gdiplus::RectF(ix, cursorY, iw, 72.0f);
        state.inspectorButtons.push_back(InspectorButton{
            InspectorBtnId::CopyOcr,
            Gdiplus::RectF(ix + iw - 66.0f, cursorY + 4.0f, 60.0f, 20.0f),
            UiIcon::Copy, std::wstring(Tr(StrId::ActionCopy)), false, false});
        cursorY += 72.0f + 12.0f;
      }

      // Action buttons
      const float gap = 8.0f;
      const float halfW = (iw - gap) * 0.5f;
      const float actH = 30.0f;

      state.inspectorButtons.push_back(InspectorButton{
          InspectorBtnId::CopyImage, Gdiplus::RectF(ix, cursorY, iw, 32.0f),
          UiIcon::Copy, std::wstring(Tr(StrId::ActionCopyImage)), true, false});
      cursorY += 32.0f + gap;

      state.inspectorButtons.push_back(InspectorButton{
          InspectorBtnId::Pin, Gdiplus::RectF(ix, cursorY, halfW, actH),
          UiIcon::Pin, std::wstring(Tr(StrId::ActionPin)), false, false});
      state.inspectorButtons.push_back(InspectorButton{
          InspectorBtnId::Annotate, Gdiplus::RectF(ix + halfW + gap, cursorY, halfW, actH),
          UiIcon::EditStage, std::wstring(Tr(StrId::ActionAnnotate)), false, false});
      cursorY += actH + gap;

      state.inspectorButtons.push_back(InspectorButton{
          InspectorBtnId::Beautify, Gdiplus::RectF(ix, cursorY, halfW, actH),
          UiIcon::Beautify, std::wstring(Tr(StrId::ActionBeautify)), false, false});
      state.inspectorButtons.push_back(InspectorButton{
          InspectorBtnId::OcrAi, Gdiplus::RectF(ix + halfW + gap, cursorY, halfW, actH),
          UiIcon::Ocr, std::wstring(TrDual(L"OCR / AI ▾", L"取字 / AI ▾")), false, false});
      cursorY += actH + gap;

      state.inspectorButtons.push_back(InspectorButton{
          InspectorBtnId::CopyAs, Gdiplus::RectF(ix, cursorY, halfW, actH),
          UiIcon::CopyAs, std::wstring(Tr(StrId::ActionCopyAs)) + L" ▾", false, false});
      state.inspectorButtons.push_back(InspectorButton{
          InspectorBtnId::Reveal, Gdiplus::RectF(ix + halfW + gap, cursorY, halfW, actH),
          UiIcon::Folder, std::wstring(TrDual(L"Reveal", L"定位文件")), false, false});
      cursorY += actH + gap;

      state.inspectorButtons.push_back(InspectorButton{
          InspectorBtnId::Delete, Gdiplus::RectF(ix, cursorY, iw, 28.0f),
          UiIcon::Trash, std::wstring(TrDual(L"Delete", L"删除记录")), false, true});
      cursorY += 28.0f + 16.0f;

      const float totalInspContent = (cursorY + state.inspectorScrollY) - bodyTop;
      state.inspectorMaxScrollY = std::max(0.0f, totalInspContent - bodyH);
      const float clampedInsp = std::clamp(state.inspectorScrollY, 0.0f, state.inspectorMaxScrollY);
      if (std::abs(clampedInsp - state.inspectorScrollY) > 0.5f) {
        state.inspectorScrollY = clampedInsp;
        UpdateLayout(state);
        return;
      }
    } else {
      state.inspectorScrollY = 0.0f;
      state.inspectorMaxScrollY = 0.0f;
    }
  } else {
    state.inspectorRect = {};
  }

  // Position Win32 child EDIT controls accurately in physical pixels.
  if (state.searchEdit && IsWindow(state.searchEdit)) {
    const float clearReserve = state.searchQuery.empty() ? 8.0f : 26.0f;
    const int ex = ScalePx(state, state.searchBoxRect.X + 28.0f);
    const int ey = ScalePx(state, state.searchBoxRect.Y + 6.0f);
    const int ew = std::max(40, ScalePx(state, state.searchBoxRect.Width - 28.0f - clearReserve));
    const int eh = std::max(16, ScalePx(state, state.searchBoxRect.Height - 12.0f));
    MoveWindow(state.searchEdit, ex, ey, ew, eh, TRUE);
  }

  if (state.tagsEdit && IsWindow(state.tagsEdit)) {
    const bool showTags = state.inspectorOpen && SelectedEntry(state) != nullptr &&
                          state.inspTagsBoxRect.Y >= kHeaderHeight + 36.0f &&
                          state.inspTagsBoxRect.GetBottom() <= state.logicalH - kStatusBarHeight - 2.0f;
    if (showTags) {
      const int tx = ScalePx(state, state.inspTagsBoxRect.X + 8.0f);
      const int ty = ScalePx(state, state.inspTagsBoxRect.Y + 5.0f);
      const int tw = std::max(40, ScalePx(state, state.inspTagsBoxRect.Width - 16.0f));
      const int th = std::max(16, ScalePx(state, state.inspTagsBoxRect.Height - 10.0f));
      MoveWindow(state.tagsEdit, tx, ty, tw, th, TRUE);
      if (!IsWindowVisible(state.tagsEdit)) ShowWindow(state.tagsEdit, SW_SHOW);
    } else {
      if (IsWindowVisible(state.tagsEdit)) ShowWindow(state.tagsEdit, SW_HIDE);
    }
  }
}

void EnsureSelectionVisible(HistoryWindowState& state) {
  if (state.selectedIndex < 0 || state.entries.empty()) return;
  const int row = state.selectedIndex / state.gridCols;
  const float cardTop = kGridPadding + row * (kCardHeight + kCardGap);
  const float cardBottom = cardTop + kCardHeight;
  if (cardTop < state.scrollY + kGridPadding * 0.5f) {
    state.scrollY = std::max(0.0f, cardTop - kGridPadding);
  } else if (cardBottom > state.scrollY + state.gridViewport.Height - kGridPadding * 0.5f) {
    state.scrollY = std::min(state.maxScrollY, cardBottom - state.gridViewport.Height + kGridPadding);
  }
  UpdateLayout(state);
}

void SelectIndex(HistoryWindowState& state, int index, bool scrollIntoView = true) {
  if (state.entries.empty()) {
    state.selectedIndex = -1;
    state.selectedId.clear();
  } else {
    state.selectedIndex = std::clamp(index, 0, static_cast<int>(state.entries.size()) - 1);
    state.selectedId = state.entries[static_cast<size_t>(state.selectedIndex)].id;
  }
  state.inspectorScrollY = 0.0f;
  SyncTagsEditToSelection(state);
  if (scrollIntoView) EnsureSelectionVisible(state);
  else UpdateLayout(state);
  if (state.window && IsWindow(state.window)) InvalidateRect(state.window, nullptr, FALSE);
}

HistoryFilter BuildCurrentFilter(const HistoryWindowState& state) {
  HistoryFilter f;
  f.searchQuery = state.searchQuery;
  f.maxResults = 500;
  switch (state.activeChip) {
    case FilterChipKind::Favorites:  f.favoritesOnly = true; break;
    case FilterChipKind::Region:     f.mode = CaptureMode::Region; break;
    case FilterChipKind::Scroll:     f.mode = CaptureMode::Scroll; break;
    case FilterChipKind::Pin:        f.mode = CaptureMode::Pin; break;
    case FilterChipKind::Annotated:  f.annotatedOnly = true; break;
    case FilterChipKind::Translated: f.translatedOnly = true; break;
    case FilterChipKind::Recordings: f.videosOnly = true; break;
    case FilterChipKind::All:
    default: break;
  }
  return f;
}

void ReloadEntries(HistoryWindowState& state, bool preserveSelection = true) {
  if (!state.store) {
    state.entries.clear();
    state.stats = {};
    state.selectedIndex = -1;
    state.selectedId.clear();
    UpdateLayout(state);
    return;
  }

  const std::wstring previousId = preserveSelection ? state.selectedId : std::wstring{};
  const int previousIndex = state.selectedIndex;

  state.entries = state.store->Query(BuildCurrentFilter(state));
  state.stats = state.store->Stats();

  // Invalidate preview cache if selected item was removed or changed.
  if (state.entries.empty()) {
    state.selectedIndex = -1;
    state.selectedId.clear();
    state.previewEntryId.clear();
    state.previewBitmap = {};
  } else {
    int found = -1;
    if (!previousId.empty()) {
      for (size_t i = 0; i < state.entries.size(); ++i) {
        if (state.entries[i].id == previousId) {
          found = static_cast<int>(i);
          break;
        }
      }
    }
    if (found >= 0) {
      state.selectedIndex = found;
      state.selectedId = state.entries[static_cast<size_t>(found)].id;
    } else {
      state.selectedIndex = std::clamp(previousIndex >= 0 ? previousIndex : 0,
                                       0, static_cast<int>(state.entries.size()) - 1);
      state.selectedId = state.entries[static_cast<size_t>(state.selectedIndex)].id;
    }
  }

  SyncTagsEditToSelection(state);
  UpdateLayout(state);
  if (state.window && IsWindow(state.window)) {
    InvalidateRect(state.window, nullptr, FALSE);
  }
}

// ---------------------------------------------------------------------------
// Actions & Callbacks
// ---------------------------------------------------------------------------

void CommitTagsFromEdit(HistoryWindowState& state) {
  if (!state.store || !state.tagsEdit || !IsWindow(state.tagsEdit)) return;
  const auto* entry = SelectedEntry(state);
  if (!entry) return;

  const int len = GetWindowTextLengthW(state.tagsEdit);
  std::wstring raw(static_cast<size_t>(std::max(0, len)) + 1, L'\0');
  GetWindowTextW(state.tagsEdit, raw.data(), len + 1);
  raw.resize(static_cast<size_t>(std::max(0, len)));

  auto newTags = SplitTagsComma(raw);
  const std::wstring existingQr = ExtractHistoryQrPayload(*entry);
  if (!existingQr.empty()) {
    newTags.push_back(L"qr:" + existingQr);
  }

  // Only persist if actually changed.
  const auto oldVisible = VisibleHistoryTags(*entry);
  const auto newVisible = SplitTagsComma(raw);
  if (oldVisible == newVisible) return;

  if (state.store->SetTags(entry->id, std::move(newTags))) {
    ReloadEntries(state, true);
    SetStatusMessage(state, std::wstring(TrDual(L"Tags saved", L"标签已保存")));
  }
}

void PerformCopyImage(HistoryWindowState& state, const HistoryEntry& entry) {
  if (state.callbacks.onCopyImage) {
    state.callbacks.onCopyImage(entry);
    SetStatusMessage(state, std::wstring(Tr(StrId::PreviewImageCopied)));
    return;
  }
  Image img;
  if (!entry.imagePath.empty() && !entry.isVideo) img = LoadImageFile(entry.imagePath);
  if (img.empty() && !entry.thumbnailPath.empty()) img = LoadImageFile(entry.thumbnailPath);
  if (!img.empty() && CopyImageToClipboard(state.window, img)) {
    SetStatusMessage(state, std::wstring(Tr(StrId::PreviewImageCopied)));
  } else {
    SetStatusMessage(state, std::wstring(TrDual(L"Could not copy image", L"无法复制图片")), true);
  }
}

void PerformCopyAs(HistoryWindowState& state, const HistoryEntry& entry, HistoryCopyAsFormat fmt) {
  if (state.callbacks.onCopyAs) {
    state.callbacks.onCopyAs(entry, fmt);
  } else {
    const std::wstring text = FormatHistoryCopyAs(entry, fmt);
    if (text.empty() || !CopyTextToClipboard(state.window, text)) {
      SetStatusMessage(state, std::wstring(TrDual(L"Copy failed", L"复制失败")), true);
      return;
    }
  }
  switch (fmt) {
    case HistoryCopyAsFormat::Path:
      SetStatusMessage(state, std::wstring(Tr(StrId::PreviewPathCopied)));
      break;
    case HistoryCopyAsFormat::WslPath:
      SetStatusMessage(state, std::wstring(Tr(StrId::PreviewWslCopied)));
      break;
    case HistoryCopyAsFormat::Markdown:
      SetStatusMessage(state, std::wstring(Tr(StrId::PreviewMarkdownCopied)));
      break;
    case HistoryCopyAsFormat::Base64DataUri:
      SetStatusMessage(state, std::wstring(Tr(StrId::PreviewBase64Copied)));
      break;
  }
}

void PerformReveal(HistoryWindowState& state, const HistoryEntry& entry) {
  if (state.callbacks.onRevealInExplorer) {
    state.callbacks.onRevealInExplorer(entry);
    return;
  }
  const fs::path target = !entry.imagePath.empty() ? entry.imagePath : entry.thumbnailPath;
  if (!target.empty()) {
    const std::wstring arg = L"/select," + QuoteArg(target.wstring());
    ShellExecuteW(state.window, L"open", L"explorer.exe", arg.c_str(), nullptr, SW_SHOWNORMAL);
  }
}

void PerformOpenFolder(HistoryWindowState& state) {
  if (state.callbacks.onOpenFolder) {
    state.callbacks.onOpenFolder();
    return;
  }
  fs::path folder = state.captureFolder;
  if (folder.empty() && state.store) folder = state.store->StorageDirectory();
  if (!folder.empty()) {
    ShellExecuteW(state.window, L"open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
  }
}

void PerformDeleteEntry(HistoryWindowState& state, const std::wstring& id) {
  if (!state.store || id.empty()) return;
  if (state.store->Remove(id, true)) {
    state.thumbCache.erase(id);
    if (state.previewEntryId == id) {
      state.previewEntryId.clear();
      state.previewBitmap = {};
    }
    ReloadEntries(state, false);
    SetStatusMessage(state, std::wstring(TrDual(L"Capture removed", L"已删除记录")));
  }
}

void PerformClearAll(HistoryWindowState& state) {
  if (!state.store || state.stats.totalItems == 0) return;
  const std::wstring title = std::wstring(Tr(StrId::HistoryTitle));
  const std::wstring prompt = std::wstring(TrDual(
      L"Clear all capture history entries and cached thumbnails? Your saved screenshot files will not be deleted.",
      L"确定清空全部截图历史与缩略图缓存吗？已保存到文件夹的截图原图不会被删除。"));
  if (MessageBoxW(state.window, prompt.c_str(), title.c_str(),
                  MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) == IDYES) {
    state.store->Clear(true);
    state.thumbCache.clear();
    state.previewEntryId.clear();
    state.previewBitmap = {};
    ReloadEntries(state, false);
    SetStatusMessage(state, std::wstring(TrDual(L"History cleared", L"已清空历史记录")));
  }
}

void PerformToggleFavorite(HistoryWindowState& state, const std::wstring& id) {
  if (!state.store || id.empty()) return;
  if (state.store->ToggleFavorite(id)) {
    ReloadEntries(state, true);
  }
}

void DispatchContextCommand(HistoryWindowState& state, UINT cmd, const HistoryEntry& entry) {
  switch (cmd) {
    case CmdCopyImage:
      PerformCopyImage(state, entry);
      break;
    case CmdPin:
      if (state.callbacks.onRePin) state.callbacks.onRePin(entry);
      else SetStatusMessage(state, std::wstring(TrDual(L"Pin action ready", L"贴屏回调未连接")));
      break;
    case CmdAnnotate:
      if (state.callbacks.onReEdit) state.callbacks.onReEdit(entry);
      else SetStatusMessage(state, std::wstring(TrDual(L"Annotate action ready", L"标注回调未连接")));
      break;
    case CmdBeautify:
      if (state.callbacks.onBeautify) state.callbacks.onBeautify(entry);
      else SetStatusMessage(state, std::wstring(TrDual(L"Beautify action ready", L"美化回调未连接")));
      break;
    case CmdOcr:
      if (state.callbacks.onRunOcr) state.callbacks.onRunOcr(entry);
      else SetStatusMessage(state, std::wstring(TrDual(L"OCR action ready", L"取字回调未连接")));
      break;
    case CmdAiVision:
      if (state.callbacks.onRunAi) state.callbacks.onRunAi(entry);
      else SetStatusMessage(state, std::wstring(TrDual(L"AI Vision action ready", L"AI 识图回调未连接")));
      break;
    case CmdCopyPath:
      PerformCopyAs(state, entry, HistoryCopyAsFormat::Path);
      break;
    case CmdCopyWsl:
      PerformCopyAs(state, entry, HistoryCopyAsFormat::WslPath);
      break;
    case CmdCopyMarkdown:
      PerformCopyAs(state, entry, HistoryCopyAsFormat::Markdown);
      break;
    case CmdCopyBase64:
      PerformCopyAs(state, entry, HistoryCopyAsFormat::Base64DataUri);
      break;
    case CmdToggleFavorite:
      PerformToggleFavorite(state, entry.id);
      break;
    case CmdReveal:
      PerformReveal(state, entry);
      break;
    case CmdDelete:
      PerformDeleteEntry(state, entry.id);
      break;
    default:
      break;
  }
}

void ShowCopyAsGlassMenu(HistoryWindowState& state, const HistoryEntry& entry, POINT screenPt) {
  const HistoryEntry entryCopy = entry;
  std::vector<GlassMenuItem> items;
  items.push_back(GlassMenuItem{CmdCopyPath, UiIcon::Copy, true,
                                std::wstring(Tr(StrId::ActionCopyPath)), {}, false, false, false, true, {}, {}});
  items.push_back(GlassMenuItem{CmdCopyWsl, UiIcon::CopyAs, true,
                                std::wstring(Tr(StrId::ActionCopyWslPath)), {}, false, false, false, true, {}, {}});
  items.push_back(GlassMenuItem{CmdCopyMarkdown, UiIcon::Text, true,
                                std::wstring(Tr(StrId::ActionCopyMarkdown)), {}, false, false, false, true, {}, {}});
  items.push_back(GlassMenuItem{CmdCopyBase64, UiIcon::Sparkles, true,
                                std::wstring(Tr(StrId::ActionCopyBase64)), {}, false, false, false, true, {}, {}});

  GlassMenuOptions opts;
  opts.minWidth = 216;
  opts.onCommand = [&state, entryCopy](UINT cmd) {
    if (g_historyState == &state) {
      DispatchContextCommand(state, cmd, entryCopy);
    }
  };
  ShowGlassContextMenu(state.instance, state.window, screenPt, std::move(items), std::move(opts));
}

void ShowOcrAiGlassMenu(HistoryWindowState& state, const HistoryEntry& entry, POINT screenPt) {
  const HistoryEntry entryCopy = entry;
  std::vector<GlassMenuItem> items;
  items.push_back(GlassMenuItem{CmdOcr, UiIcon::Ocr, true,
                                std::wstring(Tr(StrId::ActionOcr)), L"O", false, false, false, true, {}, {}});
  items.push_back(GlassMenuItem{CmdAiVision, UiIcon::Sparkles, true,
                                std::wstring(Tr(StrId::ActionAiVision)), {}, false, false, false, true, {}, {}});

  GlassMenuOptions opts;
  opts.minWidth = 196;
  opts.onCommand = [&state, entryCopy](UINT cmd) {
    if (g_historyState == &state) {
      DispatchContextCommand(state, cmd, entryCopy);
    }
  };
  ShowGlassContextMenu(state.instance, state.window, screenPt, std::move(items), std::move(opts));
}

void ShowCardContextMenu(HistoryWindowState& state, const HistoryEntry& entry, POINT screenPt) {
  const HistoryEntry entryCopy = entry;
  std::vector<GlassMenuItem> copyAsChildren;
  copyAsChildren.push_back(GlassMenuItem{CmdCopyPath, UiIcon::Copy, true,
                                         std::wstring(Tr(StrId::ActionCopyPath)), {}, false, false, false, true, {}, {}});
  copyAsChildren.push_back(GlassMenuItem{CmdCopyWsl, UiIcon::CopyAs, true,
                                         std::wstring(Tr(StrId::ActionCopyWslPath)), {}, false, false, false, true, {}, {}});
  copyAsChildren.push_back(GlassMenuItem{CmdCopyMarkdown, UiIcon::Text, true,
                                         std::wstring(Tr(StrId::ActionCopyMarkdown)), {}, false, false, false, true, {}, {}});
  copyAsChildren.push_back(GlassMenuItem{CmdCopyBase64, UiIcon::Sparkles, true,
                                         std::wstring(Tr(StrId::ActionCopyBase64)), {}, false, false, false, true, {}, {}});

  std::vector<GlassMenuItem> items;
  items.push_back(GlassMenuItem{CmdCopyImage, UiIcon::Copy, true,
                                std::wstring(Tr(StrId::ActionCopyImage)), L"Enter", false, true, false, true, {}, {}});
  items.push_back(GlassMenuItem{CmdPin, UiIcon::Pin, true,
                                std::wstring(Tr(StrId::ActionPin)), L"P", false, false, false, true, {}, {}});
  items.push_back(GlassMenuItem{CmdAnnotate, UiIcon::EditStage, true,
                                std::wstring(Tr(StrId::ActionAnnotate)), L"E", false, false, false, true, {}, {}});
  items.push_back(GlassMenuItem{CmdBeautify, UiIcon::Beautify, true,
                                std::wstring(Tr(StrId::ActionBeautify)), L"B", false, false, false, true, {}, {}});
  items.push_back(GlassMenuItem{0, UiIcon::Region, false, {}, {}, true, false, false, true, {}, {}});
  items.push_back(GlassMenuItem{CmdOcr, UiIcon::Ocr, true,
                                std::wstring(Tr(StrId::ActionOcr)), L"O", false, false, false, true, {}, {}});
  items.push_back(GlassMenuItem{CmdAiVision, UiIcon::Sparkles, true,
                                std::wstring(Tr(StrId::ActionAiVision)), {}, false, false, false, true, {}, {}});
  items.push_back(GlassMenuItem{0, UiIcon::CopyAs, true,
                                std::wstring(Tr(StrId::ActionCopyAs)), {}, false, false, false, true, {},
                                std::move(copyAsChildren)});
  items.push_back(GlassMenuItem{0, UiIcon::Region, false, {}, {}, true, false, false, true, {}, {}});
  items.push_back(GlassMenuItem{CmdToggleFavorite, entry.favorite ? UiIcon::StarFilled : UiIcon::Star, true,
                                std::wstring(TrDual(entry.favorite ? L"Remove Favorite" : L"Add to Favorites",
                                                    entry.favorite ? L"取消收藏" : L"收藏截图")),
                                L"F", false, false, entry.favorite, true, {}, {}});
  items.push_back(GlassMenuItem{CmdReveal, UiIcon::Folder, true,
                                std::wstring(TrDual(L"Reveal in Explorer", L"在资源管理器中显示")),
                                {}, false, false, false, true, {}, {}});
  items.push_back(GlassMenuItem{0, UiIcon::Region, false, {}, {}, true, false, false, true, {}, {}});
  items.push_back(GlassMenuItem{CmdDelete, UiIcon::Trash, true,
                                std::wstring(TrDual(L"Delete", L"删除记录")),
                                L"Del", false, false, false, true, {}, {}});

  GlassMenuOptions opts;
  opts.minWidth = 236;
  opts.onCommand = [&state, entryCopy](UINT cmd) {
    if (g_historyState == &state) {
      DispatchContextCommand(state, cmd, entryCopy);
    }
  };
  ShowGlassContextMenu(state.instance, state.window, screenPt, std::move(items), std::move(opts));
}

// ---------------------------------------------------------------------------
// Painting (Double-Buffered GDI+ Win11 Glass Gallery)
// ---------------------------------------------------------------------------

void DrawHeaderButton(Gdiplus::Graphics& g,
                      const Gdiplus::RectF& r,
                      UiIcon icon,
                      std::wstring_view label,
                      bool hovered,
                      bool active,
                      bool danger) {
  const auto& theme = CurrentTheme();
  auto path = CreateThemePath(r, theme.buttonRadius, theme.chamfered);
  Gdiplus::Color fill = theme.surfaceCard;
  Gdiplus::Color border = theme.borderSubtle;
  Gdiplus::Color fg = theme.textSecondary;

  if (danger && hovered) {
    fill = Gdiplus::Color(44, theme.semanticDanger.GetR(), theme.semanticDanger.GetG(), theme.semanticDanger.GetB());
    border = theme.semanticDanger;
    fg = theme.semanticDanger;
  } else if (active) {
    fill = theme.surfaceActive;
    border = theme.accentBorder;
    fg = theme.textAccent;
  } else if (hovered) {
    fill = theme.surfaceHover;
    border = theme.borderStrong;
    fg = theme.textPrimary;
  }

  Gdiplus::SolidBrush fillBr(fill);
  g.FillPath(&fillBr, path.get());
  Gdiplus::Pen borderPen(border, 1.0f);
  g.DrawPath(&borderPen, path.get());

  if (label.empty()) {
    DrawUiIcon(g, icon, Gdiplus::RectF(r.X + (r.Width - 15.0f) * 0.5f, r.Y + (r.Height - 15.0f) * 0.5f, 15.0f, 15.0f),
               fg, 1.4f);
  } else {
    DrawUiIcon(g, icon, Gdiplus::RectF(r.X + 9.0f, r.Y + (r.Height - 14.0f) * 0.5f, 14.0f, 14.0f), fg, 1.35f);
    DrawTextSingleLine(g, label, Gdiplus::RectF(r.X + 27.0f, r.Y, r.Width - 33.0f, r.Height),
                       11.5f, fg, Gdiplus::FontStyleRegular, Gdiplus::StringAlignmentNear);
  }
}

void PaintHeader(Gdiplus::Graphics& g, HistoryWindowState& state) {
  const auto& theme = CurrentTheme();

  // Header glass band
  Gdiplus::SolidBrush headerBg(Gdiplus::Color(theme.isLight ? 160 : 120,
                                              theme.surfaceElevated.GetR(),
                                              theme.surfaceElevated.GetG(),
                                              theme.surfaceElevated.GetB()));
  g.FillRectangle(&headerBg, 0.0f, 0.0f, state.logicalW, kHeaderHeight);

  // Top specular hairline
  Gdiplus::Pen topShine(theme.topShineColor, 1.0f);
  g.DrawLine(&topShine, 0.0f, 0.5f, state.logicalW, 0.5f);

  // Brand mark + Title
  DrawBrandMark(g, Gdiplus::RectF(16.0f, 15.0f, 28.0f, 28.0f), theme);
  const std::wstring title = std::wstring(Tr(StrId::HistoryTitle));
  const float titleW = std::min(165.0f, MeasureTextWidthPx(title, 15.5f, true) + 8.0f);
  DrawTextSingleLine(g, title, Gdiplus::RectF(52.0f, 14.0f, titleW, 30.0f),
                     15.5f, theme.textPrimary, Gdiplus::FontStyleBold);

  // Count + Size pill
  wchar_t statBuf[64]{};
  swprintf_s(statBuf, L"%zu · %s", state.stats.totalItems,
             FormatByteSize(state.stats.totalBytes).c_str());
  const std::wstring statPill(statBuf);
  const float pillW = std::clamp(MeasureTextWidthPx(statPill, 10.5f) + 18.0f, 70.0f, 150.0f);
  const Gdiplus::RectF pillRect(52.0f + titleW + 8.0f, 18.0f, pillW, 22.0f);
  if (pillRect.GetRight() + 10.0f < state.searchBoxRect.X) {
    auto pillPath = CreateThemePath(pillRect, 11.0f, theme.chamfered);
    Gdiplus::SolidBrush pillBr(theme.surfaceCard);
    g.FillPath(&pillBr, pillPath.get());
    Gdiplus::Pen pillPen(theme.borderSubtle, 1.0f);
    g.DrawPath(&pillPen, pillPath.get());
    DrawTextSingleLine(g, statPill, pillRect, 10.5f, theme.textMuted,
                       Gdiplus::FontStyleRegular, Gdiplus::StringAlignmentCenter, MonoFontFamily());
  }

  // Live Search Pill Frame
  const bool searchFocused = (GetFocus() == state.searchEdit);
  auto searchPath = CreateThemePath(state.searchBoxRect, theme.buttonRadius, theme.chamfered);
  Gdiplus::SolidBrush searchBg(theme.surfaceInput);
  g.FillPath(&searchBg, searchPath.get());
  Gdiplus::Pen searchPen(searchFocused ? theme.accentPrimary : theme.borderSubtle,
                         searchFocused ? 1.5f : 1.0f);
  g.DrawPath(&searchPen, searchPath.get());
  DrawUiIcon(g, UiIcon::Search,
             Gdiplus::RectF(state.searchBoxRect.X + 9.0f, state.searchBoxRect.Y + 8.0f, 14.0f, 14.0f),
             searchFocused ? theme.textAccent : theme.textMuted, 1.4f);

  if (!state.searchQuery.empty()) {
    const bool hoverClear = (state.hoverHeaderBtn == HeaderBtnId::SearchClear);
    if (hoverClear) {
      Gdiplus::SolidBrush cb(theme.surfaceHover);
      g.FillEllipse(&cb, state.searchClearRect);
    }
    DrawUiIcon(g, UiIcon::Close,
               Gdiplus::RectF(state.searchClearRect.X + 4.0f, state.searchClearRect.Y + 4.0f, 12.0f, 12.0f),
               hoverClear ? theme.textPrimary : theme.textMuted, 1.4f);
  }

  // Right header buttons
  DrawHeaderButton(g, state.btnToggleInspectorRect, UiIcon::Sliders, L"",
                   state.hoverHeaderBtn == HeaderBtnId::ToggleInspector, state.inspectorOpen, false);
  DrawHeaderButton(g, state.btnOpenFolderRect, UiIcon::Folder, Tr(StrId::HistoryOpenFolder),
                   state.hoverHeaderBtn == HeaderBtnId::OpenFolder, false, false);
  DrawHeaderButton(g, state.btnClearAllRect, UiIcon::Trash, TrDual(L"Clear", L"清空"),
                   state.hoverHeaderBtn == HeaderBtnId::ClearAll, false, true);

  // Filter Chips Row 2
  for (size_t i = 0; i < state.chips.size(); ++i) {
    const auto& chip = state.chips[i];
    if (chip.rect.GetRight() > state.logicalW - 12.0f) break;
    const bool active = (chip.kind == state.activeChip);
    const bool hovered = (state.hoverChipIndex == static_cast<int>(i));

    auto chipPath = CreateThemePath(chip.rect, 14.0f, theme.chamfered);
    if (active) {
      Gdiplus::SolidBrush fill(theme.accentPrimary);
      g.FillPath(&fill, chipPath.get());
    } else {
      Gdiplus::SolidBrush fill(hovered ? theme.surfaceHover : theme.surfaceCard);
      g.FillPath(&fill, chipPath.get());
      Gdiplus::Pen border(hovered ? theme.borderStrong : theme.borderSubtle, 1.0f);
      g.DrawPath(&border, chipPath.get());
    }

    const Gdiplus::Color textColor = active ? theme.textOnAccent
                                            : (hovered ? theme.textPrimary : theme.textSecondary);
    if (chip.hasStarIcon) {
      const Gdiplus::Color starCol = active ? theme.textOnAccent : theme.semanticWarning;
      DrawUiIcon(g, UiIcon::StarFilled,
                 Gdiplus::RectF(chip.rect.X + 9.0f, chip.rect.Y + 7.5f, 13.0f, 13.0f), starCol, 1.3f);
      DrawTextSingleLine(g, chip.label,
                         Gdiplus::RectF(chip.rect.X + 25.0f, chip.rect.Y, chip.rect.Width - 33.0f, chip.rect.Height),
                         11.5f, textColor, active ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular);
    } else {
      DrawTextSingleLine(g, chip.label, chip.rect, 11.5f, textColor,
                         active ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular,
                         Gdiplus::StringAlignmentCenter);
    }
  }

  Gdiplus::Pen divider(theme.borderSubtle, 1.0f);
  g.DrawLine(&divider, 0.0f, kHeaderHeight - 0.5f, state.logicalW, kHeaderHeight - 0.5f);
}

void PaintCard(Gdiplus::Graphics& g, HistoryWindowState& state, int index) {
  const auto& theme = CurrentTheme();
  const auto& entry = state.entries[static_cast<size_t>(index)];
  const Gdiplus::RectF card = CardRectAt(state, index);
  const bool selected = (index == state.selectedIndex);
  const bool hovered = (index == state.hoverCardIndex);
  const float cardRadius = std::min(theme.panelRadius, 12.0f);

  // Card surface
  auto cardPath = CreateThemePath(card, cardRadius, theme.chamfered);
  Gdiplus::SolidBrush cardBg(selected ? theme.surfaceElevated : theme.surfaceCard);
  g.FillPath(&cardBg, cardPath.get());

  if (selected) {
    Gdiplus::SolidBrush tint(Gdiplus::Color(theme.isLight ? 24 : 34,
                                            theme.accentPrimary.GetR(),
                                            theme.accentPrimary.GetG(),
                                            theme.accentPrimary.GetB()));
    g.FillPath(&tint, cardPath.get());
  }

  // Thumbnail stage clipped to rounded rect
  const Gdiplus::RectF stage(card.X + 6.0f, card.Y + 6.0f, card.Width - 12.0f, kCardThumbHeight - 8.0f);
  {
    const Gdiplus::GraphicsState saved = g.Save();
    auto stagePath = CreateThemePath(stage, std::max(4.0f, cardRadius - 4.0f), theme.chamfered);
    g.SetClip(stagePath.get(), Gdiplus::CombineModeIntersect);

    Gdiplus::SolidBrush well(theme.surfaceInput);
    g.FillRectangle(&well, stage);

    if (Gdiplus::Bitmap* bmp = GetThumbnailBitmap(state, entry)) {
      DrawBitmapContain(g, bmp, stage, 3.0f);
    } else {
      DrawUiIcon(g, entry.isVideo ? UiIcon::Record : UiIcon::Region,
                 Gdiplus::RectF(stage.X + (stage.Width - 28.0f) * 0.5f,
                                stage.Y + (stage.Height - 28.0f) * 0.5f, 28.0f, 28.0f),
                 theme.textMuted, 1.5f);
    }

    // Video Play Indicator
    if (entry.isVideo) {
      const Gdiplus::RectF playBadge(stage.X + 8.0f, stage.GetBottom() - 28.0f, 22.0f, 22.0f);
      Gdiplus::SolidBrush playBg(Gdiplus::Color(190, 12, 16, 24));
      g.FillEllipse(&playBg, playBadge);
      DrawUiIcon(g, UiIcon::Play,
                 Gdiplus::RectF(playBadge.X + 5.0f, playBadge.Y + 4.5f, 13.0f, 13.0f),
                 Gdiplus::Color(255, 255, 255, 255), 1.4f);
    }

    // Top-Left Mode Badge Pill
    const std::wstring modeText = entry.isVideo ? HistoryFormatLabel(entry) : HistoryModeLabel(entry.mode);
    const float badgeW = std::clamp(MeasureTextWidthPx(modeText, 10.0f, true) + 14.0f, 38.0f, 92.0f);
    const Gdiplus::RectF badgeRect(stage.X + 6.0f, stage.Y + 6.0f, badgeW, 19.0f);
    auto badgePath = CreateThemePath(badgeRect, 9.5f, theme.chamfered);
    Gdiplus::SolidBrush badgeBg(Gdiplus::Color(196, 14, 18, 28));
    g.FillPath(&badgeBg, badgePath.get());
    DrawTextSingleLine(g, modeText, badgeRect, 10.0f, Gdiplus::Color(255, 244, 248, 255),
                       Gdiplus::FontStyleBold, Gdiplus::StringAlignmentCenter);

    // Subtle indicator pills for Annotated / Translated / OCR / QR
    float dotX = badgeRect.GetRight() + 5.0f;
    if (entry.annotated) {
      Gdiplus::SolidBrush dot(theme.accentPrimary);
      g.FillEllipse(&dot, dotX, stage.Y + 12.0f, 6.0f, 6.0f);
      dotX += 9.0f;
    }
    if (entry.translated) {
      Gdiplus::SolidBrush dot(theme.accentSecondary);
      g.FillEllipse(&dot, dotX, stage.Y + 12.0f, 6.0f, 6.0f);
      dotX += 9.0f;
    }
    if (!entry.ocrText.empty() || !ExtractHistoryQrPayload(entry).empty()) {
      Gdiplus::SolidBrush dot(theme.semanticSuccess);
      g.FillEllipse(&dot, dotX, stage.Y + 12.0f, 6.0f, 6.0f);
    }

    // Top-Right Favorite Star Toggle
    if (entry.favorite || hovered) {
      const Gdiplus::RectF starRect = CardStarRect(card);
      const bool starHovered = hovered && state.hoverCardStar;
      Gdiplus::SolidBrush starBg(Gdiplus::Color(starHovered ? 225 : 175, 14, 18, 28));
      g.FillEllipse(&starBg, starRect);
      DrawUiIcon(g, entry.favorite ? UiIcon::StarFilled : UiIcon::Star,
                 Gdiplus::RectF(starRect.X + 4.0f, starRect.Y + 4.0f, 14.0f, 14.0f),
                 entry.favorite ? theme.semanticWarning : Gdiplus::Color(235, 235, 242, 255), 1.4f);
    }

    // Smooth Hover Quick-Action Strip (Copy, Pin, Edit, Beautify, Delete)
    if (hovered) {
      constexpr UiIcon icons[] = {
          UiIcon::Copy, UiIcon::Pin, UiIcon::EditStage, UiIcon::Beautify, UiIcon::Trash};
      const Gdiplus::RectF firstBtn = CardQuickActionRect(card, 0);
      const Gdiplus::RectF lastBtn = CardQuickActionRect(card, static_cast<int>(QuickAction::Count) - 1);
      const Gdiplus::RectF stripRect(firstBtn.X - 5.0f, firstBtn.Y - 4.0f,
                                     lastBtn.GetRight() - firstBtn.X + 10.0f, firstBtn.Height + 8.0f);
      auto stripPath = CreateThemePath(stripRect, 10.0f, theme.chamfered);
      Gdiplus::SolidBrush stripBg(Gdiplus::Color(224, 14, 18, 28));
      g.FillPath(&stripBg, stripPath.get());
      Gdiplus::Pen stripPen(Gdiplus::Color(90, 255, 255, 255), 1.0f);
      g.DrawPath(&stripPen, stripPath.get());

      for (int a = 0; a < static_cast<int>(QuickAction::Count); ++a) {
        const Gdiplus::RectF br = CardQuickActionRect(card, a);
        const bool btnHov = (state.hoverQuickAction == a);
        const bool isDel = (a == static_cast<int>(QuickAction::Delete));
        if (btnHov) {
          auto bp = CreateThemePath(br, 6.0f, theme.chamfered);
          Gdiplus::SolidBrush bfill(isDel
              ? Gdiplus::Color(215, theme.semanticDanger.GetR(), theme.semanticDanger.GetG(), theme.semanticDanger.GetB())
              : theme.accentPrimary);
          g.FillPath(&bfill, bp.get());
        }
        const Gdiplus::Color icCol = btnHov
            ? (isDel ? Gdiplus::Color(255, 255, 255, 255) : theme.textOnAccent)
            : Gdiplus::Color(240, 236, 242, 255);
        DrawUiIcon(g, icons[a],
                   Gdiplus::RectF(br.X + 4.5f, br.Y + 4.5f, 15.0f, 15.0f), icCol, 1.45f);
      }
    }

    g.Restore(saved);
  }

  // Metadata Footer
  const float metaTop = card.Y + kCardThumbHeight + 3.0f;
  const std::wstring title = EntryDisplayTitle(entry);
  DrawTextSingleLine(g, title, Gdiplus::RectF(card.X + 10.0f, metaTop, card.Width - 20.0f, 20.0f),
                     12.0f, theme.textPrimary, Gdiplus::FontStyleBold);

  // Row 2: Timestamp + W×H + Format Pill
  const std::wstring fmtLabel = HistoryFormatLabel(entry);
  const float fmtW = std::clamp(MeasureTextWidthPx(fmtLabel, 9.5f, true) + 10.0f, 30.0f, 44.0f);
  const Gdiplus::RectF fmtRect(card.GetRight() - 10.0f - fmtW, metaTop + 26.0f, fmtW, 17.0f);
  auto fmtPath = CreateThemePath(fmtRect, 4.0f, theme.chamfered);
  Gdiplus::SolidBrush fmtBg(theme.surfaceInput);
  g.FillPath(&fmtBg, fmtPath.get());
  DrawTextSingleLine(g, fmtLabel, fmtRect, 9.5f, theme.textAccent,
                     Gdiplus::FontStyleBold, Gdiplus::StringAlignmentCenter, MonoFontFamily());

  wchar_t dimBuf[32]{};
  swprintf_s(dimBuf, L"%d×%d", entry.width, entry.height);
  const std::wstring dimStr(dimBuf);
  const float dimW = MeasureTextWidthPx(dimStr, 10.0f) + 6.0f;
  const Gdiplus::RectF dimRect(fmtRect.X - dimW - 4.0f, metaTop + 25.0f, dimW, 19.0f);
  DrawTextSingleLine(g, dimStr, dimRect, 10.0f, theme.textMuted,
                     Gdiplus::FontStyleRegular, Gdiplus::StringAlignmentFar, MonoFontFamily());

  const std::wstring tsStr = FormatHistoryTimestamp(entry.timestampUnixMs);
  const float tsAvailW = std::max(20.0f, dimRect.X - (card.X + 10.0f) - 4.0f);
  DrawTextSingleLine(g, tsStr, Gdiplus::RectF(card.X + 10.0f, metaTop + 25.0f, tsAvailW, 19.0f),
                     10.5f, theme.textMuted);

  // Outer Card Border
  Gdiplus::Pen borderPen(selected ? theme.accentPrimary : (hovered ? theme.borderStrong : theme.borderSubtle),
                         selected ? 1.8f : 1.0f);
  g.DrawPath(&borderPen, cardPath.get());
}

void PaintGrid(Gdiplus::Graphics& g, HistoryWindowState& state) {
  const auto& theme = CurrentTheme();
  const Gdiplus::GraphicsState saved = g.Save();
  g.SetClip(Gdiplus::RectF(state.gridViewport.X, state.gridViewport.Y,
                           state.gridViewport.Width + kScrollbarWidth, state.gridViewport.Height));

  if (state.entries.empty()) {
    const float cx = state.gridViewport.X + state.gridViewport.Width * 0.5f;
    const float cy = state.gridViewport.Y + state.gridViewport.Height * 0.46f;
    DrawUiIcon(g, UiIcon::History, Gdiplus::RectF(cx - 22.0f, cy - 36.0f, 44.0f, 44.0f),
               theme.textMuted, 1.5f);
    const std::wstring msg = (!state.searchQuery.empty() || state.activeChip != FilterChipKind::All)
        ? std::wstring(TrDual(L"No matching captures", L"未找到匹配的截图"))
        : std::wstring(Tr(StrId::HistoryEmpty));
    DrawTextSingleLine(g, msg, Gdiplus::RectF(state.gridViewport.X + 24.0f, cy + 16.0f,
                                              state.gridViewport.Width - 48.0f, 24.0f),
                       14.0f, theme.textSecondary, Gdiplus::FontStyleBold, Gdiplus::StringAlignmentCenter);
    const std::wstring hint = std::wstring(TrDual(
        L"Captures appear here automatically unless Incognito mode is enabled",
        L"截图会自动收录于此（隐身模式除外）"));
    DrawTextSingleLine(g, hint, Gdiplus::RectF(state.gridViewport.X + 24.0f, cy + 42.0f,
                                               state.gridViewport.Width - 48.0f, 20.0f),
                       11.5f, theme.textMuted, Gdiplus::FontStyleRegular, Gdiplus::StringAlignmentCenter);
  } else {
    const int firstRow = std::max(0, static_cast<int>(std::floor((state.scrollY - kGridPadding) / (kCardHeight + kCardGap))));
    const int lastRow = static_cast<int>(std::ceil((state.scrollY + state.gridViewport.Height) / (kCardHeight + kCardGap)));
    const int startIdx = std::max(0, firstRow * state.gridCols);
    const int endIdx = std::min(static_cast<int>(state.entries.size()), (lastRow + 1) * state.gridCols);

    for (int i = startIdx; i < endIdx; ++i) {
      PaintCard(g, state, i);
    }
  }

  // Sleek Custom Scrollbar
  if (state.maxScrollY > 0.5f && state.scrollbarThumb.Height > 1.0f) {
    auto thumbPath = CreateThemePath(state.scrollbarThumb, 4.0f, false);
    const bool activeThumb = state.draggingScrollbar || state.hoverScrollbar;
    Gdiplus::Color col = activeThumb
        ? theme.accentPrimary
        : Gdiplus::Color(theme.isLight ? 110 : 95,
                         theme.textMuted.GetR(), theme.textMuted.GetG(), theme.textMuted.GetB());
    Gdiplus::SolidBrush br(col);
    g.FillPath(&br, thumbPath.get());
  }

  g.Restore(saved);
}

void PaintInspector(Gdiplus::Graphics& g, HistoryWindowState& state) {
  if (!state.inspectorOpen) return;
  const auto& theme = CurrentTheme();

  Gdiplus::SolidBrush bg(theme.surfaceElevated);
  g.FillRectangle(&bg, state.inspectorRect);
  Gdiplus::Pen sep(theme.borderSubtle, 1.0f);
  g.DrawLine(&sep, state.inspectorRect.X + 0.5f, state.inspectorRect.Y,
             state.inspectorRect.X + 0.5f, state.inspectorRect.GetBottom());

  // Header bar (fixed, does not scroll)
  const float padX = 14.0f;
  const float ix = state.inspectorRect.X + padX;
  const float iw = state.inspectorRect.Width - padX * 2.0f;
  const float headerY = state.inspectorRect.Y + 10.0f;

  DrawTextSingleLine(g, TrDual(L"Inspector", L"详情面板"),
                     Gdiplus::RectF(ix, headerY, iw - 60.0f, 22.0f),
                     13.0f, theme.textPrimary, Gdiplus::FontStyleBold);

  // Close drawer button
  if (state.hoverInspectorBtn == InspectorBtnId::CloseDrawer) {
    auto p = CreateThemePath(state.inspCloseRect, 6.0f, theme.chamfered);
    Gdiplus::SolidBrush hb(theme.surfaceHover);
    g.FillPath(&hb, p.get());
  }
  DrawUiIcon(g, UiIcon::Close,
             Gdiplus::RectF(state.inspCloseRect.X + 4.0f, state.inspCloseRect.Y + 4.0f, 14.0f, 14.0f),
             theme.textSecondary, 1.4f);

  const auto* entry = SelectedEntry(state);
  if (!entry) {
    DrawTextSingleLine(g, TrDual(L"Select a capture to inspect", L"选择一项截图查看详情"),
                       Gdiplus::RectF(ix, state.inspectorRect.Y + 140.0f, iw, 24.0f),
                       12.0f, theme.textMuted, Gdiplus::FontStyleRegular, Gdiplus::StringAlignmentCenter);
    return;
  }

  // Favorite star toggle in inspector header
  if (state.hoverInspectorBtn == InspectorBtnId::ToggleFavorite) {
    auto p = CreateThemePath(state.inspStarRect, 6.0f, theme.chamfered);
    Gdiplus::SolidBrush hb(theme.surfaceHover);
    g.FillPath(&hb, p.get());
  }
  DrawUiIcon(g, entry->favorite ? UiIcon::StarFilled : UiIcon::Star,
             Gdiplus::RectF(state.inspStarRect.X + 3.5f, state.inspStarRect.Y + 3.5f, 15.0f, 15.0f),
             entry->favorite ? theme.semanticWarning : theme.textSecondary, 1.4f);

  // Clip scrollable inspector content below inspector header
  const Gdiplus::GraphicsState saved = g.Save();
  g.SetClip(Gdiplus::RectF(state.inspectorRect.X + 1.0f, state.inspectorRect.Y + 38.0f,
                           state.inspectorRect.Width - 1.0f, state.inspectorRect.Height - 38.0f));

  // Large Crisp Preview Stage
  {
    const Gdiplus::GraphicsState ps = g.Save();
    auto pvPath = CreateThemePath(state.inspPreviewRect, 8.0f, theme.chamfered);
    g.SetClip(pvPath.get(), Gdiplus::CombineModeIntersect);
    DrawCheckerboard(g, state.inspPreviewRect, theme.isLight);
    if (Gdiplus::Bitmap* bmp = GetInspectorPreviewBitmap(state, *entry)) {
      DrawBitmapContain(g, bmp, state.inspPreviewRect, 4.0f);
    }
    g.Restore(ps);
    Gdiplus::Pen pvBorder(theme.borderSubtle, 1.0f);
    g.DrawPath(&pvBorder, pvPath.get());
  }

  // Metadata Key-Value Rows
  float y = state.inspPreviewRect.GetBottom() + 12.0f;
  auto drawMetaRow = [&](std::wstring_view key, std::wstring_view value, bool mono = false) {
    DrawTextSingleLine(g, key, Gdiplus::RectF(ix, y, 76.0f, 20.0f), 11.0f, theme.textMuted);
    DrawTextSingleLine(g, value.empty() ? L"—" : value,
                       Gdiplus::RectF(ix + 78.0f, y, iw - 78.0f, 20.0f),
                       11.0f, theme.textPrimary, Gdiplus::FontStyleRegular,
                       Gdiplus::StringAlignmentFar, mono ? MonoFontFamily() : UiFontFamily());
    y += 20.0f;
  };

  wchar_t dimBuf[48]{};
  swprintf_s(dimBuf, L"%d × %d px", entry->width, entry->height);
  drawMetaRow(TrDual(L"App", L"来源应用"), entry->appName);
  drawMetaRow(TrDual(L"Size", L"文件大小"), FormatByteSize(entry->fileSizeBytes), true);
  drawMetaRow(TrDual(L"Dimensions", L"像素尺寸"), dimBuf, true);
  drawMetaRow(TrDual(L"Format", L"格式 / 模式"),
              HistoryFormatLabel(*entry) + L" · " + HistoryModeLabel(entry->mode));
  drawMetaRow(TrDual(L"Date", L"捕获时间"), FormatFullDateTime(entry->timestampUnixMs), true);

  // Tags input frame
  y += 10.0f;
  DrawTextSingleLine(g, TrDual(L"Tags (comma-separated, Enter to save)", L"标签（逗号分隔，回车保存）"),
                     Gdiplus::RectF(ix, y, iw, 16.0f), 10.5f, theme.textMuted);
  const bool tagsFocused = (GetFocus() == state.tagsEdit);
  auto tagPath = CreateThemePath(state.inspTagsBoxRect, theme.buttonRadius, theme.chamfered);
  Gdiplus::SolidBrush tagBg(theme.surfaceInput);
  g.FillPath(&tagBg, tagPath.get());
  Gdiplus::Pen tagPen(tagsFocused ? theme.accentPrimary : theme.borderSubtle, tagsFocused ? 1.4f : 1.0f);
  g.DrawPath(&tagPen, tagPath.get());

  // QR Payload Box
  const std::wstring qr = ExtractHistoryQrPayload(*entry);
  if (!qr.empty() && state.inspQrBoxRect.Height > 1.0f) {
    auto qrPath = CreateThemePath(state.inspQrBoxRect, 8.0f, theme.chamfered);
    Gdiplus::SolidBrush qrBg(Gdiplus::Color(theme.isLight ? 24 : 32,
                                            theme.accentSecondary.GetR(),
                                            theme.accentSecondary.GetG(),
                                            theme.accentSecondary.GetB()));
    g.FillPath(&qrBg, qrPath.get());
    Gdiplus::Pen qrPen(theme.accentBorder, 1.0f);
    g.DrawPath(&qrPen, qrPath.get());

    DrawUiIcon(g, UiIcon::QrCode,
               Gdiplus::RectF(state.inspQrBoxRect.X + 8.0f, state.inspQrBoxRect.Y + 6.0f, 14.0f, 14.0f),
               theme.textAccent, 1.35f);
    DrawTextSingleLine(g, Tr(StrId::PreviewQrDetected),
                       Gdiplus::RectF(state.inspQrBoxRect.X + 26.0f, state.inspQrBoxRect.Y + 4.0f,
                                      state.inspQrBoxRect.Width - 34.0f, 18.0f),
                       10.5f, theme.textAccent, Gdiplus::FontStyleBold);
    const float payloadW = IsHttpUrl(qr) ? state.inspQrBoxRect.Width - 126.0f
                                         : state.inspQrBoxRect.Width - 78.0f;
    DrawTextSingleLine(g, qr,
                       Gdiplus::RectF(state.inspQrBoxRect.X + 8.0f, state.inspQrBoxRect.Y + 26.0f,
                                      std::max(40.0f, payloadW), 22.0f),
                       10.5f, theme.textPrimary, Gdiplus::FontStyleRegular,
                       Gdiplus::StringAlignmentNear, MonoFontFamily());
  }

  // OCR Text Preview Box
  if (!entry->ocrText.empty() && state.inspOcrBoxRect.Height > 1.0f) {
    auto ocrPath = CreateThemePath(state.inspOcrBoxRect, 8.0f, theme.chamfered);
    Gdiplus::SolidBrush ocrBg(theme.surfaceInput);
    g.FillPath(&ocrBg, ocrPath.get());
    Gdiplus::Pen ocrPen(theme.borderSubtle, 1.0f);
    g.DrawPath(&ocrPen, ocrPath.get());

    DrawUiIcon(g, UiIcon::Ocr,
               Gdiplus::RectF(state.inspOcrBoxRect.X + 8.0f, state.inspOcrBoxRect.Y + 7.0f, 13.0f, 13.0f),
               theme.textAccent, 1.35f);
    DrawTextSingleLine(g, TrDual(L"OCR Text", L"识别文字"),
                       Gdiplus::RectF(state.inspOcrBoxRect.X + 25.0f, state.inspOcrBoxRect.Y + 5.0f,
                                      state.inspOcrBoxRect.Width - 96.0f, 18.0f),
                       10.5f, theme.textAccent, Gdiplus::FontStyleBold);
    DrawTextMultiline(g, entry->ocrText,
                      Gdiplus::RectF(state.inspOcrBoxRect.X + 8.0f, state.inspOcrBoxRect.Y + 25.0f,
                                     state.inspOcrBoxRect.Width - 16.0f, state.inspOcrBoxRect.Height - 30.0f),
                      10.5f, theme.textSecondary);
  }

  // Action Buttons
  for (const auto& btn : state.inspectorButtons) {
    const bool hovered = (state.hoverInspectorBtn == btn.id);
    auto bp = CreateThemePath(btn.rect, theme.buttonRadius, theme.chamfered);
    Gdiplus::Color fill = theme.surfaceCard;
    Gdiplus::Color border = theme.borderSubtle;
    Gdiplus::Color fg = theme.textPrimary;

    if (btn.primary) {
      fill = hovered ? theme.accentSecondary : theme.accentPrimary;
      border = theme.accentBorder;
      fg = theme.textOnAccent;
    } else if (btn.danger) {
      fill = hovered
          ? Gdiplus::Color(210, theme.semanticDanger.GetR(), theme.semanticDanger.GetG(), theme.semanticDanger.GetB())
          : Gdiplus::Color(26, theme.semanticDanger.GetR(), theme.semanticDanger.GetG(), theme.semanticDanger.GetB());
      border = Gdiplus::Color(hovered ? 255 : 110, theme.semanticDanger.GetR(),
                              theme.semanticDanger.GetG(), theme.semanticDanger.GetB());
      fg = hovered ? Gdiplus::Color(255, 255, 255, 255) : theme.semanticDanger;
    } else if (hovered) {
      fill = theme.surfaceHover;
      border = theme.borderStrong;
    }

    Gdiplus::SolidBrush fbr(fill);
    g.FillPath(&fbr, bp.get());
    Gdiplus::Pen bpen(border, 1.0f);
    g.DrawPath(&bpen, bp.get());

    const bool compact = btn.rect.Height <= 23.0f;
    if (compact) {
      DrawTextSingleLine(g, btn.label, btn.rect, 10.5f, fg,
                         btn.primary ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular,
                         Gdiplus::StringAlignmentCenter);
    } else {
      const float iconSize = 14.0f;
      const float textW = MeasureTextWidthPx(btn.label, 11.5f, btn.primary);
      const float contentW = iconSize + 6.0f + textW;
      const float startX = btn.rect.X + std::max(8.0f, (btn.rect.Width - contentW) * 0.5f);
      DrawUiIcon(g, btn.icon,
                 Gdiplus::RectF(startX, btn.rect.Y + (btn.rect.Height - iconSize) * 0.5f, iconSize, iconSize),
                 fg, 1.4f);
      DrawTextSingleLine(g, btn.label,
                         Gdiplus::RectF(startX + iconSize + 6.0f, btn.rect.Y,
                                        std::max(20.0f, btn.rect.GetRight() - (startX + iconSize + 10.0f)),
                                        btn.rect.Height),
                         11.5f, fg, btn.primary ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular);
    }
  }

  g.Restore(saved);
}

void PaintStatusBar(Gdiplus::Graphics& g, const HistoryWindowState& state) {
  const auto& theme = CurrentTheme();
  const float y = state.logicalH - kStatusBarHeight;
  Gdiplus::SolidBrush bg(Gdiplus::Color(theme.isLight ? 190 : 160,
                                        theme.surfaceElevated.GetR(),
                                        theme.surfaceElevated.GetG(),
                                        theme.surfaceElevated.GetB()));
  g.FillRectangle(&bg, 0.0f, y, state.logicalW, kStatusBarHeight);
  Gdiplus::Pen sep(theme.borderSubtle, 1.0f);
  g.DrawLine(&sep, 0.0f, y + 0.5f, state.logicalW, y + 0.5f);

  std::wstring leftMsg = state.statusText;
  if (leftMsg.empty()) {
    wchar_t buf[96]{};
    if (IsChinese()) {
      swprintf_s(buf, L"显示 %zu / %zu 项 · 收藏 %zu",
                 state.entries.size(), state.stats.totalItems, state.stats.favoriteCount);
    } else {
      swprintf_s(buf, L"Showing %zu of %zu · %zu starred",
                 state.entries.size(), state.stats.totalItems, state.stats.favoriteCount);
    }
    leftMsg = buf;
  }

  const Gdiplus::Color dotColor = !state.statusText.empty()
      ? (state.statusIsError ? theme.semanticDanger : theme.semanticSuccess)
      : theme.statusDotNormal;
  Gdiplus::SolidBrush dotBr(dotColor);
  g.FillEllipse(&dotBr, 14.0f, y + 11.0f, 6.0f, 6.0f);

  DrawTextSingleLine(g, leftMsg, Gdiplus::RectF(26.0f, y, state.logicalW * 0.45f, kStatusBarHeight),
                     10.5f, state.statusText.empty() ? theme.textMuted : theme.textPrimary);

  const std::wstring hints = std::wstring(TrDual(
      L"Arrows Navigate · Enter Copy · P Pin · E Edit · B Beautify · Del Remove · Ctrl+F Search · Esc Close",
      L"方向键导航 · Enter 复制 · P 贴屏 · E 标注 · B 美化 · Del 删除 · Ctrl+F 搜索 · Esc 关闭"));
  DrawTextSingleLine(g, hints,
                     Gdiplus::RectF(state.logicalW * 0.40f, y, state.logicalW * 0.60f - 14.0f, kStatusBarHeight),
                     10.0f, theme.textMuted, Gdiplus::FontStyleRegular, Gdiplus::StringAlignmentFar);
}

void PaintWindow(HistoryWindowState& state) {
  PAINTSTRUCT ps{};
  HDC target = BeginPaint(state.window, &ps);
  RECT client{};
  GetClientRect(state.window, &client);
  const int w = RectWidth(client);
  const int h = RectHeight(client);
  if (w > 0 && h > 0) {
    HDC buffer = CreateCompatibleDC(target);
    HBITMAP bmp = CreateCompatibleBitmap(target, w, h);
    HGDIOBJ old = SelectObject(buffer, bmp);
    {
      Gdiplus::Graphics g(buffer);
      g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
      g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);
      g.ScaleTransform(state.scale, state.scale);

      const auto& theme = CurrentTheme();
      Gdiplus::LinearGradientBrush bg(
          Gdiplus::PointF(0.0f, 0.0f), Gdiplus::PointF(state.logicalW, state.logicalH),
          Gdiplus::Color(255, theme.bgGradientStart.GetR(), theme.bgGradientStart.GetG(), theme.bgGradientStart.GetB()),
          Gdiplus::Color(255, theme.bgGradientEnd.GetR(), theme.bgGradientEnd.GetG(), theme.bgGradientEnd.GetB()));
      g.FillRectangle(&bg, 0.0f, 0.0f, state.logicalW, state.logicalH);

      PaintGrid(g, state);
      PaintInspector(g, state);
      PaintHeader(g, state);
      PaintStatusBar(g, state);
    }
    BitBlt(target, 0, 0, w, h, buffer, 0, 0, SRCCOPY);
    SelectObject(buffer, old);
    DeleteObject(bmp);
    DeleteDC(buffer);
  }
  EndPaint(state.window, &ps);
}

// ---------------------------------------------------------------------------
// Hit Testing & Mouse Handling
// ---------------------------------------------------------------------------

int HitTestCard(const HistoryWindowState& state, float lx, float ly) {
  if (!PointInRectF(state.gridViewport, lx, ly)) return -1;
  for (size_t i = 0; i < state.entries.size(); ++i) {
    const Gdiplus::RectF r = CardRectAt(state, static_cast<int>(i));
    if (r.GetBottom() < state.gridViewport.Y || r.Y > state.gridViewport.GetBottom()) continue;
    if (PointInRectF(r, lx, ly)) return static_cast<int>(i);
  }
  return -1;
}

bool UpdateHoverState(HistoryWindowState& state, float lx, float ly) {
  HeaderBtnId nextHdr = HeaderBtnId::None;
  int nextChip = -1;
  int nextCard = -1;
  bool nextCardStar = false;
  int nextQuick = -1;
  InspectorBtnId nextInsp = InspectorBtnId::None;
  bool nextScroll = false;

  if (!state.searchQuery.empty() && PointInRectF(state.searchClearRect, lx, ly)) {
    nextHdr = HeaderBtnId::SearchClear;
  } else if (PointInRectF(state.btnToggleInspectorRect, lx, ly)) {
    nextHdr = HeaderBtnId::ToggleInspector;
  } else if (PointInRectF(state.btnOpenFolderRect, lx, ly)) {
    nextHdr = HeaderBtnId::OpenFolder;
  } else if (PointInRectF(state.btnClearAllRect, lx, ly)) {
    nextHdr = HeaderBtnId::ClearAll;
  } else if (ly < kHeaderHeight) {
    for (size_t i = 0; i < state.chips.size(); ++i) {
      if (PointInRectF(state.chips[i].rect, lx, ly)) {
        nextChip = static_cast<int>(i);
        break;
      }
    }
  } else if (state.inspectorOpen && PointInRectF(state.inspectorRect, lx, ly)) {
    if (PointInRectF(state.inspCloseRect, lx, ly)) {
      nextInsp = InspectorBtnId::CloseDrawer;
    } else if (SelectedEntry(state) && PointInRectF(state.inspStarRect, lx, ly)) {
      nextInsp = InspectorBtnId::ToggleFavorite;
    } else if (ly >= state.inspectorRect.Y + 38.0f) {
      for (const auto& btn : state.inspectorButtons) {
        if (PointInRectF(btn.rect, lx, ly)) {
          nextInsp = btn.id;
          break;
        }
      }
    }
  } else if (state.maxScrollY > 0.5f && PointInRectF(state.scrollbarTrack, lx, ly)) {
    nextScroll = true;
  } else {
    nextCard = HitTestCard(state, lx, ly);
    if (nextCard >= 0) {
      const Gdiplus::RectF cr = CardRectAt(state, nextCard);
      if (PointInRectF(CardStarRect(cr), lx, ly)) {
        nextCardStar = true;
      } else {
        for (int a = 0; a < static_cast<int>(QuickAction::Count); ++a) {
          if (PointInRectF(CardQuickActionRect(cr, a), lx, ly)) {
            nextQuick = a;
            break;
          }
        }
      }
    }
  }

  const bool changed = (nextHdr != state.hoverHeaderBtn) ||
                       (nextChip != state.hoverChipIndex) ||
                       (nextCard != state.hoverCardIndex) ||
                       (nextCardStar != state.hoverCardStar) ||
                       (nextQuick != state.hoverQuickAction) ||
                       (nextInsp != state.hoverInspectorBtn) ||
                       (nextScroll != state.hoverScrollbar);
  state.hoverHeaderBtn = nextHdr;
  state.hoverChipIndex = nextChip;
  state.hoverCardIndex = nextCard;
  state.hoverCardStar = nextCardStar;
  state.hoverQuickAction = nextQuick;
  state.hoverInspectorBtn = nextInsp;
  state.hoverScrollbar = nextScroll;
  return changed;
}

void HandleLeftClick(HistoryWindowState& state, float lx, float ly) {
  // Commit tags if user clicks outside tags edit box.
  if (GetFocus() == state.tagsEdit && !PointInRectF(state.inspTagsBoxRect, lx, ly)) {
    CommitTagsFromEdit(state);
    SetFocus(state.window);
  } else if (GetFocus() == state.searchEdit && !PointInRectF(state.searchBoxRect, lx, ly)) {
    SetFocus(state.window);
  }

  // Search box frame click focuses search edit
  if (PointInRectF(state.searchBoxRect, lx, ly)) {
    if (!state.searchQuery.empty() && PointInRectF(state.searchClearRect, lx, ly)) {
      SetWindowTextW(state.searchEdit, L"");
      SetFocus(state.searchEdit);
      return;
    }
    SetFocus(state.searchEdit);
    return;
  }

  // Header buttons
  if (PointInRectF(state.btnToggleInspectorRect, lx, ly)) {
    state.inspectorOpen = !state.inspectorOpen;
    UpdateLayout(state);
    InvalidateRect(state.window, nullptr, FALSE);
    return;
  }
  if (PointInRectF(state.btnOpenFolderRect, lx, ly)) {
    PerformOpenFolder(state);
    return;
  }
  if (PointInRectF(state.btnClearAllRect, lx, ly)) {
    PerformClearAll(state);
    return;
  }

  // Filter chips
  for (const auto& chip : state.chips) {
    if (PointInRectF(chip.rect, lx, ly)) {
      if (state.activeChip != chip.kind) {
        state.activeChip = chip.kind;
        state.scrollY = 0.0f;
        ReloadEntries(state, true);
      }
      SetFocus(state.window);
      return;
    }
  }

  // Scrollbar drag or page jump
  if (state.maxScrollY > 0.5f && PointInRectF(state.scrollbarTrack, lx, ly)) {
    if (PointInRectF(state.scrollbarThumb, lx, ly)) {
      state.draggingScrollbar = true;
      state.dragGrabOffsetY = ly - state.scrollbarThumb.Y;
      SetCapture(state.window);
    } else {
      const float travel = std::max(1.0f, state.scrollbarTrack.Height - state.scrollbarThumb.Height);
      const float targetThumbY = std::clamp(ly - state.scrollbarThumb.Height * 0.5f,
                                            state.scrollbarTrack.Y,
                                            state.scrollbarTrack.Y + travel);
      state.scrollY = ((targetThumbY - state.scrollbarTrack.Y) / travel) * state.maxScrollY;
      UpdateLayout(state);
      InvalidateRect(state.window, nullptr, FALSE);
    }
    return;
  }

  // Inspector interactions
  if (state.inspectorOpen && PointInRectF(state.inspectorRect, lx, ly)) {
    if (PointInRectF(state.inspCloseRect, lx, ly)) {
      state.inspectorOpen = false;
      UpdateLayout(state);
      InvalidateRect(state.window, nullptr, FALSE);
      return;
    }
    const auto* entry = SelectedEntry(state);
    if (!entry) return;
    if (PointInRectF(state.inspStarRect, lx, ly)) {
      PerformToggleFavorite(state, entry->id);
      return;
    }
    if (PointInRectF(state.inspTagsBoxRect, lx, ly)) {
      SetFocus(state.tagsEdit);
      return;
    }
    const HistoryEntry entryCopy = *entry;
    for (const auto& btn : state.inspectorButtons) {
      if (!PointInRectF(btn.rect, lx, ly)) continue;
      POINT anchor{ScalePx(state, btn.rect.X), ScalePx(state, btn.rect.GetBottom() + 4.0f)};
      ClientToScreen(state.window, &anchor);
      switch (btn.id) {
        case InspectorBtnId::CopyImage:
          PerformCopyImage(state, entryCopy);
          break;
        case InspectorBtnId::Pin:
          DispatchContextCommand(state, CmdPin, entryCopy);
          break;
        case InspectorBtnId::Annotate:
          DispatchContextCommand(state, CmdAnnotate, entryCopy);
          break;
        case InspectorBtnId::Beautify:
          DispatchContextCommand(state, CmdBeautify, entryCopy);
          break;
        case InspectorBtnId::OcrAi:
          ShowOcrAiGlassMenu(state, entryCopy, anchor);
          break;
        case InspectorBtnId::CopyAs:
          ShowCopyAsGlassMenu(state, entryCopy, anchor);
          break;
        case InspectorBtnId::Reveal:
          PerformReveal(state, entryCopy);
          break;
        case InspectorBtnId::Delete:
          PerformDeleteEntry(state, entryCopy.id);
          break;
        case InspectorBtnId::CopyQr: {
          const std::wstring qr = ExtractHistoryQrPayload(entryCopy);
          if (!qr.empty() && CopyTextToClipboard(state.window, qr)) {
            SetStatusMessage(state, std::wstring(Tr(StrId::PreviewQrCopied)));
          }
          break;
        }
        case InspectorBtnId::OpenQr: {
          const std::wstring qr = ExtractHistoryQrPayload(entryCopy);
          if (IsHttpUrl(qr)) {
            ShellExecuteW(state.window, L"open", qr.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
          }
          break;
        }
        case InspectorBtnId::CopyOcr:
          if (!entryCopy.ocrText.empty() && CopyTextToClipboard(state.window, entryCopy.ocrText)) {
            SetStatusMessage(state, std::wstring(TrDual(L"OCR text copied", L"OCR 文字已复制")));
          }
          break;
        default:
          break;
      }
      return;
    }
    return;
  }

  // Card grid interactions
  const int cardIdx = HitTestCard(state, lx, ly);
  if (cardIdx >= 0) {
    SetFocus(state.window);
    const Gdiplus::RectF cr = CardRectAt(state, cardIdx);
    const HistoryEntry entryCopy = state.entries[static_cast<size_t>(cardIdx)];

    // Favorite star click
    if (PointInRectF(CardStarRect(cr), lx, ly)) {
      PerformToggleFavorite(state, entryCopy.id);
      return;
    }

    // Hover quick-action strip click
    if (cardIdx == state.hoverCardIndex) {
      for (int a = 0; a < static_cast<int>(QuickAction::Count); ++a) {
        if (PointInRectF(CardQuickActionRect(cr, a), lx, ly)) {
          SelectIndex(state, cardIdx, false);
          switch (static_cast<QuickAction>(a)) {
            case QuickAction::Copy:     PerformCopyImage(state, entryCopy); break;
            case QuickAction::Pin:      DispatchContextCommand(state, CmdPin, entryCopy); break;
            case QuickAction::Edit:     DispatchContextCommand(state, CmdAnnotate, entryCopy); break;
            case QuickAction::Beautify: DispatchContextCommand(state, CmdBeautify, entryCopy); break;
            case QuickAction::Delete:   PerformDeleteEntry(state, entryCopy.id); break;
            default: break;
          }
          return;
        }
      }
    }

    SelectIndex(state, cardIdx, true);
  }
}

// ---------------------------------------------------------------------------
// Keyboard Navigation
// ---------------------------------------------------------------------------

bool HandleGalleryKeyDown(HistoryWindowState& state, WPARAM vk) {
  const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
  const HWND focus = GetFocus();
  const bool inEdit = (focus == state.searchEdit || focus == state.tagsEdit);

  if (ctrl && (vk == 'F' || vk == 'f')) {
    SetFocus(state.searchEdit);
    SendMessageW(state.searchEdit, EM_SETSEL, 0, -1);
    return true;
  }

  if (vk == VK_ESCAPE) {
    if (focus == state.searchEdit && !state.searchQuery.empty()) {
      SetWindowTextW(state.searchEdit, L"");
      SetFocus(state.window);
      return true;
    }
    if (focus == state.tagsEdit) {
      SyncTagsEditToSelection(state);
      SetFocus(state.window);
      return true;
    }
    DestroyWindow(state.window);
    return true;
  }

  if (inEdit) return false;

  if (ctrl && (vk == 'C' || vk == 'c')) {
    if (const auto* entry = SelectedEntry(state)) {
      PerformCopyImage(state, *entry);
      return true;
    }
  }

  const int count = static_cast<int>(state.entries.size());
  switch (vk) {
    case VK_LEFT:
      if (count > 0) SelectIndex(state, state.selectedIndex <= 0 ? 0 : state.selectedIndex - 1);
      return true;
    case VK_RIGHT:
      if (count > 0) SelectIndex(state, state.selectedIndex < 0 ? 0 : std::min(count - 1, state.selectedIndex + 1));
      return true;
    case VK_UP:
      if (count > 0) SelectIndex(state, state.selectedIndex < 0 ? 0 : std::max(0, state.selectedIndex - state.gridCols));
      return true;
    case VK_DOWN:
      if (count > 0) SelectIndex(state, state.selectedIndex < 0 ? 0 : std::min(count - 1, state.selectedIndex + state.gridCols));
      return true;
    case VK_HOME:
      if (count > 0) SelectIndex(state, 0);
      return true;
    case VK_END:
      if (count > 0) SelectIndex(state, count - 1);
      return true;
    case VK_PRIOR:
      if (count > 0) SelectIndex(state, std::max(0, state.selectedIndex - state.gridCols * 2));
      return true;
    case VK_NEXT:
      if (count > 0) SelectIndex(state, std::min(count - 1, state.selectedIndex + state.gridCols * 2));
      return true;
    case VK_RETURN:
      if (const auto* entry = SelectedEntry(state)) {
        PerformCopyImage(state, *entry);
      }
      return true;
    case VK_SPACE:
      state.inspectorOpen = !state.inspectorOpen;
      UpdateLayout(state);
      InvalidateRect(state.window, nullptr, FALSE);
      return true;
    case VK_DELETE:
      if (const auto* entry = SelectedEntry(state)) {
        const std::wstring id = entry->id;
        PerformDeleteEntry(state, id);
      }
      return true;
    case 'P':
      if (const auto* entry = SelectedEntry(state)) {
        const HistoryEntry copy = *entry;
        DispatchContextCommand(state, CmdPin, copy);
      }
      return true;
    case 'E':
      if (const auto* entry = SelectedEntry(state)) {
        const HistoryEntry copy = *entry;
        DispatchContextCommand(state, CmdAnnotate, copy);
      }
      return true;
    case 'B':
      if (const auto* entry = SelectedEntry(state)) {
        const HistoryEntry copy = *entry;
        DispatchContextCommand(state, CmdBeautify, copy);
      }
      return true;
    case 'O':
      if (const auto* entry = SelectedEntry(state)) {
        const HistoryEntry copy = *entry;
        DispatchContextCommand(state, CmdOcr, copy);
      }
      return true;
    case 'F':
      if (const auto* entry = SelectedEntry(state)) {
        const std::wstring id = entry->id;
        PerformToggleFavorite(state, id);
      }
      return true;
    default:
      return false;
  }
}

// ---------------------------------------------------------------------------
// Child Edit Control Subclasses (prevent Windows beeps & enable Ctrl+F/Enter/Esc)
// ---------------------------------------------------------------------------

LRESULT CALLBACK SearchEditSubclassProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                        UINT_PTR id, DWORD_PTR refData) {
  auto* state = reinterpret_cast<HistoryWindowState*>(refData);
  if (msg == WM_KEYDOWN && state) {
    const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    if (ctrl && (wp == 'F' || wp == 'f')) {
      SendMessageW(hwnd, EM_SETSEL, 0, -1);
      return 0;
    }
    if (wp == VK_RETURN) {
      SetFocus(state->window);
      return 0;
    }
    if (wp == VK_DOWN) {
      SetFocus(state->window);
      if (state->selectedIndex < 0 && !state->entries.empty()) SelectIndex(*state, 0);
      return 0;
    }
    if (wp == VK_ESCAPE) {
      HandleGalleryKeyDown(*state, VK_ESCAPE);
      return 0;
    }
  } else if (msg == WM_CHAR && (wp == VK_RETURN || wp == VK_ESCAPE)) {
    return 0;
  } else if (msg == WM_SETFOCUS || msg == WM_KILLFOCUS) {
    if (state && state->window) InvalidateRect(state->window, nullptr, FALSE);
  } else if (msg == WM_NCDESTROY) {
    RemoveWindowSubclass(hwnd, SearchEditSubclassProc, id);
  }
  return DefSubclassProc(hwnd, msg, wp, lp);
}

LRESULT CALLBACK TagsEditSubclassProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                      UINT_PTR id, DWORD_PTR refData) {
  auto* state = reinterpret_cast<HistoryWindowState*>(refData);
  if (msg == WM_KEYDOWN && state) {
    const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    if (ctrl && (wp == 'F' || wp == 'f')) {
      SetFocus(state->searchEdit);
      SendMessageW(state->searchEdit, EM_SETSEL, 0, -1);
      return 0;
    }
    if (wp == VK_RETURN) {
      CommitTagsFromEdit(*state);
      SetFocus(state->window);
      return 0;
    }
    if (wp == VK_ESCAPE) {
      SyncTagsEditToSelection(*state);
      SetFocus(state->window);
      return 0;
    }
  } else if (msg == WM_CHAR && (wp == VK_RETURN || wp == VK_ESCAPE)) {
    return 0;
  } else if (msg == WM_KILLFOCUS && state) {
    CommitTagsFromEdit(*state);
    if (state->window) InvalidateRect(state->window, nullptr, FALSE);
  } else if (msg == WM_SETFOCUS && state) {
    if (state->window) InvalidateRect(state->window, nullptr, FALSE);
  } else if (msg == WM_NCDESTROY) {
    RemoveWindowSubclass(hwnd, TagsEditSubclassProc, id);
  }
  return DefSubclassProc(hwnd, msg, wp, lp);
}

// ---------------------------------------------------------------------------
// Theme, Fonts & Window Procedure
// ---------------------------------------------------------------------------

void UpdateChildFontsAndTheme(HistoryWindowState& state) {
  if (state.uiFont) {
    DeleteObject(state.uiFont);
    state.uiFont = nullptr;
  }
  state.uiFont = CreateFontW(-ScalePx(state, 12.0f), 0, 0, 0, FW_NORMAL,
                             FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                             CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH,
                             UiFontFamily());

  const auto& theme = CurrentTheme();
  const wchar_t* uxTheme = theme.isLight ? L"Explorer" : L"DarkMode_Explorer";
  if (state.searchEdit && IsWindow(state.searchEdit)) {
    SendMessageW(state.searchEdit, WM_SETFONT, reinterpret_cast<WPARAM>(state.uiFont), TRUE);
    SetWindowTheme(state.searchEdit, uxTheme, nullptr);
    const std::wstring cue = std::wstring(Tr(StrId::HistorySearchPlaceholder));
    SendMessageW(state.searchEdit, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(cue.c_str()));
  }
  if (state.tagsEdit && IsWindow(state.tagsEdit)) {
    SendMessageW(state.tagsEdit, WM_SETFONT, reinterpret_cast<WPARAM>(state.uiFont), TRUE);
    SetWindowTheme(state.tagsEdit, uxTheme, nullptr);
    const std::wstring cue = std::wstring(TrDual(L"Add tags…", L"输入标签…"));
    SendMessageW(state.tagsEdit, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(cue.c_str()));
  }
}

void ApplyFrameTheme(HistoryWindowState& state) {
  if (!state.window || !IsWindow(state.window)) return;
  const auto& theme = CurrentTheme();
  ApplyWindowBackdrop(state.window, WindowBackdrop::Mica, !theme.isLight);
  ApplyWindowCornerPreference(state.window, theme.panelRadius <= 8.0f
                                                ? WindowCornerStyle::RoundSmall
                                                : WindowCornerStyle::Round);
  const std::wstring title = FormatWindowTitle(Tr(StrId::HistoryTitle));
  SetWindowTextW(state.window, title.c_str());

  if (state.iconBig) DestroyIcon(state.iconBig);
  if (state.iconSmall) DestroyIcon(state.iconSmall);
  state.iconBig = CreateBrandIcon(32, theme);
  state.iconSmall = CreateBrandIcon(16, theme);
  SendMessageW(state.window, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(state.iconBig));
  SendMessageW(state.window, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(state.iconSmall));

  UpdateChildFontsAndTheme(state);
}

LRESULT CALLBACK HistoryWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  auto* state = reinterpret_cast<HistoryWindowState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  if (msg == WM_NCCREATE) {
    auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
    state = static_cast<HistoryWindowState*>(cs->lpCreateParams);
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
    if (state) state->window = hwnd;
    return TRUE;
  }
  if (!state) return DefWindowProcW(hwnd, msg, wp, lp);

  switch (msg) {
    case WM_GETMINMAXINFO: {
      auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
      mmi->ptMinTrackSize.x = ScalePx(*state, static_cast<float>(kMinLogicalWidth));
      mmi->ptMinTrackSize.y = ScalePx(*state, static_cast<float>(kMinLogicalHeight));
      return 0;
    }

    case WM_SIZE:
      UpdateLayout(*state);
      InvalidateRect(hwnd, nullptr, FALSE);
      return 0;

    case WM_DPICHANGED: {
      state->dpi = HIWORD(wp) ? HIWORD(wp) : 96;
      state->scale = static_cast<float>(state->dpi) / 96.0f;
      if (const auto* suggested = reinterpret_cast<const RECT*>(lp)) {
        SetWindowPos(hwnd, nullptr, suggested->left, suggested->top,
                     RectWidth(*suggested), RectHeight(*suggested),
                     SWP_NOZORDER | SWP_NOACTIVATE);
      }
      UpdateChildFontsAndTheme(*state);
      UpdateLayout(*state);
      InvalidateRect(hwnd, nullptr, FALSE);
      return 0;
    }

    case WM_ERASEBKGND:
      return 1;

    case WM_PAINT:
      PaintWindow(*state);
      return 0;

    case WM_CTLCOLOREDIT: {
      HDC hdc = reinterpret_cast<HDC>(wp);
      const auto& theme = CurrentTheme();
      const COLORREF bg = ToOpaqueColorRef(theme.surfaceInput, theme.bgGradientStart);
      if (!state->inputBrush || state->inputBrushColor != bg) {
        if (state->inputBrush) DeleteObject(state->inputBrush);
        state->inputBrush = CreateSolidBrush(bg);
        state->inputBrushColor = bg;
      }
      SetTextColor(hdc, theme.win32EditText);
      SetBkColor(hdc, bg);
      return reinterpret_cast<LRESULT>(state->inputBrush);
    }

    case WM_COMMAND: {
      const int id = LOWORD(wp);
      const int code = HIWORD(wp);
      if (id == kIdSearchEdit && code == EN_CHANGE && !state->updatingEdits) {
        const int len = GetWindowTextLengthW(state->searchEdit);
        std::wstring q(static_cast<size_t>(std::max(0, len)) + 1, L'\0');
        GetWindowTextW(state->searchEdit, q.data(), len + 1);
        q.resize(static_cast<size_t>(std::max(0, len)));
        if (q != state->searchQuery) {
          state->searchQuery = std::move(q);
          state->scrollY = 0.0f;
          ReloadEntries(*state, true);
        }
        return 0;
      }
      return 0;
    }

    case WM_MOUSEMOVE: {
      if (!state->trackingMouse) {
        TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
        TrackMouseEvent(&tme);
        state->trackingMouse = true;
      }
      const float lx = static_cast<float>(GET_X_LPARAM(lp)) / state->scale;
      const float ly = static_cast<float>(GET_Y_LPARAM(lp)) / state->scale;
      if (state->draggingScrollbar && state->maxScrollY > 0.5f) {
        const float travel = std::max(1.0f, state->scrollbarTrack.Height - state->scrollbarThumb.Height);
        const float targetY = std::clamp(ly - state->dragGrabOffsetY,
                                         state->scrollbarTrack.Y,
                                         state->scrollbarTrack.Y + travel);
        state->scrollY = ((targetY - state->scrollbarTrack.Y) / travel) * state->maxScrollY;
        UpdateLayout(*state);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
      }
      if (UpdateHoverState(*state, lx, ly)) {
        InvalidateRect(hwnd, nullptr, FALSE);
      }
      return 0;
    }

    case WM_MOUSELEAVE:
      state->trackingMouse = false;
      if (state->hoverHeaderBtn != HeaderBtnId::None ||
          state->hoverChipIndex != -1 ||
          state->hoverCardIndex != -1 ||
          state->hoverInspectorBtn != InspectorBtnId::None ||
          state->hoverScrollbar) {
        state->hoverHeaderBtn = HeaderBtnId::None;
        state->hoverChipIndex = -1;
        state->hoverCardIndex = -1;
        state->hoverCardStar = false;
        state->hoverQuickAction = -1;
        state->hoverInspectorBtn = InspectorBtnId::None;
        state->hoverScrollbar = false;
        InvalidateRect(hwnd, nullptr, FALSE);
      }
      return 0;

    case WM_SETCURSOR: {
      if (LOWORD(lp) == HTCLIENT) {
        const bool interactive = state->hoverHeaderBtn != HeaderBtnId::None ||
                                 state->hoverChipIndex != -1 ||
                                 state->hoverCardStar ||
                                 state->hoverQuickAction != -1 ||
                                 state->hoverInspectorBtn != InspectorBtnId::None ||
                                 state->hoverScrollbar;
        SetCursor(LoadCursorW(nullptr, interactive ? IDC_HAND : IDC_ARROW));
        return TRUE;
      }
      break;
    }

    case WM_LBUTTONDOWN: {
      const float lx = static_cast<float>(GET_X_LPARAM(lp)) / state->scale;
      const float ly = static_cast<float>(GET_Y_LPARAM(lp)) / state->scale;
      UpdateHoverState(*state, lx, ly);
      HandleLeftClick(*state, lx, ly);
      return 0;
    }

    case WM_LBUTTONUP:
      if (state->draggingScrollbar) {
        state->draggingScrollbar = false;
        ReleaseCapture();
        InvalidateRect(hwnd, nullptr, FALSE);
      }
      return 0;

    case WM_LBUTTONDBLCLK: {
      const float lx = static_cast<float>(GET_X_LPARAM(lp)) / state->scale;
      const float ly = static_cast<float>(GET_Y_LPARAM(lp)) / state->scale;
      const int idx = HitTestCard(*state, lx, ly);
      if (idx >= 0) {
        SelectIndex(*state, idx, true);
        const HistoryEntry copy = state->entries[static_cast<size_t>(idx)];
        if ((GetKeyState(VK_SHIFT) & 0x8000) && state->callbacks.onReEdit) {
          state->callbacks.onReEdit(copy);
        } else {
          PerformCopyImage(*state, copy);
        }
      }
      return 0;
    }

    case WM_RBUTTONUP: {
      const float lx = static_cast<float>(GET_X_LPARAM(lp)) / state->scale;
      const float ly = static_cast<float>(GET_Y_LPARAM(lp)) / state->scale;
      const int idx = HitTestCard(*state, lx, ly);
      if (idx >= 0) {
        SelectIndex(*state, idx, false);
        POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        ClientToScreen(hwnd, &pt);
        ShowCardContextMenu(*state, state->entries[static_cast<size_t>(idx)], pt);
      }
      return 0;
    }

    case WM_MOUSEWHEEL: {
      const short delta = GET_WHEEL_DELTA_WPARAM(wp);
      POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
      ScreenToClient(hwnd, &pt);
      const float lx = static_cast<float>(pt.x) / state->scale;
      const float ly = static_cast<float>(pt.y) / state->scale;
      const float step = (static_cast<float>(-delta) / static_cast<float>(WHEEL_DELTA)) * 56.0f;

      if (state->inspectorOpen && PointInRectF(state->inspectorRect, lx, ly) &&
          state->inspectorMaxScrollY > 0.5f) {
        state->inspectorScrollY = std::clamp(state->inspectorScrollY + step, 0.0f, state->inspectorMaxScrollY);
        UpdateLayout(*state);
        InvalidateRect(hwnd, nullptr, FALSE);
      } else if (state->maxScrollY > 0.5f) {
        state->scrollY = std::clamp(state->scrollY + step, 0.0f, state->maxScrollY);
        UpdateLayout(*state);
        InvalidateRect(hwnd, nullptr, FALSE);
      }
      return 0;
    }

    case WM_KEYDOWN:
      if (HandleGalleryKeyDown(*state, wp)) return 0;
      break;

    case WM_TIMER:
      if (wp == kStatusTimerId) {
        KillTimer(hwnd, kStatusTimerId);
        state->statusText.clear();
        state->statusIsError = false;
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
      }
      break;

    case WM_CLOSE:
      CommitTagsFromEdit(*state);
      DestroyWindow(hwnd);
      return 0;

    case WM_NCDESTROY: {
      DismissGlassContextMenu();
      auto onClose = std::move(state->callbacks.onClose);
      if (state->uiFont) DeleteObject(state->uiFont);
      if (state->inputBrush) DeleteObject(state->inputBrush);
      if (state->iconBig) DestroyIcon(state->iconBig);
      if (state->iconSmall) DestroyIcon(state->iconSmall);
      if (g_historyState == state) g_historyState = nullptr;
      delete state;
      SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
      if (onClose) onClose();
      return 0;
    }

    default:
      break;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

void RegisterHistoryWindowClass(HINSTANCE instance) {
  static bool registered = false;
  if (registered) return;
  WNDCLASSEXW cls{sizeof(cls)};
  cls.style = CS_DBLCLKS;
  cls.hInstance = instance;
  cls.lpfnWndProc = HistoryWndProc;
  cls.lpszClassName = kHistoryWindowClass;
  cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  cls.hbrBackground = nullptr;
  RegisterClassExW(&cls);
  registered = true;
}

}  // namespace

// ---------------------------------------------------------------------------
// Public Capture History Gallery API
// ---------------------------------------------------------------------------

void ShowHistoryWindow(HINSTANCE instance,
                       HWND owner,
                       HistoryStore* store,
                       HistoryWindowCallbacks callbacks,
                       const fs::path& captureFolder) {
  if (g_historyState && IsWindow(g_historyState->window)) {
    if (store) g_historyState->store = store;
    g_historyState->callbacks = std::move(callbacks);
    if (!captureFolder.empty()) g_historyState->captureFolder = captureFolder;
    ApplyFrameTheme(*g_historyState);
    ReloadEntries(*g_historyState, true);
    if (IsIconic(g_historyState->window)) ShowWindow(g_historyState->window, SW_RESTORE);
    else ShowWindow(g_historyState->window, SW_SHOW);
    SetForegroundWindow(g_historyState->window);
    return;
  }

  HINSTANCE inst = instance ? instance : GetModuleHandleW(nullptr);
  RegisterHistoryWindowClass(inst);

  auto* state = new HistoryWindowState();
  state->instance = inst;
  state->owner = owner;
  state->store = store;
  state->callbacks = std::move(callbacks);
  state->captureFolder = captureFolder;

  POINT cursor{};
  GetCursorPos(&cursor);
  HMONITOR monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
  MONITORINFO mi{sizeof(mi)};
  GetMonitorInfoW(monitor, &mi);
  state->dpi = EffectiveMonitorDpi(monitor);
  state->scale = static_cast<float>(state->dpi) / 96.0f;

  const int workW = RectWidth(mi.rcWork);
  const int workH = RectHeight(mi.rcWork);
  const int winW = std::min(workW - 40, ScalePx(*state, static_cast<float>(kDefaultLogicalWidth)));
  const int winH = std::min(workH - 40, ScalePx(*state, static_cast<float>(kDefaultLogicalHeight)));
  const int winX = mi.rcWork.left + (workW - winW) / 2;
  const int winY = mi.rcWork.top + (workH - winH) / 2;

  const std::wstring title = FormatWindowTitle(Tr(StrId::HistoryTitle));
  HWND hwnd = CreateWindowExW(
      0, kHistoryWindowClass, title.c_str(),
      WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
      winX, winY, winW, winH,
      owner, nullptr, inst, state);
  if (!hwnd) {
    delete state;
    return;
  }

  g_historyState = state;

  state->searchEdit = CreateWindowExW(
      0, WC_EDITW, L"",
      WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
      0, 0, 100, 20, hwnd,
      reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdSearchEdit)), inst, nullptr);
  if (state->searchEdit) {
    SetWindowSubclass(state->searchEdit, SearchEditSubclassProc, kSearchSubclassId,
                      reinterpret_cast<DWORD_PTR>(state));
  }

  state->tagsEdit = CreateWindowExW(
      0, WC_EDITW, L"",
      WS_CHILD | WS_TABSTOP | ES_AUTOHSCROLL,
      0, 0, 100, 20, hwnd,
      reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdTagsEdit)), inst, nullptr);
  if (state->tagsEdit) {
    SetWindowSubclass(state->tagsEdit, TagsEditSubclassProc, kTagsSubclassId,
                      reinterpret_cast<DWORD_PTR>(state));
  }

  ApplyFrameTheme(*state);
  ReloadEntries(*state, false);
  ShowWindow(hwnd, SW_SHOWNORMAL);
  UpdateWindow(hwnd);
  SetFocus(hwnd);
}

void RefreshHistoryWindow() {
  if (!g_historyState || !IsWindow(g_historyState->window)) return;
  g_historyState->previewEntryId.clear();
  g_historyState->previewBitmap = {};
  ReloadEntries(*g_historyState, true);
}

void ApplyHistoryWindowTheme() {
  if (!g_historyState || !IsWindow(g_historyState->window)) return;
  ApplyFrameTheme(*g_historyState);
  UpdateLayout(*g_historyState);
  InvalidateRect(g_historyState->window, nullptr, TRUE);
}

void CloseHistoryWindow() {
  if (g_historyState && IsWindow(g_historyState->window)) {
    DestroyWindow(g_historyState->window);
  }
}

bool IsHistoryWindowOpen() {
  return g_historyState != nullptr && IsWindow(g_historyState->window);
}

bool HandleHistoryWindowMessage(MSG* message) {
  if (!message || !g_historyState || !IsWindow(g_historyState->window)) return false;
  HWND hwnd = g_historyState->window;
  if (message->hwnd != hwnd && !IsChild(hwnd, message->hwnd)) return false;

  if (message->message == WM_KEYDOWN) {
    if (HandleGalleryKeyDown(*g_historyState, message->wParam)) {
      return true;
    }
  }
  return false;
}

}  // namespace feather
