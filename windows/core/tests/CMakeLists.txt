find_package(doctest CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)

add_executable(phonecam_core_tests
  main.cpp version_test.cpp crypto_test.cpp handshake_test.cpp frame_test.cpp fuzz_test.cpp
  pairing_test.cpp settings_test.cpp pc_channel_test.cpp pipeline_test.cpp image_compose_test.cpp layout_test.cpp audio_jitter_test.cpp av_sync_test.cpp command_filter_test.cpp audio_mixer_test.cpp)
target_link_libraries(phonecam_core_tests PRIVATE phonecam_core doctest::doctest
                      nlohmann_json::nlohmann_json)
target_compile_definitions(phonecam_core_tests PRIVATE
  PHONECAM_VECTORS_DIR="${CMAKE_SOURCE_DIR}/../protocol/vectors")

# Crypto backend for tests: CNG on Windows (the real implementation), OpenSSL elsewhere.
if(WIN32)
  target_sources(phonecam_core_tests PRIVATE crypto_backend_bcrypt.cpp)
  target_link_libraries(phonecam_core_tests PRIVATE phonecam_crypto_bcrypt)
else()
  find_package(OpenSSL REQUIRED)
  target_sources(phonecam_core_tests PRIVATE crypto_backend_openssl.cpp)
  target_link_libraries(phonecam_core_tests PRIVATE OpenSSL::Crypto)
endif()
if(NOT MSVC)
  target_compile_options(phonecam_core_tests PRIVATE -Wall -Wextra)
endif()
add_test(NAME phonecam_core_tests COMMAND phonecam_core_tests)
