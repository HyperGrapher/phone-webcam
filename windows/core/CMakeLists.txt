find_package(nlohmann_json CONFIG REQUIRED)
add_library(phonecam_core STATIC
  src/version.cpp src/crypto.cpp src/frame.cpp src/handshake.cpp
  src/pairing.cpp src/settings.cpp src/pc_channel.cpp src/clock_sync.cpp src/stats.cpp src/au_queue.cpp src/nv12.cpp src/caps.cpp src/image_compose.cpp src/layout.cpp src/audio_jitter.cpp src/av_sync.cpp src/command_filter.cpp src/audio_mixer.cpp)
set_source_files_properties(src/version.cpp PROPERTIES COMPILE_DEFINITIONS "PHONECAM_VERSION=\"${PHONECAM_VERSION}\"")
target_link_libraries(phonecam_core PRIVATE nlohmann_json::nlohmann_json)
target_include_directories(phonecam_core PUBLIC include)
target_compile_features(phonecam_core PUBLIC cxx_std_20)
if(MSVC)
  target_compile_options(phonecam_core PRIVATE /W4 /permissive-)
else()
  target_compile_options(phonecam_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

