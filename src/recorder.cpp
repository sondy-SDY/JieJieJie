#include "recorder.h"
#include "glass_ui.h"
#include "i18n.h"
#include "theme.h"

#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wincodec.h>

#include <cmath>
#include <cstdio>

namespace feather {
namespace {

constexpr wchar_t kRecorderBorderClass[] = L"FeatherShot.RecorderBorder";
constexpr wchar_t kRecorderHudClass[] = L"FeatherShot.RecorderHud";
constexpr UINT_PTR kRecorderAnimTimerId = 83;
constexpr UINT kRecorderHudRefreshMsg = WM_APP + 95;
constexpr UINT kRecorderHudCloseMsg = WM_APP + 96;

class ScopedCom final {
 public:
  ScopedCom() {
    hr_ = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    needUninit_ = SUCCEEDED(hr_);
  }
  ~ScopedCom() {
    if (needUninit_) CoUninitialize();
  }
  bool Ok() const { return SUCCEEDED(hr_) || hr_ == RPC_E_CHANGED_MODE; }

 private:
  HRESULT hr_{E_FAIL};
  bool needUninit_{false};
};

class ScopedMf final {
 public:
  ScopedMf() {
    hr_ = MFStartup(MF_VERSION);
  }
  ~ScopedMf() {
    if (SUCCEEDED(hr_)) MFShutdown();
  }
  bool Ok() const { return SUCCEEDED(hr_); }
  HRESULT Result() const { return hr_; }

 private:
  HRESULT hr_{E_FAIL};
};

std::wstring FormatHresult(std::wstring_view prefix, HRESULT hr) {
  wchar_t buf[160]{};
  swprintf_s(buf, L"%.*s (0x%08X)",
             static_cast<int>(prefix.size()), prefix.data(),
             static_cast<unsigned>(hr));
  return buf;
}

void SetError(std::wstring* error, std::wstring message) {
  if (error) *error = std::move(message);
}

bool SetGifByteVectorMeta(IWICMetadataQueryWriter* writer, const wchar_t* path,
                          const uint8_t* data, UINT count) {
  if (!writer || !data || count == 0) return false;
  PROPVARIANT prop{};
  PropVariantInit(&prop);
  prop.vt = VT_UI1 | VT_VECTOR;
  prop.caub.cElems = count;
  prop.caub.pElems = static_cast<UCHAR*>(CoTaskMemAlloc(count));
  if (!prop.caub.pElems) return false;
  std::memcpy(prop.caub.pElems, data, count);
  const HRESULT hr = writer->SetMetadataByName(path, &prop);
  PropVariantClear(&prop);
  return SUCCEEDED(hr);
}

Image FitFrameToSize(const Image& src, int targetW, int targetH) {
  if (src.width == targetW && src.height == targetH) return src;
  Image out;
  out.width = targetW;
  out.height = targetH;
  out.pixels.resize(static_cast<size_t>(targetW) * static_cast<size_t>(targetH) * 4, 0);
  const int copyW = std::min(src.width, targetW);
  const int copyH = std::min(src.height, targetH);
  for (int y = 0; y < targetH; ++y) {
    const int sy = std::min(y, copyH - 1);
    uint8_t* dstRow = out.row(y);
    const uint8_t* srcRow = src.row(sy);
    std::memcpy(dstRow, srcRow, static_cast<size_t>(copyW) * 4);
    for (int x = copyW; x < targetW; ++x) {
      std::memcpy(dstRow + static_cast<size_t>(x) * 4,
                  srcRow + static_cast<size_t>(copyW - 1) * 4, 4);
    }
  }
  return out;
}

bool TryEncodeMp4H264Internal(const std::vector<RecorderFrame>& frames,
                              int fps,
                              int outW,
                              int outH,
                              const fs::path& outputPath,
                              bool enableHardware,
                              std::wstring* error) {
  ComPtr<IMFAttributes> attrs;
  HRESULT hr = MFCreateAttributes(&attrs, 2);
  if (FAILED(hr)) {
    SetError(error, FormatHresult(L"MFCreateAttributes failed", hr));
    return false;
  }
  attrs->SetGUID(MF_TRANSCODE_CONTAINERTYPE, MFTranscodeContainerType_MPEG4);
  attrs->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, enableHardware ? TRUE : FALSE);

  ComPtr<IMFSinkWriter> writer;
  hr = MFCreateSinkWriterFromURL(outputPath.c_str(), nullptr, attrs.Get(), &writer);
  if (FAILED(hr)) {
    SetError(error, FormatHresult(L"MFCreateSinkWriterFromURL failed", hr));
    return false;
  }

