// What the sidebar's site controls act on (the per-site "blocking off"
// toggle and the text for Clear Browsing Data results). The toggle follows
// spec S7 and the Mac's toggleBlockingForSite: the site key of the tab's host
// goes into settings.json's blockingDisabledSites (normal windows, saved) or
// into a list that lives until Birch quits (private windows, never saved),
// and the engine's built-in blocker reads it (engine/extensions/
// site_blocking.h). Never a global switch.
//
// Honest limit: this covers Birch's built-in list only (private windows and
// separate-login spaces). uBlock Origin Lite, which blocks in the normal
// profile, can't be told to skip a site from outside its own package, so it
// keeps blocking there.
#ifndef BIRCH_APP_SITE_CONTROLS_H_
#define BIRCH_APP_SITE_CONTROLS_H_

#include <string>

#include "app/clear_data.h"
#include "core/settings.h"

namespace birch::app::site_controls {

// At launch (Shell::Load): |settings| is the live settings the saved list
// lives in (it must outlive every call); sends the saved list to the engine.
void Init(core::Settings* settings, const std::string& profile_dir);

// Is blocking off for the site of |address_or_host| in this kind of window?
bool IsOff(const std::string& address_or_host, bool is_private);
// Turns blocking off/on for that site only; false when no site can be read
// from it. |site| gets the site key. Normal windows save settings.json.
bool SetOff(const std::string& address_or_host, bool off, bool is_private,
            std::string* site);

// The sentence(s) shown after Clear Browsing Data / Forget This Site.
std::string ClearResultText(const ClearRequest& request, const ClearReport& report);
std::string ForgetResultText(const std::string& site_key, const ClearReport& report);

}  // namespace birch::app::site_controls

#endif  // BIRCH_APP_SITE_CONTROLS_H_
