// Linux: XDG folders, environment, download origin attributes.
#include <dirent.h>
#include <fcntl.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <sys/xattr.h>
#include <unistd.h>

#include <cctype>
#include <cerrno>
#include <fstream>
#include <ctime>
#include <thread>
#include <cstdlib>
#include <string>
#include <vector>

#include <X11/Xlib.h>
#include <X11/extensions/shape.h>

#include "core/codec.h"
#include "platform/platform.h"

namespace birch::platform {

namespace {

std::string Home() {
  std::string home = Env("HOME");
  return home.empty() ? std::string("/tmp") : home;
}

// XDG_DOWNLOAD_DIR from ~/.config/user-dirs.dirs, e.g.
// XDG_DOWNLOAD_DIR="$HOME/Downloads".
std::string XdgDownloadDir() {
  std::string config = Env("XDG_CONFIG_HOME");
  if (config.empty()) {
    config = core::JoinPath(Home(), ".config");
  }
  std::string text;
  if (!core::ReadFileUtf8Path(core::JoinPath(config, "user-dirs.dirs"), &text)) {
    return std::string();
  }
  for (const std::string& raw : core::Split(text, '\n')) {
    std::string line = core::TrimSpaces(raw);
    const std::string key = "XDG_DOWNLOAD_DIR=";
    if (!core::StartsWith(line, key)) {
      continue;
    }
    std::string value = line.substr(key.size());
    if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
      value = value.substr(1, value.size() - 2);
    }
    if (core::StartsWith(value, "$HOME")) {
      value = Home() + value.substr(5);
    }
    // Only absolute paths count; "$HOME/" alone means "not set".
    if (value.empty() || value[0] != '/' || value == Home() + "/") {
      return std::string();
    }
    return value;
  }
  return std::string();
}

std::string GetAttr(const std::string& path, const char* name) {
  ssize_t n = getxattr(path.c_str(), name, nullptr, 0);
  if (n <= 0) {
    return std::string();
  }
  std::vector<char> buf(static_cast<size_t>(n));
  n = getxattr(path.c_str(), name, buf.data(), buf.size());
  return n > 0 ? std::string(buf.data(), static_cast<size_t>(n)) : std::string();
}

}  // namespace

void StripTestEnv() {
#ifndef BIRCH_TEST_HOOKS
  if (!environ) return;
  std::vector<std::string> drop;
  for (char** p = environ; *p; ++p) {
    const std::string entry(*p);
    if (core::StartsWith(entry, "BIRCH_")) {
      const size_t eq = entry.find('=');
      drop.push_back(eq == std::string::npos ? entry : entry.substr(0, eq));
    }
  }
  for (const std::string& name : drop) {
    unsetenv(name.c_str());
  }
#endif
}

std::string Env(const char* name) {
#ifndef BIRCH_TEST_HOOKS
  if (name && core::StartsWith(name, "BIRCH_")) {
    return std::string();
  }
#endif
  const char* v = std::getenv(name);
  return v ? std::string(v) : std::string();
}

std::string DefaultProfileDir() {
  std::string data = Env("XDG_DATA_HOME");
  if (data.empty() || data[0] != '/') {
    data = core::JoinPath(Home(), ".local/share");
  }
  return core::JoinPath(data, "birch");
}

std::string DefaultDownloadsDir() {
  std::string dir = XdgDownloadDir();
  return dir.empty() ? core::JoinPath(Home(), "Downloads") : dir;
}

std::string ExecutableDir() {
  std::vector<char> buf(4096);
  ssize_t n = readlink("/proc/self/exe", buf.data(), buf.size() - 1);
  if (n <= 0) {
    return std::string();
  }
  std::string exe(buf.data(), static_cast<size_t>(n));
  size_t slash = exe.rfind('/');
  return slash == std::string::npos ? exe : exe.substr(0, slash);
}

std::string ReadDownloadMark(const std::string& path) {
  std::string origin = GetAttr(path, "user.xdg.origin.url");
  std::string referrer = GetAttr(path, "user.xdg.referrer.url");
  if (origin.empty() && referrer.empty()) {
    return std::string();
  }
  return "origin=" + origin + " referrer=" + referrer;
}

std::string PrepareAppFolderForSandbox() {
  return "n/a";
}

bool StripDownloadOrigin(const std::string& path) {
  bool ok = true;
  for (const char* name : {"user.xdg.origin.url", "user.xdg.referrer.url"}) {
    if (removexattr(path.c_str(), name) != 0 && errno != ENODATA &&
        errno != ENOTSUP) {
      ok = false;
    }
  }
  return ok;
}

