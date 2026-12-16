// SPDX-License-Identifier: MIT
#include <doctest/doctest.h>

#include "phonecam/core/command_filter.h"

using namespace phonecam;

TEST_CASE("command_matches: all words, any case, any order") {
  CHECK(command_matches("", "Stop all streams"));
  CHECK(command_matches("STOP", "Stop all streams"));
  CHECK(command_matches("streams stop", "Stop all streams"));
  CHECK(command_matches("  mon  1 ", "Monitor 1 (1920x1080)"));
  CHECK_FALSE(command_matches("stop phone", "Stop all streams"));
  CHECK_FALSE(command_matches("x", "Stop all streams"));
}

TEST_CASE("filter_commands keeps the original order") {
  const std::vector<std::string> l{"Phone camera", "Monitor 1", "Window: Notepad", "Stop all streams"};
  CHECK(filter_commands("", l).size() == 4);
  CHECK(filter_commands("o", l) == std::vector<int>{0, 1, 2, 3});
  CHECK(filter_commands("win", l) == std::vector<int>{2});
  CHECK(filter_commands("zzz", l).empty());
}