  // Configure H.264 output stream
  ComPtr<IMFMediaType> outType;
  hr = MFCreateMediaType(&outType);
  if (FAILED(hr)) {
    SetError(error, FormatHresult(L"MFCreateMediaType(out) failed", hr));
    return false;
  }
  const UINT64 bitrate = std::clamp<UINT64>(
      static_cast<UINT64>(outW) * static_cast<UINT64>(outH) * static_cast<UINT64>(fps) / 4ULL,
      800'000ULL, 12'000'000ULL);
  outType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
  outType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
  outType->SetUINT32(MF_MT_AVG_BITRATE, static_cast<UINT32>(bitrate));
  outType->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
  MFSetAttributeSize(outType.Get(), MF_MT_FRAME_SIZE,
                     static_cast<UINT32>(outW), static_cast<UINT32>(outH));
  MFSetAttributeRatio(outType.Get(), MF_MT_FRAME_RATE, static_cast<UINT32>(fps), 1);
  MFSetAttributeRatio(outType.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);

  DWORD streamIndex = 0;
  hr = writer->AddStream(outType.Get(), &streamIndex);
  if (FAILED(hr)) {
    SetError(error, FormatHresult(L"SinkWriter AddStream(H264) failed", hr));
    return false;
  }

  // Configure top-down RGB32 (BGRA) input stream
  ComPtr<IMFMediaType> inType;
  hr = MFCreateMediaType(&inType);
  if (FAILED(hr)) {
    SetError(error, FormatHresult(L"MFCreateMediaType(in) failed", hr));
    return false;
  }
  const UINT32 stride = static_cast<UINT32>(outW) * 4u;
  const UINT32 frameBytes = stride * static_cast<UINT32>(outH);
  inType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
  inType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
  inType->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
  inType->SetUINT32(MF_MT_DEFAULT_STRIDE, stride);  // Positive stride = top-down RGB32
  inType->SetUINT32(MF_MT_FIXED_SIZE_SAMPLES, TRUE);
  inType->SetUINT32(MF_MT_ALL_SAMPLES_INDEPENDENT, TRUE);
  inType->SetUINT32(MF_MT_SAMPLE_SIZE, frameBytes);
  MFSetAttributeSize(inType.Get(), MF_MT_FRAME_SIZE,
                     static_cast<UINT32>(outW), static_cast<UINT32>(outH));
  MFSetAttributeRatio(inType.Get(), MF_MT_FRAME_RATE, static_cast<UINT32>(fps), 1);
  MFSetAttributeRatio(inType.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);

  hr = writer->SetInputMediaType(streamIndex, inType.Get(), nullptr);
  if (FAILED(hr)) {
    SetError(error, FormatHresult(L"SinkWriter SetInputMediaType(RGB32) failed", hr));
    return false;
  }

  hr = writer->BeginWriting();
  if (FAILED(hr)) {
    SetError(error, FormatHresult(L"SinkWriter BeginWriting failed", hr));
    return false;
  }

  LONGLONG rtStart = 0;
  const LONGLONG defaultDuration = 10'000'000LL / static_cast<LONGLONG>(fps);

  for (const auto& frame : frames) {
    if (frame.image.empty()) continue;
    const Image fitted = (frame.image.width == outW && frame.image.height == outH)
        ? Image{}
        : FitFrameToSize(frame.image, outW, outH);
    const Image& src = fitted.empty() ? frame.image : fitted;

    ComPtr<IMFMediaBuffer> buffer;
    hr = MFCreateMemoryBuffer(frameBytes, &buffer);
    if (FAILED(hr)) {
      SetError(error, FormatHresult(L"MFCreateMemoryBuffer failed", hr));
      return false;
    }

    BYTE* dst = nullptr;
    hr = buffer->Lock(&dst, nullptr, nullptr);
    if (FAILED(hr)) {
      SetError(error, FormatHresult(L"IMFMediaBuffer Lock failed", hr));
      return false;
    }
    // Copy top-down matching positive MF_MT_DEFAULT_STRIDE
    for (int y = 0; y < outH; ++y) {
      std::memcpy(dst + static_cast<size_t>(y) * stride, src.row(y), stride);
    }
    buffer->Unlock();
    buffer->SetCurrentLength(frameBytes);

    ComPtr<IMFSample> sample;
    hr = MFCreateSample(&sample);
    if (FAILED(hr)) {
      SetError(error, FormatHresult(L"MFCreateSample failed", hr));
      return false;
    }
    sample->AddBuffer(buffer.Get());
    const LONGLONG duration = (frame.delayMs > 0)
        ? std::max<LONGLONG>(10'000LL, static_cast<LONGLONG>(frame.delayMs) * 10'000LL)
        : defaultDuration;
    sample->SetSampleTime(rtStart);
    sample->SetSampleDuration(duration);

    hr = writer->WriteSample(streamIndex, sample.Get());
    if (FAILED(hr)) {
      SetError(error, FormatHresult(L"SinkWriter WriteSample failed", hr));
      return false;
    }
    rtStart += duration;
  }

  hr = writer->Finalize();
  if (FAILED(hr)) {
    SetError(error, FormatHresult(L"SinkWriter Finalize failed", hr));
    return false;
  }
  return true;
}

fs::path DefaultRecordingPath(RecordFormat format) {
  SYSTEMTIME st{};
  GetLocalTime(&st);
  wchar_t name[96]{};
  swprintf_s(name, L"JJJ_rec_%04u-%02u-%02u_%02u-%02u-%02u.%s",
             st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond,
             format == RecordFormat::Mp4 ? L"mp4" : L"gif");
  return DefaultCaptureDirectory() / name;
}

void DrawRecText(Gdiplus::Graphics& g, std::wstring_view text, const Gdiplus::RectF& box,
                 float px, Gdiplus::Color color, Gdiplus::FontStyle style = Gdiplus::FontStyleRegular,
                 Gdiplus::StringAlignment align = Gdiplus::StringAlignmentCenter,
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

void PresentLayered(HWND hwnd, int w, int h, const std::function<void(Gdiplus::Graphics&)>& draw) {
  if (!hwnd || !IsWindow(hwnd) || w <= 0 || h <= 0) return;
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
      g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
      g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
      draw(g);
    }
    SIZE sz{w, h};
    POINT src{0, 0};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    UpdateLayeredWindow(hwnd, screen, nullptr, &sz, mem, &src, 0, &blend, ULW_ALPHA);
  }
  if (old) SelectObject(mem, old);
  if (dib) DeleteObject(dib);
  DeleteDC(mem);
  ReleaseDC(nullptr, screen);
}

}  // namespace

RECT SnapRectForMp4(const RECT& rect) {
  LONG w = std::max<LONG>(2, rect.right - rect.left);
  LONG h = std::max<LONG>(2, rect.bottom - rect.top);
  if ((w & 1) != 0) ++w;
  if ((h & 1) != 0) ++h;
  return RECT{rect.left, rect.top, rect.left + w, rect.top + h};
}

