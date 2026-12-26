# Proposal: Chromium edition identity (for the owner to decide)

Status: DECIDED by the owner 2026-11-28 (B + D, as recommended) and implemented on branch `cx-privacy-extensions` (`engine/privacy/identity.*`, `BIRCH_TEST=identity`). Branch `cx-privacy-extensions`, CEF 158 (Chromium 158). Rule from CLAUDE.md: the Chromium edition shows its own honest Chrome identity and never copies the Mac's Safari identity; client hints are reduced to the minimum that keeps sites working.

## What is sent today (CEF defaults; `privacy.cc` sets no identity switch)

- `User-Agent`: Chromium's already-reduced Chrome string, for example `Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/158.0.0.0 Safari/537.36`. Chrome itself has frozen the minor version to `.0.0.0` since 101, so this part is already minimal. Confirmed on a running build, see "Measured today" below.
- Low-entropy hints, sent on every request to secure origins: `Sec-CH-UA` (brand list, normally `"Chromium";v="158", "Not-A.Brand";v="24"`; CEF builds have no Google Chrome brand), `Sec-CH-UA-Mobile` (`?0`), `Sec-CH-UA-Platform` (`"Linux"` or `"Windows"`). `navigator.userAgentData.brands/mobile/platform` expose the same.
- High-entropy hints, only when a site asks with `Accept-CH` (or a delegated `<meta http-equiv>`) and, in JS, `getHighEntropyValues()`: `Sec-CH-UA-Platform-Version`, `-Arch`, `-Bitness`, `-Model`, `-Full-Version`, `-Full-Version-List`, `-WoW64`, `-Form-Factors`. These are the fingerprinting surface (exact OS version, CPU, exact build).

## Confirmed in the binary versus inferred

Confirmed in `/tmp/birch-zorin-deps/cef/Release/libcef.so` (strings) and CEF headers:
- Switches `user-agent`, `user-agent-product` and `reduce-user-agent-minor-version` exist; `CefSettings.user_agent` and `user_agent_product` exist (cef_types.h; user_agent wins, product is ignored when it is set).
- Header names `sec-ch-ua`, `-mobile`, `-platform`, `-platform-version`, `-arch`, `-bitness`, `-model`, `-full-version`, `-full-version-list`, `-form-factors` are all present; so are the symbols `ReduceUserAgentMinorVersion`, `GetProductNameAndVersionForReducedUserAgent`, `kUACHOverrideBlank`, `ReduceAcceptLanguage`.
- DevTools `Emulation.setUserAgentOverride` with `userAgentMetadata` is compiled in (error strings "Can't specify UserAgentMetadata but no UA string" appear).
- CEF's public API (include/) has no `UserAgentMetadata` or client-hint setter at all.

Resolved by the test (see "Measured today"): the exact default strings above; that `--user-agent` leaves the default hint brand list and platform in place (Chromium derives metadata separately from the UA string); that a blank-hints feature (`UACHOverrideBlank`, a test feature) would blank the metadata without a code change. I could not confirm the feature name `UserAgentClientHint` in strings (Chromium stores feature names as plain text, so absence there is a hint it is not a runtime toggle in this build).

## Options

| # | Option | Privacy gain | Breakage risk | How in CEF | Supported? |
|---|--------|-------------|---------------|-----------|-----------|
| A | Leave defaults | None beyond Chrome's own reduction; high-entropy hints go to any site that asks | None | nothing | yes |
| B | Fixed UA string `...Chrome/158.0.0.0 Safari/537.36` | Small: removes nothing the default does not already reduce; pins the number so it can not leak a point release | Low | `--user-agent` or `CefSettings.user_agent`; must be bumped each CEF upgrade, else sites see a stale major version | yes, supported |
| C | Custom product (`Aureo/1`) via `user_agent_product` | Nothing: adds a unique token, makes Aureo more identifiable | Medium (UA sniffers) | `user_agent_product` | yes, but worse for privacy; not recommended |
| D | Keep the Chromium brand list, drop the high-entropy values: answer `getHighEntropyValues` / `Accept-CH` with empty or generic values | High: removes platform version, arch, bitness, model, full version, WoW64, form factors | Low to medium: some sites (Google properties, Windows-11 detection, download pages choosing arm64 vs x64) fall back to UA parsing, which still works | per-tab `Emulation.setUserAgentOverride` with `userAgentMetadata` through the in-process DevTools the app already uses (UI host, in-process); or a blank-metadata feature if the name is confirmed | DevTools route is supported by Chromium but is not a CEF API; needs UA string and metadata supplied together (they must stay in step with 158) |
| E | Remove Sec-CH-UA* and `navigator.userAgentData` entirely | Highest | High: Google sign-in/Meet, some video and banking pages treat a missing hints API as a very old browser | no supported pref; a renderer patch or a CEF fork | unsupported, do not |
| F | Brand "Chromium" versus a CEF/Aureo brand | An Aureo brand makes users unique; the brand list `Chromium` + GREASE blends with every other Chromium-based browser | Aureo brand: medium (some sites allow-list brands) | keep default | n/a (keep Chromium) |

