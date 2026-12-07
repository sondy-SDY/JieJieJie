#include "history.h"
#include "history_window.h"
#include "i18n.h"

#include <charconv>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <map>
#include <random>
#include <unordered_set>

namespace feather {
namespace {

constexpr int kThumbMaxWidth = 320;
constexpr int kThumbMaxHeight = 640;
constexpr std::wstring_view kQrTagPrefix = L"qr:";

int64_t NowUnixMs() {
  using namespace std::chrono;
  return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}

std::wstring ToLowerUnicode(std::wstring_view input) {
  if (input.empty()) return {};
  std::wstring out(input);
  CharLowerBuffW(out.data(), static_cast<DWORD>(out.size()));
  return out;
}

std::wstring TrimWide(std::wstring_view input) {
  size_t start = 0;
  while (start < input.size() && std::iswspace(input[start])) ++start;
  size_t end = input.size();
  while (end > start && std::iswspace(input[end - 1])) --end;
  return std::wstring(input.substr(start, end - start));
}

bool ContainsCaseInsensitive(std::wstring_view haystack, std::wstring_view needleLower) {
  if (needleLower.empty()) return true;
  if (haystack.empty()) return false;
  const std::wstring hayLower = ToLowerUnicode(haystack);
  return hayLower.find(needleLower) != std::wstring::npos;
}

std::vector<std::wstring> SplitQueryTermsLower(std::wstring_view query) {
  std::vector<std::wstring> terms;
  size_t i = 0;
  while (i < query.size()) {
    while (i < query.size() && std::iswspace(query[i])) ++i;
    const size_t start = i;
    while (i < query.size() && !std::iswspace(query[i])) ++i;
    if (i > start) {
      terms.push_back(ToLowerUnicode(query.substr(start, i - start)));
    }
  }
  return terms;
}

std::vector<std::wstring> NormalizeTags(const std::vector<std::wstring>& rawTags) {
  std::vector<std::wstring> cleaned;
  std::unordered_set<std::wstring> seen;
  cleaned.reserve(rawTags.size());
  for (const auto& raw : rawTags) {
    std::wstring trimmed = TrimWide(raw);
    if (trimmed.empty()) continue;
    const std::wstring key = ToLowerUnicode(trimmed);
    if (seen.insert(key).second) {
      cleaned.push_back(std::move(trimmed));
    }
  }
  return cleaned;
}

const char* ModeToString(CaptureMode mode) {
  switch (mode) {
    case CaptureMode::Region:     return "region";
    case CaptureMode::Scroll:     return "scroll";
    case CaptureMode::Translate:  return "translate";
    case CaptureMode::Pin:        return "pin";
    case CaptureMode::Fullscreen: return "fullscreen";
    case CaptureMode::Window:     return "window";
    case CaptureMode::Ocr:        return "ocr";
    case CaptureMode::Record:     return "record";
    case CaptureMode::Freehand:   return "freehand";
    case CaptureMode::Ellipse:    return "ellipse";
    default:                      return "region";
  }
}

CaptureMode StringToMode(std::string_view value) {
  if (value == "scroll") return CaptureMode::Scroll;
  if (value == "translate") return CaptureMode::Translate;
  if (value == "pin") return CaptureMode::Pin;
  if (value == "fullscreen") return CaptureMode::Fullscreen;
  if (value == "window") return CaptureMode::Window;
  if (value == "ocr") return CaptureMode::Ocr;
  if (value == "record") return CaptureMode::Record;
  if (value == "freehand") return CaptureMode::Freehand;
  if (value == "ellipse") return CaptureMode::Ellipse;
  return CaptureMode::Region;
}

const char* FormatToString(ImageFormat format) {
  switch (format) {
    case ImageFormat::Jpeg: return "jpeg";
    case ImageFormat::Bmp:  return "bmp";
    case ImageFormat::Tiff: return "tiff";
    case ImageFormat::Png:
    default:                return "png";
  }
}

ImageFormat StringToFormat(std::string_view value) {
  if (value == "jpeg" || value == "jpg") return ImageFormat::Jpeg;
  if (value == "bmp") return ImageFormat::Bmp;
  if (value == "tiff" || value == "tif") return ImageFormat::Tiff;
  return ImageFormat::Png;
}

std::wstring ModeSearchTokens(CaptureMode mode) {
  switch (mode) {
    case CaptureMode::Region:     return L"region 区域";
    case CaptureMode::Scroll:     return L"scroll 滚动 长截图";
    case CaptureMode::Translate:  return L"translate 翻译";
    case CaptureMode::Pin:        return L"pin 贴屏 贴图";
    case CaptureMode::Fullscreen: return L"fullscreen full 全屏";
    case CaptureMode::Window:     return L"window 窗口";
    case CaptureMode::Ocr:        return L"ocr 取字 文字识别";
    case CaptureMode::Record:     return L"record video gif mp4 录屏 录制";
    case CaptureMode::Freehand:   return L"freehand lasso 自由套索";
    case CaptureMode::Ellipse:    return L"ellipse 椭圆";
    default:                      return L"region 区域";
  }
}

bool IsPathUnderDirectory(const fs::path& candidate, const fs::path& root) {
  if (candidate.empty() || root.empty()) return false;
  std::error_code ec;
  fs::path normCand = fs::weakly_canonical(candidate, ec);
  if (ec || normCand.empty()) normCand = candidate.lexically_normal();
  ec.clear();
  fs::path normRoot = fs::weakly_canonical(root, ec);
  if (ec || normRoot.empty()) normRoot = root.lexically_normal();

  std::wstring candStr = ToLowerUnicode(normCand.wstring());
  std::wstring rootStr = ToLowerUnicode(normRoot.wstring());
  std::replace(candStr.begin(), candStr.end(), L'/', L'\\');
  std::replace(rootStr.begin(), rootStr.end(), L'/', L'\\');
  while (!rootStr.empty() && rootStr.back() == L'\\') rootStr.pop_back();
  if (rootStr.empty()) return false;
  rootStr.push_back(L'\\');
  return candStr.rfind(rootStr, 0) == 0;
}

bool WriteUtf8FileAtomic(const fs::path& targetPath, const std::string& utf8Content) {
  std::error_code ec;
  if (targetPath.has_parent_path()) {
    fs::create_directories(targetPath.parent_path(), ec);
    if (ec) return false;
  }

  const fs::path tmpPath = targetPath.parent_path() / (targetPath.filename().wstring() + L".tmp");
  HANDLE handle = CreateFileW(tmpPath.c_str(), GENERIC_WRITE, 0, nullptr,
                              CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (handle == INVALID_HANDLE_VALUE) return false;

  bool writeOk = true;
  size_t offset = 0;
  while (offset < utf8Content.size()) {
    const size_t remaining = utf8Content.size() - offset;
    const DWORD chunk = static_cast<DWORD>(std::min<size_t>(remaining, 1u << 20));
    DWORD written = 0;
    if (!WriteFile(handle, utf8Content.data() + offset, chunk, &written, nullptr) ||
        written != chunk) {
      writeOk = false;
      break;
    }
    offset += written;
  }
  if (writeOk && !FlushFileBuffers(handle)) {
    writeOk = false;
  }
  if (!CloseHandle(handle)) {
    writeOk = false;
  }
  if (!writeOk) {
    DeleteFileW(tmpPath.c_str());
    return false;
  }

  if (!MoveFileExW(tmpPath.c_str(), targetPath.c_str(),
                   MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
    DeleteFileW(tmpPath.c_str());
    return false;
  }
  return true;
}

bool ReadUtf8File(const fs::path& path, std::string& out) {
  std::ifstream stream(path, std::ios::binary);
  if (!stream.is_open()) return false;
  out.assign((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
  if (stream.bad()) return false;
  // Strip optional UTF-8 BOM
  if (out.size() >= 3 &&
      static_cast<unsigned char>(out[0]) == 0xEF &&
      static_cast<unsigned char>(out[1]) == 0xBB &&
      static_cast<unsigned char>(out[2]) == 0xBF) {
    out.erase(0, 3);
  }
  return true;
}

// ---------------------------------------------------------------------------
// Self-Contained RFC 8259 UTF-8 JSON Parser (zero external dependencies)
// ---------------------------------------------------------------------------

struct JsonValue {
  enum class Type : uint8_t { Null, Bool, Int, UInt, Double, String, Array, Object };

  Type type{Type::Null};
  bool boolVal{false};
  int64_t intVal{0};
  uint64_t uintVal{0};
  double doubleVal{0.0};
  std::string strVal;
  std::vector<JsonValue> arrayVal;
  std::map<std::string, JsonValue> objectVal;

  const JsonValue* Find(const std::string& key) const {
    if (type != Type::Object) return nullptr;
    const auto it = objectVal.find(key);
    return it == objectVal.end() ? nullptr : &it->second;
  }

  bool AsBool(bool fallback = false) const {
    return type == Type::Bool ? boolVal : fallback;
  }

  int64_t AsInt64(int64_t fallback = 0) const {
    switch (type) {
      case Type::Int:    return intVal;
      case Type::UInt:   return static_cast<int64_t>(uintVal);
      case Type::Double: return static_cast<int64_t>(doubleVal);
      default:           return fallback;
    }
  }

  uint64_t AsUint64(uint64_t fallback = 0) const {
    switch (type) {
      case Type::UInt:   return uintVal;
      case Type::Int:    return intVal >= 0 ? static_cast<uint64_t>(intVal) : fallback;
      case Type::Double: return doubleVal >= 0.0 ? static_cast<uint64_t>(doubleVal) : fallback;
      default:           return fallback;
    }
  }

  int AsInt(int fallback = 0) const {
    return static_cast<int>(AsInt64(fallback));
  }

  std::string AsString(std::string_view fallback = {}) const {
    return type == Type::String ? strVal : std::string(fallback);
  }

  std::wstring AsWide(std::wstring_view fallback = {}) const {
    return type == Type::String ? Utf8ToWide(strVal) : std::wstring(fallback);
  }
};

class JsonParser final {
 public:
  explicit JsonParser(std::string_view input) : src_(input) {}

  bool Parse(JsonValue& out) {
    SkipWs();
    if (!ParseValue(out, 0)) return false;
    SkipWs();
    return pos_ == src_.size();
  }

 private:
  static constexpr int kMaxDepth = 64;

  void SkipWs() {
    while (pos_ < src_.size()) {
      const char c = src_[pos_];
      if (c == ' ' || c == '\t' || c == '\r' || c == '\n') ++pos_;
      else break;
    }
  }

  bool Consume(char expected) {
    if (pos_ < src_.size() && src_[pos_] == expected) {
      ++pos_;
      return true;
    }
    return false;
  }

  bool ConsumeLiteral(std::string_view lit) {
    if (pos_ + lit.size() <= src_.size() && src_.substr(pos_, lit.size()) == lit) {
      pos_ += lit.size();
      return true;
    }
    return false;
  }

  static void AppendUtf8(std::string& out, uint32_t cp) {
    if (cp <= 0x7Fu) {
      out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FFu) {
      out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
      out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0xFFFFu) {
      out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
      out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
      out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0x10FFFFu) {
      out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
      out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
      out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
      out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
  }

  bool ParseHex4(uint32_t& out) {
    if (pos_ + 4 > src_.size()) return false;
    uint32_t val = 0;
    for (int i = 0; i < 4; ++i) {
      const char c = src_[pos_++];
      val <<= 4;
      if (c >= '0' && c <= '9') val |= static_cast<uint32_t>(c - '0');
      else if (c >= 'a' && c <= 'f') val |= static_cast<uint32_t>(c - 'a' + 10);
      else if (c >= 'A' && c <= 'F') val |= static_cast<uint32_t>(c - 'A' + 10);
      else return false;
    }
    out = val;
    return true;
  }

  bool ParseString(std::string& out) {
    if (!Consume('\"')) return false;
    out.clear();
    while (pos_ < src_.size()) {
      const unsigned char ch = static_cast<unsigned char>(src_[pos_++]);
      if (ch == '\"') return true;
      if (ch < 0x20u) return false;
      if (ch != '\\') {
        out.push_back(static_cast<char>(ch));
        continue;
      }
      if (pos_ >= src_.size()) return false;
      const char esc = src_[pos_++];
      switch (esc) {
        case '\"': out.push_back('\"'); break;
        case '\\': out.push_back('\\'); break;
        case '/':  out.push_back('/'); break;
        case 'b':  out.push_back('\b'); break;
        case 'f':  out.push_back('\f'); break;
        case 'n':  out.push_back('\n'); break;
        case 'r':  out.push_back('\r'); break;
        case 't':  out.push_back('\t'); break;
        case 'u': {
          uint32_t cp = 0;
          if (!ParseHex4(cp)) return false;
          if (cp >= 0xD800u && cp <= 0xDBFFu) {
            if (pos_ + 6 <= src_.size() && src_[pos_] == '\\' && src_[pos_ + 1] == 'u') {
              pos_ += 2;
              uint32_t low = 0;
              if (!ParseHex4(low) || low < 0xDC00u || low > 0xDFFFu) return false;
              cp = 0x10000u + ((cp - 0xD800u) << 10) + (low - 0xDC00u);
            } else {
              return false;
            }
          }
          AppendUtf8(out, cp);
          break;
        }
        default:
          return false;
      }
    }
    return false;
  }

  bool ParseNumber(JsonValue& out) {
    const size_t start = pos_;
    bool negative = false;
    if (pos_ < src_.size() && src_[pos_] == '-') {
      negative = true;
      ++pos_;
    }
    if (pos_ >= src_.size()) return false;
    if (src_[pos_] == '0') {
      ++pos_;
    } else if (src_[pos_] >= '1' && src_[pos_] <= '9') {
      while (pos_ < src_.size() && src_[pos_] >= '0' && src_[pos_] <= '9') ++pos_;
    } else {
      return false;
    }

    bool isFloat = false;
    if (pos_ < src_.size() && src_[pos_] == '.') {
      isFloat = true;
      ++pos_;
      if (pos_ >= src_.size() || src_[pos_] < '0' || src_[pos_] > '9') return false;
      while (pos_ < src_.size() && src_[pos_] >= '0' && src_[pos_] <= '9') ++pos_;
    }
    if (pos_ < src_.size() && (src_[pos_] == 'e' || src_[pos_] == 'E')) {
      isFloat = true;
      ++pos_;
      if (pos_ < src_.size() && (src_[pos_] == '+' || src_[pos_] == '-')) ++pos_;
      if (pos_ >= src_.size() || src_[pos_] < '0' || src_[pos_] > '9') return false;
      while (pos_ < src_.size() && src_[pos_] >= '0' && src_[pos_] <= '9') ++pos_;
    }

    const char* beginPtr = src_.data() + start;
    const char* endPtr = src_.data() + pos_;
    if (!isFloat) {
      if (negative) {
        int64_t val = 0;
        const auto res = std::from_chars(beginPtr, endPtr, val);
        if (res.ec == std::errc() && res.ptr == endPtr) {
          out.type = JsonValue::Type::Int;
          out.intVal = val;
          return true;
        }
      } else {
        uint64_t val = 0;
        const auto res = std::from_chars(beginPtr, endPtr, val);
        if (res.ec == std::errc() && res.ptr == endPtr) {
          out.type = JsonValue::Type::UInt;
          out.uintVal = val;
          return true;
        }
      }
    }

    double val = 0.0;
    const auto res = std::from_chars(beginPtr, endPtr, val);
    if (res.ec != std::errc() || res.ptr != endPtr) return false;
    out.type = JsonValue::Type::Double;
    out.doubleVal = val;
    return true;
  }

  bool ParseArray(JsonValue& out, int depth) {
    if (!Consume('[')) return false;
    out.type = JsonValue::Type::Array;
    out.arrayVal.clear();
    SkipWs();
    if (Consume(']')) return true;
    while (true) {
      SkipWs();
      JsonValue elem;
      if (!ParseValue(elem, depth + 1)) return false;
      out.arrayVal.push_back(std::move(elem));
      SkipWs();
      if (Consume(']')) return true;
      if (!Consume(',')) return false;
    }
  }

  bool ParseObject(JsonValue& out, int depth) {
    if (!Consume('{')) return false;
    out.type = JsonValue::Type::Object;
    out.objectVal.clear();
    SkipWs();
    if (Consume('}')) return true;
    while (true) {
      SkipWs();
      std::string key;
      if (!ParseString(key)) return false;
      SkipWs();
      if (!Consume(':')) return false;
      SkipWs();
      JsonValue val;
      if (!ParseValue(val, depth + 1)) return false;
      out.objectVal[std::move(key)] = std::move(val);
      SkipWs();
      if (Consume('}')) return true;
      if (!Consume(',')) return false;
    }
  }

  bool ParseValue(JsonValue& out, int depth) {
    if (depth > kMaxDepth || pos_ >= src_.size()) return false;
    const char c = src_[pos_];
    if (c == '{') return ParseObject(out, depth);
    if (c == '[') return ParseArray(out, depth);
    if (c == '\"') {
      out.type = JsonValue::Type::String;
      return ParseString(out.strVal);
    }
    if (c == 't') {
      if (!ConsumeLiteral("true")) return false;
      out.type = JsonValue::Type::Bool;
      out.boolVal = true;
      return true;
    }
    if (c == 'f') {
      if (!ConsumeLiteral("false")) return false;
      out.type = JsonValue::Type::Bool;
      out.boolVal = false;
      return true;
    }
    if (c == 'n') {
      if (!ConsumeLiteral("null")) return false;
      out.type = JsonValue::Type::Null;
      return true;
    }
    if (c == '-' || (c >= '0' && c <= '9')) {
      return ParseNumber(out);
    }
    return false;
  }

  std::string_view src_;
  size_t pos_{0};
};

std::string SerializeEntryInternal(const HistoryEntry& entry, bool splitQrForApi) {
  std::ostringstream os;
  os << "{";
  os << "\"id\":\"" << JsonEscape(entry.id) << "\",";
  os << "\"timestampUnixMs\":" << entry.timestampUnixMs << ",";
  os << "\"mode\":\"" << ModeToString(entry.mode) << "\",";
  os << "\"format\":\"" << FormatToString(entry.format) << "\",";
  os << "\"imagePath\":\"" << JsonEscape(entry.imagePath.wstring()) << "\",";
  os << "\"thumbnailPath\":\"" << JsonEscape(entry.thumbnailPath.wstring()) << "\",";
  os << "\"width\":" << entry.width << ",";
  os << "\"height\":" << entry.height << ",";
  os << "\"fileSizeBytes\":" << entry.fileSizeBytes << ",";
  os << "\"appName\":\"" << JsonEscape(entry.appName) << "\",";
  os << "\"windowTitle\":\"" << JsonEscape(entry.windowTitle) << "\",";
  os << "\"ocrText\":\"" << JsonEscape(entry.ocrText) << "\",";

  const std::wstring qrPayload = ExtractHistoryQrPayload(entry);
  if (splitQrForApi || !qrPayload.empty()) {
    os << "\"qrPayload\":\"" << JsonEscape(qrPayload) << "\",";
  }

  const auto tagsToWrite = splitQrForApi ? VisibleHistoryTags(entry) : entry.tags;
  os << "\"tags\":[";
  for (size_t i = 0; i < tagsToWrite.size(); ++i) {
    if (i > 0) os << ",";
    os << "\"" << JsonEscape(tagsToWrite[i]) << "\"";
  }
  os << "],";
  os << "\"favorite\":" << (entry.favorite ? "true" : "false") << ",";
  os << "\"annotated\":" << (entry.annotated ? "true" : "false") << ",";
  os << "\"translated\":" << (entry.translated ? "true" : "false") << ",";
  os << "\"isVideo\":" << (entry.isVideo ? "true" : "false");
  os << "}";
  return os.str();
}

bool ParseEntryFromJson(const JsonValue& obj, HistoryEntry& out) {
  if (obj.type != JsonValue::Type::Object) return false;
  const JsonValue* idVal = obj.Find("id");
  if (!idVal || idVal->type != JsonValue::Type::String || idVal->strVal.empty()) return false;

  out = {};
  out.id = idVal->AsWide();
  if (const auto* v = obj.Find("timestampUnixMs")) out.timestampUnixMs = v->AsInt64(0);
  if (const auto* v = obj.Find("mode")) out.mode = StringToMode(v->AsString());
  if (const auto* v = obj.Find("format")) out.format = StringToFormat(v->AsString());
  if (const auto* v = obj.Find("imagePath")) out.imagePath = fs::path(v->AsWide());
  if (const auto* v = obj.Find("thumbnailPath")) out.thumbnailPath = fs::path(v->AsWide());
  if (const auto* v = obj.Find("width")) out.width = v->AsInt(0);
  if (const auto* v = obj.Find("height")) out.height = v->AsInt(0);
  if (const auto* v = obj.Find("fileSizeBytes")) out.fileSizeBytes = v->AsUint64(0);
  if (const auto* v = obj.Find("appName")) out.appName = v->AsWide();
  if (const auto* v = obj.Find("windowTitle")) out.windowTitle = v->AsWide();
  if (const auto* v = obj.Find("ocrText")) out.ocrText = v->AsWide();

  if (const auto* v = obj.Find("tags"); v && v->type == JsonValue::Type::Array) {
    std::vector<std::wstring> raw;
    raw.reserve(v->arrayVal.size());
    for (const auto& item : v->arrayVal) {
      if (item.type == JsonValue::Type::String) {
        raw.push_back(item.AsWide());
      }
    }
    out.tags = NormalizeTags(raw);
  }

  // Forward-compat: if a top-level qrPayload exists without a matching qr: tag, hydrate it.
  if (const auto* v = obj.Find("qrPayload"); v && v->type == JsonValue::Type::String) {
    const std::wstring qr = TrimWide(v->AsWide());
    if (!qr.empty() && ExtractHistoryQrPayload(out).empty()) {
      out.tags.push_back(std::wstring(kQrTagPrefix) + qr);
    }
  }

  if (const auto* v = obj.Find("favorite")) out.favorite = v->AsBool(false);
  if (const auto* v = obj.Find("annotated")) out.annotated = v->AsBool(false);
  if (const auto* v = obj.Find("translated")) out.translated = v->AsBool(false);
  if (const auto* v = obj.Find("isVideo")) out.isVideo = v->AsBool(false);
  return true;
}

Image MakeThumbnailImage(const Image& image) {
  if (image.empty()) return {};
  Image cropped;
  const Image* source = &image;
  // For ultra-tall scroll captures, keep top 2x width slice so gallery cards stay legible.
  if (image.height > image.width * 3 && image.height > kThumbMaxHeight) {
    const int cropH = std::min(image.height, std::max(image.width * 2, kThumbMaxHeight));
    cropped = CropImage(image, RECT{0, 0, image.width, cropH});
    if (!cropped.empty()) source = &cropped;
  }
  double scale = 1.0;
  if (source->width > kThumbMaxWidth) {
    scale = std::min(scale, static_cast<double>(kThumbMaxWidth) / static_cast<double>(source->width));
  }
  if (source->height > kThumbMaxHeight) {
    scale = std::min(scale, static_cast<double>(kThumbMaxHeight) / static_cast<double>(source->height));
  }
  const int targetW = std::max(1, static_cast<int>(std::lround(source->width * scale)));
  const int targetH = std::max(1, static_cast<int>(std::lround(source->height * scale)));
  if (targetW == source->width && targetH == source->height) {
    return *source;
  }
  return ResizeImageBicubic(*source, targetW, targetH);
}

bool MatchesEntryTerms(const HistoryEntry& entry, const std::vector<std::wstring>& termsLower) {
  if (termsLower.empty()) return true;
  const std::wstring filename = entry.imagePath.filename().wstring();
  const std::wstring fullPath = entry.imagePath.wstring();
  const std::wstring modeTokens = ModeSearchTokens(entry.mode);
  const std::wstring formatLabel = HistoryFormatLabel(entry);

  for (const auto& term : termsLower) {
    bool hit = ContainsCaseInsensitive(filename, term) ||
               ContainsCaseInsensitive(fullPath, term) ||
               ContainsCaseInsensitive(entry.appName, term) ||
               ContainsCaseInsensitive(entry.windowTitle, term) ||
               ContainsCaseInsensitive(entry.ocrText, term) ||
               ContainsCaseInsensitive(modeTokens, term) ||
               ContainsCaseInsensitive(formatLabel, term);
    if (!hit) {
      for (const auto& tag : entry.tags) {
        if (ContainsCaseInsensitive(tag, term)) {
          hit = true;
          break;
        }
      }
    }
    if (!hit) return false;
  }
  return true;
}

}  // namespace

// ---------------------------------------------------------------------------
// HistoryStore::Impl
// ---------------------------------------------------------------------------

struct HistoryStore::Impl {
  fs::path storageRoot;
  fs::path thumbsDir;
  fs::path snapshotsDir;
  fs::path indexPath;
  mutable std::mutex mutex;
  std::vector<HistoryEntry> entries;
  uint64_t idSequence{0};
  std::mt19937_64 rng{std::random_device{}()};

  explicit Impl(fs::path root) {
    if (root.empty()) {
      storageRoot = Config::DataDirectory() / L"History";
    } else {
      storageRoot = std::move(root);
    }
    thumbsDir = storageRoot / L"thumbs";
    snapshotsDir = storageRoot / L"snapshots";
    indexPath = storageRoot / L"index.json";
  }

  std::wstring GenerateIdLocked(int64_t unixMs) {
    const time_t seconds = static_cast<time_t>(unixMs / 1000);
    const int ms = static_cast<int>(std::abs(unixMs % 1000));
    tm utc{};
    gmtime_s(&utc, &seconds);
    const uint64_t seq = ++idSequence;
    const uint32_t rnd = static_cast<uint32_t>(rng() & 0xFFFFu);
    wchar_t buf[64]{};
    swprintf_s(buf, L"%04d%02d%02d_%02d%02d%02d_%03d_%04llx%04x",
               utc.tm_year + 1900, utc.tm_mon + 1, utc.tm_mday,
               utc.tm_hour, utc.tm_min, utc.tm_sec, ms,
               static_cast<unsigned long long>(seq & 0xFFFFu), rnd);
    return buf;
  }

  bool SaveIndexLocked() const {
    std::ostringstream os;
    os << "{\n  \"version\": 1,\n  \"items\": [\n";
    for (size_t i = 0; i < entries.size(); ++i) {
      os << "    " << SerializeEntryInternal(entries[i], false);
      if (i + 1 < entries.size()) os << ",";
      os << "\n";
    }
    os << "  ]\n}\n";
    return WriteUtf8FileAtomic(indexPath, os.str());
  }

  void DeleteManagedFilesForEntry(const HistoryEntry& entry) const {
    std::error_code ec;
    if (!entry.thumbnailPath.empty() && IsPathUnderDirectory(entry.thumbnailPath, storageRoot)) {
      fs::remove(entry.thumbnailPath, ec);
      ec.clear();
    }
    if (!entry.imagePath.empty() && IsPathUnderDirectory(entry.imagePath, snapshotsDir)) {
      fs::remove(entry.imagePath, ec);
      ec.clear();
    }
  }

  fs::path SaveThumbnailLocked(const std::wstring& id, const Image& image) const {
    if (image.empty()) return {};
    const Image thumb = MakeThumbnailImage(image);
    if (thumb.empty()) return {};
    std::error_code ec;
    fs::create_directories(thumbsDir, ec);
    if (ec) return {};
    const fs::path thumbPath = thumbsDir / (id + L".png");
    if (!SavePng(thumb, thumbPath)) return {};
    return thumbPath;
  }

  std::vector<HistoryEntry>::iterator FindIterLocked(std::wstring_view id) {
    return std::find_if(entries.begin(), entries.end(),
                        [id](const HistoryEntry& e) { return e.id == id; });
  }

  std::vector<HistoryEntry>::const_iterator FindIterLocked(std::wstring_view id) const {
    return std::find_if(entries.begin(), entries.end(),
                        [id](const HistoryEntry& e) { return e.id == id; });
  }
};

// ---------------------------------------------------------------------------
// HistoryStore Public Methods
// ---------------------------------------------------------------------------

HistoryStore::HistoryStore(fs::path storageRoot)
    : impl_(std::make_unique<Impl>(std::move(storageRoot))) {}

HistoryStore::~HistoryStore() = default;

bool HistoryStore::Load() {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  impl_->entries.clear();

  std::error_code ec;
  if (!fs::exists(impl_->indexPath, ec)) {
    return !ec;
  }

  std::string raw;
  if (!ReadUtf8File(impl_->indexPath, raw)) return false;
  if (raw.empty()) return true;

  JsonValue root;
  JsonParser parser(raw);
  if (!parser.Parse(root) || root.type != JsonValue::Type::Object) {
    return false;
  }

  const JsonValue* items = root.Find("items");
  if (!items || items->type != JsonValue::Type::Array) {
    return false;
  }

  std::unordered_set<std::wstring> seenIds;
  impl_->entries.reserve(items->arrayVal.size());
  for (const auto& itemVal : items->arrayVal) {
    HistoryEntry parsed;
    if (ParseEntryFromJson(itemVal, parsed) && seenIds.insert(parsed.id).second) {
      impl_->entries.push_back(std::move(parsed));
    }
  }

  // Keep entries ordered newest-first, preserving existing order on equal timestamps.
  std::stable_sort(impl_->entries.begin(), impl_->entries.end(),
                   [](const HistoryEntry& a, const HistoryEntry& b) {
                     return a.timestampUnixMs > b.timestampUnixMs;
                   });
  return true;
}

HistoryEntry HistoryStore::AddCapture(const Image& image,
                                      CaptureMode mode,
                                      const fs::path& savedPath,
                                      ImageFormat format,
                                      std::wstring_view appName,
                                      std::wstring_view windowTitle,
                                      bool annotated,
                                      bool translated) {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  HistoryEntry entry;
  entry.timestampUnixMs = NowUnixMs();
  entry.id = impl_->GenerateIdLocked(entry.timestampUnixMs);
  entry.mode = mode;
  entry.format = format;
  entry.width = image.width;
  entry.height = image.height;
  entry.appName = std::wstring(appName);
  entry.windowTitle = std::wstring(windowTitle);
  entry.annotated = annotated;
  entry.translated = translated;
  entry.isVideo = false;

  std::error_code ec;
  if (!savedPath.empty()) {
    entry.imagePath = savedPath;
    if (fs::exists(savedPath, ec)) {
      entry.fileSizeBytes = fs::file_size(savedPath, ec);
    }
  } else if (!image.empty()) {
    // Temporary/copy-only capture: persist a managed snapshot so Gallery can re-open/copy it.
    fs::create_directories(impl_->snapshotsDir, ec);
    if (!ec) {
      const fs::path snapshotPath = impl_->snapshotsDir / (entry.id + ImageFormatExtension(format));
      if (SaveImage(image, snapshotPath, format)) {
        entry.imagePath = snapshotPath;
        entry.fileSizeBytes = fs::file_size(snapshotPath, ec);
      }
    }
  }

  entry.thumbnailPath = impl_->SaveThumbnailLocked(entry.id, image);

  impl_->entries.insert(impl_->entries.begin(), entry);
  std::stable_sort(impl_->entries.begin(), impl_->entries.end(),
                   [](const HistoryEntry& a, const HistoryEntry& b) {
                     return a.timestampUnixMs > b.timestampUnixMs;
                   });
  impl_->SaveIndexLocked();
  return entry;
}

HistoryEntry HistoryStore::AddRecording(const fs::path& mediaPath,
                                        const Image& previewFrame,
                                        RecordFormat format,
                                        std::wstring_view appName) {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  HistoryEntry entry;
  entry.timestampUnixMs = NowUnixMs();
  entry.id = impl_->GenerateIdLocked(entry.timestampUnixMs);
  entry.mode = CaptureMode::Record;
  entry.format = ImageFormat::Png;
  entry.imagePath = mediaPath;
  entry.width = previewFrame.width;
  entry.height = previewFrame.height;
  entry.appName = std::wstring(appName);
  entry.windowTitle = (format == RecordFormat::Mp4) ? L"MP4" : L"GIF";
  entry.isVideo = true;

  std::error_code ec;
  if (!mediaPath.empty() && fs::exists(mediaPath, ec)) {
    entry.fileSizeBytes = fs::file_size(mediaPath, ec);
  }
  entry.thumbnailPath = impl_->SaveThumbnailLocked(entry.id, previewFrame);

  impl_->entries.insert(impl_->entries.begin(), entry);
  std::stable_sort(impl_->entries.begin(), impl_->entries.end(),
                   [](const HistoryEntry& a, const HistoryEntry& b) {
                     return a.timestampUnixMs > b.timestampUnixMs;
                   });
  impl_->SaveIndexLocked();
  return entry;
}

std::vector<HistoryEntry> HistoryStore::Query(const HistoryFilter& filter) const {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  const auto termsLower = SplitQueryTermsLower(filter.searchQuery);
  const std::wstring tagLower = ToLowerUnicode(TrimWide(filter.tag));

  std::vector<HistoryEntry> result;
  const size_t reserveCount = filter.maxResults > 0
      ? std::min(impl_->entries.size(), filter.maxResults)
      : impl_->entries.size();
  result.reserve(reserveCount);

  for (const auto& entry : impl_->entries) {
    if (filter.mode.has_value() && entry.mode != *filter.mode) continue;
    if (filter.favoritesOnly && !entry.favorite) continue;
    if (filter.annotatedOnly && !entry.annotated) continue;
    if (filter.translatedOnly && !entry.translated) continue;
    if (filter.videosOnly && !entry.isVideo) continue;

    if (!tagLower.empty()) {
      bool hasTag = false;
      for (const auto& tag : entry.tags) {
        if (ToLowerUnicode(tag) == tagLower) {
          hasTag = true;
          break;
        }
      }
      if (!hasTag) continue;
    }

    if (!MatchesEntryTerms(entry, termsLower)) continue;

    result.push_back(entry);
    if (filter.maxResults > 0 && result.size() >= filter.maxResults) break;
  }

  return result;
}

std::optional<HistoryEntry> HistoryStore::FindById(std::wstring_view id) const {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  const auto it = impl_->FindIterLocked(id);
  if (it == impl_->entries.end()) return std::nullopt;
  return *it;
}

bool HistoryStore::ToggleFavorite(std::wstring_view id) {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  const auto it = impl_->FindIterLocked(id);
  if (it == impl_->entries.end()) return false;
  it->favorite = !it->favorite;
  impl_->SaveIndexLocked();
  return true;
}

bool HistoryStore::SetTags(std::wstring_view id, std::vector<std::wstring> tags) {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  const auto it = impl_->FindIterLocked(id);
  if (it == impl_->entries.end()) return false;
  it->tags = NormalizeTags(tags);
  impl_->SaveIndexLocked();
  return true;
}

bool HistoryStore::UpdateOcrText(std::wstring_view id, std::wstring_view ocrText) {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  const auto it = impl_->FindIterLocked(id);
  if (it == impl_->entries.end()) return false;
  it->ocrText = std::wstring(ocrText);
  impl_->SaveIndexLocked();
  return true;
}

bool HistoryStore::Remove(std::wstring_view id, bool deleteManagedFiles) {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  const auto it = impl_->FindIterLocked(id);
  if (it == impl_->entries.end()) return false;
  const HistoryEntry removed = std::move(*it);
  impl_->entries.erase(it);
  if (deleteManagedFiles) {
    impl_->DeleteManagedFilesForEntry(removed);
  }
  impl_->SaveIndexLocked();
  return true;
}

size_t HistoryStore::Prune(int maxItems, int retentionDays) {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  size_t removedCount = 0;

  // 1. Age-based pruning (favorites are always protected).
  if (retentionDays > 0) {
    const int64_t cutoffMs =
        NowUnixMs() - static_cast<int64_t>(retentionDays) * 86400LL * 1000LL;
    std::vector<HistoryEntry> kept;
    kept.reserve(impl_->entries.size());
    for (auto& entry : impl_->entries) {
      if (!entry.favorite && entry.timestampUnixMs > 0 && entry.timestampUnixMs < cutoffMs) {
        impl_->DeleteManagedFilesForEntry(entry);
        ++removedCount;
      } else {
        kept.push_back(std::move(entry));
      }
    }
    impl_->entries = std::move(kept);
  }

  // 2. Count-based pruning from oldest to newest (favorites are always protected).
  if (maxItems > 0 && impl_->entries.size() > static_cast<size_t>(maxItems)) {
    const size_t limit = static_cast<size_t>(maxItems);
    size_t currentSize = impl_->entries.size();
    std::vector<bool> removeMask(impl_->entries.size(), false);
    for (size_t idx = impl_->entries.size(); idx > 0 && currentSize > limit; --idx) {
      const size_t i = idx - 1;
      if (!impl_->entries[i].favorite) {
        removeMask[i] = true;
        --currentSize;
      }
    }

    std::vector<HistoryEntry> kept;
    kept.reserve(currentSize);
    for (size_t i = 0; i < impl_->entries.size(); ++i) {
      if (removeMask[i]) {
        impl_->DeleteManagedFilesForEntry(impl_->entries[i]);
        ++removedCount;
      } else {
        kept.push_back(std::move(impl_->entries[i]));
      }
    }
    impl_->entries = std::move(kept);
  }

  if (removedCount > 0) {
    impl_->SaveIndexLocked();
  }
  return removedCount;
}

void HistoryStore::Clear(bool deleteManagedFiles) {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  if (deleteManagedFiles) {
    for (const auto& entry : impl_->entries) {
      impl_->DeleteManagedFilesForEntry(entry);
    }
  }
  impl_->entries.clear();
  impl_->SaveIndexLocked();
}

HistoryStats HistoryStore::Stats() const {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  HistoryStats stats;
  stats.totalItems = impl_->entries.size();
  for (const auto& entry : impl_->entries) {
    stats.totalBytes += entry.fileSizeBytes;
    if (entry.favorite) ++stats.favoriteCount;
  }
  return stats;
}

fs::path HistoryStore::StorageDirectory() const {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  return impl_->storageRoot;
}

// ---------------------------------------------------------------------------
// JSON Export, Policy, QR Payload & Formatting Helpers (declared in history_window.h)
// ---------------------------------------------------------------------------

std::string SerializeHistoryEntryJson(const HistoryEntry& entry) {
  return SerializeEntryInternal(entry, true);
}

std::string ExportHistoryJson(const HistoryStore& store, const HistoryFilter& filter) {
  const auto items = store.Query(filter);
  const auto stats = store.Stats();
  std::ostringstream os;
  os << "{\"items\":[";
  for (size_t i = 0; i < items.size(); ++i) {
    if (i > 0) os << ",";
    os << SerializeEntryInternal(items[i], true);
  }
  os << "],\"count\":" << items.size()
     << ",\"stats\":{\"totalItems\":" << stats.totalItems
     << ",\"favoriteCount\":" << stats.favoriteCount
     << ",\"totalBytes\":" << stats.totalBytes << "}}";
  return os.str();
}

std::optional<HistoryEntry> RecordHistoryCapture(HistoryStore& store,
                                                 const Config& config,
                                                 const Image& image,
                                                 CaptureMode mode,
                                                 const fs::path& savedPath,
                                                 ImageFormat format,
                                                 std::wstring_view appName,
                                                 std::wstring_view windowTitle,
                                                 bool annotated,
                                                 bool translated,
                                                 std::wstring_view qrPayload) {
  if (!config.historyEnabled || config.historyIncognito) {
    return std::nullopt;
  }
  HistoryEntry entry = store.AddCapture(
      image, mode, savedPath, format, appName, windowTitle, annotated, translated);
  if (!qrPayload.empty()) {
    UpdateHistoryQrPayload(store, entry.id, qrPayload);
    if (auto updated = store.FindById(entry.id)) {
      entry = std::move(*updated);
    }
  }
  store.Prune(config.historyMaxItems, config.historyRetentionDays);
  return entry;
}

std::optional<HistoryEntry> RecordHistoryRecording(HistoryStore& store,
                                                   const Config& config,
                                                   const fs::path& mediaPath,
                                                   const Image& previewFrame,
                                                   RecordFormat format,
                                                   std::wstring_view appName) {
  if (!config.historyEnabled || config.historyIncognito) {
    return std::nullopt;
  }
  HistoryEntry entry = store.AddRecording(mediaPath, previewFrame, format, appName);
  store.Prune(config.historyMaxItems, config.historyRetentionDays);
  return entry;
}

bool UpdateHistoryQrPayload(HistoryStore& store,
                            std::wstring_view id,
                            std::wstring_view qrPayload) {
  const auto existing = store.FindById(id);
  if (!existing) return false;
  std::vector<std::wstring> tags = VisibleHistoryTags(*existing);
  const std::wstring cleaned = TrimWide(qrPayload);
  if (!cleaned.empty()) {
    tags.push_back(std::wstring(kQrTagPrefix) + cleaned);
  }
  return store.SetTags(id, std::move(tags));
}

std::wstring ExtractHistoryQrPayload(const HistoryEntry& entry) {
  for (const auto& tag : entry.tags) {
    if (tag.size() > kQrTagPrefix.size() &&
        _wcsnicmp(tag.c_str(), kQrTagPrefix.data(), kQrTagPrefix.size()) == 0) {
      return tag.substr(kQrTagPrefix.size());
    }
  }
  return {};
}

std::vector<std::wstring> VisibleHistoryTags(const HistoryEntry& entry) {
  std::vector<std::wstring> result;
  result.reserve(entry.tags.size());
  for (const auto& tag : entry.tags) {
    if (tag.size() >= kQrTagPrefix.size() &&
        _wcsnicmp(tag.c_str(), kQrTagPrefix.data(), kQrTagPrefix.size()) == 0) {
      continue;
    }
    result.push_back(tag);
  }
  return result;
}

std::wstring HistoryModeLabel(CaptureMode mode) {
  switch (mode) {
    case CaptureMode::Region:     return std::wstring(Tr(StrId::ModeRegion));
    case CaptureMode::Scroll:     return std::wstring(Tr(StrId::ModeScroll));
    case CaptureMode::Translate:  return std::wstring(Tr(StrId::ModeTranslate));
    case CaptureMode::Pin:        return std::wstring(Tr(StrId::ModePin));
    case CaptureMode::Fullscreen: return std::wstring(Tr(StrId::ModeFullscreen));
    case CaptureMode::Window:     return std::wstring(Tr(StrId::ModeWindow));
    case CaptureMode::Ocr:        return std::wstring(Tr(StrId::ModeOcr));
    case CaptureMode::Record:     return std::wstring(Tr(StrId::ModeRecord));
    case CaptureMode::Freehand:   return std::wstring(Tr(StrId::ModeFreehand));
    case CaptureMode::Ellipse:    return std::wstring(Tr(StrId::ModeEllipse));
    default:                      return std::wstring(Tr(StrId::ModeRegion));
  }
}

std::wstring HistoryFormatLabel(const HistoryEntry& entry) {
  if (entry.isVideo) {
    const std::wstring ext = ToLowerUnicode(entry.imagePath.extension().wstring());
    if (ext == L".mp4" || ToLowerUnicode(entry.windowTitle) == L"mp4") return L"MP4";
    return L"GIF";
  }
  return ImageFormatLabel(entry.format);
}

std::wstring FormatHistoryTimestamp(int64_t timestampUnixMs) {
  if (timestampUnixMs <= 0) return L"—";
  const time_t seconds = static_cast<time_t>(timestampUnixMs / 1000);
  tm localTime{};
  if (localtime_s(&localTime, &seconds) != 0) return L"—";

  const time_t nowSec = std::time(nullptr);
  tm nowLocal{};
  localtime_s(&nowLocal, &nowSec);

  wchar_t buf[64]{};
  if (localTime.tm_year == nowLocal.tm_year && localTime.tm_yday == nowLocal.tm_yday) {
    swprintf_s(buf, L"%s %02d:%02d",
               IsChinese() ? L"今天" : L"Today",
               localTime.tm_hour, localTime.tm_min);
  } else if (localTime.tm_year == nowLocal.tm_year) {
    swprintf_s(buf, L"%02d-%02d %02d:%02d",
               localTime.tm_mon + 1, localTime.tm_mday,
               localTime.tm_hour, localTime.tm_min);
  } else {
    swprintf_s(buf, L"%04d-%02d-%02d %02d:%02d",
               localTime.tm_year + 1900, localTime.tm_mon + 1, localTime.tm_mday,
               localTime.tm_hour, localTime.tm_min);
  }
  return buf;
}

std::wstring FormatHistoryCopyAs(const HistoryEntry& entry,
                                 HistoryCopyAsFormat format,
                                 const Image* loadedImage) {
  switch (format) {
    case HistoryCopyAsFormat::Path:
      return entry.imagePath.wstring();

    case HistoryCopyAsFormat::WslPath:
      return WslPathForWindowsPath(entry.imagePath);

    case HistoryCopyAsFormat::Markdown: {
      if (entry.imagePath.empty()) return {};
      std::wstring pathStr = entry.imagePath.wstring();
      std::replace(pathStr.begin(), pathStr.end(), L'\\', L'/');
      std::wstring alt = entry.imagePath.stem().wstring();
      if (alt.empty()) alt = L"JJJ";
      if (pathStr.find(L' ') != std::wstring::npos) {
        return L"![" + alt + L"](<" + pathStr + L">)";
      }
      return L"![" + alt + L"](" + pathStr + L")";
    }

    case HistoryCopyAsFormat::Base64DataUri: {
      if (loadedImage && !loadedImage->empty()) {
        return EncodePngDataUri(*loadedImage);
      }
      if (!entry.imagePath.empty() && !entry.isVideo) {
        const Image img = LoadImageFile(entry.imagePath);
        if (!img.empty()) return EncodePngDataUri(img);
      }
      if (!entry.thumbnailPath.empty()) {
        const Image thumb = LoadImageFile(entry.thumbnailPath);
        if (!thumb.empty()) return EncodePngDataUri(thumb);
      }
      return {};
    }

    default:
      return {};
  }
}

}  // namespace feather
