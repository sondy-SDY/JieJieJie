#include "i18n.h"
#include <iostream>

using namespace feather;

namespace {
bool Check(bool condition, const char* label) {
  if (!condition) std::cerr << "FAIL: " << label << '\n';
  return condition;
}
}  // namespace

int wmain() {
  bool ok = true;

  const Lang detected = DetectSystemLang();
  ok &= Check(detected == Lang::En || detected == Lang::ZhCn,
              "DetectSystemLang resolves to concrete En or ZhCn");

  ok &= Check(ParseLangCode(L"auto") == Lang::Auto, "parse auto");
  ok &= Check(ParseLangCode(L"en") == Lang::En, "parse en");
  ok &= Check(ParseLangCode(L"en-US") == Lang::En, "parse en-US");
  ok &= Check(ParseLangCode(L"zh-CN") == Lang::ZhCn, "parse zh-CN");
  ok &= Check(ParseLangCode(L"zh_Hans") == Lang::ZhCn, "parse zh_Hans");
  ok &= Check(ParseLangCode(L"简体中文") == Lang::ZhCn, "parse Chinese label");
  ok &= Check(FormatLangCode(Lang::Auto) == L"auto", "format auto");
  ok &= Check(FormatLangCode(Lang::En) == L"en", "format en");
  ok &= Check(FormatLangCode(Lang::ZhCn) == L"zh-CN", "format zh-CN");

  // English mode
  SetLanguage(Lang::En);
  ok &= Check(CurrentLanguage() == Lang::En && !IsChinese(), "English active");
  ok &= Check(BrandName() == L"JJJ", "English BrandName");
  ok &= Check(BrandCompactName() == L"JJJ", "Compact BrandName");
  ok &= Check(BrandTagline() == L"Snap · Annotate · Pin", "English BrandTagline");
  ok &= Check(FormatWindowTitle(L"Settings") == L"JJJ · Settings", "English window title");
  ok &= Check(TrDual(L"Hello", L"你好") == L"Hello", "TrDual EN");
  ok &= Check(UiFontFamily() != nullptr && wcslen(UiFontFamily()) > 0, "UiFontFamily EN non-empty");
  ok &= Check(MonoFontFamily() != nullptr && wcslen(MonoFontFamily()) > 0, "MonoFontFamily non-empty");

  for (uint16_t i = 0; i < static_cast<uint16_t>(StrId::Count); ++i) {
    if (Tr(static_cast<StrId>(i)).empty()) {
      std::cerr << "FAIL: empty EN string at StrId " << i << '\n';
      ok = false;
    }
  }

  // Simplified Chinese mode
  SetLanguage(L"zh-CN");
  ok &= Check(CurrentLanguage() == Lang::ZhCn && IsChinese(), "Chinese active");
  ok &= Check(BrandName() == L"JJJ · 捷截桀", "Chinese BrandName");
  ok &= Check(BrandTagline() == L"随手截 · 精标注 · 随处贴", "Chinese BrandTagline");
  ok &= Check(FormatWindowTitle(L"设置") == L"JJJ 捷截桀 · 设置", "Chinese window title");
  ok &= Check(TrDual(L"Hello", L"你好") == L"你好", "TrDual ZH");
  ok &= Check(std::wstring_view(UiFontFamily()) == L"Microsoft YaHei UI", "UiFontFamily ZH");

  for (uint16_t i = 0; i < static_cast<uint16_t>(StrId::Count); ++i) {
    if (Tr(static_cast<StrId>(i)).empty()) {
      std::cerr << "FAIL: empty ZH string at StrId " << i << '\n';
      ok = false;
    }
  }

  // Auto mode follows OS
  SetLanguage(Lang::Auto);
  ok &= Check(ConfiguredLanguage() == Lang::Auto && CurrentLanguage() == detected,
              "Auto resolves to DetectSystemLang");

  return ok ? 0 : 1;
}
