#pragma once
#include "annotation.h"
#include "image.h"

namespace feather {

void DrawImageLine(Image& image, POINT from, POINT to, COLORREF color,
                   int thickness = 4, BYTE alpha = 230);
void DrawImageRectangle(Image& image, RECT rect, COLORREF color,
                        int thickness = 4, BYTE alpha = 230);
void DrawImageArrow(Image& image, POINT from, POINT to, COLORREF color,
                    int thickness = 4, BYTE alpha = 230);
void PixelateImageRect(Image& image, RECT rect, int blockSize = 12);
void BlurImageRect(Image& image, RECT rect, int radius = 12);
Image RotateImageClockwise(const Image& source);
Image RotateImageCounterClockwise(const Image& source);
Image RotateImage180(const Image& source);

}  // namespace feather
