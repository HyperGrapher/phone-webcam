cmake_minimum_required(VERSION 3.24)
project(PhoneCam VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(PHONECAM_BUILD_TESTS "Build unit tests" ON)

if(PHONECAM_BUILD_TESTS)
  enable_testing()
endif()

# core is portable and builds on Linux, macOS and Windows.
add_subdirectory(core)

# Everything else is Windows-only.
if(WIN32)
  add_subdirectory(app)
endif()