Web search for Helium, Brave and ungoogled-chromium was not done (kept cheap); from general knowledge only: Brave and ungoogled-chromium both ship a reduced UA and trim high-entropy hints, so option D is in line with them. Treat that as unverified.

## Recommendation

Adopt B plus D: send the plain reduced Chrome user agent with a fixed `Chrome/158.0.0.0` (kept in one constant next to the CEF version pin), keep the `Chromium` + GREASE brand list, and answer every high-entropy hint with a generic fixed value (platform `Linux`/`Windows`, empty platform version, architecture, model, bitness; full version `158.0.0.0`; mobile false) via per-tab DevTools metadata override. Never add an Aureo brand or product token, and never remove the API.

Open owner decisions: (1) accept DevTools-based override as not a CEF-supported API (one new in-process DevTools call, like the site-storage call the owner approved on 2026-11-27); (2) accept some sites guessing OS version/CPU wrongly.

## The test that proves it

1. Add `chromium/tests/fixtures/pages/identity.html`: on load, record `navigator.userAgent`, `navigator.userAgentData.{brands,mobile,platform}` and `await navigator.userAgentData.getHighEntropyValues([platformVersion, architecture, bitness, model, uaFullVersion, fullVersionList, wow64, formFactors])` into `document.title` as JSON (or POST it to `/__identity`).
2. The page's response from `server.py` sends `Accept-CH` listing every high-entropy hint, and the server logs the request headers (`User-Agent`, `Sec-CH-UA*`) for the page and for a second same-origin fetch, extending `log_request` with a `headers` field (only for `/identity*` paths).
3. Hook `BIRCH_TEST=identity`, with expected/got lines: UA equals the constant; brands are exactly Chromium + GREASE; platform-version, arch, bitness, model, wow64 and form-factors are the generic values in both JS and the second request's headers; no hint appears over plain HTTP or on a third-party origin; private windows and separate-login spaces give the same result.
4. Before changing anything, run the same page against the current build and record the "today" values, so this document's inferred rows become confirmed.

## Measured today (before the change) and after

Recorded 2026-11-28 by `BIRCH_TEST=identity` on Linux (Ubuntu 24.04 base, x86_64, CEF 158.0.3 = Chromium 158.0.8127.18), unmodified build, in a normal window, a private window and a separate-login space (all three identical):

- `User-Agent`: `Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/158.0.0.0 Safari/537.36` (already reduced; confirmed).
- Brands (JS and `Sec-CH-UA`): `"Not.A/Brand";v="24", "Chromium";v="158"` (the GREASE brand first; confirmed no Google Chrome brand). `Sec-CH-UA-Mobile: ?0`, `Sec-CH-UA-Platform: "Linux"`.
- High-entropy, asked for with Accept-CH (headers and `getHighEntropyValues` agree): platform version `""` (empty on Linux), architecture `"x86"`, bitness `"64"`, model `""`, full version `"158.0.8127.18"`, full version list `"Not.A/Brand";v="24.0.0.0", "Chromium";v="158.0.8127.18"`, WoW64 `?0`, form factors `"Desktop"`. So the leak on Linux was architecture, bitness and the exact build number (Windows would also leak the OS version).
- Plain http origin: no `Sec-CH-*` at all and `navigator.userAgentData` is undefined. A cross-origin fetch to another origin got the three low-entropy hints only, never the high-entropy ones (a third party has to ask itself).
- Answers to the earlier open points: `--user-agent` was not needed (the default string already equals the constant); the default brand list is as predicted; no blank-hints feature was tried.

After the change (same test, 31 checks, plus the server-log checks): UA unchanged and now pinned by the constant; brands unchanged in content and order; architecture `""`, bitness `""`, full version `"158.0.0.0"`, full version list `"Not.A/Brand";v="24.0.0.0", "Chromium";v="158.0.0.0"`; the rest unchanged. Third parties and plain http: unchanged (nothing extra). The first request of a new tab on a site with remembered Accept-CH already carries the generic values.

Known limits: the override is applied by a DevTools call right after each tab's browser is created, and the tab's first navigation is held until the call is answered (without the hold, one full-harness run showed a new tab's first document reading the real values from JS); if the call fails the page loads with Chromium's own identity; workers' own requests and Accept-Language were not tested or changed; sites that guess the CPU or exact version from the missing hints get a generic answer (owner decision 2 above, accepted).
