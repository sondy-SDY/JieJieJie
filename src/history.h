#pragma once
#include "image.h"

namespace feather {

struct HistoryEntry {
  std::wstring id;
  int64_t timestampUnixMs{0};
  CaptureMode mode{CaptureMode::Region};
  ImageFormat format{ImageFormat::Png};
  fs::path imagePath;
  fs::path thumbnailPath;
  int width{0};
  int height{0};
  uint64_t fileSizeBytes{0};
  std::wstring appName;
  std::wstring windowTitle;
  std::wstring ocrText;
  std::vector<std::wstring> tags;
  bool favorite{false};
  bool annotated{false};
  bool translated{false};
  bool isVideo{false};
};

struct HistoryFilter {
  std::wstring searchQuery;
  std::optional<CaptureMode> mode;
  bool favoritesOnly{false};
  bool annotatedOnly{false};
  bool translatedOnly{false};
  bool videosOnly{false};
  std::wstring tag;
  size_t maxResults{500};
};

struct HistoryStats {
  size_t totalItems{0};
  uint64_t totalBytes{0};
  size_t favoriteCount{0};
};

// Persistent atomic JSON history index + thumbnail store under %LOCALAPPDATA%\JJJ\History.
class HistoryStore final {
 public:
  explicit HistoryStore(fs::path storageRoot = {});
  ~HistoryStore();
  HistoryStore(const HistoryStore&) = delete;
  HistoryStore& operator=(const HistoryStore&) = delete;

  bool Load();

  HistoryEntry AddCapture(const Image& image,
                          CaptureMode mode,
                          const fs::path& savedPath = {},
                          ImageFormat format = ImageFormat::Png,
                          std::wstring_view appName = {},
                          std::wstring_view windowTitle = {},
                          bool annotated = false,
                          bool translated = false);

  HistoryEntry AddRecording(const fs::path& mediaPath,
                            const Image& previewFrame,
                            RecordFormat format,
                            std::wstring_view appName = {});

  std::vector<HistoryEntry> Query(const HistoryFilter& filter = {}) const;
  std::optional<HistoryEntry> FindById(std::wstring_view id) const;

  bool ToggleFavorite(std::wstring_view id);
  bool SetTags(std::wstring_view id, std::vector<std::wstring> tags);
  bool UpdateOcrText(std::wstring_view id, std::wstring_view ocrText);
  bool Remove(std::wstring_view id, bool deleteManagedFiles = true);

  // Prunes non-favorite items beyond maxItems or older than retentionDays (0 = no age limit).
  size_t Prune(int maxItems, int retentionDays);
  void Clear(bool deleteManagedFiles = true);

  HistoryStats Stats() const;
  fs::path StorageDirectory() const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace feather
