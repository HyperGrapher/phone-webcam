cmake_minimum_required(VERSION 3.24)
# Static CRT everywhere (matches the x64-windows-static vcpkg triplet) so the zip needs no redistributable.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
project(PhoneCam VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Set by the release workflow; shown by the app and in the file properties of PhoneCam.exe.
set(PHONECAM_VERSION "0.0-local" CACHE STRING "Version of this build, for example 0.0.5 or dev-pr7")
if(NOT PHONECAM_VERSION MATCHES "^[0-9A-Za-z._+-]+$")
  message(FATAL_ERROR "PHONECAM_VERSION may only hold letters, digits and . _ + -")
endif()

option(PHONECAM_BUILD_TESTS "Build unit tests" ON)

if(PHONECAM_BUILD_TESTS)
  enable_testing()
endif()

# core is portable and builds on Linux, macOS and Windows.
add_subdirectory(core)

# Windows-only platform layer and app.
if(WIN32)
  add_subdirectory(platform)
  add_subdirectory(app)
  add_subdirectory(tools/test-sender)
endif()

# Tests come last: on Windows they exercise the real BCrypt backend from platform/.
if(PHONECAM_BUILD_TESTS)
  add_subdirectory(core/tests)
endif()
