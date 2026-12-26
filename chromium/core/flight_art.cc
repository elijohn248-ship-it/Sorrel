#include "core/flight_art.h"

#include <algorithm>
#include <cmath>

namespace birch::core {
namespace {

// y of cubic-bezier(x1, y1, x2, y2) at |x| (a CSS timing function).
double Bezier(double x1, double y1, double x2, double y2, double x) {
  if (x <= 0) return 0;
  if (x >= 1) return 1;
  auto at = [](double a, double b, double t) {
    const double u = 1 - t;
    return 3 * u * u * t * a + 3 * u * t * t * b + t * t * t;
  };
  double lo = 0, hi = 1, t = x;
  for (int i = 0; i < 24; ++i) {
    t = (lo + hi) / 2;
    if (at(x1, x2, t) < x) lo = t; else hi = t;
  }
  return at(y1, y2, t);
}

double Mix(double a, double b, double t) { return a + (b - a) * t; }
double Part(double t, double from, double to) { return std::clamp((t - from) / (to - from), 0.0, 1.0); }

// icons.svg "document" in its 16-unit box, as line segments.
struct Segment { double x0, y0, x1, y1; };
constexpr Segment kDocument[] = {
    {4, 2.5, 9, 2.5}, {9, 2.5, 12, 5.5}, {12, 5.5, 12, 13.5}, {12, 13.5, 4, 13.5}, {4, 13.5, 4, 2.5},
    {9, 2.5, 9, 5.5}, {9, 5.5, 12, 5.5}, {6, 8, 10, 8}, {6, 10.5, 10, 10.5}};
constexpr double kBox = 16, kIcon = 40, kStroke = 1.6;  // units, points, units
// --shadow-md: 4 pt down, 14 pt blur, black at 16 %.
constexpr double kShadowDrop = 4, kShadowReach = 7, kShadowAlpha = 0.16;

// Distance from a point (box units) to the nearest stroke centre.
double ToDocument(double x, double y) {
  double best = 1e9;
  for (const Segment& s : kDocument) {
    const double dx = s.x1 - s.x0, dy = s.y1 - s.y0;
    const double along = std::clamp(((x - s.x0) * dx + (y - s.y0) * dy) / (dx * dx + dy * dy), 0.0, 1.0);
    best = std::min(best, std::hypot(x - s.x0 - dx * along, y - s.y0 - dy * along));
  }
  return best;
}

}  // namespace

FlightPose FlightPoseAt(double t) {
  t = std::clamp(t, 0.0, 1.0);
  FlightPose p;
  if (t < 0.12) {
    p.scale = Mix(0.35, 1.14, Bezier(0.22, 1, 0.36, 1, Part(t, 0, 0.12)));
  } else if (t < 0.21) {
    p.scale = Mix(1.14, 1, Bezier(0.4, 0, 0.2, 1, Part(t, 0.12, 0.21)));
  } else if (t < 0.45) {
    const double e = Bezier(0.4, 0, 0.2, 1, Part(t, 0.21, 0.45));
    p.scale = Mix(1, 1.05, e);
    p.angle = Mix(0, 0.04, e);
  } else {
    const double e = Bezier(0.5, 0, 0.9, 0.7, Part(t, 0.45, 1));
    p.scale = Mix(1.05, 0.28, e);
    p.angle = Mix(0.04, -0.3, e);
  }
  p.opacity = Part(t, 0, 0.06) * (1 - Part(t, 0.9, 1));
  p.halo = 0.9 * Part(t, 0, 0.2) * (1 - Part(t, 0.85, 1));
  return p;
}

void PaintFlight(const FlightPose& pose, RGB ink, double ink_alpha, RGB glow, int side_px, double scale,
                 std::vector<unsigned char>* rgba) {
  const size_t side = static_cast<size_t>(std::max(0, side_px));
  rgba->assign(side * side * 4, 0);
  if (side == 0 || scale <= 0 || pose.scale <= 0) return;
  const double middle = side_px / 2.0;
  const double unit = kIcon / kBox * pose.scale * scale;  // device pixels per box unit
  const double c = std::cos(pose.angle), s = std::sin(pose.angle);
  const double half = kStroke / 2 * unit;
  auto distance = [&](double px, double py) {  // device pixels to the stroke's edge
    const double x = (px * c + py * s) / unit + kBox / 2, y = (-px * s + py * c) / unit + kBox / 2;
    return ToDocument(x, y) * unit - half;
  };
  for (int y = 0; y < side_px; ++y) {
    for (int x = 0; x < side_px; ++x) {
      const double px = x + 0.5 - middle, py = y + 0.5 - middle;
      // The glow: a radial gradient out at 70 % of the half side, in a circle.
      const double r = std::hypot(px, py) / (middle * 0.7 * std::sqrt(2.0));
      const double in_circle = std::clamp(middle - std::hypot(px, py) + 0.5, 0.0, 1.0);
      const double g = pose.halo * std::clamp(1 - r, 0.0, 1.0) * in_circle;
      // The soft shadow: the strokes' distance, blurred.
      const double fall = std::clamp(
          0.5 - distance(px, py - kShadowDrop * pose.scale * scale) / (2 * kShadowReach * pose.scale * scale), 0.0, 1.0);
      const double shadow = pose.opacity * kShadowAlpha * fall * fall * (3 - 2 * fall);
      const double line = pose.opacity * ink_alpha * std::clamp(0.5 - distance(px, py), 0.0, 1.0);
      // Glow, then shadow (black), then ink; premultiplied on the way.
      double a = g, red = glow.r * g, green = glow.g * g, blue = glow.b * g;
      a = shadow + a * (1 - shadow);
      red *= 1 - shadow; green *= 1 - shadow; blue *= 1 - shadow;
      a = line + a * (1 - line);
      red = ink.r * line + red * (1 - line);
      green = ink.g * line + green * (1 - line);
      blue = ink.b * line + blue * (1 - line);
      if (a <= 0) continue;
      unsigned char* out = &(*rgba)[(static_cast<size_t>(y) * side + static_cast<size_t>(x)) * 4];
      out[0] = static_cast<unsigned char>(std::lround(std::clamp(red / a, 0.0, 1.0) * 255));
      out[1] = static_cast<unsigned char>(std::lround(std::clamp(green / a, 0.0, 1.0) * 255));
      out[2] = static_cast<unsigned char>(std::lround(std::clamp(blue / a, 0.0, 1.0) * 255));
      out[3] = static_cast<unsigned char>(std::lround(std::clamp(a, 0.0, 1.0) * 255));
    }
  }
}

}  // namespace birch::core