namespace {

// Starts |argv| (no shell) detached from Aureo, output discarded, and reaps
// it on a small thread so no zombie is left.
bool Launch(const std::vector<std::string>& argv_in) {
  std::vector<char*> argv;
  for (const std::string& a : argv_in) argv.push_back(const_cast<char*>(a.c_str()));
  argv.push_back(nullptr);
  posix_spawn_file_actions_t actions;
  posix_spawn_file_actions_init(&actions);
  posix_spawn_file_actions_addopen(&actions, 0, "/dev/null", O_RDONLY, 0);
  posix_spawn_file_actions_addopen(&actions, 1, "/dev/null", O_WRONLY, 0);
  posix_spawn_file_actions_addopen(&actions, 2, "/dev/null", O_WRONLY, 0);
  posix_spawnattr_t attr;
  posix_spawnattr_init(&attr);
  posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSID);
  pid_t pid = 0;
  int rc = posix_spawnp(&pid, argv[0], &actions, &attr, argv.data(), environ);
  posix_spawn_file_actions_destroy(&actions);
  posix_spawnattr_destroy(&attr);
  if (rc != 0) return false;
  std::thread([pid] {
    int status = 0;
    waitpid(pid, &status, 0);
  }).detach();
  return true;
}

}  // namespace

bool OpenWithDefaultApp(const std::string& path) {
  if (path.empty() || path[0] != '/') return false;
  return Launch({"xdg-open", path});
}

bool ShowInFileManager(const std::string& path) {
  size_t slash = path.rfind('/');
  if (path.empty() || path[0] != '/' || slash == std::string::npos) return false;
  return Launch({"xdg-open", slash == 0 ? std::string("/") : path.substr(0, slash)});
}

namespace {
std::string Lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}
bool IsExecutableFile(const std::string& path) {
  struct stat st;
  return stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode) && access(path.c_str(), X_OK) == 0;
}
std::vector<std::string> SplitOn(const std::string& s, char sep) {
  std::vector<std::string> out;
  size_t at = 0;
  while (at <= s.size()) {
    size_t next = s.find(sep, at);
    if (next == std::string::npos) next = s.size();
    out.push_back(s.substr(at, next - at));
    at = next + 1;
  }
  return out;
}
// The program of an installed .desktop launcher whose Name is |name|.
std::string FromDesktopFiles(const std::string& name) {
  std::vector<std::string> dirs;
  const char* home = std::getenv("XDG_DATA_HOME");
  const char* user_home = std::getenv("HOME");
  if (home && home[0] == '/') dirs.push_back(home);
  else if (user_home && user_home[0] == '/') dirs.push_back(std::string(user_home) + "/.local/share");
  const char* data = std::getenv("XDG_DATA_DIRS");
  for (const std::string& d : SplitOn(data && data[0] ? data : "/usr/local/share:/usr/share", ':')) {
    if (!d.empty() && d[0] == '/') dirs.push_back(d);
  }
  const std::string want = Lower(name);
  for (const std::string& dir : dirs) {
    DIR* d = opendir((dir + "/applications").c_str());
    if (!d) continue;
    std::vector<std::string> files;
    while (dirent* e = readdir(d)) {
      std::string f = e->d_name;
      if (f.size() > 8 && f.compare(f.size() - 8, 8, ".desktop") == 0) files.push_back(f);
    }
    closedir(d);
    for (const std::string& f : files) {
      std::ifstream in(dir + "/applications/" + f);
      std::string line, found_name, exec;
      bool in_entry = false;
      while (std::getline(in, line)) {
        if (!line.empty() && line[0] == '[') in_entry = line == "[Desktop Entry]";
        else if (in_entry && line.rfind("Name=", 0) == 0 && found_name.empty()) found_name = line.substr(5);
        else if (in_entry && line.rfind("Exec=", 0) == 0 && exec.empty()) exec = line.substr(5);
      }
      if (Lower(found_name) != want || exec.empty()) continue;
      // The program is Exec's first word (field codes and arguments dropped).
      if (exec[0] == '"') {
        size_t close = exec.find('"', 1);
        exec = close == std::string::npos ? std::string() : exec.substr(1, close - 1);
      } else {
        exec = exec.substr(0, exec.find(' '));
      }
      if (!exec.empty() && exec[0] == '/' && IsExecutableFile(exec)) return exec;
      if (!exec.empty() && exec.find('/') == std::string::npos) return exec;  // looked up on PATH below
    }
  }
  return std::string();
}
std::string FindOnPath(const std::string& program) {
  if (program.empty() || program.find('/') != std::string::npos) return std::string();
  const char* path = std::getenv("PATH");
  for (const std::string& dir : SplitOn(path ? path : "", ':')) {
    if (dir.empty() || dir[0] != '/') continue;
    const std::string full = dir + "/" + program;
    if (IsExecutableFile(full)) return full;
  }
  return std::string();
}
}  // namespace

