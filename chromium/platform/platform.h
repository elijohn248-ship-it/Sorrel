// Operating-system services for the Chromium edition: environment, profile
// and Downloads folders, test logging, and download marks. Windows code is in
// platform_win.cc, Linux in platform_linux.cc, shared code in platform.cc.
// No CEF here. Owner: shared (CLAUDE.md ▸ Chromium edition ▸ module map);
// wave-3 agent 8 adds file pickers and "show in folder".
#ifndef BIRCH_PLATFORM_PLATFORM_H_
#define BIRCH_PLATFORM_PLATFORM_H_

#include <cstdint>
#include <functional>
#include <string>

namespace birch::platform {

// Removes BIRCH_* test hook variables from the process environment in shipping
// builds (where BIRCH_TEST_HOOKS is not defined) before CEF starts (spec S19).
void StripTestEnv();

// Value of an environment variable (UTF-8), or "" when unset.
// In shipping builds, BIRCH_* queries always return "".
std::string Env(const char* name);
// Set and not "0".
bool EnvOn(const char* name);

// True when BIRCH_HOME is set: a test run with a scratch profile. Test hooks
// (BIRCH_*) are honoured only then, and site data stays in memory.
bool IsTestRun();

// Where Aureo keeps its profile without BIRCH_HOME:
// %LOCALAPPDATA%\Birch on Windows, $XDG_DATA_HOME/birch (normally
// ~/.local/share/birch) on Linux.
std::string DefaultProfileDir();
// BIRCH_HOME when set, else DefaultProfileDir().
std::string ProfileDir();

// The person's Downloads folder (Windows known folder; Linux XDG user dir,
// else ~/Downloads).
std::string DefaultDownloadsDir();
// Test runs: BIRCH_DOWNLOADS, else <BIRCH_HOME>/Downloads (never the real
// folder). Otherwise DefaultDownloadsDir().
std::string DownloadsDir();

// The folder holding the executable (resources such as birch.png live there).
std::string ExecutableDir();

// Test logging: one line to stderr and to BIRCH_LOG. Does nothing outside
// test runs, so a normal Aureo never writes addresses to a log.
void Log(const std::string& line);
// "<area>: <what> expected=<e> got=<g> -> PASS|FAIL"; returns the result.
bool Check(const std::string& area, const std::string& what,
           const std::string& expected, const std::string& got);

// Download marks. Windows: the Zone.Identifier stream ("Mark of the Web");
// Linux: the user.xdg.origin.url / user.xdg.referrer.url attributes.
// Returns the mark as text ("" when there is none).
std::string ReadDownloadMark(const std::string& path);
// For a private window's download: keeps "came from the Internet" (ZoneId=3
// on Windows) but removes the source and referrer addresses, so nothing on
// disk says where a private download came from. Returns true on success.
bool StripDownloadOrigin(const std::string& path);

// Windows: Chromium's network-service sandbox (an LPAC app container) must be
// able to read Aureo's program folder. Chrome's installer grants "ALL
// RESTRICTED APPLICATION PACKAGES" read/execute on it; a zip loses that, so
// the browser process adds the grant to its own folder when it is missing.
// Linux: nothing to do. Returns "present", "added", "failed" or "n/a".
std::string PrepareAppFolderForSandbox();

// Opens |path| with the operating system's default application / shows it
// in the file manager (Linux: opens its folder; Windows: Explorer with the
// file selected). |path| is always a file Aureo itself saved, checked by the
// caller (app/library_data.cc, which also launches nothing in test runs).
// Return false when the system could not be asked.
bool OpenWithDefaultApp(const std::string& path);
bool ShowInFileManager(const std::string& path);

// tab.openInFallback: starts the browser the person named (Settings ▸ General
// ▸ Backup browser) with |url| as its one argument. No shell is involved and
// the name is only looked up, never run as typed: Linux searches PATH and the
// installed .desktop launchers, Windows the App Paths registry. |url| must be
// http or https. Test runs launch only a program inside the test profile.
enum class BrowserLaunch { kLaunched, kNotInstalled, kFailed };
BrowserLaunch OpenInBrowser(const std::string& name, const std::string& url);

// Seconds east of UTC for the person's time zone now (history grouping).
int64_t LocalUtcOffsetSeconds();

// Rounds the corners of a top-level window the toolkit gave square ones
// (frameless Linux window on X11): |window| is the X11 window id from
// CefWindow::GetWindowHandle, |radius_px| the corner radius in pixels, 0 to
// square it again (maximized, fullscreen). Uses the X11 Shape extension, so
// the corners are hard-edged (not anti-aliased). Does nothing on Windows and
// on Wayland (no X11 window id), and never talks to a remote display.
void SetWindowCornerRadius(unsigned long window, int radius_px);

// A free file name in |dir| for |name| ("a.pdf", "a (1).pdf", …).
// |taken|: names promised to files not on disk yet (nullptr = none).
std::string UniqueFilePath(const std::string& dir, const std::string& name,
                           const std::function<bool(const std::string&)>& taken = nullptr);

// Default browser status and registration (Settings ▸ General).
struct DefaultBrowserInfo {
  bool supported = false;
  bool is_default = false;
  std::string current;
};
DefaultBrowserInfo GetDefaultBrowser();
// Opens the platform's own default-browser UI / asks xdg-settings, never
// silently. Returns "" on success or a sentence explaining why not.
std::string SetDefaultBrowser();
// Registers Aureo as an available http/https URL handler without making it
// the default (Windows HKCU StartMenuInternet/RegisteredApplications; no-op
// in test runs and on Linux where the .desktop file carries the registration).
void RegisterUrlHandler();

}  // namespace birch::platform

#endif  // BIRCH_PLATFORM_PLATFORM_H_
