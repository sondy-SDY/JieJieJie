#include "history.h"
#include "history_window.h"
#include "i18n.h"

#include <atomic>
#include <chrono>
#include <fstream>
#include <iostream>
#include <thread>

using namespace feather;

namespace {

bool Expect(bool condition, const char* label) {
  if (!condition) {
    std::cerr << "FAIL: " << label << '\n';
  }
  return condition;
}

struct TestDir {
  fs::path root = fs::temp_directory_path() /
      (L"JJJ-history-test-" + std::to_wstring(GetCurrentProcessId()) +
       L"-" + std::to_wstring(GetTickCount64()));

  TestDir() {
    std::error_code ec;
    fs::create_directories(root, ec);
  }
  ~TestDir() {
    std::error_code ec;
    fs::remove_all(root, ec);
  }
};

struct GdiplusGuard {
  ULONG_PTR token{};
  GdiplusGuard() {
    Gdiplus::GdiplusStartupInput input;
    Gdiplus::GdiplusStartup(&token, &input, nullptr);
  }
  ~GdiplusGuard() {
    if (token) Gdiplus::GdiplusShutdown(token);
  }
};

Image MakeSyntheticImage(int width, int height, uint8_t r, uint8_t g, uint8_t b) {
  Image img;
  img.width = width;
  img.height = height;
  img.pixels.resize(static_cast<size_t>(width) * static_cast<size_t>(height) * 4);
  for (int y = 0; y < height; ++y) {
    uint8_t* row = img.row(y);
    for (int x = 0; x < width; ++x) {
      row[x * 4 + 0] = static_cast<uint8_t>((b + x) & 0xFF);
      row[x * 4 + 1] = static_cast<uint8_t>((g + y) & 0xFF);
      row[x * 4 + 2] = r;
      row[x * 4 + 3] = 255;
    }
  }
  return img;
}

bool WriteTextFile(const fs::path& path, const std::string& content) {
  std::error_code ec;
  if (path.has_parent_path()) fs::create_directories(path.parent_path(), ec);
  std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
  if (!ofs.is_open()) return false;
  ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
  return ofs.good();
}

}  // namespace

