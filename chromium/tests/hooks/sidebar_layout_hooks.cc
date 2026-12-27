// Native Chromium sidebar layout and pointer tests with a scratch profile.
#include "tests/hooks/hooks.h"

#include <algorithm>
#include <cmath>
#include <array>
#include <cstdlib>
#include <string>

#include "include/views/cef_browser_view.h"
#include "include/views/cef_display.h"

#include "platform/platform.h"
#include "app/shell.h"
#include "ui/main_window.h"
#include "ui/sidebar/pointer.h"

#if defined(_WIN32)
#include <windows.h>
#elif defined(__linux__)
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/shape.h>
#endif

namespace birch::tests {
namespace {

constexpr char kArea[] = "sidebarlayout";
constexpr int kTabCount = 36;

CefRect ClientBounds() {
  return Main()->cef_window()->GetClientAreaBoundsInScreen();
}

// Used on every OS (the checks below the Linux-only part use them too).
std::string SizeText(const CefRect& bounds) {
  return std::to_string(bounds.width) + "x" + std::to_string(bounds.height);
}

std::string BoundsText(const CefRect& bounds) {
  return std::to_string(bounds.x) + "," + std::to_string(bounds.y) + " " +
         SizeText(bounds);
}

#if defined(__linux__)
Display* OpenLocalX11Display() {
  const char* name = std::getenv("DISPLAY");
  return name && name[0] == ':' ? XOpenDisplay(name) : nullptr;
}

#if defined(__linux__)
// Whether window pixel (x, y) is inside the X11 bounding shape of the main
// window (an unshaped window reports one rectangle covering itself).
// "none" when there is no X11 window (Wayland).
std::string ShapeHas(int x, int y) {
  const auto handle = static_cast<Window>(Main()->cef_window()->GetWindowHandle());
  Display* display = OpenLocalX11Display();
  if (!display || !handle) {
    if (display) XCloseDisplay(display);
    return "none";
  }
  int count = 0, ordering = 0;
  XRectangle* rects = XShapeGetRectangles(display, handle, ShapeBounding, &count, &ordering);
  bool inside = false;
  for (int i = 0; i < count && rects; ++i) {
    if (x >= rects[i].x && x < rects[i].x + rects[i].width &&
        y >= rects[i].y && y < rects[i].y + rects[i].height) inside = true;
  }
  if (rects) XFree(rects);
  XCloseDisplay(display);
  return inside ? "in" : "out";
}
#endif

CefRect ToDisplayPixels(CefRefPtr<CefDisplay> display, const CefRect& bounds) {
  CefPoint origin(bounds.x, bounds.y);
  CefPoint end(bounds.x + bounds.width, bounds.y + bounds.height);
  display->ConvertPointToPixels(origin);
  display->ConvertPointToPixels(end);
  return CefRect(origin.x, origin.y, end.x - origin.x, end.y - origin.y);
}

template <size_t N>
bool ReadRootCardinals(Display* display, const char* name, long offset,
                       std::array<unsigned long, N>& values) {
  const Atom property = XInternAtom(display, name, True);
  if (property == None) return false;
  Atom type = None;
  int format = 0;
  unsigned long count = 0, remaining = 0;
  unsigned char* data = nullptr;
  const bool read = XGetWindowProperty(display, DefaultRootWindow(display),
      property, offset, N, False, XA_CARDINAL, &type, &format, &count,
      &remaining, &data) == Success &&
      type == XA_CARDINAL && format == 32 && count == N && data;
  if (read) {
    std::copy_n(reinterpret_cast<const unsigned long*>(data), N, values.begin());
  }
  if (data) XFree(data);
  return read;
}

CefRect X11WorkAreaInPixels(CefRefPtr<CefDisplay> monitor) {
  const auto fallback = ToDisplayPixels(monitor, monitor->GetWorkArea());
  Display* display = OpenLocalX11Display();
  if (!display) return fallback;
  std::array<unsigned long, 1> desktop{};
  std::array<unsigned long, 4> work_area{};
  const bool read = ReadRootCardinals(display, "_NET_CURRENT_DESKTOP", 0, desktop) &&
      ReadRootCardinals(display, "_NET_WORKAREA", 4L * desktop[0], work_area);
  XCloseDisplay(display);
  if (!read) return fallback;
  // CEF can report the entire monitor under Mutter. Intersect the window
  // manager's workspace with this monitor so the desktop panel is excluded.
  const auto screen = ToDisplayPixels(monitor, monitor->GetBounds());
  const int x = static_cast<int>(work_area[0]);
  const int y = static_cast<int>(work_area[1]);
  const int left = std::max(x, screen.x);
  const int top = std::max(y, screen.y);
  const int right = std::min(x + static_cast<int>(work_area[2]), screen.x + screen.width);
  const int bottom = std::min(y + static_cast<int>(work_area[3]), screen.y + screen.height);
  return right > left && bottom > top ? CefRect(left, top, right - left, bottom - top)
                                      : fallback;
}

CefRect X11FrameBounds() {
  Display* display = OpenLocalX11Display();
  if (!display) {
    return {};
  }
  Window window = Main()->cef_window()->GetWindowHandle();
  // On native Wayland CEF's handle is a Wayland widget ID, even when
  // XWayland also exposes DISPLAY. Only query X11 for a managed X11 window.
  Atom type = None;
  int format = 0;
  unsigned long count = 0, remaining = 0;
  unsigned char* data = nullptr;
  const Window root_window = DefaultRootWindow(display);
  const Atom clients = XInternAtom(display, "_NET_CLIENT_LIST", True);
  bool managed = false;
  if (clients != None &&
      XGetWindowProperty(display, root_window, clients, 0, 4096, False,
                         XA_WINDOW, &type, &format, &count, &remaining,
                         &data) == Success &&
      type == XA_WINDOW && format == 32 && data) {
    const auto* windows = reinterpret_cast<const Window*>(data);
    for (unsigned long i = 0; i < count; ++i) {
      if (windows[i] == window) {
        managed = true;
        break;
      }
    }
  }
  if (data) XFree(data);
  if (!managed) {
    XCloseDisplay(display);
    return {};
  }
  // Walk up to the outer frame so decorations count toward the work area.
  Window root = None;
  Window parent = None;
  while (window != None) {
    Window* children = nullptr;
    unsigned int child_count = 0;
    const auto ok = XQueryTree(display, window, &root, &parent, &children,
                              &child_count);
    if (children) {
      XFree(children);
    }
    if (!ok || parent == root) {
      break;
    }
    window = parent;
  }
  XWindowAttributes frame{};
  const bool found = window != None && parent == root &&
                     XGetWindowAttributes(display, window, &frame) != 0;
  XCloseDisplay(display);
  return found ? CefRect(frame.x, frame.y, frame.width, frame.height) : CefRect();
}

bool MatchesDisplaySize(const CefRect& bounds) {
  std::vector<CefRefPtr<CefDisplay>> displays;
  CefDisplay::GetAllDisplays(displays);
  for (const auto& display : displays) {
    const auto screen = display->GetBounds();
    if (bounds.width == screen.width && bounds.height == screen.height) return true;
  }
  return false;
}

bool CoversWorkArea(const CefRect& frame, const CefRect& work_area) {
  return work_area.width > 0 && work_area.height > 0 &&
         frame.x <= work_area.x && frame.y <= work_area.y &&
         frame.x + frame.width >= work_area.x + work_area.width &&
         frame.y + frame.height >= work_area.y + work_area.height;
}
#endif

bool MovePointer(int client_x, int client_y, bool leave = false) {
#if defined(__linux__)
  if (X11FrameBounds().width == 0) {
    // Wayland denies a global mouse warp. Deliver mouse events to the actual
    // sidebar BrowserView so Chromium still runs DOM hit testing and hover.
    auto browser = Main()->sidebar_page()->view()->AsBrowserView()->GetBrowser();
    if (!browser) return false;
    CefMouseEvent event;
    event.x = client_x;
    event.y = client_y;
    browser->GetHost()->SendMouseMoveEvent(event, leave);
    return true;
  }
#else
  (void)leave;
#endif
  const auto bounds = ClientBounds();
  const auto point = CefDisplay::ConvertScreenPointToPixels(
      CefPoint(bounds.x + client_x, bounds.y + client_y));
#if defined(_WIN32)
  return SetCursorPos(point.x, point.y) != FALSE;
#elif defined(__linux__)
  Display* display = OpenLocalX11Display();
  if (!display) {
    return false;
  }
  const int requested = XWarpPointer(display, None, DefaultRootWindow(display),
                                     0, 0, 0, 0, point.x, point.y);
  XSync(display, False);
  XCloseDisplay(display);
  return requested != 0;
#endif
}

void MoveToPage() {
  const auto bounds = ClientBounds();
  Expect(kArea, "move the pointer outside the sidebar", "yes",
         YesNo(MovePointer(bounds.width * 3 / 4, bounds.height / 2, true)));
}

void CheckMode(const std::string& label, const std::string& mode) {
  SidebarEvalStep(label, Main, label, R"JS(
    new Promise(resolve => {
      const start = performance.now();
      function read() {
        const mode = document.body.dataset.mode;
        if (mode === ')JS" + mode + R"JS(' || performance.now() - start > 2500) {
          resolve(mode || 'missing');
        } else {
          setTimeout(read, 40);
        }
      }
      read();
    })
  )JS");
  Then("verify " + label, [label, mode] {
    Expect(kArea, label, mode, Value(label));
  });
#if defined(__linux__)
  const auto key = label + " controls";
  SidebarEvalStep(key, Main, key, R"JS(
    (() => {
      const buttons = [...document.querySelectorAll('#window-controls button')];
      return buttons.filter(button => {
        const r = button.getBoundingClientRect();
        return getComputedStyle(button).visibility === 'visible' &&
          r.width > 0 && r.left >= 0 && r.right <= innerWidth;
      }).sort((a, b) => a.offsetLeft - b.offsetLeft)
        .map(button => button.dataset.command).join(',');
    })()
  )JS");
  Then("verify " + key, [key, mode] {
    Expect(kArea, key, mode == "hidden" ? "" : "window.close,window.minimize,window.maximize",
           Value(key));
  });
#endif
}

// |floating|: revealed from hidden, the Mac's floating sidebar, inset from
// the window's left, top and bottom edges by the card's inset.
void CheckLayout(const std::string& label, bool require_overflow, bool floating = false) {
  SidebarEvalStep(label, Main, label, R"JS(
    new Promise(resolve => {
      const start = performance.now();
      function read() {
        const tabs = document.querySelector('#tabs');
        if (tabs.querySelectorAll('li.tab').length < 36 &&
            performance.now() - start < 2500) {
          setTimeout(read, 40);
          return;
        }
        const button = document.querySelector('#new-space');
        const bounds = button.getBoundingClientRect();
        const footer = document.querySelector('footer').getBoundingClientRect();
        const hit = document.elementFromPoint(
          bounds.left + bounds.width / 2, bounds.top + bounds.height / 2);
        const fits = footer.top >= 0 && footer.bottom <= innerHeight + 1 &&
          tabs.getBoundingClientRect().bottom <= footer.top + 1 &&
          button.contains(hit);
        resolve([innerWidth + "x" + innerHeight, Math.round(footer.bottom),
          fits ? 'fits' : 'clipped', tabs.scrollHeight > tabs.clientHeight
            ? 'scrolls' : 'no overflow'].join('|'));
      }
      read();
    })
  )JS");
  Then("verify " + label, [label, require_overflow, floating] {
#if defined(__linux__)
    const auto sidebar = Main()->sidebar_page()->view()->GetBoundsInScreen();
    const auto client = ClientBounds();
    const int top = floating ? std::max(ui::kLinuxTopStrip, ui::kCardBorder) : ui::kLinuxTopStrip;
    const int left = floating ? ui::kCardBorder : 0;
    const int bottom = floating ? ui::kCardBorder : 0;
    Expect(kArea, label + (floating ? " floating sidebar inset like the card" : " sidebar starts below the drag strip"),
           BoundsText(CefRect(client.x + left, client.y + top, sidebar.width, client.height - top - bottom)),
           BoundsText(sidebar));
#else
    const int top = floating ? ui::kCardBorder : 0;
    const int bottom = floating ? ui::kCardBorder : 0;
#endif
    const auto result = Value(label);
    const auto separator = result.find('|');
    const auto width = std::clamp(
        static_cast<int>(Main()->store().state().sidebar_width), 190, 420);
    Expect(kArea, label + " viewport size",
           std::to_string(width) + "x" + std::to_string(ClientBounds().height - top - bottom),
           result.substr(0, separator));
    Expect(kArea, label + " footer controls within viewport", "yes",
           YesNo(result.find("|fits|") != std::string::npos));
    if (require_overflow) {
      Expect(kArea, label + " overflowing tab list scrolls", "yes",
             YesNo(EndsWith(result, "|scrolls")));
    }
  });
}

}  // namespace

BIRCH_TEST_SCENARIO(sidebarlayout) {
  Then("add background tabs without starting extra renderers", [] {
    for (int i = 0; i < kTabCount; ++i) {
      Main()->NewTab("aureo://welcome", false);
    }
  });

  auto before_resize = std::make_shared<int>();
  Do("make the browser window short",
     [before_resize] {
       *before_resize = ClientBounds().height;
       Main()->cef_window()->SetSize(CefSize(900, 480));
     },
     [before_resize] { return ClientBounds().height < *before_resize; }, 5000);
  Sleep(300);  // Let the renderer apply the native viewport resize.
  CheckLayout("short window", true);
  SidebarEvalStep("read the sidebar tab layout", Main, "row-layout", R"JS(
    (() => {
      const tabs = document.querySelector('#tabs');
      const newTab = document.querySelector('#new-tab');
      const firstTab = tabs.querySelector('li.tab');
      const emptySections = [...tabs.querySelectorAll('.section')].filter(
        row => ['favorites', 'pinned'].includes(row.dataset.destination));
      if (!firstTab || !newTab) return 'missing rows';
      const newTabFirst = tabs.contains(newTab) &&
        newTab.getBoundingClientRect().bottom <= firstTab.getBoundingClientRect().top;
      const hiddenAtRest = emptySections.length === 2 && emptySections.every(
        row => getComputedStyle(row).display === 'none');
      const dataTransfer = new DataTransfer();
      firstTab.dispatchEvent(new DragEvent('dragstart', { bubbles: true, dataTransfer }));
      const visibleDuringDrag = emptySections.every(
        row => getComputedStyle(row).display !== 'none');
      firstTab.dispatchEvent(new DragEvent('dragend', { bubbles: true, dataTransfer }));
      return [!!newTabFirst, hiddenAtRest, visibleDuringDrag].join('|');
    })()
  )JS");
  Then("verify New Tab and empty sections", [] {
    Expect(kArea, "New Tab above open tabs, empty sections visible only during a drag",
           "true|true|true", Value("row-layout"));
  });
  Then("mark the short-window screenshot", [] {
    platform::Log("sidebarlayout: short screenshot");
  });
  Sleep(3500);

  Do("make the browser window taller",
     [before_resize] {
       *before_resize = ClientBounds().height;
       Main()->cef_window()->SetSize(CefSize(900, 700));
     },
     [before_resize] { return ClientBounds().height > *before_resize; }, 5000);
  Sleep(300);
  CheckLayout("taller window", true);

#if defined(__linux__)
  auto windowed_bounds = std::make_shared<CefRect>();
  auto work_area = std::make_shared<CefRect>();
  auto has_x11_frame = std::make_shared<bool>(false);
  Then("record geometry before clicking maximize",
     [windowed_bounds, work_area, has_x11_frame] {
       *has_x11_frame = X11FrameBounds().width > 0;
       *windowed_bounds = ClientBounds();
       auto window = Main()->cef_window();
       if (*has_x11_frame) {
         if (auto display = window->GetDisplay()) {
           *work_area = X11WorkAreaInPixels(display);
         }
       }
     });
  SidebarClickStep("click the sidebar maximize button", Main, "maximize",
                   "[data-command='window.maximize']");
  Do("wait for the client to grow", [] {},
     [windowed_bounds, work_area, has_x11_frame] {
       const auto bounds = ClientBounds();
       return Main()->cef_window()->IsMaximized() &&
              (!*has_x11_frame || CoversWorkArea(X11FrameBounds(), *work_area)) &&
              bounds.width > windowed_bounds->width &&
              bounds.height > windowed_bounds->height;
     },
     5000);
  Then("verify native maximized geometry", [windowed_bounds, work_area, has_x11_frame] {
    const auto bounds = ClientBounds();
    platform::Log("sidebarlayout: maximized client " + BoundsText(bounds));
    Expect(kArea, "global cursor only used for a managed X11 window",
           YesNo(*has_x11_frame), YesNo(ui::SidebarCursor().has_value()));
    if (*has_x11_frame) {
      const auto frame = X11FrameBounds();
      platform::Log("sidebarlayout: maximized frame " + BoundsText(frame) +
                    ", work area " + BoundsText(*work_area));
      Expect(kArea, "maximized frame covers the display work area", "yes",
             YesNo(CoversWorkArea(frame, *work_area)));
    }
    Expect(kArea, "maximized client grew from windowed size", "yes",
           YesNo(bounds.width > windowed_bounds->width &&
                 bounds.height > windowed_bounds->height));
  });
  Sleep(350);
#if defined(__linux__)
  Then("maximized window corners are square", [has_x11_frame] {
    if (!*has_x11_frame) return;
    Expect(kArea, "maximized: corner pixel inside the window shape", "in", ShapeHas(0, 0));
  });
#endif
  CheckMode("pinned sidebar stays pinned when maximized", "pinned");
  CheckLayout("maximized", false);
  Then("mark the maximized screenshot", [] {
    platform::Log("sidebarlayout: maximized screenshot");
  });
  Sleep(3500);

  SidebarClickStep("click the sidebar restore button", Main, "restore",
                   "[data-command='window.maximize']");
  Do("wait for restored geometry", [] {},
     [windowed_bounds] {
       const auto bounds = ClientBounds();
       return !Main()->cef_window()->IsMaximized() &&
              bounds.width == windowed_bounds->width &&
              bounds.height == windowed_bounds->height;
     },
     5000);
#if defined(__linux__)
  Sleep(300);  // past the 120 ms corner pass
  Then("restored window corners are rounded", [has_x11_frame] {
    if (!*has_x11_frame) return;
    CefRefPtr<CefDisplay> display = Main()->cef_window()->GetDisplay();
    const double scale = display ? display->GetDeviceScaleFactor() : 1.0;
    const int r = static_cast<int>(std::lround(16 * scale));
    const int w = static_cast<int>(std::lround(ClientBounds().width * scale));
    const int h = static_cast<int>(std::lround(ClientBounds().height * scale));
    Expect(kArea, "restored: outer corner pixels cut away (radius " + std::to_string(r) + ")",
           "out|out|out|out", ShapeHas(1, 1) + "|" + ShapeHas(w - 2, 1) + "|" +
                              ShapeHas(1, h - 2) + "|" + ShapeHas(w - 2, h - 2));
    Expect(kArea, "restored: edges and arc interior kept", "in|in|in|in",
           ShapeHas(r, 1) + "|" + ShapeHas(1, r) + "|" + ShapeHas(r / 3 + 1, r / 3 + 1) + "|" +
           ShapeHas(w / 2, h / 2));
  });
#endif
  Then("verify size restored from maximized", [windowed_bounds] {
    Expect(kArea, "restored client size after maximizing", SizeText(*windowed_bounds),
           SizeText(ClientBounds()));
  });
  Sleep(350);
  CheckLayout("window after maximizing", true);

  auto display_bounds = std::make_shared<CefRect>();
  Do("enter native fullscreen and wait for the window manager to expand it",
     [windowed_bounds, display_bounds] {
       *windowed_bounds = ClientBounds();
       auto window = Main()->cef_window();
       if (auto display = window->GetDisplay()) {
         *display_bounds = display->GetBounds();
       }
       window->SetFullscreen(true);
     },
     [display_bounds, has_x11_frame] {
       const auto bounds = ClientBounds();
       if (!Main()->cef_window()->IsFullscreen()) return false;
       if (!*has_x11_frame) return MatchesDisplaySize(bounds);
       return bounds.x == display_bounds->x && bounds.y == display_bounds->y &&
              bounds.width == display_bounds->width &&
              bounds.height == display_bounds->height;
     },
     5000);
  Then("verify native fullscreen geometry", [windowed_bounds, display_bounds, has_x11_frame] {
    const auto bounds = ClientBounds();
    if (*has_x11_frame) {
      Expect(kArea, "fullscreen client fills its display",
             BoundsText(*display_bounds), BoundsText(bounds));
    } else {
      Expect(kArea, "fullscreen client matches a connected display", "yes",
             YesNo(MatchesDisplaySize(bounds)));
    }
    Expect(kArea, "fullscreen client grew from windowed size", "yes",
           YesNo(bounds.width > windowed_bounds->width &&
                 bounds.height > windowed_bounds->height));
  });
#else
  Do("enter native fullscreen", [] { Main()->cef_window()->SetFullscreen(true); },
     [] { return Main()->cef_window()->IsFullscreen(); }, 5000);
#endif
  Sleep(350);
  CheckMode("pinned sidebar stays pinned in fullscreen", "pinned");
  CheckLayout("fullscreen", false);
  Then("mark the fullscreen screenshot", [] {
    platform::Log("sidebarlayout: fullscreen screenshot");
  });
  Sleep(3500);

#if defined(__linux__)
  Do("exit native fullscreen and wait for the window manager to restore it",
     [] { Main()->cef_window()->SetFullscreen(false); },
     [windowed_bounds] {
       const auto bounds = ClientBounds();
       return !Main()->cef_window()->IsFullscreen() &&
              bounds.width == windowed_bounds->width &&
              bounds.height == windowed_bounds->height;
     },
     5000);
  Then("verify restored window size", [windowed_bounds] {
    Expect(kArea, "restored window client size", SizeText(*windowed_bounds),
           SizeText(ClientBounds()));
  });
#else
  Do("exit native fullscreen", [] { Main()->cef_window()->SetFullscreen(false); },
     [] { return !Main()->cef_window()->IsFullscreen(); }, 5000);
#endif
  Sleep(350);
  CheckLayout("window after fullscreen", true);

  Then("park the cursor away from the sidebar", MoveToPage);
  SidebarClickStep("hide the pinned sidebar", Main, "hide", "#sidebar-mode");
  CheckMode("sidebar hides after toggle", "hidden");
  SidebarEvalStep("sample frames during hover reveal", Main, "sample", R"JS(
    (() => {
      window.hoverIntervals = [];
      const observer = new MutationObserver(() => {
        if (document.body.dataset.mode !== 'peeking') return;
        observer.disconnect();
        let first, last;
        window.hoverTransform = document.getAnimations().some(a =>
          a.effect && a.effect.getKeyframes().some(k => k.transform && k.transform !== 'none'));
        function sample(t) {
          if (last !== undefined) window.hoverIntervals.push(t - last);
          first ??= t;
          last = t;
          if (t - first < 200) requestAnimationFrame(sample);
        }
        requestAnimationFrame(sample);
      });
      observer.observe(document.body, {attributes:true, attributeFilter:['data-mode']});
      return 'ready';
    })()
  )JS");
  auto hidden_page = std::make_shared<CefRect>();
  auto sets_before = std::make_shared<int>();
  // (The 20 px top move strip this once checked was replaced by the sidebar
  // header's move area; see "drag" checks above.)
  Then("record native sidebar resizes", [sets_before] {
    *sets_before = Main()->SidebarBoundsSetsForTest();
  });
  Then("measure the hidden page", [hidden_page] {
    *hidden_page = SelectedPage(Main())->view()->GetBoundsInScreen();
  });
  Then("move the cursor onto the window edge", [] {
    Expect(kArea, "move the pointer to the reveal strip", "yes",
           YesNo(MovePointer(3, ClientBounds().height / 2)));
  });
  CheckMode("pointer reveals the sidebar", "peeking");

  Then("move the cursor inside the overlay", [] {
    Expect(kArea, "move the pointer inside the overlay", "yes",
           YesNo(MovePointer(100, ClientBounds().height / 2)));
  });
  Sleep(450);
  CheckMode("sidebar stays open under the pointer", "peeking");
  CheckLayout("hover overlay", true, true);
  Then("the floating sidebar casts the Mac's shadow beside it", [] {
    const CefRect sidebar = Main()->sidebar_overlay_bounds();
    const CefRect shadow = Main()->float_shadow_bounds_for_test();
    Expect(kArea, "shadow band starts at the floating sidebar's right edge", "yes",
           YesNo(shadow.width > 0 && shadow.x == sidebar.x + sidebar.width && shadow.y == sidebar.y));
  });
#if defined(__linux__)
  Then("mark the floating screenshot", [] { platform::Log("sidebarlayout: floating screenshot"); });
  Sleep(500);
#endif
  SidebarEvalStep("read reveal frame intervals", Main, "frame-intervals", R"JS(
    (() => {
      const intervals = window.hoverIntervals.slice().sort((a,b) => a-b);
      return intervals.length + ' samples, median ms ' +
        (intervals[Math.floor(intervals.length/2)] ?? 0).toFixed(1) +
        ', max ms ' + (intervals[intervals.length-1] ?? 0).toFixed(1) +
        ', transform ' + window.hoverTransform;
    })()
  )JS");
  Then("report reveal frame cadence", [sets_before] {
    platform::Log("sidebarlayout: reveal " + Value("frame-intervals"));
    const auto v = Value("frame-intervals");
    const auto pos = v.find("max ms ");
    const double worst = pos == std::string::npos ? 1e9 : std::atof(v.c_str() + pos + 7);
    Expect(kArea, "no reveal frame longer than 50 ms", "yes", YesNo(worst <= 50.0));
    if (Main()->sidebar_page()->transparent()) {
      // Patched CEF: the page moves itself (a transform), and the native
      // overlay is resized once for the whole reveal, never per frame.
      Expect(kArea, "compositor reveal is a transform animation", "yes",
             YesNo(v.find("transform true") != std::string::npos));
      Expect(kArea, "native sidebar overlay resized at most once for the reveal", "yes",
             YesNo(Main()->SidebarBoundsSetsForTest() - *sets_before <= 1));
    }
  });
  Then("measure the revealed page", [hidden_page] {
    const auto revealed = SelectedPage(Main())->view()->GetBoundsInScreen();
    Expect(kArea, "page width through hover reveal", std::to_string(hidden_page->width),
           std::to_string(revealed.width));
    Expect(kArea, "page position through hover reveal", std::to_string(hidden_page->x),
           std::to_string(revealed.x));
  });

  SidebarClickStep("open a dialog while peeking", Main, "open-dialog", "#new-folder");
  SidebarEvalStep("read the folder dialog state", Main, "folder-dialog",
                  "document.querySelector('#folder-editor').open");
  Then("verify the dialog opened", [] {
    Expect(kArea, "folder dialog opened", "true", Value("folder-dialog"));
  });
  Then("leave the overlay with the dialog open", MoveToPage);
  Sleep(450);
  CheckMode("open dialog holds the revealed sidebar", "peeking");
  SidebarClickStep("close the dialog", Main, "close-dialog", "#cancel-folder");
  CheckMode("sidebar hides when dialog closes off the overlay", "hidden");

  Then("return to the window edge", [] {
    Expect(kArea, "return the cursor to the reveal strip", "yes",
           YesNo(MovePointer(3, ClientBounds().height / 2)));
  });
  CheckMode("edge can reveal the sidebar again", "peeking");
  Then("return to the selected page", MoveToPage);
  CheckMode("sidebar dismisses when pointer returns to the page", "hidden");

  // The 4 px border is Chromium's resize zone and never passes the pointer to
  // the sidebar's own strip: something just inside it must reveal.
  Then("check the hidden reveal zone", [] {
    const CefRect sensor = Main()->hover_sensor_bounds();
    platform::Log("sidebarlayout: hover sensor " + BoundsText(sensor));
    Expect(kArea, "hidden reveal zone reaches past the 4 px resize border", "yes",
           YesNo(ui::SidebarCursor().has_value() ||
                 (sensor.x == ui::kLinuxBorder && sensor.width >= 2)));
  });
  // Edge reveal again after a hide, just inside the border (Wayland: the
  // sensor's own hover change, past its 300 ms re-arm; X11: real pointer).
  auto reveal_at_edge = [] {
    if (ui::SidebarCursor().has_value()) {
      Expect(kArea, "move the pointer just inside the resize border", "yes",
             YesNo(MovePointer(ui::kLinuxBorder + 2, ClientBounds().height / 2)));
    } else {
      Main()->HoverSensorChanged(false);
      Main()->HoverSensorChanged(true);
    }
  };
  // Wayland: ...and on into the sidebar, which holds it out (the page's
  // pointer bit). A step later, as a real pointer would: a synthetic move in
  // the same task as the reveal can reach the view before the widened
  // overlay is composited (the compositor slide widens it once, at the
  // start) and miss the page's hit-test region.
  auto into_sidebar = [] {
    if (!ui::SidebarCursor().has_value()) MovePointer(100, ClientBounds().height / 2);
  };
  Sleep(400);
  Then("enter the edge again after the hide", reveal_at_edge);
  Sleep(50);
  Then("on into the sidebar", into_sidebar);
  CheckMode("edge reveals again after a hide, just inside the resize border", "peeking");
  Then("leave for the page", MoveToPage);
  CheckMode("hides again from just inside the border", "hidden");

  // Auto-hide and the move area: pressing the header hands the pointer to the
  // window, which the sidebar page sees as a leave still inside itself; that
  // must not hide the sidebar (it did on Wayland, so the window could not be
  // dragged). The page beyond the exit tolerance is sensed while revealed.
  if (!ui::SidebarCursor().has_value()) {
    Sleep(400);
    Then("reveal for the move-area checks", reveal_at_edge);
    Sleep(50);
    Then("on into the sidebar", into_sidebar);
    CheckMode("revealed for the move-area checks", "peeking");
    Then("leave onto the header's move area", [] { MovePointer(150, 20, true); });
    Sleep(450);
    CheckMode("a leave onto the move area keeps the sidebar out", "peeking");
    Then("check the page sensor", [] {
      const int width = std::clamp(static_cast<int>(Main()->store().state().sidebar_width), 190, 420);
      const CefRect page = Main()->page_sensor_bounds();
      platform::Log("sidebarlayout: page sensor " + BoundsText(page));
      Expect(kArea, "revealed: the page beyond the exit tolerance is sensed", "yes",
             YesNo(page.x > width && page.x + page.width == ClientBounds().width));
      Main()->PageSensorChanged(true);
    });
    CheckMode("the pointer on the page hides the sidebar", "hidden");
  }

  // Mid-slide: the sidebar page keeps its full width and only its visible
  // part changes (no per-frame relayout, no opaque block over the page).
  Sleep(400);
  Then("hold slides halfway", [] { ui::motion::HoldForTest(0.5); });
  Then("reveal with the slide held", reveal_at_edge);
  Sleep(50);
  Then("on into the sidebar", into_sidebar);
  Sleep(300);
  Then("check the held slide", [] {
    const int width = std::clamp(static_cast<int>(Main()->store().state().sidebar_width), 190, 420);
    const CefRect visible = Main()->sidebar_overlay_bounds();
    const CefRect page = Main()->sidebar_page()->view()->GetBounds();
    platform::Log("sidebarlayout: mid-slide visible " + BoundsText(visible) + ", page " + BoundsText(page));
    Expect(kArea, "mid-slide sidebar page keeps its full width", std::to_string(width),
           std::to_string(page.width));
    const bool compositor = Main()->sidebar_page()->transparent();
    platform::Log(std::string("sidebarlayout: compositor slide ") + YesNo(compositor));
    if (compositor) {
      // Patched CEF: the see-through view is widened for the slide and never
      // moves; the page moves its own surface (checked below).
      Expect(kArea, "mid-slide see-through view is full width and unmoved", "yes",
             YesNo(visible.width == width && page.x == 0));
    } else {
      Expect(kArea, "mid-slide only part of the sidebar shows", "yes",
             YesNo(visible.width > ui::kCardBorder && visible.width < width &&
                   page.x + page.width == visible.width));
    }
    platform::Log("sidebarlayout: midslide screenshot");
  });
  SidebarEvalStep("read the held surface", [] { return Main(); }, "held-surface",
                  "(() => { const b = document.body.classList;"
                  " if (!b.contains('compositor')) return 'native';"
                  " const r = document.getElementById('sidebar-surface').getBoundingClientRect();"
                  " return b.contains('sliding') && r.right > 4 && r.right < innerWidth - 1"
                  " ? 'part-way' : 'at ' + Math.round(r.right); })()");
  Then("check the held surface", [] {
    Expect(kArea, "mid-slide surface is part way (compositor) or the view moves (native)",
           Main()->sidebar_page()->transparent() ? "part-way" : "native", Value("held-surface"));
  });
  Sleep(3500);
  Then("release the held slide", [] { ui::motion::ReleaseForTest(); });
  CheckMode("held reveal lands", "peeking");
  Then("leave the held reveal", MoveToPage);
  CheckMode("sidebar hides after the held reveal", "hidden");

#if defined(__linux__)
  // The delayed corner pass must not touch a window that is already gone (an
  // X BadWindow would end the whole browser): resize a second window and
  // close it straight away, several times.
  auto spare = std::make_shared<CefRefPtr<ui::MainWindow>>();
  auto dead_id = std::make_shared<unsigned long>(0);
  Do("open a second window",
     [spare] { *spare = CefRefPtr<ui::MainWindow>(app::Shell::Get().OpenPrivate()); },
     [spare] { return *spare && (*spare)->cef_window() && !(*spare)->destroyed(); }, 15000);
  Sleep(400);
  for (int round = 0; round < 3; ++round) {
    Then("resize the second window and close it at once", [spare, dead_id, round] {
      if (!*spare) return;
      *dead_id = static_cast<unsigned long>((*spare)->cef_window()->GetWindowHandle());
      (*spare)->cef_window()->SetSize(CefSize(700 + 40 * round, 500));
      (*spare)->Close();
    });
    Do("second window gone", [] {}, [spare] { return !*spare || (*spare)->destroyed(); }, 15000);
    Sleep(300);  // past the 120 ms corner pass
    Then("shape a window id that no longer exists", [dead_id] {
      // The very request a late corner pass would make; with Xlib's default
      // error handler this ends the browser (BadWindow).
      platform::SetWindowCornerRadius(*dead_id, 16);
    });
    if (round < 2) {
      Do("open another window",
         [spare] { *spare = CefRefPtr<ui::MainWindow>(app::Shell::Get().OpenPrivate()); },
         [spare] { return *spare && (*spare)->cef_window() && !(*spare)->destroyed(); }, 15000);
    }
  }
  Then("the browser survived and the first window is intact", [] {
    Expect(kArea, "main window still alive after resize-then-close", "yes",
           YesNo(Main() && !Main()->destroyed() && Main()->cef_window()));
  });
#endif
}

#if defined(__linux__)
BIRCH_TEST_SCENARIO(sidebarresize) {
  auto width_before = std::make_shared<int>();
  auto page_width = [] {
    const auto selected = Main()->selected_id();
    const auto* page = selected ? Main()->PageFor(*selected) : nullptr;
    return page && page->view() ? page->view()->GetSize().width : 0;
  };
  auto check_width = [](int width) {
    return Main()->sidebar_overlay_bounds().width == width;
  };
  auto width_saved = [](int width) {
    return Main()->store().state().sidebar_width == width;
  };

  Do("open a page beside the pinned sidebar",
     [] { Main()->NewTab("aureo://welcome", true); },
     [page_width] { return page_width() > 0; }, 10000);
  Then("report the client origin and size for xdotool", [width_before, page_width] {
    *width_before = page_width();
    platform::Log("sidebarresize: drag from " + BoundsText(ClientBounds()));
  });
  Do("grow the sidebar with the button still down", [] {},
     [check_width] { return check_width(340); }, 15000);
  Then("verify live layout before release", [width_before, page_width, width_saved] {
    Expect(kArea, "page narrows during a sidebar drag", "90",
           std::to_string(*width_before - page_width()));
    Expect(kArea, "drag preview has not changed the stored width", "yes", YesNo(width_saved(250)));
  });
  SidebarEvalStep("read the live sidebar surface width", Main, "live-sidebar-width", R"JS(
    new Promise(resolve => {
      const surface = document.getElementById("sidebar-surface");
      const start = performance.now();
      function read() {
        const width = Math.round(surface.getBoundingClientRect().width);
        if (width === 340 || performance.now() - start > 2000) resolve(String(width));
        else requestAnimationFrame(read);
      }
      read();
    })
  )JS");
  Then("verify the sidebar itself relayouts before release", [] {
    Expect(kArea, "sidebar controls span the full live width", "340", Value("live-sidebar-width"));
    platform::Log("sidebarresize: live preview checked");
  });
  Do("release the new width", [] {}, [width_saved] { return width_saved(340); }, 10000);
  Then("first release", [] { platform::Log("sidebarresize: width 340"); });
  Do("drag beyond the maximum", [] {}, [check_width, width_saved] {
    return check_width(420) && width_saved(420);
  }, 10000);
  Then("maximum width reached", [] { platform::Log("sidebarresize: width 420"); });
  Do("drag below the minimum", [] {}, [check_width, width_saved] {
    return check_width(190) && width_saved(190);
  }, 10000);
  Then("the keyboard goes to the edge", [] {
    Main()->RunCommand("sidebar.resize");
  });
  Sleep(500);
  Then("ready for real keys", [] { platform::Log("sidebarresize: keys"); });
  // The harness presses Right, Right, Shift+Right, then End, Home, Escape.
  Do("arrow keys widen by 10, 10 and 50", [] {}, [check_width, width_saved] {
    return check_width(260) && width_saved(260);
  }, 10000);
  UiEvalStep("the edge reports its width", [] { return Main()->sidebar_resize_page_for_test(); }, "edge",
             "new Promise(r=>setTimeout(()=>{const d=document.getElementById('divider');"
             "r(['aria-valuenow','aria-valuemin','aria-valuemax','aria-label'].map(a=>d.getAttribute(a)).join('|'))},300))");
  Then("check the reported width", [] {
    Expect(kArea, "the edge's value, limits and name", "260|190|420|Resize sidebar", Value("edge"));
    platform::Log("sidebarresize: width 260");
  });
  Do("End is the maximum", [] {}, [check_width, width_saved] {
    return check_width(420) && width_saved(420);
  }, 10000);
  Then("End reached", [] { platform::Log("sidebarresize: keyed 420"); });
  Do("Home is the minimum and Escape returns to the page", [] {}, [check_width, width_saved] {
    return check_width(190) && width_saved(190) && SelectedPage(Main())->HasFocus();
  }, 10000);
  SidebarEvalStep("the top row at the minimum width", Main, "narrow-top",
                  "new Promise(r=>setTimeout(()=>{const s=document.getElementById('sidebar-surface').getBoundingClientRect();"
                  "const b=[...document.querySelectorAll('.chrome-row button')].filter(e=>e.offsetWidth).map(e=>e.getBoundingClientRect());"
                  "const reload=document.getElementById('reload').getBoundingClientRect();"
                  "r([reload.width>=22&&reload.right<=s.right&&reload.right<=innerWidth,"
                  "b.every((x,i)=>!i||x.left>=b[i-1].right-0.5)].join('|'))},300))");
  Then("check the top row", [] {
    Expect(kArea, "at 190 px Reload is whole inside the sidebar and no buttons overlap", "true|true", Value("narrow-top"));
  });
  Then("minimum width reached", [] { platform::Log("sidebarresize: width 190"); });

  auto window_width = std::make_shared<int>();
  Then("record the width before dragging its resize border", [window_width] {
    *window_width = ClientBounds().width;
    platform::Log("sidebarresize: window edge " + BoundsText(ClientBounds()));
  });
  Do("resize the window at its actual right edge", [] {}, [window_width] {
    return ClientBounds().width < *window_width;
  }, 10000);
  Then("the window edge left the sidebar width alone", [width_saved] {
    Expect(kArea, "window resize preserves sidebar width", "yes", YesNo(width_saved(190)));
    Main()->RunCommand("sidebar.toggle");
  });
  CheckMode("sidebar hides after resizing", "hidden");
  Then("ready to hover from the window edge", [] {
    platform::Log("sidebarresize: hover edge " + BoundsText(ClientBounds()));
  });
  CheckMode("sidebar reveals after resizing", "peeking");
  Do("wait for the floating sidebar to land", [] {}, [check_width] {
    return check_width(190);
  }, 3000);
  Then("report the floating sidebar bounds", [] {
    platform::Log("sidebarresize: floating " +
                  BoundsText(Main()->sidebar_page()->view()->GetBoundsInScreen()));
  });
  Sleep(1800);
  Then("the floating sidebar cannot be resized", [width_saved] {
    Expect(kArea, "floating drag preserves sidebar width", "yes", YesNo(width_saved(190)));
  });
  Then("pin for relaunch", [] { Main()->RunCommand("sidebar.toggle"); });

  auto private_window = std::make_shared<CefRefPtr<ui::MainWindow>>();
  Do("open a private window", [private_window] {
    *private_window = app::Shell::Get().OpenPrivate("aureo://welcome");
  }, [private_window] {
    return *private_window && (*private_window)->sidebar_page()->ready();
  }, 10000);
  Then("report the private sidebar's edge (it starts pinned)", [private_window] {
    Expect(kArea, "a private window opens with its sidebar pinned", "no",
           YesNo((*private_window)->store().state().sidebar_collapsed));
    const CefRect bounds = (*private_window)->cef_window()->GetClientAreaBoundsInScreen();
    platform::Log("sidebarresize: private " + BoundsText(bounds));
  });
  Do("drag the pinned private sidebar", [] {}, [private_window] {
    return (*private_window)->store().state().sidebar_width == 310 &&
           (*private_window)->sidebar_overlay_bounds().width == 310;
  }, 10000);
  Then("private drag stays in its own store", [width_saved] {
    Expect(kArea, "private drag preserves the normal window's stored width", "yes",
           YesNo(width_saved(190)));
  });
}

BIRCH_TEST_SCENARIO(sidebarresizerestore) {
  Then("verify restored sidebar width", [] {
    Expect(kArea, "resized sidebar width survives relaunch", "190",
           std::to_string(static_cast<int>(Main()->store().state().sidebar_width)));
    Expect(kArea, "restored width is applied to the pinned sidebar", "190",
           std::to_string(Main()->sidebar_overlay_bounds().width));
  });
}
#endif

}  // namespace birch::tests
