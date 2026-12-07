#include "recorder.h"

#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wincodec.h>

#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>

using namespace feather;

#define CHECK(cond)                                                               \
  do {                                                                            \
    if (!(cond)) {                                                                \
      std::cerr << "CHECK failed at " << __FILE__ << ":" << __LINE__              \
                << " -> " << #cond << "\n";                                       \
      std::exit(1);                                                               \
    }                                                                             \
  } while (false)

namespace {

Image MakeAnimatedFrame(int w, int h, int frameIndex) {
  Image img{w, h, {}};
  img.pixels.resize(static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
  for (int y = 0; y < h; ++y) {
    uint8_t* row = img.row(y);
    const bool topHalf = (y < h / 2);
    for (int x = 0; x < w; ++x) {
      const int boxX = 8 + frameIndex * 10;
      const bool inBox = (x >= boxX && x < boxX + 16 && y >= 12 && y < 28);
      uint8_t r = topHalf ? 220 : 24;
      uint8_t g = topHalf ? 36 : 70;
      uint8_t b = topHalf ? 42 : 228;
      if (inBox) {
        r = 250;
        g = 245;
        b = 60;
      }
      row[x * 4 + 0] = b;
      row[x * 4 + 1] = g;
      row[x * 4 + 2] = r;
      row[x * 4 + 3] = 255;
    }
  }
  return img;
}

std::string ReadFileBytes(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  CHECK(in.is_open());
  return std::string((std::istreambuf_iterator<char>(in)),
                     std::istreambuf_iterator<char>());
}

void TestSnapRectForMp4() {
  const RECT r1 = SnapRectForMp4(RECT{10, 20, 111, 83});
  CHECK(r1.left == 10 && r1.top == 20);
  CHECK(RectWidth(r1) == 102 && RectHeight(r1) == 64);

  const RECT r2 = SnapRectForMp4(RECT{0, 0, 100, 80});
  CHECK(RectWidth(r2) == 100 && RectHeight(r2) == 80);

  const RECT r3 = SnapRectForMp4(RECT{5, 5, 6, 6});
  CHECK(RectWidth(r3) == 2 && RectHeight(r3) == 2);
}

void TestGifEncoding(const fs::path& dir) {
  std::vector<RecorderFrame> frames;
  for (int i = 0; i < 4; ++i) {
    frames.push_back(RecorderFrame{MakeAnimatedFrame(96, 64, i), 80});
  }

  const fs::path gifPath = dir / L"test_anim.gif";
  std::wstring error;
  const bool ok = EncodeAnimatedGif(frames, gifPath, &error);
  if (!ok) {
    std::wcerr << L"EncodeAnimatedGif failed: " << error << L"\n";
  }
  CHECK(ok);
  CHECK(fs::exists(gifPath));

  const std::string bytes = ReadFileBytes(gifPath);
  CHECK(bytes.size() > 100);
  CHECK(bytes.compare(0, 6, "GIF89a") == 0);
  CHECK(bytes.find("NETSCAPE2.0") != std::string::npos);

  ComPtr<IWICImagingFactory> factory;
  CHECK(SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                   IID_PPV_ARGS(&factory))));
  ComPtr<IWICBitmapDecoder> decoder;
  CHECK(SUCCEEDED(factory->CreateDecoderFromFilename(
      gifPath.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnLoad, &decoder)));
  UINT frameCount = 0;
  CHECK(SUCCEEDED(decoder->GetFrameCount(&frameCount)));
  CHECK(frameCount == 4);

  ComPtr<IWICBitmapFrameDecode> frame0;
  CHECK(SUCCEEDED(decoder->GetFrame(0, &frame0)));
  UINT w = 0, h = 0;
  CHECK(SUCCEEDED(frame0->GetSize(&w, &h)));
  CHECK(w == 96 && h == 64);

  ComPtr<IWICMetadataQueryReader> reader;
  if (SUCCEEDED(frame0->GetMetadataQueryReader(&reader))) {
    PROPVARIANT delay{};
    PropVariantInit(&delay);
    if (SUCCEEDED(reader->GetMetadataByName(L"/grctlext/Delay", &delay))) {
      CHECK(delay.vt == VT_UI2 && delay.uiVal == 8);
      PropVariantClear(&delay);
    }
  }
}

