add_subdirectory(crypto)

# Network, Media Foundation decode, D3D11 preview (M3).
add_library(phonecam_platform STATIC
  net/tcp_socket.cpp
  link/phone_link.cpp
  decode/h264_decoder.cpp
  render/preview_renderer.cpp)
target_include_directories(phonecam_platform PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(phonecam_platform PUBLIC phonecam_core
  ws2_32 d3d11 dxgi d2d1 dwrite mfplat mf mfuuids wmcodecdspuuid ole32 oleaut32 uuid)
target_compile_definitions(phonecam_platform PUBLIC UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
if(MSVC)
  target_compile_options(phonecam_platform PRIVATE /W4 /permissive- /utf-8)
endif()
