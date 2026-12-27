# Saved passwords and form filling (Chromium edition): design for approval

Status: proposal, 2026-12-26. Nothing here is built. The owner asked for a design before any code.

## Today

Aureo saves no passwords and fills no forms. Chromium's own password service is switched off
(`credentials_enable_service`, `engine/privacy/privacy.cc`), and CEF gives an Alloy-style window like Aureo's no
screen for saving, choosing or managing logins. HTTP Basic sign-in is separate and asks each time.
On the Mac, a password manager extension does this job; Aureo itself saves nothing there either.

## Three ways

| | What the person gets | What it takes | Risk |
|---|---|---|---|
| **A. A password manager extension** (Bitwarden, Proton Pass, 1Password…) | Passwords shared with their phone and other browsers, filling, passkeys where the extension has them | The extension project already planned (`docs/chromium-extensions-prompts.md`, E1–E4). No password code in Aureo | Low: a maintained product holds the passwords. Needs a third-party account |
| **B. Aureo's own small password store** | "Save this password?", filling on a click, a Passwords page in Settings. This computer only | New storage, a new permission question, form detection in web pages, import | High: mistakes leak passwords. Months of care, not days |
| **C. Turn on Chromium's hidden password service** | Uncertain | A trial to see whether it works at all without Chrome's window | Medium: it keeps its own file and screens that Aureo does not control |

**Recommendation: A first.** It covers most of what people expect, sooner, and keeps passwords in software built for
them. Consider B afterwards for people who don't want an account. Do not do C beyond a trial.

## If B is approved: the rules

1. **Encrypted on disk.** One file in the profile, each entry sealed with a random key. The key lives in the system's
   keyring (Secret Service on Linux, DPAPI on Windows). No keyring: Aureo says so and saves nothing. Never a fallback to plain text.
2. **Exact site only.** A login belongs to scheme, host and port. It is offered on that exact site over https, never on a
   look-alike, a subdomain, an http page or a frame from another site.
3. **Nothing is filled by itself.** The field shows a key button in Aureo's own interface; a click or Ctrl+Shift+L fills it.
   A page can never cause a fill, learn that a login exists, or read a password before the person chooses it.
4. **Always asked before saving**, in the sidebar's question card, with Save, Never for This Site and Not Now.
5. **Private windows** can fill after a click but never save, and "Never for This Site" is not offered there.
6. **Seeing a password** in Settings needs the system's own password prompt. Copied passwords leave the clipboard after 30 s.
7. **Nothing leaves the computer.** No sync, no breach lookups, no site icons fetched for the list.
8. **Clearing data** asks separately about passwords. They are never part of "Clear Browsing Data" by default.
9. Tests never open a real keyring: they use one made for the run.

### The one exception it needs

Web pages can't talk to Aureo (`spec/security-invariants.md` S9). Noticing a login form needs a small, fixed reader in
Aureo's own part of the page process, outside the page's reach, sending only "this frame has a login form" and, on
submit, the two values to be saved. The browser side checks the frame's real address itself and never trusts one from
the page. **This widens S9 and needs the owner's explicit yes.**

### Steps for B, each its own branch

1. Storage and keyring, with unit tests only.
2. Settings page: list, search, reveal, delete, import from a Chrome or Firefox CSV (and a reminder to delete the CSV).
3. Filling after a click.
4. Asking to save and to update.
5. Address filling, only if wanted. Payment cards are left out.

## Decisions for the owner

1. A first, as recommended, or B straight away?
2. If B: may the S9 exception above be made?
3. If B: is a new system library acceptable on Linux (`libsecret`, already on most desktops)?
