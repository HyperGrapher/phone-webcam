add_executable(PhoneCam WIN32 main.cpp phone_session.cpp settings_store.cpp pair_window.cpp region_picker.cpp live_indicator.cpp command_palette.cpp camera_check.cpp
  ../third_party/qrcodegen/qrcodegen.cpp app.rc)
target_include_directories(PhoneCam PRIVATE ../third_party/qrcodegen)
target_link_libraries(PhoneCam PRIVATE phonecam_core phonecam_platform shcore shell32 user32 gdi32 advapi32 dwmapi ole32)
target_compile_definitions(PhoneCam PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
if(MSVC)
  target_compile_options(PhoneCam PRIVATE /W4 /permissive- /utf-8)
  target_link_options(PhoneCam PRIVATE /MANIFEST:NO)  # manifest comes from app.rc
endif()