BrowserLaunch OpenInBrowser(const std::string& name, const std::string& url) {
  if (url.rfind("http://", 0) != 0 && url.rfind("https://", 0) != 0) return BrowserLaunch::kFailed;
  if (name.empty() || name.find_first_of("/\\") != std::string::npos) return BrowserLaunch::kNotInstalled;
  std::string lower = Lower(name), dashed = lower;
  for (char& c : dashed) if (c == ' ') c = '-';
  std::string program;
  for (const std::string& candidate : {name, lower, dashed, dashed + "-browser"}) {
    program = FindOnPath(candidate);
    if (!program.empty()) break;
  }
  if (program.empty()) {
    const std::string from_desktop = FromDesktopFiles(name);
    program = from_desktop.empty() || from_desktop[0] == '/' ? from_desktop : FindOnPath(from_desktop);
  }
  if (program.empty()) return BrowserLaunch::kNotInstalled;
  if (IsTestRun()) {
    // Under test only a program inside the test profile may start.
    const std::string home = ProfileDir() + "/";
    if (program.rfind(home, 0) != 0) {
      Log("fallback browser: refused to start a program outside the test profile");
      return BrowserLaunch::kFailed;
    }
  }
  return Launch({program, url}) ? BrowserLaunch::kLaunched : BrowserLaunch::kFailed;
}

int64_t LocalUtcOffsetSeconds() {
  time_t now = time(nullptr);
  struct tm local;
  if (!localtime_r(&now, &local)) return 0;
  return static_cast<int64_t>(local.tm_gmtoff);
}

namespace {
// The window can be gone by the time a request reaches the X server; the
// default Xlib handler would exit the whole browser on BadWindow.
int IgnoreXError(Display*, XErrorEvent*) { return 0; }
}  // namespace

void SetWindowCornerRadius(unsigned long window, int radius_px) {
  if (window == 0) return;  // Wayland: no X11 window to shape
  static Display* display = []() -> Display* {
    const char* name = std::getenv("DISPLAY");
    return name && name[0] == ':' ? XOpenDisplay(name) : nullptr;  // local only
  }();
  if (!display) return;
  auto previous = XSetErrorHandler(IgnoreXError);
  Window root;
  int x, y;
  unsigned w, h, border, depth;
  if (!XGetGeometry(display, window, &root, &x, &y, &w, &h, &border, &depth)) {
    XSetErrorHandler(previous);
    return;
  }
  if (radius_px <= 0 || w < 4u * static_cast<unsigned>(radius_px) ||
      h < 4u * static_cast<unsigned>(radius_px)) {
    XShapeCombineMask(display, window, ShapeBounding, 0, 0, None, ShapeSet);
    XSync(display, False);
    XSetErrorHandler(previous);
    return;
  }
  const int r = radius_px, d = 2 * r;
  Pixmap mask = XCreatePixmap(display, window, w, h, 1);
  GC gc = XCreateGC(display, mask, 0, nullptr);
  XSetForeground(display, gc, 0);
  XFillRectangle(display, mask, gc, 0, 0, w, h);
  XSetForeground(display, gc, 1);
  XFillRectangle(display, mask, gc, r, 0, w - d, h);
  XFillRectangle(display, mask, gc, 0, r, w, h - d);
  const int iw = static_cast<int>(w), ih = static_cast<int>(h);
  XFillArc(display, mask, gc, 0, 0, d, d, 0, 360 * 64);
  XFillArc(display, mask, gc, iw - d - 1, 0, d, d, 0, 360 * 64);
  XFillArc(display, mask, gc, 0, ih - d - 1, d, d, 0, 360 * 64);
  XFillArc(display, mask, gc, iw - d - 1, ih - d - 1, d, d, 0, 360 * 64);
  XShapeCombineMask(display, window, ShapeBounding, 0, 0, mask, ShapeSet);
  XFreeGC(display, gc);
  XFreePixmap(display, mask);
  XSync(display, False);  // errors for a vanished window land here, ignored
  XSetErrorHandler(previous);
}

