add_executable(PhoneCamTestSender test_sender.cpp)
target_link_libraries(PhoneCamTestSender PRIVATE phonecam_sender)

# Checks, from a low-integrity process, what a sandboxed program may do with the camera's objects.
add_executable(PhoneCamLowIlProbe lowil_probe.cpp)
target_link_libraries(PhoneCamLowIlProbe PRIVATE advapi32)
