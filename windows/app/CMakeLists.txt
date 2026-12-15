add_executable(PhoneCam WIN32 main.cpp app.rc)
target_link_libraries(PhoneCam PRIVATE phonecam_core shell32 user32)
target_compile_definitions(PhoneCam PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
if(MSVC)
  target_compile_options(PhoneCam PRIVATE /W4 /permissive- /utf-8)
  target_link_options(PhoneCam PRIVATE /MANIFEST:NO)  # manifest comes from app.rc
  # Static CRT so the zip runs without a redistributable.
  set_property(TARGET PhoneCam PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()
