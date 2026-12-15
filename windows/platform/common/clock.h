// SPDX-License-Identifier: MIT
#pragma once
#include <windows.h>

#include <cstdint>

namespace phonecam {

/// Monotonic microseconds (QueryPerformanceCounter).
inline std::int64_t steady_us() {
  static const LONGLONG freq = [] {
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    return f.QuadPart;
  }();
  LARGE_INTEGER t;
  QueryPerformanceCounter(&t);
  return static_cast<std::int64_t>(t.QuadPart / freq * 1'000'000 +
                                   (t.QuadPart % freq) * 1'000'000 / freq);
}

}  // namespace phonecam
