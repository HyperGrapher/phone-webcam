// SPDX-License-Identifier: MIT
#pragma once
#include <windows.h>

#include <cstdint>
#include <string>

#include "phonecam/core/layout.h"

namespace phonecam {

enum class SourceKind { Phone, Monitor, Region, Window, Off };  // Off: all streams stopped

/// What feeds the virtual camera.
struct SourceSpec {
  SourceKind kind = SourceKind::Phone;
  int monitor = 0;        // index into list_monitors(), for Monitor and Region
  IRect region{};         // monitor-relative, for Region
  HWND window = nullptr;  // for Window
  bool cursor = true;     // draw the mouse pointer
  bool fill = false;      // false: whole desktop picture with bars; true: cover and crop
  int fps = 30;           // desktop frame rate, 15 or 30
  std::uint64_t generation = 0;  // set by PhoneSession::set_source: which request this is

  bool desktop() const { return kind == SourceKind::Monitor || kind == SourceKind::Region || kind == SourceKind::Window; }
  bool off() const { return kind == SourceKind::Off; }
};

/// What the session reports back.
struct SourceStatus {
  SourceKind kind = SourceKind::Phone;
  std::wstring problem;  // empty when the source works
  IRect screen{};        // captured area in virtual-desktop pixels (monitor, region), else empty
  std::uint64_t generation = 0;  // of the request this status answers
  bool fell_back = false;        // the session itself went back to the phone; `problem` says why
};

}  // namespace phonecam
