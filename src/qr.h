#pragma once
#include "image.h"

namespace feather {

enum class QrEcLevel : uint8_t {
  Low,       // ~7%
  Medium,    // ~15%
  Quartile,  // ~25%
  High       // ~30%
};

struct QrDecodeResult {
  bool ok{false};
  std::string utf8Payload;
  std::wstring text;
  int version{0};
  RECT bounds{};
  bool isUrl{false};
  std::wstring error;
};

// Pure-C++ offline QR Code Version 1-10 decoder & encoder (zero external dependencies).
QrDecodeResult DecodeQr(const Image& image);

Image EncodeQrImage(std::string_view utf8Payload,
                    int modulePx = 8,
                    int quietModules = 4,
                    QrEcLevel ec = QrEcLevel::Medium);

// Renders a themed presentation QR card with caption, suitable for Pin / Copy / Save.
Image RenderQrCard(std::wstring_view text, int targetWidth = 360);

bool IsQrUrl(std::wstring_view text);

}  // namespace feather
