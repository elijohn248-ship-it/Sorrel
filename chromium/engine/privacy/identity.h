// The Chromium edition's web identity (docs/chromium-identity-proposal.md,
// owner decision 2026-11-28): the honest reduced Chrome user agent with a
// fixed version, the Chromium + GREASE brand list, and generic fixed answers
// to every high-entropy client hint. Never an Aureo brand or product token,
// never the Mac's Safari identity, never removing navigator.userAgentData.
#ifndef BIRCH_ENGINE_PRIVACY_IDENTITY_H_
#define BIRCH_ENGINE_PRIVACY_IDENTITY_H_

#include <string>

#include "include/cef_browser.h"

namespace birch::engine::privacy {

// The Chrome major version shown to sites. Keep it equal to the Chromium
// major of the pinned CEF in deps.json ("...+chromium-158.0.x.y"); the
// BIRCH_TEST=identity run fails when they differ (it compares this constant
// with the Chromium the app is really built against).
inline constexpr int kChromeMajor = 158;
// What every site sees as the full version (Chrome's reduced form).
inline constexpr char kChromeFullVersion[] = "158.0.0.0";
// The GREASE brand Chromium itself shows for this major (found by the
// identity test against the unmodified build, recorded in the proposal).
inline constexpr char kGreaseBrand[] = "Not.A/Brand";
inline constexpr char kGreaseMajor[] = "24";
inline constexpr char kGreaseFullVersion[] = "24.0.0.0";

// "Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko)
// Chrome/158.0.0.0 Safari/537.36" (the Windows form on Windows).
std::string UserAgent();
// "Linux", "Windows" or "macOS": navigator.userAgentData.platform.
const char* PlatformName();

// The one approved DevTools use for identity (CLAUDE.md ▸ Chromium edition ▸
// Identity; the second production DevTools call after Storage.clearDataForOrigin):
// sends Emulation.setUserAgentOverride with fixed, Aureo-chosen values to
// |browser|'s page. Never page-supplied text. |message_id| is the DevTools
// message id to use. False when the call could not be sent.
bool ApplyIdentity(CefRefPtr<CefBrowserHost> host, int message_id);

}  // namespace birch::engine::privacy

#endif  // BIRCH_ENGINE_PRIVACY_IDENTITY_H_
