# Progress

## Done
- **M0 (merged):** monorepo layout, licences, CMake/vcpkg skeleton, tray app stub, Expo SDK 58 app (minSdk 26) with `phonecam-engine` stub, three CI workflows.
- **M1 (in review):** protocol and crypto core.
  - C++ `windows/core`: `ICrypto` interface, HKDF-SHA256, frame writer/reader (incremental parser, size limits, strict seq), PC and phone handshake state machines.
  - Windows crypto backend `windows/platform/crypto` (BCrypt/CNG); the core tests run against it on `windows-latest` and against OpenSSL on Linux.
  - Kotlin `phonecam-engine` (`com.phonecam.engine.protocol`): the same on `javax.crypto`.
  - `protocol/tools/gen_vectors.py` generates `protocol/vectors/*.json` independently of both codebases (CI fails if they drift). `protocol/spec.md` now pins the details the overview left open.
  - Fuzz-style tests (random chunking, truncation, bit flips, garbage) in both suites.
  - Local results: C++ 28 test cases pass on Linux; Kotlin 24 tests pass on a host JVM against the same vectors.

## Next
- Confirm CI is green for M1 (Windows BCrypt backend and the Android Gradle unit-test task are only exercised in CI).
- M2: phone capture and encode (Camera2, CapsProbe, MediaCodec, AudioRecord, debug TCP server, Stream screen).

## Open questions
- Windows CI pins no vcpkg baseline yet; add one if vcpkg updates break the build.
- Wire detail I fixed in `protocol/spec.md` that the plan left open: every frame type (also ping/pong/control) carries `pts_us` first; HKDF output order is k_p2c, k_c2p, iv_p2c, iv_c2p. Say if you want either changed before M2 builds on it.