void TestMp4Encoding(const fs::path& dir) {
  std::vector<RecorderFrame> frames;
  for (int i = 0; i < 6; ++i) {
    frames.push_back(RecorderFrame{MakeAnimatedFrame(95, 63, i), 42});
  }

  const fs::path mp4Path = dir / L"test_video.mp4";
  std::wstring error;
  const bool ok = EncodeMp4H264(frames, 24, mp4Path, &error);
  if (!ok) {
    std::wcerr << L"EncodeMp4H264 failed: " << error << L"\n";
  }
  CHECK(ok);
  CHECK(fs::exists(mp4Path));

  const std::string bytes = ReadFileBytes(mp4Path);
  CHECK(bytes.size() > 256);
  CHECK(bytes.size() >= 12 && bytes.compare(4, 4, "ftyp") == 0);

  CHECK(SUCCEEDED(MFStartup(MF_VERSION)));
  {
    ComPtr<IMFAttributes> attrs;
    CHECK(SUCCEEDED(MFCreateAttributes(&attrs, 1)));
    attrs->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);

    ComPtr<IMFSourceReader> reader;
    CHECK(SUCCEEDED(MFCreateSourceReaderFromURL(mp4Path.c_str(), attrs.Get(), &reader)));

    ComPtr<IMFMediaType> rgbType;
    CHECK(SUCCEEDED(MFCreateMediaType(&rgbType)));
    rgbType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    rgbType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
    CHECK(SUCCEEDED(reader->SetCurrentMediaType(
        static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), nullptr, rgbType.Get())));

    ComPtr<IMFMediaType> actualType;
    CHECK(SUCCEEDED(reader->GetCurrentMediaType(
        static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), &actualType)));
    UINT32 decW = 0, decH = 0;
    CHECK(SUCCEEDED(MFGetAttributeSize(actualType.Get(), MF_MT_FRAME_SIZE, &decW, &decH)));
    CHECK(decW == 96 && decH == 64);

    UINT32 strideU32 = 0;
    LONG stride = static_cast<LONG>(decW * 4);
    if (SUCCEEDED(actualType->GetUINT32(MF_MT_DEFAULT_STRIDE, &strideU32))) {
      stride = static_cast<LONG>(strideU32);
    }

    ComPtr<IMFSample> sample;
    DWORD flags = 0;
    LONGLONG ts = 0;
    for (int attempt = 0; attempt < 6 && !sample; ++attempt) {
      CHECK(SUCCEEDED(reader->ReadSample(
          static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM),
          0, nullptr, &flags, &ts, &sample)));
    }
    CHECK(sample != nullptr);

    ComPtr<IMFMediaBuffer> buf;
    CHECK(SUCCEEDED(sample->ConvertToContiguousBuffer(&buf)));
    BYTE* data = nullptr;
    DWORD curLen = 0;
    CHECK(SUCCEEDED(buf->Lock(&data, nullptr, &curLen)));
    CHECK(data && curLen >= decW * decH * 4);

    const bool bottomUp = (stride < 0);
    const int absStride = std::abs(stride);
    const auto rowPtr = [&](int y) -> const BYTE* {
      const int physY = bottomUp ? (static_cast<int>(decH) - 1 - y) : y;
      return data + static_cast<size_t>(physY) * static_cast<size_t>(absStride);
    };
    const BYTE* topPx = rowPtr(8) + 70 * 4;
    const BYTE* botPx = rowPtr(56) + 70 * 4;
    // Top half red-dominant (R > B + 80), bottom half blue-dominant (B > R + 80)
    CHECK(static_cast<int>(topPx[2]) > static_cast<int>(topPx[0]) + 80);
    CHECK(static_cast<int>(botPx[0]) > static_cast<int>(botPx[2]) + 80);
    buf->Unlock();
  }
  MFShutdown();
}

}  // namespace

int main() {
  const HRESULT comHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  const fs::path tempDir = fs::temp_directory_path() / L"jjj_recorder_test";
  std::error_code ec;
  fs::remove_all(tempDir, ec);
  fs::create_directories(tempDir, ec);

  TestSnapRectForMp4();
  TestGifEncoding(tempDir);
  TestMp4Encoding(tempDir);

  fs::remove_all(tempDir, ec);
  if (SUCCEEDED(comHr)) CoUninitialize();
  std::cout << "recorder tests passed\n";
  return 0;
}
