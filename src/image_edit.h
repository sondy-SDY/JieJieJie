#pragma once
#include "image.h"

namespace feather {

void DrawImageLine(Image& image, POINT from, POINT to, COLORREF color,
                   int thickness = 4, BYTE alpha = 230);
void DrawImageRectangle(Image& image, RECT rect, COLORREF color,
                        int thickness = 4, BYTE alpha = 230);
void DrawImageArrow(Image& image, POINT from, POINT to, COLORREF color,
                    int thickness = 4, BYTE alpha = 230);
void PixelateImageRect(Image& image, RECT rect, int blockSize = 12);
Image RotateImageClockwise(const Image& source);

}  // namespace feather
