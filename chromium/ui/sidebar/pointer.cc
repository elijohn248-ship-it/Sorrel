#include "ui/sidebar/pointer.h"
#include "include/views/cef_display.h"
#if defined(_WIN32)
#include <windows.h>
#elif defined(__linux__)
#include <X11/Xlib.h>
#include <cstdlib>
#include <string_view>

#include "include/cef_command_line.h"
#endif
namespace birch::ui {
std::optional<CefPoint> SidebarCursor() {
#if defined(_WIN32)
  POINT point;
  if(!GetCursorPos(&point)) return std::nullopt;
  return CefDisplay::ConvertScreenPointFromPixels(CefPoint(point.x,point.y));
#elif defined(__linux__)
  // DISPLAY is also set on Wayland desktops, where an X11 cursor is in
  // the wrong coordinate space for a native Wayland window.
  static const bool uses_x11 = [] {
    const auto platform = CefCommandLine::GetGlobalCommandLine()
                              ->GetSwitchValue("ozone-platform").ToString();
    if (!platform.empty()) return platform == "x11";
    const char* session = std::getenv("XDG_SESSION_TYPE");
    return !session || std::string_view(session) != "wayland";
  }();
  if (!uses_x11) return std::nullopt;
  // Only the local X11/XWayland display. Never connect to a remote display.
  static Display* display=[]()->Display* {
    const char* name=std::getenv("DISPLAY");
    return name && name[0]==':' ? XOpenDisplay(name) : nullptr;
  }();
  if(!display) return std::nullopt;
  Window root,child;int x,y,wx,wy;unsigned mask;
  if(!XQueryPointer(display,DefaultRootWindow(display),&root,&child,&x,&y,&wx,&wy,&mask))
    return std::nullopt;
  return CefDisplay::ConvertScreenPointFromPixels(CefPoint(x,y));
#else
  return std::nullopt;
#endif
}
}
