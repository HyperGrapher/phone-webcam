// SPDX-License-Identifier: MIT
#include <doctest/doctest.h>

#include "phonecam/core/layout.h"

using namespace phonecam;

TEST_CASE("fit letterboxes and keeps the whole picture") {
  const auto p = place_frame(1920, 1080, 1280, 720, false);
  CHECK(p.src == IRect{0, 0, 1920, 1080});
  CHECK(p.dst == IRect{0, 0, 1280, 720});

  const auto narrow = place_frame(1080, 1920, 1280, 720, false);  // portrait phone on a landscape output
  CHECK(narrow.dst.height() == 720);
  CHECK(narrow.dst.width() == 404);  // 1080*0.375 = 405 -> even
  CHECK(narrow.dst.left == (1280 - 404) / 2);
  CHECK(narrow.dst.top == 0);

  const auto wide = place_frame(2560, 1080, 1280, 720, false);  // ultra-wide monitor
  CHECK(wide.dst.width() == 1280);
  CHECK(wide.dst.height() % 2 == 0);
  CHECK(wide.dst.top > 0);
  CHECK(wide.dst.left == 0);
}

TEST_CASE("fill covers the output and crops around the centre") {
  const auto p = place_frame(2560, 1080, 1280, 720, true);
  CHECK(p.dst == IRect{0, 0, 1280, 720});
  CHECK(p.src.height() == 1080);
  CHECK(p.src.width() == 1920);  // 16:9 slice of the ultra-wide picture
  CHECK(p.src.left == 320);
  CHECK(p.src.left % 2 == 0);

  const auto tall = place_frame(1080, 1920, 1280, 720, true);
  CHECK(tall.src.width() == 1080);
  CHECK(tall.src.height() == 608);  // 1080 * 9/16 = 607.5, rounded and made even
  CHECK(tall.src.top == (1920 - 608) / 2);

  const auto same = place_frame(1280, 720, 1280, 720, true);
  CHECK(same.src == IRect{0, 0, 1280, 720});
}

TEST_CASE("bad sizes do not crash") {
  CHECK(place_frame(0, 0, 1280, 720, false).dst == IRect{0, 0, 1280, 720});
  CHECK(place_frame(10, 10, 0, 0, true).src == IRect{0, 0, 10, 10});
}

TEST_CASE("a dragged region is mapped to its monitor") {
  const std::vector<IRect> mons{{0, 0, 1920, 1080}, {1920, 0, 3840, 1080}, {-1280, 100, 0, 1124}};
  const auto a = region_on_monitor({100, 100, 700, 500}, mons);
  REQUIRE(a.has_value());
  CHECK(a->monitor == 0);
  CHECK(a->local == IRect{100, 100, 700, 500});

  // dragged right-to-left and bottom-to-top, on the second monitor
  const auto b = region_on_monitor({2520, 600, 2120, 200}, mons);
  REQUIRE(b.has_value());
  CHECK(b->monitor == 1);
  CHECK(b->local == IRect{200, 200, 600, 600});

  // on a monitor left of the primary (negative coordinates)
  const auto c = region_on_monitor({-1000, 200, -400, 600}, mons);
  REQUIRE(c.has_value());
  CHECK(c->monitor == 2);
  CHECK(c->local == IRect{280, 100, 880, 500});

  // spills over the edge: clipped to the monitor holding its centre
  const auto d = region_on_monitor({1800, 100, 2000, 300}, mons);
  REQUIRE(d.has_value());
  CHECK(d->monitor == 0);  // centre x = 1900
  CHECK(d->local.right == 1920);

  // odd coordinates become even
  const auto e = region_on_monitor({101, 101, 703, 505}, mons);
  REQUIRE(e.has_value());
  CHECK(e->local.left % 2 == 0);
  CHECK(e->local.width() % 2 == 0);
  CHECK(e->local.height() % 2 == 0);

  CHECK_FALSE(region_on_monitor({10, 10, 20, 20}, mons).has_value());          // too small
  CHECK_FALSE(region_on_monitor({5000, 5000, 5200, 5200}, mons).has_value());  // outside everything
}

TEST_CASE("an area of a rotated monitor maps into the panel picture") {
  // A 1920x1080 panel turned by 90 degrees: the user sees 1080x1920.
  CHECK(to_panel({0, 0, 1080, 1920}, 1080, 1920, 90) == IRect{0, 0, 1920, 1080});
  // The user's top-left corner is the panel's bottom-left corner.
  CHECK(to_panel({0, 0, 100, 200}, 1080, 1920, 90) == IRect{0, 980, 200, 1080});
  // Turned by 270 degrees it is the panel's top-right corner.
  CHECK(to_panel({0, 0, 100, 200}, 1080, 1920, 270) == IRect{1720, 0, 1920, 100});
  CHECK(to_panel({0, 0, 100, 200}, 1920, 1080, 180) == IRect{1820, 880, 1920, 1080});
  CHECK(to_panel({10, 20, 30, 40}, 1920, 1080, 0) == IRect{10, 20, 30, 40});
}