int wmain() {
  GdiplusGuard gdiplus;
  TestDir temp;
  bool ok = true;

  const fs::path storeDir = temp.root / L"store";
  const fs::path userDir = temp.root / L"用户截图目录";
  std::error_code ec;
  fs::create_directories(userDir, ec);

  // 1. Fresh load on non-existent index succeeds cleanly
  {
    HistoryStore store(storeDir);
    ok &= Expect(store.StorageDirectory() == storeDir, "StorageDirectory returns custom root");
    ok &= Expect(store.Load(), "Load on empty directory succeeds");
    const auto stats = store.Stats();
    ok &= Expect(stats.totalItems == 0 && stats.favoriteCount == 0 && stats.totalBytes == 0,
                 "initial stats are zero");
  }

  // 2. AddCapture: external saved file, thumbnail sizing, managed snapshot, Unicode & recordings
  const fs::path externalSavedPng = userDir / L"发票截图_测试.png";
  const fs::path externalSavedJpg = userDir / L"design_mockup.jpg";
  const fs::path fakeGif = userDir / L"demo_recording.gif";
  const fs::path fakeMp4 = userDir / L"screencast.mp4";
  std::wstring idUnicode;
  std::wstring idSnapshot;
  std::wstring idScroll;
  std::wstring idGif;
  std::wstring idMp4;
  fs::path snapshotManagedPath;
  fs::path unicodeThumbPath;

  {
    HistoryStore store(storeDir);
    ok &= Expect(store.Load(), "load before insert");

    // 2a. 640x480 image saved to external Unicode path -> thumbnail scaled to 320x240
    const Image largeImg = MakeSyntheticImage(640, 480, 120, 80, 210);
    ok &= Expect(SavePng(largeImg, externalSavedPng), "save external Unicode PNG");
    const auto e1 = store.AddCapture(
        largeImg, CaptureMode::Region, externalSavedPng, ImageFormat::Png,
        L"WeChat", L"需求评审 — \"引号\"\\反斜杠", true, true);
    idUnicode = e1.id;
    unicodeThumbPath = e1.thumbnailPath;
    ok &= Expect(!e1.id.empty(), "generated unique ID");
    ok &= Expect(e1.width == 640 && e1.height == 480, "captured dimensions");
    ok &= Expect(e1.fileSizeBytes > 0, "external saved file size recorded");
    ok &= Expect(fs::exists(e1.thumbnailPath), "thumbnail PNG created on disk");
    const Image thumb1 = LoadImageFile(e1.thumbnailPath);
    ok &= Expect(thumb1.width == 320 && thumb1.height == 240, "thumbnail scaled proportionally to 320x240");
    ok &= Expect(e1.annotated && e1.translated && !e1.isVideo, "metadata flags set");

    ok &= Expect(store.UpdateOcrText(e1.id, L"总计金额 ¥1,280.00\nInvoice #42\nCode: ALPHA-99"),
                 "UpdateOcrText succeeds");
    ok &= Expect(store.SetTags(e1.id, {L" 财务 ", L"Invoice", L"invoice", L"", L"重要"}),
                 "SetTags normalizes & deduplicates");
    ok &= Expect(UpdateHistoryQrPayload(store, e1.id, L"https://jjj.example/pay?id=测试42"),
                 "UpdateHistoryQrPayload stores QR payload");
    ok &= Expect(store.ToggleFavorite(e1.id), "ToggleFavorite sets favorite=true");

    // 2b. Copy-only capture (empty savedPath) -> creates managed snapshot + non-upscaled thumb
    Sleep(5);
    const Image smallImg = MakeSyntheticImage(120, 80, 40, 190, 90);
    const auto e2 = store.AddCapture(
        smallImg, CaptureMode::Pin, {}, ImageFormat::Png, L"Code", L"history.cpp", false, false);
    idSnapshot = e2.id;
    snapshotManagedPath = e2.imagePath;
    ok &= Expect(e2.id != e1.id, "unique IDs across captures");
    ok &= Expect(!e2.imagePath.empty() && fs::exists(e2.imagePath), "managed snapshot saved when savedPath empty");
    ok &= Expect(e2.fileSizeBytes > 0, "managed snapshot size recorded");
    const Image thumb2 = LoadImageFile(e2.thumbnailPath);
    ok &= Expect(thumb2.width == 120 && thumb2.height == 80, "small image thumbnail not upscaled");

    // 2c. Ultra-tall scroll capture -> thumbnail stays <=320px wide and readable
    Sleep(5);
    const Image tallImg = MakeSyntheticImage(400, 2200, 70, 110, 180);
    ok &= Expect(SaveImage(tallImg, externalSavedJpg, ImageFormat::Jpeg, 85), "save external JPEG");
    const auto e3 = store.AddCapture(
        tallImg, CaptureMode::Scroll, externalSavedJpg, ImageFormat::Jpeg, L"Chrome", L"Long Article");
    idScroll = e3.id;
    const Image thumb3 = LoadImageFile(e3.thumbnailPath);
    ok &= Expect(!thumb3.empty() && thumb3.width <= 320 && thumb3.height <= 640,
                 "ultra-tall scroll capture thumbnail capped cleanly");

    // 2d. Recordings (GIF & MP4)
    Sleep(5);
    ok &= Expect(WriteTextFile(fakeGif, "GIF89a_mock_payload"), "write mock GIF");
    ok &= Expect(WriteTextFile(fakeMp4, "ftypisom_mock_mp4_payload_12345"), "write mock MP4");
    const Image frame = MakeSyntheticImage(480, 270, 220, 70, 70);
    const auto e4 = store.AddRecording(fakeGif, frame, RecordFormat::Gif, L"OBS");
    Sleep(5);
    const auto e5 = store.AddRecording(fakeMp4, frame, RecordFormat::Mp4, L"Terminal");
    idGif = e4.id;
    idMp4 = e5.id;
    ok &= Expect(e4.isVideo && e4.mode == CaptureMode::Record && HistoryFormatLabel(e4) == L"GIF",
                 "GIF recording entry metadata");
    ok &= Expect(e5.isVideo && e5.mode == CaptureMode::Record && HistoryFormatLabel(e5) == L"MP4",
                 "MP4 recording entry metadata");
    ok &= Expect(fs::exists(e4.thumbnailPath) && fs::exists(e5.thumbnailPath),
                 "recording preview thumbnails created");

    // Verify no leftover atomic temp file
    ok &= Expect(!fs::exists(storeDir / L"index.json.tmp"), "no leftover index.json.tmp");
  }

  // 3. Reload into a brand-new HistoryStore instance and verify full round-trip + Query
  {
    HistoryStore reloaded(storeDir);
    ok &= Expect(reloaded.Load(), "reload persisted index.json");

    const auto stats = reloaded.Stats();
    ok &= Expect(stats.totalItems == 5, "5 items reloaded");
    ok &= Expect(stats.favoriteCount == 1, "1 favorite reloaded");
    ok &= Expect(stats.totalBytes > 0, "totalBytes aggregated");

    // Newest-first sort order
    const auto all = reloaded.Query();
    ok &= Expect(all.size() == 5, "Query all returns 5");
    ok &= Expect(all.front().id == idMp4 && all.back().id == idUnicode,
                 "Query sorted newest-first");

    // Full Unicode + escape round-trip verification
    const auto found = reloaded.FindById(idUnicode);
    ok &= Expect(found.has_value(), "FindById locates Unicode entry");
    if (found) {
      ok &= Expect(found->imagePath == externalSavedPng, "Unicode path preserved");
      ok &= Expect(found->appName == L"WeChat", "appName preserved");
      ok &= Expect(found->windowTitle == L"需求评审 — \"引号\"\\反斜杠", "quotes & backslash preserved");
      ok &= Expect(found->ocrText == L"总计金额 ¥1,280.00\nInvoice #42\nCode: ALPHA-99",
                   "multiline Unicode OCR preserved");
      ok &= Expect(found->favorite && found->annotated && found->translated, "boolean flags preserved");
      ok &= Expect(ExtractHistoryQrPayload(*found) == L"https://jjj.example/pay?id=测试42",
                   "QR payload round-tripped");
      const auto visTags = VisibleHistoryTags(*found);
      ok &= Expect(visTags.size() == 3 && visTags[0] == L"财务" && visTags[1] == L"Invoice" &&
                   visTags[2] == L"重要", "visible tags exclude internal qr: tag and preserve deduped tags");
    }

    // Search tests (case-insensitive across filename, OCR, app, tag, QR payload, multi-term)
    HistoryFilter fOcr;
    fOcr.searchQuery = L"alpha-99";
    ok &= Expect(reloaded.Query(fOcr).size() == 1 && reloaded.Query(fOcr)[0].id == idUnicode,
                 "case-insensitive OCR search");

    HistoryFilter fChineseFilename;
    fChineseFilename.searchQuery = L"发票截图";
    ok &= Expect(reloaded.Query(fChineseFilename).size() == 1 &&
                 reloaded.Query(fChineseFilename)[0].id == idUnicode,
                 "Chinese filename search");

    HistoryFilter fMultiTerm;
    fMultiTerm.searchQuery = L"wechat 财务";
    ok &= Expect(reloaded.Query(fMultiTerm).size() == 1 &&
                 reloaded.Query(fMultiTerm)[0].id == idUnicode,
                 "multi-term search across app + Chinese tag");

    HistoryFilter fQrSearch;
    fQrSearch.searchQuery = L"jjj.example/pay";
    ok &= Expect(reloaded.Query(fQrSearch).size() == 1 &&
                 reloaded.Query(fQrSearch)[0].id == idUnicode,
                 "search matches QR payload");

    HistoryFilter fTag;
    fTag.tag = L"INVOICE";
    ok &= Expect(reloaded.Query(fTag).size() == 1 && reloaded.Query(fTag)[0].id == idUnicode,
                 "exact case-insensitive tag filter");

    HistoryFilter fFav;
    fFav.favoritesOnly = true;
    ok &= Expect(reloaded.Query(fFav).size() == 1 && reloaded.Query(fFav)[0].id == idUnicode,
                 "favoritesOnly filter");

    HistoryFilter fAnn;
    fAnn.annotatedOnly = true;
    ok &= Expect(reloaded.Query(fAnn).size() == 1 && reloaded.Query(fAnn)[0].id == idUnicode,
                 "annotatedOnly filter");

    HistoryFilter fTrans;
    fTrans.translatedOnly = true;
    ok &= Expect(reloaded.Query(fTrans).size() == 1 && reloaded.Query(fTrans)[0].id == idUnicode,
                 "translatedOnly filter");

    HistoryFilter fMode;
    fMode.mode = CaptureMode::Scroll;
    ok &= Expect(reloaded.Query(fMode).size() == 1 && reloaded.Query(fMode)[0].id == idScroll,
                 "mode filter (Scroll)");

    HistoryFilter fVid;
    fVid.videosOnly = true;
    ok &= Expect(reloaded.Query(fVid).size() == 2, "videosOnly returns GIF + MP4");

    HistoryFilter fLimit;
    fLimit.maxResults = 2;
    ok &= Expect(reloaded.Query(fLimit).size() == 2, "maxResults caps returned count");

    // ExportHistoryJson verification
    const std::string json = ExportHistoryJson(reloaded, fFav);
    ok &= Expect(json.find("\"items\":[") != std::string::npos, "ExportHistoryJson contains items array");
    ok &= Expect(json.find("\"count\":1") != std::string::npos, "ExportHistoryJson has filtered count");
    ok &= Expect(json.find("\"totalItems\":5") != std::string::npos, "ExportHistoryJson has store totalItems");
    ok &= Expect(json.find("\"favoriteCount\":1") != std::string::npos, "ExportHistoryJson has favoriteCount");
    ok &= Expect(json.find("\"qrPayload\":\"https://jjj.example/pay?id=") != std::string::npos,
                 "ExportHistoryJson exports top-level qrPayload");
    ok &= Expect(json.find("ALPHA-99") != std::string::npos, "ExportHistoryJson exports ocrText");

    // Copy As formatting verification
    if (found) {
      const std::wstring pathText = FormatHistoryCopyAs(*found, HistoryCopyAsFormat::Path);
      const std::wstring wslText = FormatHistoryCopyAs(*found, HistoryCopyAsFormat::WslPath);
      const std::wstring mdText = FormatHistoryCopyAs(*found, HistoryCopyAsFormat::Markdown);
      const std::wstring b64Text = FormatHistoryCopyAs(*found, HistoryCopyAsFormat::Base64DataUri);
      ok &= Expect(pathText == externalSavedPng.wstring(), "CopyAs Path");
      ok &= Expect(wslText.rfind(L"'/mnt/", 0) == 0 && wslText.back() == L'\'' &&
                   wslText.find(L"发票截图_测试.png") != std::wstring::npos, "CopyAs WSL shell-quoted path");
      ok &= Expect(mdText.rfind(L"![", 0) == 0 && mdText.find(L".png") != std::wstring::npos, "CopyAs Markdown");
      ok &= Expect(b64Text.rfind(L"data:image/png;base64,", 0) == 0, "CopyAs Base64 data URI");
    }

    // Clear QR payload and confirm removal
    ok &= Expect(UpdateHistoryQrPayload(reloaded, idUnicode, L""), "clear QR payload");
    if (const auto afterClearQr = reloaded.FindById(idUnicode)) {
      ok &= Expect(ExtractHistoryQrPayload(*afterClearQr).empty(), "QR payload cleared");
      ok &= Expect(VisibleHistoryTags(*afterClearQr).size() == 3, "clearing QR preserves user tags");
    }

    // 4. Prune(maxItems, 0): keeps favorites protected and deletes oldest non-favorites
    // Currently 5 items: [idMp4, idGif, idScroll, idSnapshot, idUnicode(FAV)]
    // Prune to maxItems=3 must remove idSnapshot & idScroll (2 oldest non-favs),
    // keeping idMp4, idGif, and favorite idUnicode!
    const size_t prunedByCount = reloaded.Prune(3, 0);
    ok &= Expect(prunedByCount == 2, "Prune(3, 0) removed 2 oldest non-favorites");
    ok &= Expect(reloaded.Stats().totalItems == 3, "3 items remain after Prune(3, 0)");
    ok &= Expect(reloaded.FindById(idUnicode).has_value(), "oldest favorite protected from maxItems prune");
    ok &= Expect(!reloaded.FindById(idSnapshot).has_value(), "oldest non-favorite pruned");
    ok &= Expect(!reloaded.FindById(idScroll).has_value(), "second oldest non-favorite pruned");
    ok &= Expect(!fs::exists(snapshotManagedPath), "managed snapshot deleted when pruned");
    ok &= Expect(fs::exists(externalSavedJpg), "external user file NEVER deleted when pruned");

    // 5. Remove & Clear cleanup verification
    ok &= Expect(reloaded.Remove(idUnicode, true), "Remove existing entry");
    ok &= Expect(!reloaded.Remove(L"does-not-exist"), "Remove missing entry returns false");
    ok &= Expect(!fs::exists(unicodeThumbPath), "Remove deletes managed thumbnail");
    ok &= Expect(fs::exists(externalSavedPng), "Remove NEVER deletes external user capture file");

    reloaded.Clear(true);
    ok &= Expect(reloaded.Stats().totalItems == 0, "Clear empties store");
    ok &= Expect(fs::exists(fakeGif) && fs::exists(fakeMp4), "Clear NEVER deletes external user recordings");
  }

  // 6. Age-based pruning (retentionDays) protecting favorites
  {
    const fs::path ageStoreDir = temp.root / L"age-store";
    const int64_t nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    const int64_t dayMs = 86400LL * 1000LL;
    const std::string seededJson =
        "{\n"
        "  \"version\": 1,\n"
        "  \"items\": [\n"
        "    {\"id\":\"recent-1\",\"timestampUnixMs\":" + std::to_string(nowMs - 2 * dayMs) +
        ",\"mode\":\"region\",\"format\":\"png\",\"width\":100,\"height\":100,\"favorite\":false},\n"
        "    {\"id\":\"old-nonfav\",\"timestampUnixMs\":" + std::to_string(nowMs - 45 * dayMs) +
        ",\"mode\":\"region\",\"format\":\"png\",\"width\":100,\"height\":100,\"favorite\":false},\n"
        "    {\"id\":\"old-fav\",\"timestampUnixMs\":" + std::to_string(nowMs - 90 * dayMs) +
        ",\"mode\":\"pin\",\"format\":\"png\",\"width\":100,\"height\":100,\"favorite\":true}\n"
        "  ]\n"
        "}\n";
    ok &= Expect(WriteTextFile(ageStoreDir / L"index.json", seededJson), "seed aged index.json");

    HistoryStore ageStore(ageStoreDir);
    ok &= Expect(ageStore.Load(), "load aged index.json");
    const size_t removedOld = ageStore.Prune(0, 30);
    ok &= Expect(removedOld == 1, "Prune(0, 30) removes 1 aged non-favorite");
    ok &= Expect(ageStore.FindById(L"recent-1").has_value(), "recent item kept");
    ok &= Expect(!ageStore.FindById(L"old-nonfav").has_value(), "45-day non-favorite pruned");
    ok &= Expect(ageStore.FindById(L"old-fav").has_value(), "90-day favorite protected from age prune");
  }

  // 7. Incognito & historyEnabled policy enforcement + auto-prune
  {
    const fs::path policyDir = temp.root / L"policy-store";
    HistoryStore policyStore(policyDir);
    ok &= Expect(policyStore.Load(), "load policy store");

    const Image sample = MakeSyntheticImage(64, 64, 100, 150, 200);
    Config cfg;
    cfg.historyEnabled = true;
    cfg.historyIncognito = true;
    cfg.historyMaxItems = 2;
    cfg.historyRetentionDays = 30;

    const auto incognitoRes = RecordHistoryCapture(policyStore, cfg, sample, CaptureMode::Region);
    ok &= Expect(!incognitoRes.has_value(), "incognito skips capture indexing");
    const auto incognitoRec = RecordHistoryRecording(policyStore, cfg, fakeGif, sample, RecordFormat::Gif);
    ok &= Expect(!incognitoRec.has_value(), "incognito skips recording indexing");
    ok &= Expect(policyStore.Stats().totalItems == 0 && !fs::exists(policyDir / L"index.json"),
                 "incognito writes zero files to disk");

    cfg.historyIncognito = false;
    cfg.historyEnabled = false;
    const auto disabledRes = RecordHistoryCapture(policyStore, cfg, sample, CaptureMode::Region);
    ok &= Expect(!disabledRes.has_value() && policyStore.Stats().totalItems == 0,
                 "historyEnabled=false skips indexing");

    cfg.historyEnabled = true;
    const auto c1 = RecordHistoryCapture(policyStore, cfg, sample, CaptureMode::Region, {}, ImageFormat::Png,
                                         L"App1", L"Win1", false, false, L"https://qr.one");
    Sleep(3);
    const auto c2 = RecordHistoryCapture(policyStore, cfg, sample, CaptureMode::Window, {}, ImageFormat::Png,
                                         L"App2", L"Win2");
    Sleep(3);
    const auto c3 = RecordHistoryCapture(policyStore, cfg, sample, CaptureMode::Fullscreen, {}, ImageFormat::Png,
                                         L"App3", L"Win3");
    ok &= Expect(c1.has_value() && c2.has_value() && c3.has_value(), "normal captures recorded");
    ok &= Expect(policyStore.Stats().totalItems == 2, "auto-pruned to config.historyMaxItems=2");
    ok &= Expect(!policyStore.FindById(c1->id).has_value() &&
                 policyStore.FindById(c2->id).has_value() &&
                 policyStore.FindById(c3->id).has_value(),
                 "newest 2 entries retained after auto-prune");
  }

  // 8. Thread-safety stress test (concurrent readers + writer)
  {
    const fs::path mtDir = temp.root / L"mt-store";
    HistoryStore mtStore(mtDir);
    mtStore.Load();
    const Image tiny = MakeSyntheticImage(32, 32, 50, 120, 200);

    std::atomic_bool done{false};
    std::atomic_bool readerOk{true};
    std::thread reader([&] {
      while (!done.load(std::memory_order_relaxed)) {
        const auto list = mtStore.Query();
        const auto st = mtStore.Stats();
        if (st.totalItems < list.size()) readerOk.store(false);
        const auto j = ExportHistoryJson(mtStore);
        if (j.empty() || j.front() != '{') readerOk.store(false);
      }
    });

    for (int i = 0; i < 12; ++i) {
      const auto e = mtStore.AddCapture(tiny, CaptureMode::Region, {}, ImageFormat::Png, L"Stress");
      mtStore.UpdateOcrText(e.id, L"OCR " + std::to_wstring(i));
      if (i % 3 == 0) mtStore.ToggleFavorite(e.id);
    }
    done.store(true, std::memory_order_relaxed);
    reader.join();

    ok &= Expect(readerOk.load(), "concurrent reader saw consistent state");
    ok &= Expect(mtStore.Stats().totalItems == 12 && mtStore.Stats().favoriteCount == 4,
                 "all concurrent writes persisted accurately");
  }

  // 9. JSON \uXXXX + UTF-16 surrogate pair decoding & corrupt JSON rejection
  {
    const fs::path jsonDir = temp.root / L"json-edge";
    const std::string surrogateJson =
        "{\n"
        "  \"version\": 1,\n"
        "  \"items\": [\n"
        "    {\"id\":\"surrogate-1\",\"timestampUnixMs\":1733450000000,\"mode\":\"ocr\","
        "\"format\":\"tiff\",\"ocrText\":\"\\u4e2d\\u6587 \\uD83D\\uDE80\",\"qrPayload\":\"https://qr.escaped\","
        "\"unknownFutureField\":{\"nested\":[1,2,true,null]}}\n"
        "  ]\n"
        "}\n";
    ok &= Expect(WriteTextFile(jsonDir / L"index.json", surrogateJson), "write surrogate escape JSON");
    HistoryStore s(jsonDir);
    ok &= Expect(s.Load(), "load JSON with \\uXXXX, surrogate pair, and unknown fields");
    const auto item = s.FindById(L"surrogate-1");
    ok &= Expect(item.has_value(), "surrogate entry found");
    if (item) {
      ok &= Expect(item->mode == CaptureMode::Ocr && item->format == ImageFormat::Tiff, "mode & tiff format");
      ok &= Expect(item->ocrText == L"中文 \U0001F680", "Unicode escape + surrogate pair decoded cleanly");
      ok &= Expect(ExtractHistoryQrPayload(*item) == L"https://qr.escaped", "top-level qrPayload hydrated");
    }

    const fs::path corruptDir = temp.root / L"json-corrupt";
    ok &= Expect(WriteTextFile(corruptDir / L"index.json", "{ broken json ["), "write corrupt JSON");
    HistoryStore corruptStore(corruptDir);
    ok &= Expect(!corruptStore.Load(), "corrupt index.json rejected safely");
  }

  if (ok) {
    std::cout << "history tests passed\n";
  }
  return ok ? 0 : 1;
}
