# Progress

## Done
- **M0 (in review):** monorepo layout, MIT licence + third-party notices, `windows/` CMake + vcpkg skeleton with `core` library and doctest target (passes on Linux locally), empty tray `PhoneCam.exe`, `mobile/` Expo SDK 58 app with `minSdkVersion 26` and `phonecam-engine` stub module, `protocol/spec.md`, three CI workflows.

## Next
- M0 CI: core-tests, windows and android all green on `dev`; artifacts produced (Windows zip, release APK). The Android job failed once on a transient Gradle plugin download and passed on rerun.
- Merge the M0 PR, then start M1.
- M1: protocol and crypto core (C++ and Kotlin) with shared vectors.

## Open questions
- Windows CI pins no vcpkg baseline yet; add one if vcpkg updates break the build.
- Local sandbox has no Android SDK or Windows toolchain, so only the Linux core tests and `expo prebuild`/typecheck were run here; Gradle and MSVC builds are verified by CI only.
