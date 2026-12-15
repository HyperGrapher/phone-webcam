# PhoneCam DirectShow filter. Standalone project so it can be built for x64 and x86 without vcpkg:
#   cmake -S windows/filter -B build/filter-x64 -A x64 && cmake --build build/filter-x64 --config Release
#   cmake -S windows/filter -B build/filter-x86 -A Win32 && cmake --build build/filter-x86 --config Release
cmake_minimum_required(VERSION 3.24)
# Static CRT: the DLL is loaded into other people's processes and must not need a redistributable.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
project(PhoneCamFilter LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Microsoft DirectShow base classes (Windows-classic-samples, MIT), unchanged from softcam's copy.
set(BASE ${CMAKE_CURRENT_SOURCE_DIR}/baseclasses)
add_library(pc_strmbase STATIC
  ${BASE}/amfilter.cpp ${BASE}/amvideo.cpp ${BASE}/combase.cpp ${BASE}/dllentry.cpp
  ${BASE}/dllsetup.cpp ${BASE}/mtype.cpp ${BASE}/source.cpp ${BASE}/winutil.cpp
  ${BASE}/wxdebug.cpp ${BASE}/wxlist.cpp ${BASE}/wxutil.cpp)
target_include_directories(pc_strmbase PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${BASE})
target_compile_definitions(pc_strmbase PUBLIC WIN32 _WINDOWS UNICODE _UNICODE _CRT_SECURE_NO_WARNINGS)

add_library(PhoneCamFilter SHARED
  src/filter/dllmain.cpp src/filter/PhoneCamFilter.cpp src/filter/PhoneCamFilter.def
  src/shared/FrameBuffer.cpp src/shared/Misc.cpp src/shared/Watchdog.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/../core/src/image_compose.cpp)
target_include_directories(PhoneCamFilter PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../core/include)
target_link_libraries(PhoneCamFilter PRIVATE pc_strmbase winmm kernel32 user32 gdi32 advapi32
                      ole32 oleaut32 uuid strmiids)
set_target_properties(PhoneCamFilter PROPERTIES PREFIX "")
