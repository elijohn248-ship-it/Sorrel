#pragma once
#include <array>
#include <optional>
#include <string>
#include <vector>
#include "core/model.h"

namespace birch::core {
struct RGB { double r=0, g=0, b=0; };
struct Lab { double L=0, a=0, b=0; };
// The sidebar page's light/dark rule: private, or the mean luminance of the
// theme's stops below 0.55 (none: judge the surround colour).
bool ThemeIsDark(bool is_private, std::vector<std::string> stops, const std::string& surround);
std::optional<RGB> ParseHex(const std::string& hex);
std::string Hex(RGB color);
Lab ToOKLab(RGB color);
RGB FromOKLab(Lab lab);
Lab Soften(RGB color, double intensity, bool dark, double brightness=0);
std::vector<Lab> SoftLabs(const Theme& theme, bool dark);
std::array<RGB,16> GradientStops(const Theme& theme, bool dark);
double GrainAmount(const Theme& theme);
double BrightnessAmount(const Theme& theme);
struct GrainTile { std::vector<unsigned char> rgba; };
GrainTile GenerateGrainTile();

// The gradient at (u, v) of the box it fills, as the Mac's CAGradientLayer
// draws it (spec/space-colours.md ▸ Gradient): unit coordinates with v up,
// start (0.5 - cos/2, 0.5 - sin/2) to end (0.5 + cos/2, 0.5 + sin/2), the 16
// stops evenly along that line, mixed in sRGB; past either end, the end stop.
RGB GradientAt(const std::array<RGB,16>& stops, double angle_degrees, double u, double v);

// The window's backdrop (gradient + grain, as the Mac's ThemeBackgroundView
// draws it behind the sidebar and page card) for device pixels
// [x0, x0+w) × [y0, y0+h) of a window_w × window_h point window at |scale|
// device pixels per point. Writes w*h straight RGBA bytes, row-major from the
// top. Grain: the spec's tile, 256 px per 128 pt, anchored at the window's
// top left, opacity grain_amount × 0.32, none at ≤ 0.001.
void PaintBackdrop(const std::array<RGB,16>& stops, double angle_degrees, double grain_amount,
                   double window_w, double window_h, double scale,
                   int x0, int y0, int w, int h, std::vector<unsigned char>* rgba);

// The Mac's ContentCard line (spec/visual, `card`: 0.5 pt, black at 0x26)
// drawn just outside the card's rounded rect (x, y, w, h, radius in points)
// over a backdrop tile painted by PaintBackdrop (same x0, y0, w, h, scale):
// antialiased by how much of each device pixel the 0.5 pt band covers.
inline constexpr double kCardLineWidth = 0.5;
inline constexpr double kCardLineAlpha = 0x26 / 255.0;
void PaintCardLine(double card_x, double card_y, double card_w, double card_h, double radius,
                   double scale, int x0, int y0, int w, int h, std::vector<unsigned char>* rgba);

// The Mac's floating sidebar shadow (spec/visual, `sidebar` while peeking:
// black at 0x4D, 24 pt blur, 6 pt down), as CSS box-shadow draws it: a
// Gaussian (sigma = blur / 2) blurred copy of the box (x, y, w, h, points,
// window coordinates) moved by the offset. Writes straight RGBA (black with
// that alpha) for device pixels [x0, x0+w) × [y0, y0+h) at |scale|.
inline constexpr double kFloatShadowAlpha = 0x4D / 255.0;
inline constexpr double kFloatShadowBlur = 24;
inline constexpr double kFloatShadowOffsetY = 6;
void PaintFloatShadow(double box_x, double box_y, double box_w, double box_h, double scale,
                      int x0, int y0, int w, int h, std::vector<unsigned char>* rgba);

std::string Sha256(const std::vector<unsigned char>& bytes);
}
