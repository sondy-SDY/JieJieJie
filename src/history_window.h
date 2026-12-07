#pragma once
#include "config.h"
#include "history.h"

namespace feather {

enum class HistoryCopyAsFormat : uint8_t {
  Path,
  WslPath,
  Markdown,
  Base64DataUri
};

struct HistoryWindowCallbacks {
  std::function<void(const HistoryEntry&)> onCopyImage;
  std::function<void(const HistoryEntry&)> onReEdit;
  std::function<void(const HistoryEntry&)> onBeautify;
  std::function<void(const HistoryEntry&)> onRePin;
  std::function<void(const HistoryEntry&)> onRunOcr;
  std::function<void(const HistoryEntry&)> onRunAi;
  std::function<void(const HistoryEntry&, HistoryCopyAsFormat)> onCopyAs;
  std::function<void(const HistoryEntry&)> onRevealInExplorer;
  std::function<void()> onOpenFolder;
  std::function<void()> onClose;
};

// --- History Store JSON, Policy & Metadata Helpers (implemented in history.cpp) ---

// Exports filtered history entries + stats as UTF-8 JSON (used by Local API /v2/history).
std::string ExportHistoryJson(const HistoryStore& store, const HistoryFilter& filter = {});
std::string SerializeHistoryEntryJson(const HistoryEntry& entry);

// Policy-aware recording helpers respecting config.historyEnabled and config.historyIncognito.
// When incognito is active or history is disabled, skips disk indexing and returns std::nullopt.
std::optional<HistoryEntry> RecordHistoryCapture(
    HistoryStore& store,
    const Config& config,
    const Image& image,
    CaptureMode mode,
    const fs::path& savedPath = {},
    ImageFormat format = ImageFormat::Png,
    std::wstring_view appName = {},
    std::wstring_view windowTitle = {},
    bool annotated = false,
    bool translated = false,
    std::wstring_view qrPayload = {});

std::optional<HistoryEntry> RecordHistoryRecording(
    HistoryStore& store,
    const Config& config,
    const fs::path& mediaPath,
    const Image& previewFrame,
    RecordFormat format,
    std::wstring_view appName = {});

// Stores/extracts QR payload persisted cleanly inside HistoryEntry tags ("qr:<payload>").
bool UpdateHistoryQrPayload(HistoryStore& store, std::wstring_view id, std::wstring_view qrPayload);
std::wstring ExtractHistoryQrPayload(const HistoryEntry& entry);
std::vector<std::wstring> VisibleHistoryTags(const HistoryEntry& entry);

// Localization & export formatting helpers
std::wstring HistoryModeLabel(CaptureMode mode);
std::wstring HistoryFormatLabel(const HistoryEntry& entry);
std::wstring FormatHistoryTimestamp(int64_t timestampUnixMs);
std::wstring FormatHistoryCopyAs(const HistoryEntry& entry,
                                 HistoryCopyAsFormat format,
                                 const Image* loadedImage = nullptr);

// --- Modern Capture History Gallery Window (980x660 logical px, DPI-scaled) ---

void ShowHistoryWindow(HINSTANCE instance,
                       HWND owner,
                       HistoryStore* store,
                       HistoryWindowCallbacks callbacks = {},
                       const fs::path& captureFolder = {});
void RefreshHistoryWindow();
void ApplyHistoryWindowTheme();
void CloseHistoryWindow();
bool IsHistoryWindowOpen();
bool HandleHistoryWindowMessage(MSG* message);

}  // namespace feather
