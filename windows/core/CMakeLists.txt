add_library(phonecam_core STATIC src/version.cpp src/crypto.cpp src/frame.cpp src/handshake.cpp)
target_include_directories(phonecam_core PUBLIC include)
target_compile_features(phonecam_core PUBLIC cxx_std_20)
if(MSVC)
  target_compile_options(phonecam_core PRIVATE /W4 /permissive-)
else()
  target_compile_options(phonecam_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

