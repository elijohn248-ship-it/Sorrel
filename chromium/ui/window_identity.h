// Linux desktop identity for every Aureo top-level window: the Wayland app_id
// and X11 WM_CLASS that the desktop uses to match a window to birch.desktop
// (its icon in the dock, grouping, "pinned" state). Without it CEF leaves
// app_id empty on Wayland and GNOME shows a generic icon.
#ifndef BIRCH_UI_WINDOW_IDENTITY_H_
#define BIRCH_UI_WINDOW_IDENTITY_H_

#if defined(__linux__)
#include "include/internal/cef_types_wrappers.h"

namespace birch::ui {

// Fixed constants only. "birch" names the desktop entry birch.desktop; "Aureo"
// is what the desktop shows for a window it has no entry for.
inline bool FillLinuxWindowIdentity(CefLinuxWindowProperties& properties) {
  CefString(&properties.wayland_app_id) = "birch";
  CefString(&properties.wm_class_name) = "birch";
  CefString(&properties.wm_class_class) = "Aureo";
  return true;
}

}  // namespace birch::ui

#endif  // __linux__
#endif  // BIRCH_UI_WINDOW_IDENTITY_H_
