#pragma once
#include "image.h"

namespace feather {

struct RecorderFrame {
  Image image;
  uint32_t delayMs{66};
};

struct RecorderOptions {
  RECT screenRect{};
  RecordFormat format{RecordFormat::Gif};
  int fps{15};                // GIF: 10/15/20, MP4: 24/30
  bool includeCursor{true};
  int maxSeconds{60};
  fs::path outputPath;        // Optional; auto-generated in capture dir when empty
};

struct RecorderResult {
  bool ok{false};
  bool cancelled{false};
  RecordFormat format{RecordFormat::Gif};
  fs::path outputPath;
  int frameCount{0};
  uint32_t durationMs{0};
  uint64_t fileSizeBytes{0};
  Image previewFrame;
  std::wstring error;
};

using RecorderFinishedCallback = std::function<void(RecorderResult)>;

// Headless-testable native encoders: WIC animated GIF89a + Media Foundation H.264 MP4.
bool EncodeAnimatedGif(const std::vector<RecorderFrame>& frames,
                       const fs::path& outputPath,
                       std::wstring* error = nullptr);

bool EncodeMp4H264(const std::vector<RecorderFrame>& frames,
                   int fps,
                   const fs::path& outputPath,
                   std::wstring* error = nullptr);

// Snaps odd width/height to even dimensions >= 2 for H.264 YUV420 compatibility.
RECT SnapRectForMp4(const RECT& rect);

// Live region recorder managing capture thread + WDA_EXCLUDEFROMCAPTURE floating HUD.
class RegionRecorder final {
 public:
  RegionRecorder();
  ~RegionRecorder();
  RegionRecorder(const RegionRecorder&) = delete;
  RegionRecorder& operator=(const RegionRecorder&) = delete;

  bool Start(HINSTANCE instance, HWND owner, RecorderOptions options,
             RecorderFinishedCallback callback);
  void TogglePause();
  void Stop();
  void Cancel();

  bool IsRecording() const;
  bool IsPaused() const;
  uint32_t ElapsedMs() const;
  int FrameCount() const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace feather
