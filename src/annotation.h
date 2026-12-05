#pragma once
#include "image.h"
#include "ocr.h"

namespace feather {

enum class ToolKind : uint8_t {
  Select,
  Pen,
  Highlighter,
  Arrow,
  DoubleArrow,
  Line,
  Rect,
  RoundRect,
  Ellipse,
  Text,
  Callout,
  StepBadge,
  Mosaic,
  GaussianBlur,
  SolidRedact,
  Spotlight,
  Eraser,
  Crop
};

enum class StepSequenceStyle : uint8_t {
  Numeric,     // 1, 2, 3...
  UpperAlpha,  // A, B, C...
  LowerAlpha   // a, b, c...
};

enum class TextBackdropStyle : uint8_t {
  None,
  Halo,
  Pill,
  CalloutBubble
};

struct AnnotationStyle {
  COLORREF color{RGB(255, 69, 58)};
  COLORREF fillColor{RGB(255, 69, 58)};
  bool filled{false};
  float strokeWidth{4.0f};
  BYTE opacity{255};
  float fontSize{20.0f};
  bool bold{false};
  TextBackdropStyle textBackdrop{TextBackdropStyle::Halo};
  int privacyStrength{12};
  StepSequenceStyle stepStyle{StepSequenceStyle::Numeric};
};

struct AnnotationObject {
  uint64_t id{};
  ToolKind kind{ToolKind::Pen};
  AnnotationStyle style;
  std::vector<POINT> points;  // Image-space coordinates (Pen/Highlighter/Arrow/Line/Callout tail)
  RECT bounds{};              // Image-space bounding rect (Rect/Ellipse/Text/Privacy/Spotlight/Badge)
  std::wstring text;
  int stepNumber{1};
  bool visible{true};
};

struct PiiMatch {
  RECT bounds{};
  std::wstring category;  // e.g. L"email", L"phone", L"ip", L"card", L"secret", L"id"
  std::wstring preview;
};

// Offline regex PII detector over OCR lines (emails, phones, IPv4, credit cards, API keys/tokens).
std::vector<PiiMatch> DetectPiiRegions(const std::vector<OcrLine>& ocrLines);

// Fast in-place image privacy & transform primitives (headless-testable).
void ApplyFastGaussianBlur(Image& image, const RECT& rect, int radius);
void ApplyMosaicBlur(Image& image, const RECT& rect, int blockSize);
Image FlipImageHorizontal(const Image& source);
Image FlipImageVertical(const Image& source);

// Non-destructive vector annotation model shared by CaptureOverlay Edit Stage & PinWindow v2.
class AnnotationDocument {
 public:
  AnnotationDocument();
  ~AnnotationDocument();
  AnnotationDocument(const AnnotationDocument& other);
  AnnotationDocument& operator=(const AnnotationDocument& other);
  AnnotationDocument(AnnotationDocument&& other) noexcept;
  AnnotationDocument& operator=(AnnotationDocument&& other) noexcept;

  uint64_t Add(AnnotationObject object);
  bool Update(uint64_t id, const AnnotationObject& updated);
  bool Remove(uint64_t id);
  void Clear();

  size_t Count() const;
  bool Empty() const;
  const std::vector<AnnotationObject>& Objects() const;
  const AnnotationObject* Find(uint64_t id) const;

  uint64_t SelectedId() const;
  void Select(uint64_t id);
  void ClearSelection();

  // Hit-testing in image-space pixels. Returns 0 when nothing is hit.
  uint64_t HitTest(POINT imagePoint, int tolerancePx = 8) const;
  // Returns handle index: -1 none, 0..7 bbox corners/edges (TL,T,TR,R,BR,B,BL,L), 8 start pt, 9 end pt.
  int HitTestHandle(uint64_t id, POINT imagePoint, int tolerancePx = 8) const;

  bool Move(uint64_t id, int dx, int dy);
  bool Resize(uint64_t id, const RECT& newBounds);
  bool SetStyle(uint64_t id, const AnnotationStyle& style);
  bool SetText(uint64_t id, std::wstring_view text);

  // Groups interactive drag/resize edits into a single undo snapshot.
  void BeginTransaction();
  void CommitTransaction();

  bool CanUndo() const;
  bool CanRedo() const;
  bool Undo();
  bool Redo();

  int NextStepNumber() const;
  void ResetStepCounter(int startAt = 1);

  // Creates privacy annotation objects for every PII match detected in ocrLines.
  size_t AutoRedactPii(const std::vector<OcrLine>& ocrLines,
                       ToolKind privacyTool = ToolKind::Mosaic,
                       int strength = 12);

  // Renders the base image + all non-destructive vector/privacy/spotlight layers into destRect.
  void Render(Gdiplus::Graphics& graphics, const Image& base,
              const Gdiplus::RectF& destRect, bool drawSelectionHandles = false) const;

  // Composites all annotations into a new full-resolution BGRA Image.
  Image Flatten(const Image& base) const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace feather