bool EncodeAnimatedGif(const std::vector<RecorderFrame>& frames,
                       const fs::path& outputPath,
                       std::wstring* error) {
  if (frames.empty() || frames.front().image.empty()) {
    SetError(error, L"No frames to encode for GIF.");
    return false;
  }
  if (outputPath.empty()) {
    SetError(error, L"Output path is empty.");
    return false;
  }

  std::error_code ec;
  if (outputPath.has_parent_path()) {
    fs::create_directories(outputPath.parent_path(), ec);
  }

  ScopedCom com;
  if (!com.Ok()) {
    SetError(error, L"COM initialization failed for GIF encoder.");
    return false;
  }

  ComPtr<IWICImagingFactory> factory;
  HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&factory));
  if (FAILED(hr)) {
    SetError(error, FormatHresult(L"Failed to create WICImagingFactory", hr));
    return false;
  }

  ComPtr<IWICStream> stream;
  hr = factory->CreateStream(&stream);
  if (FAILED(hr)) {
    SetError(error, FormatHresult(L"WIC CreateStream failed", hr));
    return false;
  }
  hr = stream->InitializeFromFilename(outputPath.c_str(), GENERIC_WRITE);
  if (FAILED(hr)) {
    SetError(error, FormatHresult(L"WIC InitializeFromFilename failed", hr));
    return false;
  }

  ComPtr<IWICBitmapEncoder> encoder;
  hr = factory->CreateEncoder(GUID_ContainerFormatGif, nullptr, &encoder);
  if (FAILED(hr)) {
    SetError(error, FormatHresult(L"WIC CreateEncoder(GIF) failed", hr));
    return false;
  }
  hr = encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache);
  if (FAILED(hr)) {
    SetError(error, FormatHresult(L"WIC GIF encoder Initialize failed", hr));
    return false;
  }

  // Write GIF89a NETSCAPE2.0 infinite loop application extension
  ComPtr<IWICMetadataQueryWriter> containerWriter;
  if (SUCCEEDED(encoder->GetMetadataQueryWriter(&containerWriter))) {
    const uint8_t appName[11] = {'N', 'E', 'T', 'S', 'C', 'A', 'P', 'E', '2', '.', '0'};
    const uint8_t loopData[4] = {0x03, 0x01, 0x00, 0x00};
    SetGifByteVectorMeta(containerWriter.Get(), L"/appext/Application", appName, 11);
    SetGifByteVectorMeta(containerWriter.Get(), L"/appext/Data", loopData, 4);
  }

  const int targetW = frames.front().image.width;
  const int targetH = frames.front().image.height;

  for (const auto& frame : frames) {
    if (frame.image.empty()) continue;
    const Image fitted = (frame.image.width == targetW && frame.image.height == targetH)
        ? Image{}
        : FitFrameToSize(frame.image, targetW, targetH);
    const Image& src = fitted.empty() ? frame.image : fitted;

    ComPtr<IWICBitmapFrameEncode> frameEncode;
    hr = encoder->CreateNewFrame(&frameEncode, nullptr);
    if (FAILED(hr)) {
      SetError(error, FormatHresult(L"WIC GIF CreateNewFrame failed", hr));
      return false;
    }
    hr = frameEncode->Initialize(nullptr);
    if (FAILED(hr)) {
      SetError(error, FormatHresult(L"WIC GIF frame Initialize failed", hr));
      return false;
    }
    hr = frameEncode->SetSize(static_cast<UINT>(targetW), static_cast<UINT>(targetH));
    if (FAILED(hr)) {
      SetError(error, FormatHresult(L"WIC GIF frame SetSize failed", hr));
      return false;
    }

    // Write Graphic Control Extension delay & disposal metadata
    ComPtr<IWICMetadataQueryWriter> frameWriter;
    if (SUCCEEDED(frameEncode->GetMetadataQueryWriter(&frameWriter))) {
      const USHORT delayCs = static_cast<USHORT>(
          std::clamp<uint32_t>((frame.delayMs + 5u) / 10u, 2u, 65535u));
      PROPVARIANT delayProp{};
      PropVariantInit(&delayProp);
      delayProp.vt = VT_UI2;
      delayProp.uiVal = delayCs;
      frameWriter->SetMetadataByName(L"/grctlext/Delay", &delayProp);
      PropVariantClear(&delayProp);

      PROPVARIANT dispProp{};
      PropVariantInit(&dispProp);
      dispProp.vt = VT_UI1;
      dispProp.bVal = 1;  // Keep previous frame
      frameWriter->SetMetadataByName(L"/grctlext/Disposal", &dispProp);
      PropVariantClear(&dispProp);

      PROPVARIANT transProp{};
      PropVariantInit(&transProp);
      transProp.vt = VT_BOOL;
      transProp.boolVal = VARIANT_FALSE;
      frameWriter->SetMetadataByName(L"/grctlext/TransparencyFlag", &transProp);
      PropVariantClear(&transProp);
    }

    ComPtr<IWICBitmap> wicBitmap;
    hr = factory->CreateBitmapFromMemory(
        static_cast<UINT>(targetW), static_cast<UINT>(targetH),
        GUID_WICPixelFormat32bppBGRA,
        static_cast<UINT>(src.stride()),
        static_cast<UINT>(src.pixels.size()),
        const_cast<BYTE*>(src.pixels.data()),
        &wicBitmap);
    if (FAILED(hr)) {
      SetError(error, FormatHresult(L"WIC CreateBitmapFromMemory failed", hr));
      return false;
    }

    ComPtr<IWICPalette> palette;
    hr = factory->CreatePalette(&palette);
    if (FAILED(hr)) {
      SetError(error, FormatHresult(L"WIC CreatePalette failed", hr));
      return false;
    }
    hr = palette->InitializeFromBitmap(wicBitmap.Get(), 256, FALSE);
    if (FAILED(hr)) {
      palette->InitializePredefined(WICBitmapPaletteTypeFixedHalftone256, FALSE);
    }

    ComPtr<IWICFormatConverter> converter;
    hr = factory->CreateFormatConverter(&converter);
    if (FAILED(hr)) {
      SetError(error, FormatHresult(L"WIC CreateFormatConverter failed", hr));
      return false;
    }
    hr = converter->Initialize(wicBitmap.Get(), GUID_WICPixelFormat8bppIndexed,
                               WICBitmapDitherTypeErrorDiffusion, palette.Get(),
                               0.0, WICBitmapPaletteTypeCustom);
    if (FAILED(hr)) {
      SetError(error, FormatHresult(L"WIC FormatConverter Initialize failed", hr));
      return false;
    }

    WICPixelFormatGUID pf = GUID_WICPixelFormat8bppIndexed;
    frameEncode->SetPixelFormat(&pf);
    frameEncode->SetPalette(palette.Get());

    hr = frameEncode->WriteSource(converter.Get(), nullptr);
    if (FAILED(hr)) {
      SetError(error, FormatHresult(L"WIC GIF WriteSource failed", hr));
      return false;
    }
    hr = frameEncode->Commit();
    if (FAILED(hr)) {
      SetError(error, FormatHresult(L"WIC GIF frame Commit failed", hr));
      return false;
    }
  }

  hr = encoder->Commit();
  if (FAILED(hr)) {
    SetError(error, FormatHresult(L"WIC GIF encoder Commit failed", hr));
    return false;
  }
  return true;
}

