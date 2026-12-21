// SPDX-License-Identifier: MIT
#include "phonecam/core/layout.h"

#include <algorithm>
#include <cmath>

namespace phonecam {
namespace {
int even_down(int v) { return v & ~1; }
}  // namespace

Placement place_frame(int src_w, int src_h, int out_w, int out_h, bool fill) {
  Placement p;
  p.src = {0, 0, src_w, src_h};
  p.dst = {0, 0, out_w, out_h};
  if (src_w <= 0 || src_h <= 0 || out_w <= 0 || out_h <= 0) return p;

  if (!fill) {
    const double s = std::min(static_cast<double>(out_w) / src_w, static_cast<double>(out_h) / src_h);
    const int dw = std::max(2, even_down(static_cast<int>(src_w * s)));
    const int dh = std::max(2, even_down(static_cast<int>(src_h * s)));
    p.dst.left = (out_w - dw) / 2;
    p.dst.top = (out_h - dh) / 2;
    p.dst.right = p.dst.left + dw;
    p.dst.bottom = p.dst.top + dh;
    return p;
  }

  const double s = std::max(static_cast<double>(out_w) / src_w, static_cast<double>(out_h) / src_h);
  const int cw = std::min(src_w, std::max(2, even_down(static_cast<int>(std::lround(out_w / s)))));
  const int ch = std::min(src_h, std::max(2, even_down(static_cast<int>(std::lround(out_h / s)))));
  p.src.left = even_down((src_w - cw) / 2);
  p.src.top = even_down((src_h - ch) / 2);
  p.src.right = p.src.left + cw;
  p.src.bottom = p.src.top + ch;
  return p;
}

std::optional<MonitorRegion> region_on_monitor(IRect d, const std::vector<IRect>& monitors, int min_size) {
  if (d.left > d.right) std::swap(d.left, d.right);
  if (d.top > d.bottom) std::swap(d.top, d.bottom);
  const int cx = d.left + d.width() / 2;
  const int cy = d.top + d.height() / 2;
  for (std::size_t i = 0; i < monitors.size(); ++i) {
    const IRect& m = monitors[i];
    if (cx < m.left || cx >= m.right || cy < m.top || cy >= m.bottom) continue;
    IRect c{std::max(d.left, m.left), std::max(d.top, m.top), std::min(d.right, m.right), std::min(d.bottom, m.bottom)};
    IRect local{c.left - m.left, c.top - m.top, c.right - m.left, c.bottom - m.top};
    local.left = even_down(local.left);
    local.top = even_down(local.top);
    local.right = local.left + even_down(local.right - local.left);
    local.bottom = local.top + even_down(local.bottom - local.top);
    if (local.width() < min_size || local.height() < min_size) return std::nullopt;
    return MonitorRegion{static_cast<int>(i), local};
  }
  return std::nullopt;
}

IRect to_panel(const IRect& a, int desk_w, int desk_h, int rotation) {
  switch (rotation) {
    case 90: return {a.top, desk_w - a.right, a.bottom, desk_w - a.left};
    case 180: return {desk_w - a.right, desk_h - a.bottom, desk_w - a.left, desk_h - a.top};
    case 270: return {desk_h - a.bottom, a.left, desk_h - a.top, a.right};
    default: return a;
  }
}

}  // namespace phonecam
