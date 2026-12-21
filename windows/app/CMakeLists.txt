# The numeric file version is MAJOR,MINOR,BUILD,0; a development build ("dev-pr7") gets zeros.
if(PHONECAM_VERSION MATCHES "^([0-9]+)\\.([0-9]+)\\.([0-9]+)$")
  set(PHONECAM_VERSION_NUMBERS "${CMAKE_MATCH_1},${CMAKE_MATCH_2},${CMAKE_MATCH_3},0")
else()
  set(PHONECAM_VERSION_NUMBERS "0,0,0,0")
endif()
configure_file(version_info.rc.in ${CMAKE_CURRENT_BINARY_DIR}/version_info.rc @ONLY)
add_executable(PhoneCam WIN32 main.cpp phone_session.cpp settings_store.cpp pair_window.cpp region_picker.cpp live_indicator.cpp command_palette.cpp camera_check.cpp
  ../third_party/qrcodegen/qrcodegen.cpp app.rc ${CMAKE_CURRENT_BINARY_DIR}/version_info.rc)
target_include_directories(PhoneCam PRIVATE ../third_party/qrcodegen)
target_link_libraries(PhoneCam PRIVATE phonecam_core phonecam_platform shcore shell32 user32 gdi32 advapi32 dwmapi ole32)
target_compile_definitions(PhoneCam PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
if(MSVC)
  target_compile_options(PhoneCam PRIVATE /W4 /permissive- /utf-8)
  target_link_options(PhoneCam PRIVATE /MANIFEST:NO)  # manifest comes from app.rc
endif()
