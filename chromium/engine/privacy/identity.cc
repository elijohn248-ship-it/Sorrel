#include "engine/privacy/identity.h"

#include "include/cef_values.h"

namespace birch::engine::privacy {

namespace {

CefRefPtr<CefDictionaryValue> Brand(const char* brand, const char* version) {
  CefRefPtr<CefDictionaryValue> d = CefDictionaryValue::Create();
  d->SetString("brand", brand);
  d->SetString("version", version);
  return d;
}

}  // namespace

const char* PlatformName() {
#if defined(_WIN32)
  return "Windows";
#elif defined(__APPLE__)
  return "macOS";
#else
  return "Linux";
#endif
}

std::string UserAgent() {
#if defined(_WIN32)
  const char* os = "Windows NT 10.0; Win64; x64";
#elif defined(__APPLE__)
  const char* os = "Macintosh; Intel Mac OS X 10_15_7";
#else
  const char* os = "X11; Linux x86_64";
#endif
  return std::string("Mozilla/5.0 (") + os +
         ") AppleWebKit/537.36 (KHTML, like Gecko) Chrome/" +
         kChromeFullVersion + " Safari/537.36";
}

// APPROVED DEVTOOLS USE (owner, 2026-11-28; the second production call after
// Page::ClearOriginStorage). CEF has no API for the user agent's client-hint
// metadata, so this one fixed method is sent for every web page's browser as
// soon as it exists. Never widen it to other methods and never put
// page-supplied text in it: every value below is an Aureo constant.
bool ApplyIdentity(CefRefPtr<CefBrowserHost> host, int message_id) {
  if (!host) {
    return false;
  }
  CefRefPtr<CefListValue> brands = CefListValue::Create();
  CefRefPtr<CefListValue> full = CefListValue::Create();
  // Same order as Chromium's own list: the GREASE brand first.
  brands->SetDictionary(0, Brand(kGreaseBrand, kGreaseMajor));
  brands->SetDictionary(1, Brand("Chromium", std::to_string(kChromeMajor).c_str()));
  full->SetDictionary(0, Brand(kGreaseBrand, kGreaseFullVersion));
  full->SetDictionary(1, Brand("Chromium", kChromeFullVersion));
  CefRefPtr<CefListValue> form_factors = CefListValue::Create();
  form_factors->SetString(0, "Desktop");

  CefRefPtr<CefDictionaryValue> meta = CefDictionaryValue::Create();
  meta->SetList("brands", brands);
  meta->SetList("fullVersionList", full);
  meta->SetString("fullVersion", kChromeFullVersion);
  meta->SetString("platform", PlatformName());
  meta->SetString("platformVersion", "");
  meta->SetString("architecture", "");
  meta->SetString("model", "");
  meta->SetBool("mobile", false);
  meta->SetString("bitness", "");
  meta->SetBool("wow64", false);
  meta->SetList("formFactors", form_factors);

  CefRefPtr<CefDictionaryValue> params = CefDictionaryValue::Create();
  params->SetString("userAgent", UserAgent());
  params->SetDictionary("userAgentMetadata", meta);
  return host->ExecuteDevToolsMethod(message_id, "Emulation.setUserAgentOverride",
                                     params) != 0;
}

}  // namespace birch::engine::privacy
