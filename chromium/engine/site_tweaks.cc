#include "engine/site_tweaks.h"

#include <algorithm>
#include <optional>

#include "core/site.h"
#include "include/cef_values.h"
#include "platform/platform.h"

namespace birch::engine {

namespace {

SiteTweaks g_tweaks;

const char kScriptRules[] = "profile.content_settings.exceptions.javascript";

bool HostName(const std::string& s) {
  return !s.empty() && s.size() <= 253 && s.front() != '.' && s.front() != '-' && s.back() != '.' &&
         std::all_of(s.begin(), s.end(), [](char c) {
           return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-';
         });
}

bool IsYouTube(const std::string& host) {
  return core::SiteHostIsIn(host, {"youtube.com", "youtube-nocookie.com"});
}

// The Mac's keepPlayingSource, unchanged but for the wrapper. YouTube notes
// when it last saw the person (_lact) and pauses after a long quiet spell; a
// playing video now counts as being there. If the question comes up anyway,
// with nobody at the page for a minute, it is answered. A video the person
// paused stays paused.
const char kKeepPlaying[] = R"JS((() => {
let touched = Date.now(), played = 0;
const video = () => document.querySelector('#movie_player video, ytmusic-player video');
for (const kind of ['pointerdown', 'pointermove', 'keydown', 'wheel']) {
    document.addEventListener(kind, () => { touched = Date.now(); }, { capture: true, passive: true });
}
document.addEventListener('click', event => { if (event.isTrusted) touched = Date.now(); }, { capture: true, passive: true });
setInterval(() => {
    const v = video();
    if (!v || v.paused || v.ended) return;
    played = Date.now();
    if (typeof window._lact === 'number') window._lact = Date.now();
}, 20000);
document.addEventListener('yt-popup-opened', event => {
    const box = event.detail instanceof Element ? event.detail : event.target;
    const asks = 'yt-confirm-dialog-renderer, ytmusic-you-there-renderer';
    const dialog = box instanceof Element ? (box.matches(asks) ? box : box.querySelector(asks)) : null;
    const now = Date.now();
    if (!dialog || now - touched < 60000 || now - played > 60000) return;
    (dialog.querySelector('#confirm-button button') ?? dialog.querySelector('button'))?.click();
    const v = video();
    if (v && v.paused) v.play().catch(() => {});
}, true);
})();)JS";

// The Mac's hiding rules, as a style sheet of Aureo's own. One rule each, so
// a selector a later Chromium refuses costs only itself.
const char kHideShorts[] = R"JS((() => {
const sheet = new CSSStyleSheet();
sheet.replaceSync(`
ytd-reel-shelf-renderer { display: none !important; }
ytd-rich-shelf-renderer[is-shorts] { display: none !important; }
grid-shelf-view-model:has(a[href^="/shorts/"]) { display: none !important; }
ytd-guide-entry-renderer:has(a[href^="/shorts/"]) { display: none !important; }
ytd-mini-guide-entry-renderer:has(a[href^="/shorts/"]) { display: none !important; }
ytd-video-renderer:has(a[href^="/shorts/"]) { display: none !important; }
ytd-rich-item-renderer:has(a[href^="/shorts/"]) { display: none !important; }
ytd-compact-video-renderer:has(a[href^="/shorts/"]) { display: none !important; }
`);
document.adoptedStyleSheets = [...document.adoptedStyleSheets, sheet];
})();)JS";
const char kHideSuggested[] = R"JS((() => {
const sheet = new CSSStyleSheet();
sheet.replaceSync(`
ytd-watch-next-secondary-results-renderer { display: none !important; }
.ytp-endscreen-content { display: none !important; }
.ytp-ce-element { display: none !important; }
.ytp-fullscreen-grid { display: none !important; }
`);
document.adoptedStyleSheets = [...document.adoptedStyleSheets, sheet];
})();)JS";

}  // namespace

namespace {
// {"[*.]example.com,*": {"setting": 2}}: 2 is Chromium's "block"; the first
// pattern is the page in the address box, so what it embeds is off too.
std::string RuleKey(const std::string& host) { return "[*.]" + host + ",*"; }
void AddRule(CefRefPtr<CefDictionaryValue> rules, const std::string& host) {
  CefRefPtr<CefDictionaryValue> rule = CefDictionaryValue::Create();
  rule->SetInt("setting", 2);
  rules->SetDictionary(RuleKey(host), rule);
}
CefRefPtr<CefDictionaryValue> CurrentRules(CefRefPtr<CefRequestContext> context) {
  CefRefPtr<CefValue> current = context->GetPreference(kScriptRules);
  if (current && current->GetType() == VTYPE_DICTIONARY) return current->GetDictionary()->Copy(true);
  return CefDictionaryValue::Create();
}
void StoreRules(CefRefPtr<CefRequestContext> context, CefRefPtr<CefDictionaryValue> rules) {
  CefRefPtr<CefValue> value = CefValue::Create();
  value->SetDictionary(rules);
  CefString error;
  if (!context->SetPreference(kScriptRules, value, error)) {
    platform::Log("scripts: site rules not set: " + error.ToString());
  }
}
}  // namespace

void ApplyScriptRules(CefRefPtr<CefRequestContext> context) {
  if (!context) return;
  CefRefPtr<CefDictionaryValue> rules = CefDictionaryValue::Create();
  for (const std::string& site : g_tweaks.scripts_off) {
    if (site.find('.') != std::string::npos && HostName(site)) AddRule(rules, site);
  }
  if (rules->GetSize() == 0 && CurrentRules(context)->GetSize() == 0) return;
  StoreRules(context, rules);
}

void PrepareScriptRule(CefRefPtr<CefRequestContext> context, const std::string& host) {
  if (!context || g_tweaks.scripts_off.empty() || !HostName(host) ||
      host.find('.') == std::string::npos) {
    return;
  }
  std::vector<std::string> names;
  for (const std::string& site : g_tweaks.scripts_off) {
    if (site.find('.') == std::string::npos) names.push_back(site);
  }
  if (names.empty() || !core::SiteHostIsIn(host, names)) return;
  // Kept in this context alone: a private window's address never reaches the
  // normal profile's rules.
  CefRefPtr<CefDictionaryValue> rules = CurrentRules(context);
  if (rules->HasKey(RuleKey(host))) return;
  AddRule(rules, host);
  StoreRules(context, rules);
}

void ApplyYouTubeTweaks(CefRefPtr<CefFrame> frame) {
  if (!frame || !frame->IsValid() || !frame->IsMain()) return;
  std::optional<std::string> host = core::UrlHost(frame->GetURL().ToString());
  if (!host || !IsYouTube(*host)) return;
  if (g_tweaks.youtube_keep_playing) frame->ExecuteJavaScript(kKeepPlaying, CefString(), 0);
  if (g_tweaks.youtube_hide_shorts) frame->ExecuteJavaScript(kHideShorts, CefString(), 0);
  if (g_tweaks.youtube_hide_suggested) frame->ExecuteJavaScript(kHideSuggested, CefString(), 0);
}

void ApplyScriptRulesEverywhere();  // engine/cef/page.cc: knows the contexts

void SetSiteTweaks(const SiteTweaks& tweaks) {
  g_tweaks = tweaks;
  ApplyScriptRulesEverywhere();
}

}  // namespace birch::engine
