// What Settings ▸ Ad Blocking changes on a site's own pages (the Mac's
// YouTube.swift and SiteRules.scriptsOff): YouTube keeps playing in the
// background and can hide Shorts and suggested videos, and chosen sites run
// none of their own JavaScript.
//
// The YouTube part is fixed source run in the page (no value put into it,
// nothing sent back to Aureo). The JavaScript part is Chromium's own content
// setting. UI thread.
#ifndef BIRCH_ENGINE_SITE_TWEAKS_H_
#define BIRCH_ENGINE_SITE_TWEAKS_H_

#include <string>
#include <vector>

#include "include/cef_frame.h"
#include "include/cef_request_context.h"

namespace birch::engine {

struct SiteTweaks {
  bool youtube_keep_playing = true;
  bool youtube_hide_shorts = false;
  bool youtube_hide_suggested = false;
  std::vector<std::string> scripts_off;  // site names (core::SiteHostIsIn)
};

// The app's choices, for pages loaded from now on, in every web context.
void SetSiteTweaks(const SiteTweaks& tweaks);

// A web context's first use: its JavaScript rules are the settings' (and
// nothing Chromium stored by itself).
void ApplyScriptRules(CefRefPtr<CefRequestContext> context);
// Before a main-frame load of |host|: a site named without its ending
// ("google") gets its rule for the address being opened.
void PrepareScriptRule(CefRefPtr<CefRequestContext> context, const std::string& host);
// A main-frame document began: the YouTube part.
void ApplyYouTubeTweaks(CefRefPtr<CefFrame> frame);

}  // namespace birch::engine

#endif  // BIRCH_ENGINE_SITE_TWEAKS_H_
