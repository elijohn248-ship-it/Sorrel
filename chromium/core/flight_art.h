// The flying download icon as pixels, for engines whose UI pages cannot be
// see-through (stock CEF): the same picture and the same keyframes as
// ui/web/downloadfx/downloadfx.css (the Mac's DownloadFlight.fly), drawn
// frame by frame into an image with real transparency. Pure: no UI, no files.
#ifndef BIRCH_CORE_FLIGHT_ART_H_
#define BIRCH_CORE_FLIGHT_ART_H_

#include <vector>

#include "core/theme.h"

namespace birch::core {

// Where the icon is in its own animation at |t| (0..1 of the flight).
struct FlightPose {
  double scale = 1;    // of the 40 pt icon
  double angle = 0;    // radians, clockwise
  double opacity = 0;  // the icon and its shadow
  double halo = 0;     // the glow behind it
};
FlightPose FlightPoseAt(double t);

// Straight RGBA, |side_px| square, |scale| device pixels per point: the
// document icon in |ink| (|ink_alpha| opaque) over a glow of |glow|.
void PaintFlight(const FlightPose& pose, RGB ink, double ink_alpha, RGB glow, int side_px, double scale,
                 std::vector<unsigned char>* rgba);

}  // namespace birch::core

#endif  // BIRCH_CORE_FLIGHT_ART_H_