bool EncodeMp4H264(const std::vector<RecorderFrame>& frames,
                   int fps,
                   const fs::path& outputPath,
                   std::wstring* error) {
  if (frames.empty() || frames.front().image.empty()) {
    SetError(error, L"No frames to encode for MP4.");
    return false;
  }
  if (outputPath.empty()) {
    SetError(error, L"Output path is empty.");
    return false;
  }

  const int clampedFps = std::clamp(fps, 1, 60);
  int outW = std::max(2, frames.front().image.width);
  int outH = std::max(2, frames.front().image.height);
  if ((outW & 1) != 0) ++outW;
  if ((outH & 1) != 0) ++outH;

  std::error_code ec;
  if (outputPath.has_parent_path()) {
    fs::create_directories(outputPath.parent_path(), ec);
  }

  ScopedCom com;
  if (!com.Ok()) {
    SetError(error, L"COM initialization failed for MP4 encoder.");
    return false;
  }
  ScopedMf mf;
  if (!mf.Ok()) {
    SetError(error, FormatHresult(L"MFStartup failed", mf.Result()));
    return false;
  }

  // Try hardware transforms first, falling back gracefully to software H.264 MFT.
  std::wstring hwError;
  if (TryEncodeMp4H264Internal(frames, clampedFps, outW, outH, outputPath, true, &hwError)) {
    return true;
  }
  fs::remove(outputPath, ec);
  std::wstring swError;
  if (TryEncodeMp4H264Internal(frames, clampedFps, outW, outH, outputPath, false, &swError)) {
    return true;
  }
  fs::remove(outputPath, ec);
  SetError(error, swError.empty() ? hwError : swError);
  return false;
}

// ---------------------------------------------------------------------------
// RegionRecorder (Pimpl): Live Capture Thread + WDA_EXCLUDEFROMCAPTURE HUD
// ---------------------------------------------------------------------------

struct RegionRecorder::Impl {
  static constexpr int kHudW = 364;
  static constexpr int kHudH = 40;
  static constexpr int kBorderPad = 4;

  HINSTANCE instance{};
  HWND owner{};
  RecorderOptions options{};
  RECT captureRect{};
  RecorderFinishedCallback callback;

  std::atomic_bool recording{false};
  std::atomic_bool paused{false};
  std::atomic_bool encoding{false};
  std::atomic_bool stopRequested{false};
  std::atomic_bool cancelRequested{false};
  std::atomic<uint32_t> elapsedMs{0};
  std::atomic<int> frameCount{0};
  std::atomic<int> formatVal{0};  // 0 = Gif, 1 = Mp4
  std::atomic<int> fpsVal{15};
  std::atomic_bool formatLocked{false};

  std::atomic<HWND> hudHwnd{nullptr};
  std::atomic<HWND> borderHwnd{nullptr};
  std::thread hudThread;
  std::thread captureThread;

  float scale{1.0f};
  int hoverHit{0};
  bool draggingHud{false};
  POINT dragOffset{};
  uint32_t animTick{0};

  ~Impl() {
    Shutdown();
  }

  void Shutdown() {
    cancelRequested.store(true);
    stopRequested.store(true);
    CloseHudWindows();
    if (captureThread.joinable()) captureThread.join();
    if (hudThread.joinable()) hudThread.join();
    recording.store(false);
  }

  void CloseHudWindows() {
    HWND h = hudHwnd.load();
    if (h && IsWindow(h)) PostMessageW(h, kRecorderHudCloseMsg, 0, 0);
    HWND b = borderHwnd.load();
    if (b && IsWindow(b)) PostMessageW(b, kRecorderHudCloseMsg, 0, 0);
  }

  bool StartSession(HINSTANCE inst, HWND own, RecorderOptions opts, RecorderFinishedCallback cb) {
    if (recording.load()) return false;
    if (captureThread.joinable()) captureThread.join();
    if (hudThread.joinable()) hudThread.join();

    if (!IsUsefulRect(opts.screenRect)) return false;

    instance = inst ? inst : GetModuleHandleW(nullptr);
    owner = own;
    options = std::move(opts);
    if (options.format == RecordFormat::Mp4) {
      captureRect = SnapRectForMp4(options.screenRect);
    } else {
      captureRect = options.screenRect;
    }
    options.fps = std::clamp(options.fps, 1, 60);
    options.maxSeconds = std::clamp(options.maxSeconds, 1, 600);
    callback = std::move(cb);

    paused.store(false);
    encoding.store(false);
    stopRequested.store(false);
    cancelRequested.store(false);
    elapsedMs.store(0);
    frameCount.store(0);
    formatVal.store(options.format == RecordFormat::Mp4 ? 1 : 0);
    fpsVal.store(options.fps);
    formatLocked.store(false);
    recording.store(true);

    hudThread = std::thread([this] { HudThreadMain(); });
    captureThread = std::thread([this] { CaptureThreadMain(); });
    return true;
  }

