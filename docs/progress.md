# Progress

## Done
- **M0 (in review):** monorepo layout, MIT licence + third-party notices, `windows/` CMake + vcpkg skeleton with `core` library and doctest target (passes on Linux locally), empty tray `PhoneCam.exe`, `mobile/` Expo SDK 58 app with `minSdkVersion 26` and `phonecam-engine` stub module, `protocol/spec.md`, three CI workflows.

## Next
- Android CI: first run failed resolving the Gradle foojay plugin (exists on the portal, looks transient); re-running. Windows and core-tests are green. Then download the zip and APK (M0 "done when").
- Then M1: protocol and crypto core (C++ and Kotlin) with shared vectors.

## Open questions
- Windows CI pins no vcpkg baseline yet; add one if vcpkg updates break the build.
- Local sandbox has no Android SDK or Windows toolchain, so only the Linux core tests and `expo prebuild`/typecheck were run here; Gradle and MSVC builds are verified by CI only.
