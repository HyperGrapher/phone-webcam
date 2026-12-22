add_subdirectory(crypto)

# Sender half of the virtual camera: the same shared-memory code the filter DLL uses.
set(FILTER_SRC ${CMAKE_CURRENT_SOURCE_DIR}/../filter/src)
add_library(phonecam_sender STATIC
  ${FILTER_SRC}/shared/FrameBuffer.cpp ${FILTER_SRC}/shared/Misc.cpp ${FILTER_SRC}/shared/Watchdog.cpp
  ${FILTER_SRC}/sender/SenderAPI.cpp)
target_include_directories(phonecam_sender PUBLIC ${FILTER_SRC}/shared ${FILTER_SRC}/sender)
target_link_libraries(phonecam_sender PUBLIC winmm advapi32)
target_compile_definitions(phonecam_sender PRIVATE _CRT_SECURE_NO_WARNINGS)

# Network, Media Foundation decode, D3D11 preview and virtual camera output (M3, M4).
add_library(phonecam_platform STATIC
  net/tcp_socket.cpp
  net/adapters.cpp
  net/udp_discovery.cpp
  security/secure_store.cpp
  link/phone_link.cpp
  decode/h264_decoder.cpp
  render/preview_renderer.cpp
  render/frame_converter.cpp
  output/camera_output.cpp
  audio/audio_devices.cpp
  audio/wasapi_render.cpp
  audio/wasapi_loopback.cpp
  capture/monitors.cpp
  capture/window_list.cpp
  capture/desktop_capture.cpp
  capture/window_capture.cpp)
target_include_directories(phonecam_platform PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(phonecam_platform PUBLIC phonecam_core phonecam_sender
  ws2_32 iphlpapi crypt32 bcrypt phonecam_crypto_bcrypt d3d11 dxgi d2d1 dwrite mfplat mf mfuuid wmcodecdspuuid ole32 oleaut32 uuid avrt windowsapp dwmapi)
target_compile_definitions(phonecam_platform PUBLIC UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
if(MSVC)
  target_compile_options(phonecam_platform PRIVATE /W4 /permissive- /utf-8)
endif()

if(PHONECAM_BUILD_TESTS)
  add_executable(phonecam_stalled_phone_test tests/stalled_phone_test.cpp)
  target_link_libraries(phonecam_stalled_phone_test PRIVATE phonecam_platform)
  add_test(NAME stalled_phone COMMAND phonecam_stalled_phone_test)
  set_tests_properties(stalled_phone PROPERTIES TIMEOUT 60)
endif()