  void CaptureThreadMain() {
    ScopedCom com;
    std::vector<RecorderFrame> frames;
    const auto maxDur = std::chrono::seconds(options.maxSeconds);
    auto lastTick = std::chrono::steady_clock::now();
    uint32_t accumulatedMs = 0;

    while (!stopRequested.load() && !cancelRequested.load()) {
      const int currentFps = std::clamp(fpsVal.load(), 1, 60);
      const auto frameInterval = std::chrono::milliseconds(std::max(16, 1000 / currentFps));

      if (paused.load()) {
        Sleep(40);
        lastTick = std::chrono::steady_clock::now();
        continue;
      }

      if ((GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0) {
        stopRequested.store(true);
        break;
      }

      const auto now = std::chrono::steady_clock::now();
      const uint32_t stepMs = static_cast<uint32_t>(
          std::chrono::duration_cast<std::chrono::milliseconds>(now - lastTick).count());
      lastTick = now;

      Image img = CaptureScreenRect(captureRect, options.includeCursor);
      if (!img.empty()) {
        if (!frames.empty()) {
          frames.back().delayMs = std::clamp<uint32_t>(stepMs, 16u, 5000u);
          accumulatedMs += frames.back().delayMs;
        }
        RecorderFrame rf;
        rf.image = std::move(img);
        rf.delayMs = static_cast<uint32_t>(frameInterval.count());
        frames.push_back(std::move(rf));
        formatLocked.store(true);
        frameCount.store(static_cast<int>(frames.size()));
        elapsedMs.store(accumulatedMs);
      }

      if (std::chrono::milliseconds(accumulatedMs) >= maxDur) {
        stopRequested.store(true);
        break;
      }

      const auto afterCapture = std::chrono::steady_clock::now();
      const auto spent = std::chrono::duration_cast<std::chrono::milliseconds>(afterCapture - now);
      if (spent < frameInterval) {
        const auto remain = static_cast<int>((frameInterval - spent).count());
        const int slices = std::max(1, remain / 20);
        for (int i = 0; i < slices; ++i) {
          if (stopRequested.load() || cancelRequested.load()) break;
          Sleep(static_cast<DWORD>(remain / slices));
        }
      }
    }

    RecorderResult result;
    result.format = formatVal.load() == 1 ? RecordFormat::Mp4 : RecordFormat::Gif;
    result.frameCount = static_cast<int>(frames.size());
    result.durationMs = accumulatedMs;

    if (cancelRequested.load() || frames.empty()) {
      result.cancelled = cancelRequested.load();
      result.ok = false;
      if (!result.cancelled) result.error = L"No frames were captured.";
    } else {
      encoding.store(true);
      HWND h = hudHwnd.load();
      if (h && IsWindow(h)) PostMessageW(h, kRecorderHudRefreshMsg, 0, 0);

      result.previewFrame = frames.front().image;
      fs::path targetPath = options.outputPath.empty()
          ? DefaultRecordingPath(result.format)
          : options.outputPath;
      if (result.format == RecordFormat::Mp4) {
        result.ok = EncodeMp4H264(frames, fpsVal.load(), targetPath, &result.error);
      } else {
        result.ok = EncodeAnimatedGif(frames, targetPath, &result.error);
      }
      if (result.ok) {
        result.outputPath = targetPath;
        std::error_code ec;
        result.fileSizeBytes = fs::file_size(targetPath, ec);
      }
    }

    encoding.store(false);
    recording.store(false);
    CloseHudWindows();

    if (callback) {
      callback(std::move(result));
    }
  }

  // Hit rects in HUD logical coordinates (364 x 40)
  RECT GifBtnRect() const { return RECT{82, 7, 114, 33}; }
  RECT Mp4BtnRect() const { return RECT{115, 7, 150, 33}; }
  RECT FpsBtnRect() const { return RECT{156, 7, 206, 33}; }
  RECT PauseBtnRect() const { return RECT{216, 6, 246, 34}; }
  RECT StopBtnRect() const { return RECT{252, 6, 322, 34}; }
  RECT CancelBtnRect() const { return RECT{328, 6, 356, 34}; }

  int HitHud(POINT logical) const {
    const RECT rGif = GifBtnRect();
    const RECT rMp4 = Mp4BtnRect();
    const RECT rFps = FpsBtnRect();
    const RECT rPause = PauseBtnRect();
    const RECT rStop = StopBtnRect();
    const RECT rCancel = CancelBtnRect();
    if (!formatLocked.load() && PtInRect(&rGif, logical)) return 1;
    if (!formatLocked.load() && PtInRect(&rMp4, logical)) return 2;
    if (!formatLocked.load() && PtInRect(&rFps, logical)) return 3;
    if (PtInRect(&rPause, logical)) return 4;
    if (PtInRect(&rStop, logical)) return 5;
    if (PtInRect(&rCancel, logical)) return 6;
    return 0;
  }

  void DrawBorder(Gdiplus::Graphics& g, int w, int h) {
    const auto& theme = CurrentTheme();
    const float phase = 0.5f + 0.5f * std::sin(static_cast<float>(animTick) * 0.22f);
    const BYTE alpha = paused.load()
        ? 180
        : static_cast<BYTE>(175.0f + 80.0f * phase);
    const Gdiplus::Color rimCol = paused.load()
        ? Gdiplus::Color(alpha, theme.semanticWarning.GetR(), theme.semanticWarning.GetG(), theme.semanticWarning.GetB())
        : Gdiplus::Color(alpha, 239, 68, 68);
    const float stroke = std::max(2.0f, 2.5f * scale);
    Gdiplus::Pen glow(Gdiplus::Color(static_cast<BYTE>(alpha / 3), rimCol.GetR(), rimCol.GetG(), rimCol.GetB()),
                      stroke + 2.0f);
    Gdiplus::Pen pen(rimCol, stroke);
    const float inset = stroke * 0.5f;
    g.DrawRectangle(&glow, inset, inset, static_cast<float>(w) - stroke, static_cast<float>(h) - stroke);
    g.DrawRectangle(&pen, inset, inset, static_cast<float>(w) - stroke, static_cast<float>(h) - stroke);
  }

  void DrawHud(Gdiplus::Graphics& g) {
    const auto& theme = CurrentTheme();
    g.ScaleTransform(scale, scale);

    const float w = static_cast<float>(kHudW);
    const float h = static_cast<float>(kHudH);
    auto pill = CreateThemePath(Gdiplus::RectF(0.5f, 0.5f, w - 1.0f, h - 1.0f),
                                theme.chamfered ? 10.0f : 20.0f, theme.chamfered);
    Gdiplus::LinearGradientBrush bg(Gdiplus::PointF(0, 0), Gdiplus::PointF(w, h),
                                    theme.bgGradientStart, theme.bgGradientEnd);
    g.FillPath(&bg, pill.get());
    Gdiplus::Pen border(theme.borderColor, 1.0f);
    g.DrawPath(&border, pill.get());

    // Pulsing red REC indicator
    const bool isPaused = paused.load();
    const bool isEncoding = encoding.load();
    const float pulse = 0.45f + 0.55f * std::sin(static_cast<float>(animTick) * 0.25f);
    const Gdiplus::Color dotCol = isEncoding
        ? theme.accentPrimary
        : (isPaused ? theme.semanticWarning
                    : Gdiplus::Color(static_cast<BYTE>(120 + 135 * pulse), 248, 82, 82));
    Gdiplus::SolidBrush dotBrush(dotCol);
    g.FillEllipse(&dotBrush, 14.0f, 15.0f, 10.0f, 10.0f);

    // Elapsed timer MM:SS (or Encoding status)
    if (isEncoding) {
      DrawRecText(g, TrDual(L"Encoding…", L"编码中…"),
                  Gdiplus::RectF(28.0f, 0.0f, 180.0f, h), 11.5f,
                  theme.textPrimary, Gdiplus::FontStyleBold, Gdiplus::StringAlignmentNear);
      return;
    }

    const uint32_t totalSec = elapsedMs.load() / 1000u;
    wchar_t timerStr[16]{};
    swprintf_s(timerStr, L"%02u:%02u", totalSec / 60u, totalSec % 60u);
    DrawRecText(g, timerStr, Gdiplus::RectF(28.0f, 0.0f, 50.0f, h), 12.0f,
                theme.textPrimary, Gdiplus::FontStyleBold, Gdiplus::StringAlignmentNear,
                MonoFontFamily());

    // Segmented GIF | MP4 toggle (dimmed/locked once recording started)
    const bool isMp4 = formatVal.load() == 1;
    const bool locked = formatLocked.load();
    auto drawSeg = [&](const RECT& r, const wchar_t* label, bool active, bool hot) {
      Gdiplus::RectF rf(static_cast<float>(r.left), static_cast<float>(r.top),
                        static_cast<float>(RectWidth(r)), static_cast<float>(RectHeight(r)));
      auto p = CreateThemePath(rf, 6.0f, theme.chamfered);
      Gdiplus::Color fill = active
          ? Gdiplus::Color(locked ? 110 : 170, theme.accentPrimary.GetR(),
                           theme.accentPrimary.GetG(), theme.accentPrimary.GetB())
          : (hot ? theme.surfaceHover : theme.surfaceInput);
      Gdiplus::SolidBrush fb(fill);
      g.FillPath(&fb, p.get());
      DrawRecText(g, label, rf, 10.0f,
                  active ? theme.textOnAccent : theme.textMuted,
                  active ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular,
                  Gdiplus::StringAlignmentCenter, MonoFontFamily());
    };
    drawSeg(GifBtnRect(), L"GIF", !isMp4, hoverHit == 1);
    drawSeg(Mp4BtnRect(), L"MP4", isMp4, hoverHit == 2);

    // FPS chip
    const RECT rFps = FpsBtnRect();
    Gdiplus::RectF fpsF(static_cast<float>(rFps.left), static_cast<float>(rFps.top),
                        static_cast<float>(RectWidth(rFps)), static_cast<float>(RectHeight(rFps)));
    auto fpsPath = CreateThemePath(fpsF, 6.0f, theme.chamfered);
    Gdiplus::SolidBrush fpsBg(hoverHit == 3 ? theme.surfaceHover : theme.surfaceInput);
    g.FillPath(&fpsBg, fpsPath.get());
    wchar_t fpsText[24]{};
    swprintf_s(fpsText, L"%d FPS", fpsVal.load());
    DrawRecText(g, fpsText, fpsF, 9.5f, theme.textSecondary, Gdiplus::FontStyleRegular,
                Gdiplus::StringAlignmentCenter, MonoFontFamily());

    // Divider
    Gdiplus::Pen sep(theme.borderSubtle, 1.0f);
    g.DrawLine(&sep, 211.0f, 10.0f, 211.0f, 30.0f);

    // Pause / Resume button
    const RECT rPause = PauseBtnRect();
    Gdiplus::RectF pauseF(static_cast<float>(rPause.left), static_cast<float>(rPause.top),
                          static_cast<float>(RectWidth(rPause)), static_cast<float>(RectHeight(rPause)));
    auto pausePath = CreateThemePath(pauseF, 8.0f, theme.chamfered);
    Gdiplus::SolidBrush pauseBg(hoverHit == 4 ? theme.surfaceHover : theme.surfaceCard);
    g.FillPath(&pauseBg, pausePath.get());
    DrawUiIcon(g, isPaused ? UiIcon::Play : UiIcon::Pause,
               Gdiplus::RectF(pauseF.X + 7.5f, pauseF.Y + 6.5f, 15.0f, 15.0f),
               isPaused ? theme.semanticSuccess : theme.textPrimary, 1.45f);

    // Stop button (red pill)
    const RECT rStop = StopBtnRect();
    Gdiplus::RectF stopF(static_cast<float>(rStop.left), static_cast<float>(rStop.top),
                         static_cast<float>(RectWidth(rStop)), static_cast<float>(RectHeight(rStop)));
    auto stopPath = CreateThemePath(stopF, 8.0f, theme.chamfered);
    Gdiplus::SolidBrush stopBg(hoverHit == 5
        ? Gdiplus::Color(255, 220, 38, 38)
        : Gdiplus::Color(235, 239, 68, 68));
    g.FillPath(&stopBg, stopPath.get());
    DrawUiIcon(g, UiIcon::Stop, Gdiplus::RectF(stopF.X + 8.0f, stopF.Y + 7.5f, 13.0f, 13.0f),
               Gdiplus::Color(255, 255, 255, 255), 1.4f);
    DrawRecText(g, Tr(StrId::ActionStop),
                Gdiplus::RectF(stopF.X + 23.0f, stopF.Y, stopF.Width - 26.0f, stopF.Height),
                11.0f, Gdiplus::Color(255, 255, 255, 255), Gdiplus::FontStyleBold,
                Gdiplus::StringAlignmentCenter);

    // Cancel button
    const RECT rCancel = CancelBtnRect();
    Gdiplus::RectF cancelF(static_cast<float>(rCancel.left), static_cast<float>(rCancel.top),
                           static_cast<float>(RectWidth(rCancel)), static_cast<float>(RectHeight(rCancel)));
    if (hoverHit == 6) {
      auto cPath = CreateThemePath(cancelF, 8.0f, theme.chamfered);
      Gdiplus::SolidBrush cBg(theme.surfaceHover);
      g.FillPath(&cBg, cPath.get());
    }
    DrawUiIcon(g, UiIcon::Close, Gdiplus::RectF(cancelF.X + 7.0f, cancelF.Y + 7.0f, 14.0f, 14.0f),
               theme.textSecondary, 1.45f);
  }

  void RepaintBorder() {
    HWND b = borderHwnd.load();
    if (!b || !IsWindow(b)) return;
    RECT rc{};
    GetWindowRect(b, &rc);
    const int w = RectWidth(rc), h = RectHeight(rc);
    PresentLayered(b, w, h, [&](Gdiplus::Graphics& g) { DrawBorder(g, w, h); });
  }

  void RepaintHud() {
    HWND h = hudHwnd.load();
    if (!h || !IsWindow(h)) return;
    RECT rc{};
    GetWindowRect(h, &rc);
    PresentLayered(h, RectWidth(rc), RectHeight(rc), [&](Gdiplus::Graphics& g) { DrawHud(g); });
  }

  void HudThreadMain() {
    WNDCLASSEXW clsBorder{sizeof(clsBorder)};
    clsBorder.hInstance = instance;
    clsBorder.lpfnWndProc = BorderProc;
    clsBorder.lpszClassName = kRecorderBorderClass;
    RegisterClassExW(&clsBorder);

    WNDCLASSEXW clsHud{sizeof(clsHud)};
    clsHud.hInstance = instance;
    clsHud.lpfnWndProc = HudProc;
    clsHud.lpszClassName = kRecorderHudClass;
    clsHud.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassExW(&clsHud);

    const POINT anchor{(captureRect.left + captureRect.right) / 2,
                       (captureRect.top + captureRect.bottom) / 2};
    HMONITOR mon = MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(mon, &mi);
    scale = static_cast<float>(EffectiveMonitorDpi(mon)) / 96.0f;

    const int pad = static_cast<int>(std::lround(kBorderPad * scale));
    const int bw = RectWidth(captureRect) + pad * 2;
    const int bh = RectHeight(captureRect) + pad * 2;
    HWND bWnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT | WS_EX_LAYERED,
        kRecorderBorderClass, kAppName, WS_POPUP,
        captureRect.left - pad, captureRect.top - pad, bw, bh,
        nullptr, nullptr, instance, this);
    if (bWnd) {
      borderHwnd.store(bWnd);
      SetWindowExcludeFromCapture(bWnd, true);
      ShowWindow(bWnd, SW_SHOWNOACTIVATE);
      RepaintBorder();
    }

    const int hw = static_cast<int>(std::lround(kHudW * scale));
    const int hh = static_cast<int>(std::lround(kHudH * scale));
    const int gap = static_cast<int>(std::lround(12.0f * scale));
    int hx = (captureRect.left + captureRect.right - hw) / 2;
    hx = std::clamp(hx, static_cast<int>(mi.rcWork.left + 8),
                    std::max(static_cast<int>(mi.rcWork.left + 8),
                             static_cast<int>(mi.rcWork.right - hw - 8)));
    int hy = captureRect.bottom + gap;
    if (hy + hh > mi.rcWork.bottom - 8) {
      hy = captureRect.top - gap - hh;
    }
    if (hy < mi.rcWork.top + 8) {
      hy = mi.rcWork.top + 12;
    }

    HWND hWnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED,
        kRecorderHudClass, kAppName, WS_POPUP,
        hx, hy, hw, hh,
        nullptr, nullptr, instance, this);
    if (hWnd) {
      hudHwnd.store(hWnd);
      SetWindowExcludeFromCapture(hWnd, true);
      ShowWindow(hWnd, SW_SHOWNOACTIVATE);
      SetTimer(hWnd, kRecorderAnimTimerId, 120, nullptr);
      RepaintHud();
    }

