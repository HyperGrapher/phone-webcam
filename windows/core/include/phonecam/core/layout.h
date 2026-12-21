// SPDX-License-Identifier: MIT
#pragma once
// Rectangle maths for the camera picture and the desktop source (no Windows types, so it is tested on Linux).
#include <optional>
#include <vector>

namespace phonecam {

struct IRect {
  int left = 0, top = 0, right = 0, bottom = 0;
  int width() const { return right - left; }
  int height() const { return bottom - top; }
  bool operator==(const IRect&) const = default;
};

struct Placement {
  IRect src;  // part of the source picture that is shown
  IRect dst;  // where it lands in the output picture
};

/// Fit: the whole source, scaled to fit, centred, black bars where the aspect differs.
/// Fill: the output is covered completely and the source is cropped around its centre.
/// All edges are even numbers (video processors like that).
Placement place_frame(int src_w, int src_h, int out_w, int out_h, bool fill);

/// Turns a dragged rectangle (virtual-desktop pixels, any corner order) into a rectangle local to the
/// monitor that holds most of its centre: clipped to the monitor, even edges, at least `min_size` wide
/// and high. `monitors` are the monitors' virtual-desktop rectangles. nullopt if it is too small or
/// outside every monitor.
struct MonitorRegion {
  int monitor = 0;
  IRect local;  // relative to the monitor's top-left corner
};
std::optional<MonitorRegion> region_on_monitor(IRect dragged, const std::vector<IRect>& monitors, int min_size = 32);

/// Where a rectangle of a rotated monitor lies in the picture Desktop Duplication delivers, which is
/// in the panel's own orientation. `area` is relative to the monitor as the user sees it, desk_w x
/// desk_h that monitor's size, rotation the clockwise degrees (0, 90, 180, 270) that turn the panel
/// picture into what the user sees.
IRect to_panel(const IRect& area, int desk_w, int desk_h, int rotation);

}  // namespace phonecam