namespace {

bool RunCapture(const std::vector<std::string>& argv_in, std::string* output,
                int* exit_code) {
  int fds[2];
  if (pipe(fds) != 0) return false;
  std::vector<char*> argv;
  for (const std::string& a : argv_in) argv.push_back(const_cast<char*>(a.c_str()));
  argv.push_back(nullptr);
  posix_spawn_file_actions_t actions;
  posix_spawn_file_actions_init(&actions);
  posix_spawn_file_actions_addopen(&actions, 0, "/dev/null", O_RDONLY, 0);
  posix_spawn_file_actions_adddup2(&actions, fds[1], 1);
  posix_spawn_file_actions_addopen(&actions, 2, "/dev/null", O_WRONLY, 0);
  posix_spawn_file_actions_addclose(&actions, fds[0]);
  posix_spawn_file_actions_addclose(&actions, fds[1]);
  pid_t pid = 0;
  int rc = posix_spawnp(&pid, argv[0], &actions, nullptr, argv.data(), environ);
  posix_spawn_file_actions_destroy(&actions);
  close(fds[1]);
  if (rc != 0) {
    close(fds[0]);
    return false;
  }
  std::string out;
  char buf[512];
  for (;;) {
    ssize_t n = read(fds[0], buf, sizeof buf);
    if (n <= 0) break;
    if (out.size() < 4096) out.append(buf, static_cast<size_t>(n));
  }
  close(fds[0]);
  int status = 0;
  if (waitpid(pid, &status, 0) < 0) return false;
  while (!out.empty() && (out.back() == '\n' || out.back() == '\r' ||
                          out.back() == ' ' || out.back() == '\t')) {
    out.pop_back();
  }
  if (output) *output = core::TrimSpaces(out);
  if (exit_code) *exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
  return true;
}

std::vector<std::string> ApplicationDirs() {
  std::vector<std::string> dirs;
  std::string data = Env("XDG_DATA_HOME");
  if (data.empty() || data[0] != '/') data = core::JoinPath(Home(), ".local/share");
  dirs.push_back(core::JoinPath(data, "applications"));
  std::string xdg_dirs = Env("XDG_DATA_DIRS");
  if (xdg_dirs.empty()) xdg_dirs = "/usr/local/share:/usr/share";
  for (const std::string& d : core::Split(xdg_dirs, ':')) {
    if (!d.empty()) dirs.push_back(core::JoinPath(d, "applications"));
  }
  return dirs;
}

std::string DesktopDisplayName(const std::string& desktop_id) {
  for (const std::string& dir : ApplicationDirs()) {
    std::string text;
    if (!core::ReadFileUtf8Path(core::JoinPath(dir, desktop_id), &text)) continue;
    for (const std::string& raw : core::Split(text, '\n')) {
      std::string line = core::TrimSpaces(raw);
      if (core::StartsWith(line, "Name=")) {
        std::string name = core::TrimSpaces(line.substr(5));
        if (!name.empty()) return name;
      }
    }
  }
  return core::EndsWith(desktop_id, ".desktop")
             ? desktop_id.substr(0, desktop_id.size() - 8)
             : desktop_id;
}

std::string FindInstalledDesktopId() {
  for (const char* candidate : {"birch.desktop", "birch-chromium-test.desktop"}) {
    for (const std::string& dir : ApplicationDirs()) {
      if (core::FileExists(core::JoinPath(dir, candidate))) return candidate;
    }
  }
  return {};
}

bool IsBirchDesktopId(const std::string& id) {
  return id == "birch.desktop" || id == "birch-chromium-test.desktop";
}

}  // namespace

DefaultBrowserInfo GetDefaultBrowser() {
  if (IsTestRun()) {
    std::string override_val = Env("BIRCH_DEFAULT_BROWSER");
    if (!override_val.empty()) {
      if (override_val == "unsupported") return {false, false, {}};
      if (override_val == "birch") return {true, true, "Aureo"};
      return {true, false, override_val};
    }
  }
  std::string out;
  int code = -1;
  if (!RunCapture({"xdg-settings", "get", "default-web-browser"}, &out, &code)) {
    return {false, false, {}};
  }
  if (code != 0 || out.empty()) {
    return {true, false, {}};
  }
  if (IsBirchDesktopId(out)) {
    return {true, true, "Aureo"};
  }
  return {true, false, DesktopDisplayName(out)};
}

std::string SetDefaultBrowser() {
  if (IsTestRun()) {
    Log("settings: default browser action (test)");
    if (Env("BIRCH_DEFAULT_BROWSER") == "unsupported") {
      return "Default browser settings are not available here.";
    }
    return {};
  }
  const std::string desktop_id = FindInstalledDesktopId();
  if (desktop_id.empty()) {
    return "Install Aureo's package before setting it as the default browser.";
  }
  std::string out;
  int code = -1;
  if (!RunCapture({"xdg-settings", "set", "default-web-browser", desktop_id},
                  &out, &code) ||
      code != 0) {
    return "Could not set Aureo as the default browser with xdg-settings.";
  }
  return {};
}

void RegisterUrlHandler() {}  // Linux .desktop file carries the registration.

}  // namespace birch::platform
