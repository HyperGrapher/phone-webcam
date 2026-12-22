# PhoneCamCheck.exe: checks the installed camera the way a video app sees it. Standalone like the
# filter (no vcpkg), so it can be built for x64 and x86:
#   cmake -S windows/tools/camera-check -B build/check-x64 -A x64 && cmake --build build/check-x64 --config Release
cmake_minimum_required(VERSION 3.24)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
project(PhoneCamCheck LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(FILTER ${CMAKE_CURRENT_SOURCE_DIR}/../../filter)
set(BASE ${FILTER}/baseclasses)
add_library(check_strmbase STATIC
  ${BASE}/amfilter.cpp ${BASE}/amvideo.cpp ${BASE}/combase.cpp ${BASE}/dllentry.cpp
  ${BASE}/dllsetup.cpp ${BASE}/mtype.cpp ${BASE}/source.cpp ${BASE}/winutil.cpp
  ${BASE}/wxdebug.cpp ${BASE}/wxlist.cpp ${BASE}/wxutil.cpp)
target_include_directories(check_strmbase PUBLIC ${FILTER} ${BASE})
target_compile_definitions(check_strmbase PUBLIC WIN32 _WINDOWS UNICODE _UNICODE _CRT_SECURE_NO_WARNINGS)

add_executable(PhoneCamCheck main.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../../core/src/image_compose.cpp)
target_include_directories(PhoneCamCheck PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../core/include)
target_link_libraries(PhoneCamCheck PRIVATE check_strmbase winmm kernel32 user32 gdi32 advapi32
                      ole32 oleaut32 uuid strmiids)
