#include "annotation.h"
#include <cmath>
#include <iostream>
#include <set>

using namespace feather;

namespace {

bool Check(bool cond, const char* msg) {
  if (!cond) {
    std::cerr << "FAIL [annotation]: " << msg << '\n';
    return false;
  }
  return true;
}

Image MakeSolid(int w, int h, uint8_t r, uint8_t g, uint8_t b) {
  Image img{w, h, {}};
  img.pixels.resize(static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
  for (int y = 0; y < h; ++y) {
    uint8_t* row = img.row(y);
    for (int x = 0; x < w; ++x) {
      row[x * 4 + 0] = b;
      row[x * 4 + 1] = g;
      row[x * 4 + 2] = r;
      row[x * 4 + 3] = 255;
    }
  }
  return img;
}

Image MakeChecker(int w, int h, int cell = 4) {
  Image img{w, h, {}};
  img.pixels.resize(static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
  for (int y = 0; y < h; ++y) {
    uint8_t* row = img.row(y);
    for (int x = 0; x < w; ++x) {
      const bool hi = (((x / cell) + (y / cell)) & 1) == 0;
      const uint8_t v = hi ? 240 : 20;
      row[x * 4 + 0] = v;
      row[x * 4 + 1] = hi ? 210 : 40;
      row[x * 4 + 2] = hi ? 180 : 60;
      row[x * 4 + 3] = 255;
    }
  }
  return img;
}

size_t CountChangedPixels(const Image& a, const Image& b, RECT roi) {
  if (a.width != b.width || a.height != b.height) return 0;
  size_t changed = 0;
  for (int y = std::max<int>(0, roi.top); y < std::min<int>(a.height, roi.bottom); ++y) {
    const uint8_t* ra = a.row(y);
    const uint8_t* rb = b.row(y);
    for (int x = std::max<int>(0, roi.left); x < std::min<int>(a.width, roi.right); ++x) {
      const size_t off = static_cast<size_t>(x) * 4;
      if (std::abs(int(ra[off]) - int(rb[off])) > 3 ||
          std::abs(int(ra[off + 1]) - int(rb[off + 1])) > 3 ||
          std::abs(int(ra[off + 2]) - int(rb[off + 2])) > 3) {
        ++changed;
      }
    }
  }
  return changed;
}

bool TestCrudUndoTransactionsAndHitTest() {
  bool ok = true;
  AnnotationDocument doc;
  ok &= Check(doc.Empty() && doc.Count() == 0, "Initial document empty");
  ok &= Check(!doc.CanUndo() && !doc.CanRedo(), "Initial undo/redo empty");

  AnnotationObject rect;
  rect.kind = ToolKind::Rect;
  rect.bounds = RECT{20, 20, 120, 80};
  rect.style.color = RGB(255, 50, 50);
  rect.style.strokeWidth = 4.0f;
  const uint64_t rectId = doc.Add(rect);

  AnnotationObject arrow;
  arrow.kind = ToolKind::Arrow;
  arrow.points = {POINT{30, 140}, POINT{180, 140}};
  arrow.style.color = RGB(0, 180, 255);
  const uint64_t arrowId = doc.Add(arrow);

  ok &= Check(doc.Count() == 2 && !doc.Empty(), "Added 2 objects");
  ok &= Check(doc.Find(rectId) != nullptr && doc.Find(arrowId) != nullptr, "Find objects");
  ok &= Check(doc.HitTest(POINT{20, 50}, 8) == rectId, "HitTest hits rect border");
  ok &= Check(doc.HitTest(POINT{70, 50}, 4) == 0, "HitTest misses hollow rect center");
  ok &= Check(doc.HitTest(POINT{100, 140}, 8) == arrowId, "HitTest hits arrow shaft");

  // 8-handle + endpoint handle hit-testing
  ok &= Check(doc.HitTestHandle(rectId, POINT{20, 20}, 6) == 0, "Handle TL (0)");
  ok &= Check(doc.HitTestHandle(rectId, POINT{70, 20}, 6) == 1, "Handle T (1)");
  ok &= Check(doc.HitTestHandle(rectId, POINT{120, 20}, 6) == 2, "Handle TR (2)");
  ok &= Check(doc.HitTestHandle(rectId, POINT{120, 50}, 6) == 3, "Handle R (3)");
  ok &= Check(doc.HitTestHandle(rectId, POINT{120, 80}, 6) == 4, "Handle BR (4)");
  ok &= Check(doc.HitTestHandle(rectId, POINT{70, 80}, 6) == 5, "Handle B (5)");
  ok &= Check(doc.HitTestHandle(rectId, POINT{20, 80}, 6) == 6, "Handle BL (6)");
  ok &= Check(doc.HitTestHandle(rectId, POINT{20, 50}, 6) == 7, "Handle L (7)");
  ok &= Check(doc.HitTestHandle(arrowId, POINT{30, 140}, 6) == 8, "Arrow start handle (8)");
  ok &= Check(doc.HitTestHandle(arrowId, POINT{180, 140}, 6) == 9, "Arrow end handle (9)");

  // Selection, Move, Resize, Style, Text
  doc.Select(rectId);
  ok &= Check(doc.SelectedId() == rectId, "Selection tracks rectId");

  // Transaction groups 3 moves into a single Undo step
  doc.BeginTransaction();
  doc.Move(rectId, 10, 5);
  doc.Move(rectId, 10, 5);
  doc.Move(rectId, 5, 10);
  doc.CommitTransaction();
  ok &= Check(doc.Find(rectId)->bounds.left == 45 && doc.Find(rectId)->bounds.top == 40,
              "Transaction move accumulated");
  ok &= Check(doc.Undo(), "Single Undo reverts entire transaction");
  ok &= Check(doc.Find(rectId)->bounds.left == 20 && doc.Find(rectId)->bounds.top == 20,
              "Bounds restored after transaction Undo");
  ok &= Check(doc.Redo(), "Redo reapplies transaction");
  ok &= Check(doc.Find(rectId)->bounds.left == 45, "Bounds reapplied after Redo");

  ok &= Check(doc.Resize(rectId, RECT{10, 10, 160, 110}), "Resize rect");
  ok &= Check(doc.Find(rectId)->bounds.right == 160 && doc.Find(rectId)->bounds.bottom == 110,
              "Resized bounds stored");
  ok &= Check(!doc.CanRedo(), "New edit clears redo stack");

  AnnotationStyle filledStyle = doc.Find(rectId)->style;
  filledStyle.filled = true;
  ok &= Check(doc.SetStyle(rectId, filledStyle), "SetStyle updates rect");
  ok &= Check(doc.HitTest(POINT{80, 60}, 4) == rectId, "Filled rect hits interior");

  AnnotationObject textObj;
  textObj.kind = ToolKind::Text;
  textObj.bounds = RECT{10, 160, 140, 200};
  textObj.text = L"Hello";
  const uint64_t textId = doc.Add(textObj);
  ok &= Check(doc.SetText(textId, L"Updated JJJ"), "SetText updates text");
  ok &= Check(doc.Find(textId)->text == L"Updated JJJ", "Text value matches");

  // Deep copy Pimpl independence
  AnnotationDocument copyDoc = doc;
  ok &= Check(copyDoc.Count() == doc.Count(), "Copy constructor preserves count");
  copyDoc.Clear();
  ok &= Check(copyDoc.Empty() && doc.Count() == 3, "Copy is deep/independent");

  // Remove clears selection when removing selected item
  ok &= Check(doc.Remove(rectId), "Remove selected object");
  ok &= Check(doc.SelectedId() == 0, "Selection cleared when selected object removed");
  ok &= Check(doc.Undo() && doc.Find(rectId) != nullptr, "Undo restores removed object");

  return ok;
}

bool TestStepCounters() {
  bool ok = true;
  AnnotationDocument doc;
  ok &= Check(doc.NextStepNumber() == 1, "Initial step counter is 1");

  AnnotationObject s1;
  s1.kind = ToolKind::StepBadge;
  s1.bounds = RECT{20, 20, 56, 56};
  s1.style.stepStyle = StepSequenceStyle::Numeric;
  const uint64_t id1 = doc.Add(s1);

  AnnotationObject s2;
  s2.kind = ToolKind::StepBadge;
  s2.bounds = RECT{70, 20, 106, 56};
  s2.style.stepStyle = StepSequenceStyle::UpperAlpha;
  const uint64_t id2 = doc.Add(s2);

  AnnotationObject s3;
  s3.kind = ToolKind::StepBadge;
  s3.bounds = RECT{120, 20, 156, 56};
  s3.style.stepStyle = StepSequenceStyle::LowerAlpha;
  const uint64_t id3 = doc.Add(s3);

  ok &= Check(doc.Find(id1)->stepNumber == 1, "Step 1 auto-assigned 1");
  ok &= Check(doc.Find(id2)->stepNumber == 2, "Step 2 auto-assigned 2 (B)");
  ok &= Check(doc.Find(id3)->stepNumber == 3, "Step 3 auto-assigned 3 (c)");
  ok &= Check(doc.NextStepNumber() == 4, "NextStepNumber is 4");

  ok &= Check(doc.Undo() && doc.NextStepNumber() == 3, "Undo restores NextStepNumber");

  doc.ResetStepCounter(1);
  ok &= Check(doc.NextStepNumber() == 1, "ResetStepCounter(1)");
  AnnotationObject sReset;
  sReset.kind = ToolKind::StepBadge;
  sReset.bounds = RECT{160, 20, 196, 56};
  const uint64_t idR = doc.Add(sReset);
  ok &= Check(doc.Find(idR)->stepNumber == 1, "Post-reset StepBadge starts at 1");

  // Verify badges render visibly
  const Image base = MakeSolid(220, 90, 240, 244, 250);
  const Image flat = doc.Flatten(base);
  ok &= Check(CountChangedPixels(base, flat, RECT{15, 15, 60, 60}) > 200, "StepBadge 1 renders");
  ok &= Check(CountChangedPixels(base, flat, RECT{65, 15, 110, 60}) > 200, "StepBadge B renders");

  return ok;
}

bool TestEveryToolFlattenAndRender() {
  bool ok = true;
  const Image base = MakeSolid(260, 200, 235, 240, 248);

  auto verifyToolDraws = [&](const char* name, AnnotationObject obj, RECT checkRoi) {
    AnnotationDocument doc;
    doc.Add(std::move(obj));
    const Image flat = doc.Flatten(base);
    const size_t diff = CountChangedPixels(base, flat, checkRoi);
    ok &= Check(diff > 15, name);
  };

  {
    AnnotationObject o;
    o.kind = ToolKind::Pen;
    o.points = {{20, 30}, {60, 80}, {120, 40}, {180, 90}};
    o.style.color = RGB(220, 30, 40);
    o.style.strokeWidth = 5.0f;
    verifyToolDraws("Pen renders smooth curve", o, RECT{15, 20, 190, 100});
  }
  {
    AnnotationObject o;
    o.kind = ToolKind::Highlighter;
    o.points = {{20, 100}, {180, 100}};
    o.style.color = RGB(255, 235, 0);
    o.style.strokeWidth = 6.0f;
    AnnotationDocument doc;
    doc.Add(o);
    const Image flat = doc.Flatten(base);
    const uint8_t* px = flat.row(100) + 100 * 4;
    // Translucent yellow over light gray preserves partial blue channel (> 80) while tinting yellow
    ok &= Check(px[2] > 235 && px[1] > 230 && px[0] > 80 && px[0] < 210,
                "Highlighter blends translucently over base");
  }
  {
    AnnotationObject o;
    o.kind = ToolKind::Arrow;
    o.points = {{20, 50}, {180, 50}};
    o.style.color = RGB(230, 40, 40);
    o.style.strokeWidth = 5.0f;
    verifyToolDraws("Arrow renders tapered head", o, RECT{150, 35, 185, 65});
  }
  {
    AnnotationObject o;
    o.kind = ToolKind::DoubleArrow;
    o.points = {{30, 80}, {210, 80}};
    o.style.color = RGB(30, 120, 240);
    o.style.strokeWidth = 5.0f;
    AnnotationDocument doc;
    doc.Add(o);
    const Image flat = doc.Flatten(base);
    ok &= Check(CountChangedPixels(base, flat, RECT{25, 65, 60, 95}) > 20 &&
                    CountChangedPixels(base, flat, RECT{180, 65, 215, 95}) > 20,
                "DoubleArrow renders both heads");
  }
  {
    AnnotationObject o;
    o.kind = ToolKind::Line;
    o.points = {{20, 20}, {180, 120}};
    o.style.color = RGB(20, 160, 60);
    o.style.strokeWidth = 4.0f;
    verifyToolDraws("Line renders", o, RECT{20, 20, 180, 120});
  }
  {
    AnnotationObject o;
    o.kind = ToolKind::Rect;
    o.bounds = RECT{30, 30, 130, 100};
    o.style.color = RGB(220, 40, 40);
    verifyToolDraws("Rect renders", o, RECT{25, 25, 135, 105});
  }
  {
    AnnotationObject o;
    o.kind = ToolKind::RoundRect;
    o.bounds = RECT{30, 30, 150, 110};
    o.style.filled = true;
    o.style.fillColor = RGB(80, 140, 250);
    verifyToolDraws("RoundRect renders filled", o, RECT{40, 40, 140, 100});
  }
  {
    AnnotationObject o;
    o.kind = ToolKind::Ellipse;
    o.bounds = RECT{40, 40, 180, 140};
    o.style.color = RGB(180, 40, 220);
    verifyToolDraws("Ellipse renders", o, RECT{35, 35, 185, 145});
  }
  {
    AnnotationObject o;
    o.kind = ToolKind::Text;
    o.bounds = RECT{20, 40, 220, 90};
    o.text = L"JJJ Studio Text";
    o.style.color = RGB(255, 69, 58);
    o.style.textBackdrop = TextBackdropStyle::Halo;
    verifyToolDraws("Text with Halo renders", o, RECT{20, 40, 220, 90});
  }
  {
    AnnotationObject o;
    o.kind = ToolKind::Callout;
    o.bounds = RECT{60, 20, 220, 80};
    o.points = {POINT{30, 130}};
    o.text = L"Callout Note";
    o.style.color = RGB(255, 69, 58);
    o.style.textBackdrop = TextBackdropStyle::CalloutBubble;
    verifyToolDraws("Callout with tail renders", o, RECT{25, 20, 225, 135});
  }
  {
    AnnotationObject o;
    o.kind = ToolKind::SolidRedact;
    o.bounds = RECT{40, 40, 120, 80};
    o.style.color = RGB(12, 16, 24);
    AnnotationDocument doc;
    doc.Add(o);
    const Image flat = doc.Flatten(base);
    const uint8_t* inside = flat.row(60) + 80 * 4;
    const uint8_t* outside = flat.row(10) + 10 * 4;
    ok &= Check(inside[2] == 12 && inside[1] == 16 && inside[0] == 24, "SolidRedact exact interior");
    ok &= Check(outside[2] == 235 && outside[1] == 240 && outside[0] == 248, "SolidRedact outside untouched");
  }
  {
    // Spotlight dims everything outside spotlight rect while preserving interior pixels 100%
    AnnotationDocument doc;
    AnnotationObject spot;
    spot.kind = ToolKind::Spotlight;
    spot.bounds = RECT{60, 50, 180, 140};
    doc.Add(spot);
    const Image flat = doc.Flatten(base);
    const uint8_t* inPx = flat.row(95) + 120 * 4;
    const uint8_t* outPx = flat.row(15) + 15 * 4;
    ok &= Check(inPx[2] == 235 && inPx[1] == 240 && inPx[0] == 248,
                "Spotlight preserves inside rect pixels");
    ok &= Check(outPx[2] < 130 && outPx[1] < 135 && outPx[0] < 140,
                "Spotlight dims pixels outside rect");
  }
  {
    // Vector Eraser restores base pixels over drawn annotation
    AnnotationDocument doc;
    AnnotationObject box;
    box.kind = ToolKind::SolidRedact;
    box.bounds = RECT{40, 40, 160, 120};
    box.style.color = RGB(250, 10, 10);
    doc.Add(box);

    AnnotationObject eraser;
    eraser.kind = ToolKind::Eraser;
    eraser.points = {{60, 80}, {140, 80}};
    eraser.style.strokeWidth = 18.0f;
    doc.Add(eraser);

    const Image flat = doc.Flatten(base);
    const uint8_t* erasedPx = flat.row(80) + 100 * 4;
    const uint8_t* keptRedPx = flat.row(48) + 100 * 4;
    ok &= Check(erasedPx[2] == 235 && erasedPx[1] == 240 && erasedPx[0] == 248,
                "Eraser restores original base pixels");
    ok &= Check(keptRedPx[2] > 230 && keptRedPx[1] < 30,
                "Eraser leaves un-erased annotation pixels intact");
  }
  {
    // Crop object crops Flatten output while remaining non-destructive in Render
    AnnotationDocument doc;
    AnnotationObject crop;
    crop.kind = ToolKind::Crop;
    crop.bounds = RECT{20, 30, 140, 110};
    doc.Add(crop);
    const Image flat = doc.Flatten(base);
    ok &= Check(flat.width == 120 && flat.height == 80, "Crop Flatten produces cropped size");

    Image canvas = MakeSolid(130, 100, 0, 0, 0);
    Gdiplus::Bitmap bmp(canvas.width, canvas.height, canvas.stride(), PixelFormat32bppARGB,
                        canvas.pixels.data());
    Gdiplus::Graphics g(&bmp);
    doc.Select(doc.Objects().front().id);
    doc.Render(g, base, Gdiplus::RectF(0.0f, 0.0f, 130.0f, 100.0f), true);
    ok &= Check(canvas.row(50)[65 * 4 + 2] > 180, "Render draws scaled preview + handles cleanly");
  }

  return ok;
}

bool TestGaussianVsMosaicAndFlips() {
  bool ok = true;
  const Image checker = MakeChecker(120, 120, 4);
  const RECT roi{20, 20, 100, 100};

  Image blurred = checker;
  ApplyFastGaussianBlur(blurred, roi, 10);

  Image pixelated = checker;
  ApplyMosaicBlur(pixelated, roi, 10);

  // Outside ROI must remain 100% identical
  ok &= Check(CountChangedPixels(checker, blurred, RECT{0, 0, 120, 20}) == 0,
              "Gaussian blur leaves outside ROI untouched");
  ok &= Check(CountChangedPixels(checker, pixelated, RECT{0, 0, 120, 20}) == 0,
              "Mosaic blur leaves outside ROI untouched");

  // Inside ROI both must alter high-frequency checker substantially and differ from each other
  ok &= Check(CountChangedPixels(checker, blurred, roi) > 4000, "Gaussian blur modifies ROI");
  ok &= Check(CountChangedPixels(checker, pixelated, roi) > 4000, "Mosaic blur modifies ROI");

  // Verify mosaic produces flat 10x10 blocks while Gaussian produces smooth transitions
  Image stepEdge = MakeSolid(100, 60, 10, 10, 10);
  for (int y = 0; y < 60; ++y) {
    for (int x = 50; x < 100; ++x) {
      uint8_t* p = stepEdge.row(y) + static_cast<size_t>(x) * 4;
      p[0] = p[1] = p[2] = 240;
    }
  }
  Image gEdge = stepEdge;
  Image mEdge = stepEdge;
  ApplyFastGaussianBlur(gEdge, RECT{10, 10, 90, 50}, 10);
  ApplyMosaicBlur(mEdge, RECT{10, 10, 90, 50}, 10);

  std::set<uint8_t> gaussLevels;
  for (int x = 35; x <= 65; ++x) gaussLevels.insert(gEdge.row(30)[x * 4]);
  ok &= Check(gaussLevels.size() >= 8, "Fast 3-pass Gaussian blur produces smooth multi-level ramp");
  ok &= Check(mEdge.row(30)[40 * 4] == mEdge.row(30)[49 * 4] &&
                  mEdge.row(30)[49 * 4] != mEdge.row(30)[50 * 4],
              "Mosaic produces crisp block quantization distinct from Gaussian");

  // Flip Horizontal & Vertical
  Image grad = MakeSolid(16, 12, 0, 0, 0);
  for (int y = 0; y < 12; ++y) {
    for (int x = 0; x < 16; ++x) {
      uint8_t* p = grad.row(y) + static_cast<size_t>(x) * 4;
      p[0] = static_cast<uint8_t>(x * 15);
      p[1] = static_cast<uint8_t>(y * 20);
      p[2] = static_cast<uint8_t>(x + y);
    }
  }
  const Image fh = FlipImageHorizontal(grad);
  ok &= Check(fh.row(0)[0] == grad.row(0)[15 * 4] && fh.row(11)[15 * 4] == grad.row(11)[0],
              "FlipImageHorizontal mirrors X");
  ok &= Check(FlipImageHorizontal(fh).pixels == grad.pixels, "Double FlipH round-trip");

  const Image fv = FlipImageVertical(grad);
  ok &= Check(fv.row(0)[4] == grad.row(11)[4] && fv.row(11)[4] == grad.row(0)[4],
              "FlipImageVertical mirrors Y");
  ok &= Check(FlipImageVertical(fv).pixels == grad.pixels, "Double FlipV round-trip");

  return ok;
}

bool TestOfflinePiiDetectionAndAutoRedact() {
  bool ok = true;

  std::vector<OcrLine> lines;
  // Line 1: Email + CN phone with exact word rects
  {
    OcrLine l;
    l.bounds = RECT{10, 10, 500, 34};
    l.text = L"Contact alice.smith@example.com or +86 138 1234 5678 today";
    l.words = {
        {RECT{10, 10, 70, 34}, L"Contact"},
        {RECT{78, 10, 260, 34}, L"alice.smith@example.com"},
        {RECT{268, 10, 286, 34}, L"or"},
        {RECT{294, 10, 326, 34}, L"+86"},
        {RECT{332, 10, 362, 34}, L"138"},
        {RECT{368, 10, 408, 34}, L"1234"},
        {RECT{414, 10, 454, 34}, L"5678"},
        {RECT{462, 10, 500, 34}, L"today"},
    };
    lines.push_back(std::move(l));
  }
  // Line 2: OpenAI sk- key + GitHub ghp_ token
  {
    OcrLine l;
    l.bounds = RECT{10, 50, 620, 74};
    l.text = L"OPENAI=sk-proj-AbCdEfGhIjKlMnOpQrStUvWxYz123456 GH=ghp_1234567890abcdefghijklmnopqrstuvwx";
    lines.push_back(std::move(l));
  }
  // Line 3: JWT + IPv4 + US phone + Credit Card + CN ID + AWS key
  {
    OcrLine l;
    l.bounds = RECT{10, 90, 780, 114};
    l.text = L"JWT eyJhbGciOiJIUzI1NiJ9.eyJzdWIiOiIxMjM0NTYifQ.SflKxwRJSMeKKF2QT4fwpMeJf36POk6yJV_adQssw5c "
             L"host 192.168.1.42 tel +1 (415) 555-0199 card 4111-1111-1111-1111 "
             L"id 110101199001011234 aws AKIAIOSFODNN7EXAMPLE";
    lines.push_back(std::move(l));
  }
  // Line 4: Clean non-PII text + invalid IP/Luhn (must NOT trigger false positives)
  {
    OcrLine l;
    l.bounds = RECT{10, 130, 500, 154};
    l.text = L"JJJ version 1.0.0 build 2026-12-05 badip 999.1.2.3 badcard 4111-1111-1111-1112";
    lines.push_back(std::move(l));
  }

  const auto matches = DetectPiiRegions(lines);
  std::set<std::wstring> cats;
  bool emailRectExact = false;
  bool cnPhoneRectUnion = false;
  bool foundSk = false;
  bool foundGhp = false;
  bool foundJwt = false;
  bool foundAws = false;
  bool line4FalsePositive = false;

  for (const auto& m : matches) {
    cats.insert(m.category);
    if (m.category == L"email" && m.bounds.left == 78 && m.bounds.right == 260) {
      emailRectExact = true;
    }
    if (m.category == L"phone" && m.bounds.left == 294 && m.bounds.right == 454) {
      cnPhoneRectUnion = true;
    }
    if (m.preview.find(L"sk-proj-") != std::wstring::npos) foundSk = true;
    if (m.preview.find(L"ghp_") != std::wstring::npos) foundGhp = true;
    if (m.preview.find(L"eyJ") != std::wstring::npos) foundJwt = true;
    if (m.preview.find(L"AKIA") != std::wstring::npos) foundAws = true;
    if (m.bounds.top >= 130) line4FalsePositive = true;
  }

  ok &= Check(cats.count(L"email") == 1, "Detected email PII");
  ok &= Check(cats.count(L"phone") == 1, "Detected phone PII");
  ok &= Check(cats.count(L"secret") == 1, "Detected secret PII");
  ok &= Check(cats.count(L"ip") == 1, "Detected IPv4 PII");
  ok &= Check(cats.count(L"card") == 1, "Detected Luhn-valid credit card PII");
  ok &= Check(cats.count(L"id") == 1, "Detected CN 18-digit ID PII");
  ok &= Check(emailRectExact, "Email bounding box matches exact OcrWord rect");
  ok &= Check(cnPhoneRectUnion, "Multi-word CN phone unions exact OcrWord rects");
  ok &= Check(foundSk && foundGhp && foundJwt && foundAws, "Detected sk-, ghp_, JWT, AKIA secrets");
  ok &= Check(!line4FalsePositive, "Zero false positives on clean text / invalid IP / bad Luhn");

  // AutoRedactPii creates editable GaussianBlur objects in one undoable transaction
  AnnotationDocument doc;
  const size_t added = doc.AutoRedactPii(lines, ToolKind::GaussianBlur, 14);
  ok &= Check(added == matches.size() && doc.Count() == matches.size(),
              "AutoRedactPii added all PII redaction objects");
  ok &= Check(doc.Objects().front().kind == ToolKind::GaussianBlur,
              "AutoRedactPii respects requested privacyTool");
  ok &= Check(doc.Undo() && doc.Empty(), "Single Undo reverts full AutoRedactPii batch");
  ok &= Check(doc.Redo() && doc.Count() == matches.size(), "Redo restores AutoRedactPii batch");

  // Flatten applies auto-redaction cleanly over checker image
  const Image base = MakeChecker(800, 170, 3);
  const Image redacted = doc.Flatten(base);
  ok &= Check(CountChangedPixels(base, redacted, RECT{78, 10, 260, 34}) > 1000,
              "AutoRedactPii flattens blur onto email region");
  ok &= Check(CountChangedPixels(base, redacted, RECT{10, 130, 500, 154}) == 0,
              "AutoRedactPii leaves non-PII line untouched");

  return ok;
}

}  // namespace

int main() {
  Gdiplus::GdiplusStartupInput input;
  ULONG_PTR token{};
  if (Gdiplus::GdiplusStartup(&token, &input, nullptr) != Gdiplus::Ok) {
    std::cerr << "FAIL [annotation]: GdiplusStartup failed\n";
    return 1;
  }

  bool ok = true;
  ok &= TestCrudUndoTransactionsAndHitTest();
  ok &= TestStepCounters();
  ok &= TestEveryToolFlattenAndRender();
  ok &= TestGaussianVsMosaicAndFlips();
  ok &= TestOfflinePiiDetectionAndAutoRedact();

  Gdiplus::GdiplusShutdown(token);
  if (!ok) return 1;
  std::cout << "annotation tests passed\n";
  return 0;
}
