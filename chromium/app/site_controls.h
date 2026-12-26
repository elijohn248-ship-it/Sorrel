// What the sidebar's site controls act on (the per-site "blocking off"
// toggle and the text for Clear Browsing Data results). The toggle follows
// spec S7 and the Mac's toggleBlockingForSite: the site key of the tab's host
// goes into settings.json's blockingDisabledSites (normal windows, saved) or
// into a list that lives until Aureo quits (private windows, never saved),
// and the engine's built-in blocker reads it (engine/extensions/
// site_blocking.h). Never a global switch.
//
// uBlock Origin Lite, which blocks in the normal profile, keeps the same list
// (the Mac's BlockerLink): each change goes to it, and what was changed in its
// own dashboard comes back at launch and when Settings ▸ Ad Blocking opens.
// settings.json's blockingSitesSync says where that stands: "new" (never
// exchanged: both lists are joined), "pending" (a change of Aureo's has not
// arrived: Aureo's list replaces uBOL's), "done".
#ifndef BIRCH_APP_SITE_CONTROLS_H_
#define BIRCH_APP_SITE_CONTROLS_H_

#include <cstdint>
#include <functional>
#include <string>

#include "app/clear_data.h"
#include "core/settings.h"

namespace birch::app::site_controls {

// At launch (Shell::Load): |settings| is the live settings the saved list
// lives in (it must outlive every call); sends the saved list to the engine.
void Init(core::Settings* settings, const std::string& profile_dir);

// After uBOL's answer changed the saved list (the windows show it again).
void SetChangeListener(std::function<void()> listener);
// Brings both lists in step, where uBOL runs. |delay_ms|: at launch, once
// uBOL has started.
void Exchange(int64_t delay_ms = 0);

// Is blocking off for the site of |address_or_host| in this kind of window?
bool IsOff(const std::string& address_or_host, bool is_private);
// Turns blocking off/on for that site only; false when no site can be read
// from it. |site| gets the site key. Normal windows save settings.json.
// |done| (UI thread) runs once every blocker follows, at once where uBOL
// doesn't run; false when uBOL didn't take the change, and then the saved
// list is as before.
bool SetOff(const std::string& address_or_host, bool off, bool is_private,
            std::string* site, std::function<void(bool ok)> done = nullptr);

// Settings ▸ Ad Blocking ▸ Exceptions: |site| exactly as named, for the saved list.
void EditSite(const std::string& site, bool add);

// The sentence(s) shown after Clear Browsing Data / Forget This Site.
std::string ClearResultText(const ClearRequest& request, const ClearReport& report);
std::string ForgetResultText(const std::string& site_key, const ClearReport& report);

}  // namespace birch::app::site_controls

#endif  // BIRCH_APP_SITE_CONTROLS_H_
