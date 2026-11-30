// Linux: XDG folders, environment, download origin attributes.
#include <fcntl.h>
#include <spawn.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <sys/xattr.h>
#include <unistd.h>

#include <cerrno>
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

std::string Env(const char* name) {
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

// Starts |argv| (no shell) detached from Birch, output discarded, and reaps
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

}  // namespace birch::platform
