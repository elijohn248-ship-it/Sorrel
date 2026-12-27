#include "engine/privacy/privacy.h"

#include "engine/media/media.h"
#include "engine/spelling.h"

#include "include/cef_preference.h"
#include "include/cef_values.h"
#include "platform/platform.h"

namespace birch::engine::privacy {

namespace {

// Switches that turn off (part of) Chromium's sandbox. Aureo never runs
// without it; CI checks every process.
const char* const kSandboxDisabling[] = {
    "no-sandbox",          "disable-gpu-sandbox", "disable-setuid-sandbox",
    "no-zygote-sandbox",   "disable-seccomp-filter-sandbox",
    "disable-namespace-sandbox", "single-process", "in-process-gpu",
};

// Remote DevTools would expose every page, Aureo's UI pages included
// (CLAUDE.md ▸ Chromium edition ▸ UI host). Tests use in-process DevTools.
const char* const kRemoteDebugging[] = {
    "remote-debugging-port", "remote-debugging-pipe",
    "remote-debugging-address", "remote-allow-origins",
};

const char* const kPrivacySwitches[] = {
    "disable-background-networking",         // variations, network time, …
    "disable-default-apps",
    "disable-sync",
    "disable-domain-reliability",
    "disable-client-side-phishing-detection",
    "disable-breakpad",                      // no crash reports
    "no-pings",                              // <a ping>
    "no-first-run",
    "no-default-browser-check",
};

// Chromium features that reach Google or other servers in the background.
// Unknown names are ignored by Chromium, so the list is safe across versions.
const char kDisabledFeatures[] =
    "OptimizationHints,OptimizationHintsFetching,"
    "OptimizationGuideModelDownloading,OptimizationTargetPrediction,"
    "MediaRouter,DialMediaRouteProvider,CastMediaRouteProvider,Translate,"
    "AutofillServerCommunication,CertificateTransparencyComponentUpdater,"
    "NetworkTimeServiceQuerying,InterestFeedContentSuggestions,DnsOverHttps,"
    "UseDnsHttpsSvcb,SafeBrowsingEnhancedProtection,ComponentUpdaterTimeouts,"
    "PrivacySandboxSettings4,PrivacySandboxAdsAPIsOverride,FedCm,"
    // "AI Mode" eligibility check (www.google.com/async/folae).
    "AimEnabled,AimServerEligibilityEnabled,AimServerRequestOnStartupEnabled,"
    "AimUrlNavigationFetchEnabled";

#if defined(_WIN32)
// Chromium 158 leaves the network service unsandboxed on Windows by default;
// Aureo turns its LPAC sandbox on (the build grants the app folder to
// restricted app packages, as CEF's CMake does).
const char kEnabledFeatures[] = "NetworkServiceSandbox";
#endif

void MergeList(CefRefPtr<CefCommandLine> cl, const char* name,
               const std::string& ours) {
  std::string merged = ours;
  std::string existing = cl->GetSwitchValue(name).ToString();
  if (!existing.empty()) {
    merged = existing + "," + ours;
    cl->RemoveSwitch(name);
  }
  cl->AppendSwitchWithValue(name, merged);
}

CefRefPtr<CefValue> Bool(bool b) {
  CefRefPtr<CefValue> v = CefValue::Create();
  v->SetBool(b);
  return v;
}
CefRefPtr<CefValue> Int(int i) {
  CefRefPtr<CefValue> v = CefValue::Create();
  v->SetInt(i);
  return v;
}
CefRefPtr<CefValue> Str(const std::string& s) {
  CefRefPtr<CefValue> v = CefValue::Create();
  v->SetString(s);
  return v;
}

void Set(CefRefPtr<CefPreferenceManager> m, const char* label,
         const char* name, CefRefPtr<CefValue> value) {
  CefString error;
  bool ok = m->SetPreference(name, value, error);
  platform::Log(std::string("privacy: pref ") + label + " " + name + " -> " +
                (ok ? "set" : "not set (" + error.ToString() + ")"));
}

}  // namespace

bool IsSandboxDisablingSwitch(const std::string& name) {
  for (const char* s : kSandboxDisabling) {
    if (name == s) {
      return true;
    }
  }
  return false;
}

void ApplySwitches(CefRefPtr<CefCommandLine> cl) {
  for (const char* bad : kSandboxDisabling) {
    if (cl->HasSwitch(bad)) {
      cl->RemoveSwitch(bad);
      platform::Log(std::string("sandbox: removed forbidden switch --") + bad);
    }
  }
  for (const char* dev : kRemoteDebugging) {
    if (cl->HasSwitch(dev)) {
      cl->RemoveSwitch(dev);
      platform::Log(std::string("devtools: removed switch --") + dev);
    }
  }
  for (const char* sw : kPrivacySwitches) {
    cl->AppendSwitch(sw);
  }
  if (!media::DrmEnabledAtStartup()) {
    cl->AppendSwitch("disable-component-update");
  }
  MergeList(cl, "disable-features", kDisabledFeatures);
#if defined(_WIN32)
  MergeList(cl, "enable-features", kEnabledFeatures);
#endif
  // Proxies: Aureo follows the operating system's proxy settings, as Chrome
  // and Edge do, including Windows' "Automatically detect settings" (WPAD:
  // one DNS lookup of "wpad" on the local network). Owner decision
  // 2026-11-24; never add --no-proxy-server here.
}

void ApplyProfilePrefs(CefRefPtr<CefRequestContext> context,
                       const char* label) {
  if (!context) {
    return;
  }
  Set(context, label, "net.network_prediction_options", Int(2));  // no prefetch
  Set(context, label, "safebrowsing.enabled", Bool(false));
  Set(context, label, "search.suggest_enabled", Bool(false));
  Set(context, label, "alternate_error_pages.enabled", Bool(false));
  // Spelling is checked on this computer with the dictionary Aureo ships
  // (engine/spelling.h), in web pages only. English is named before checking
  // is turned on, so Chromium never looks for (and downloads) another
  // language's dictionary; Google's spelling service stays off.
  {
    const bool check = std::string(label) != "ui" && SpellingReady();
    CefRefPtr<CefListValue> languages = CefListValue::Create();
    if (check) languages->SetString(0, "en-US");
    CefRefPtr<CefValue> list = CefValue::Create();
    list->SetList(languages);
    Set(context, label, "spellcheck.use_spelling_service", Bool(false));
    Set(context, label, "spellcheck.dictionaries", list);
    Set(context, label, "browser.enable_spellchecking", Bool(check));
  }
  Set(context, label, "translate.enabled", Bool(false));
  Set(context, label, "url_keyed_anonymized_data_collection.enabled",
      Bool(false));
  Set(context, label, "credentials_enable_service", Bool(false));
  Set(context, label, "omnibox.ai_mode_settings", Int(1));
  // Session cookies end with the quit. On only while developer tools are open
  // (page.cc DevToolsOpened).
  Set(context, label, "session.restore_on_startup", Int(5));
  // Chromium's own HTTPS-Upgrades and HTTPS-First modes: Aureo's HTTPS-first
  // replaces them (engine.h ▸ navigation policy; the Mac's behaviour).
  // Chromium's version retries every plain http load over https by itself,
  // so after the person chose Continue on Aureo's warning it upgraded the
  // load again and blocked it (net error -20; the fixture server never saw
  // the request). Aureo tries https first in the same cases and shows its
  // own warning instead. HSTS and its preload list stay on.
  Set(context, label, "https_upgrades.policy.upgrades_enabled", Bool(false));
  Set(context, label, "https_first_balanced_mode_enabled", Bool(false));
  Set(context, label, "https_only_mode_enabled", Bool(false));
  // Downloads a page starts without a click: Aureo asks once per site
  // (core/asks.h, engine/cef/page.cc DownloadStarting; S13). Chromium's own
  // limiter stands in front of that question: after one automatic download
  // per page it raises a "multiple downloads" permission that Aureo's
  // permission handler refuses, so a person's "Allow" for the same site
  // could never take effect. Setting the content setting to Allow only
  // lets the download reach Aureo's own question; nothing is saved without
  // the person's yes (or their own click or typed address).
  // Owner-approved 2026-11-27: Aureo's ask replaces Chromium's limiter.
  Set(context, label, "profile.default_content_setting_values.automatic_downloads",
      Int(1));
  // Pop-ups a page opens without a click: Chromium's own blocker refuses
  // them before Aureo can see where they were going, so the site panel could
  // neither list them nor open them (site panel, 2026-12-06). Allowing the
  // content setting only lets the request reach Aureo's OnBeforePopup
  // (engine/cef/page.cc), which still opens nothing as a window and opens a
  // tab only for a click or a site the person allowed; every other pop-up is
  // cancelled there and kept as a blocked target for the site panel.
  Set(context, label, "profile.default_content_setting_values.popups", Int(1));
  media::ApplyMediaProfilePrefs(context, label);
}

void ApplyLocalStatePrefs() {
  CefRefPtr<CefPreferenceManager> local =
      CefPreferenceManager::GetGlobalPreferenceManager();
  Set(local, "local-state", "dns_over_https.mode", Str("off"));
  Set(local, "local-state", "user_experience_metrics.reporting_enabled",
      Bool(false));
  media::ApplyMediaLocalStatePrefs();
}

}  // namespace birch::engine::privacy
