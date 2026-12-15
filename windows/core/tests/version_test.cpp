#include <doctest/doctest.h>

#include "phonecam/core/version.h"

TEST_CASE("version basics") {
  CHECK(phonecam::kProtocolVersion == 1);
  CHECK_FALSE(phonecam::app_version().empty());
}