    if (!recording.load()) {
      if (bWnd && IsWindow(bWnd)) DestroyWindow(bWnd);
      if (hWnd && IsWindow(hWnd)) DestroyWindow(hWnd);
      borderHwnd.store(nullptr);
      hudHwnd.store(nullptr);
      return;
    }

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
      TranslateMessage(&msg);
      DispatchMessageW(&msg);
    }
    borderHwnd.store(nullptr);
    hudHwnd.store(nullptr);
  }

  static LRESULT CALLBACK BorderProc(HWND wnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == kRecorderHudCloseMsg) {
      DestroyWindow(wnd);
      return 0;
    }
    return DefWindowProcW(wnd, msg, wp, lp);
  }

  static LRESULT CALLBACK HudProc(HWND wnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* self = reinterpret_cast<Impl*>(GetWindowLongPtrW(wnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
      self = static_cast<Impl*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
      SetWindowLongPtrW(wnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    if (!self) return DefWindowProcW(wnd, msg, wp, lp);
    switch (msg) {
      case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
      case kRecorderHudRefreshMsg:
        self->RepaintHud();
        return 0;
      case kRecorderHudCloseMsg:
        KillTimer(wnd, kRecorderAnimTimerId);
        DestroyWindow(wnd);
        return 0;
      case WM_TIMER:
        if (wp == kRecorderAnimTimerId) {
          ++self->animTick;
          self->RepaintHud();
          self->RepaintBorder();
        }
        return 0;
      case WM_MOUSEMOVE: {
        if (self->draggingHud) {
          POINT screen{};
          GetCursorPos(&screen);
          SetWindowPos(wnd, HWND_TOPMOST,
                       screen.x - self->dragOffset.x,
                       screen.y - self->dragOffset.y,
                       0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
          return 0;
        }
        const POINT logical{static_cast<LONG>(std::lround(GET_X_LPARAM(lp) / self->scale)),
                            static_cast<LONG>(std::lround(GET_Y_LPARAM(lp) / self->scale))};
        const int hit = self->HitHud(logical);
        if (hit != self->hoverHit) {
          self->hoverHit = hit;
          self->RepaintHud();
        }
        return 0;
      }
      case WM_LBUTTONDOWN: {
        const POINT logical{static_cast<LONG>(std::lround(GET_X_LPARAM(lp) / self->scale)),
                            static_cast<LONG>(std::lround(GET_Y_LPARAM(lp) / self->scale))};
        const int hit = self->HitHud(logical);
        if (hit == 1 && !self->formatLocked.load()) {
          self->formatVal.store(0);
          self->fpsVal.store(15);
          self->RepaintHud();
        } else if (hit == 2 && !self->formatLocked.load()) {
          self->formatVal.store(1);
          self->fpsVal.store(30);
          self->RepaintHud();
        } else if (hit == 3 && !self->formatLocked.load()) {
          const bool isMp4 = self->formatVal.load() == 1;
          const int cur = self->fpsVal.load();
          self->fpsVal.store(isMp4 ? (cur == 24 ? 30 : 24)
                                   : (cur == 10 ? 15 : (cur == 15 ? 20 : 10)));
          self->RepaintHud();
        } else if (hit == 4) {
          self->paused.store(!self->paused.load());
          self->RepaintHud();
          self->RepaintBorder();
        } else if (hit == 5) {
          self->stopRequested.store(true);
        } else if (hit == 6) {
          self->cancelRequested.store(true);
        } else {
          RECT rc{};
          GetWindowRect(wnd, &rc);
          POINT screen{};
          GetCursorPos(&screen);
          self->dragOffset = POINT{screen.x - rc.left, screen.y - rc.top};
          self->draggingHud = true;
          SetCapture(wnd);
        }
        return 0;
      }
      case WM_LBUTTONUP:
        if (self->draggingHud) {
          self->draggingHud = false;
          ReleaseCapture();
        }
        return 0;
      case WM_SETCURSOR: {
        POINT pt{};
        GetCursorPos(&pt);
        ScreenToClient(wnd, &pt);
        const POINT logical{static_cast<LONG>(std::lround(pt.x / self->scale)),
                            static_cast<LONG>(std::lround(pt.y / self->scale))};
        SetCursor(LoadCursorW(nullptr, self->HitHud(logical) ? IDC_HAND : IDC_SIZEALL));
        return TRUE;
      }
      case WM_DESTROY:
        KillTimer(wnd, kRecorderAnimTimerId);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(wnd, msg, wp, lp);
  }
};

RegionRecorder::RegionRecorder() : impl_(std::make_unique<Impl>()) {}
RegionRecorder::~RegionRecorder() = default;

bool RegionRecorder::Start(HINSTANCE instance, HWND owner, RecorderOptions options,
                           RecorderFinishedCallback callback) {
  return impl_->StartSession(instance, owner, std::move(options), std::move(callback));
}

void RegionRecorder::TogglePause() {
  if (!impl_->recording.load()) return;
  impl_->paused.store(!impl_->paused.load());
  HWND h = impl_->hudHwnd.load();
  if (h && IsWindow(h)) PostMessageW(h, kRecorderHudRefreshMsg, 0, 0);
}

void RegionRecorder::Stop() {
  impl_->stopRequested.store(true);
}

void RegionRecorder::Cancel() {
  impl_->cancelRequested.store(true);
}

bool RegionRecorder::IsRecording() const {
  return impl_->recording.load();
}

bool RegionRecorder::IsPaused() const {
  return impl_->paused.load();
}

uint32_t RegionRecorder::ElapsedMs() const {
  return impl_->elapsedMs.load();
}

int RegionRecorder::FrameCount() const {
  return impl_->frameCount.load();
}

}  // namespace feather
