# Progress

## Done
- **M0 (merged):** monorepo layout, licences, CMake/vcpkg skeleton, tray app stub, Expo SDK 58 app (minSdk 26) with `phonecam-engine` stub, three CI workflows.
- **M1 (merged):** protocol and crypto core.
  - C++ `windows/core`: `ICrypto` interface, HKDF-SHA256, frame writer/reader (incremental parser, size limits, strict seq), PC and phone handshake state machines.
  - Windows crypto backend `windows/platform/crypto` (BCrypt/CNG); the core tests run against it on `windows-latest` and against OpenSSL on Linux.
  - Kotlin `phonecam-engine` (`com.phonecam.engine.protocol`): the same on `javax.crypto`.
  - `protocol/tools/gen_vectors.py` generates `protocol/vectors/*.json` independently of both codebases (CI fails if they drift). `protocol/spec.md` now pins the details the overview left open.
  - Fuzz-style tests (random chunking, truncation, bit flips, garbage) in both suites.
  - Local results: C++ 28 test cases pass on Linux; Kotlin 24 tests pass on a host JVM against the same vectors.

- **M2 (in review):** phone capture and encode, in `phonecam-engine` (Kotlin) plus the Stream screen.
  - `CapsProbe` + pure `CapsLogic`: camera sizes x AE fps ranges x min frame duration x `VideoCapabilities` (hardware AVC encoder preferred); only combinations both sides report are offered.
  - `CameraController` (Camera2, TEMPLATE_RECORD, encoder + preview targets), `VideoEncoder` (H.264 Baseline, Surface input, CBR else VBR, 2 s keyframes, SPS/PPS prepended to keyframes), `AudioCapture` (VOICE_COMMUNICATION 48 kHz mono, 10 ms blocks, NS/AEC optional).
  - `StreamServer` on TCP 47110 with the bounded `OutQueue` (video non-key dropped past 150 ms then wait for a keyframe, audio dropped only past 500 ms). **Debug plaintext framing only**, behind a default-off developer switch, until M5; documented in `protocol/spec.md`.
  - Stream screen: live preview, camera and quality pickers from caps, mic switch, start/stop, stats; streaming stops when the screen closes.
  - `protocol/tools/debug_receiver.py`: PC-side check tool that connects, prints fps/Mbps and can dump `video.h264` / `audio.wav`.
  - 40 Android unit tests pass locally with the real Gradle task (I installed an Android SDK in my sandbox, so this milestone compiled locally too).

## Next
- Confirm M2 CI is green; owner runs the M2 checks on the S7 Edge.
- M3: PC receive, decode, preview (`tools/fake-phone`, Winsock client, MF decode, D3D11 preview).

## Open questions
- Windows CI pins no vcpkg baseline yet; add one if vcpkg updates break the build.
- Not testable here and a likely source of device surprises: the S7 Edge encoder might reject an explicit Baseline profile (code retries without it), and 1080p60 / 4K30 are offered only if Camera2 and the encoder both report them.
- Foreground service, battery exemption, dimming and adaptive bitrate are M9; for now keep the screen on and the app in the foreground during the 10-minute check.
