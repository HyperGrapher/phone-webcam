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

- **Switch to plain Kotlin + Compose (in review, on `dev`):** `mobile/` (React Native + Expo) is gone; the app is now `android/` (Gradle Kotlin DSL, version catalog, AGP 9.5.3, Kotlin 2.4.21, Compose BOM 2026.12.00, Gradle 9.9.4).
  - `android/engine` (library): the Kotlin files moved with `git mv`; the Expo module and view were replaced by `PhoneCamEngine` (`caps()`, `start()`, `stop()`, `setControl()`, `StateFlow`s for state and stats, preview-surface hook) and a real foreground `StreamService` (notification with Stop, `camera|microphone` type with an API 29 check, partial wake lock). The capture session is rebuilt when the preview surface appears or disappears.
  - `android/app`: Compose + Material 3 dark theme, Navigation Compose, one ViewModel per screen: Home, Stream (preview in a `SurfaceView`, camera/quality pickers, mic switch, debug switch, permission explanations, stats), Settings (camera and encoder diagnostics with a Copy button).
  - CI `android.yml`: JDK 17, Gradle cache, `./gradlew test lint`, then `assembleRelease` signed from the four secrets or `assembleDebug` without them; APK artifact on every run; GitHub Release on `v*` tags.
  - Release APK is 1.2 MB unsigned (the Expo one was about 36 MB). 41 JVM tests pass; `lintRelease` and `assembleRelease` pass locally.
  - Left for later milestones: QR Pair screen, Keystore + DataStore key storage (M5, no PC pairing UI exists yet); screen-dim, battery exemption request, camera controls (M9).

## Next
- Owner installs the new APK and checks it; sends the diagnostics text (Settings, Copy) so we can see why 60 fps and 2160p are not offered.
- M3: PC receive, decode, preview (`tools/fake-phone`, Winsock client, MF decode, D3D11 preview).

## Open questions
- Windows CI pins no vcpkg baseline yet; add one if vcpkg updates break the build.
- Not testable here and a likely source of device surprises: the S7 Edge encoder might reject an explicit Baseline profile (code retries without it), and 1080p60 / 4K30 are offered only if Camera2 and the encoder both report them.
- Battery exemption, dimming and adaptive bitrate are M9. The foreground service now exists, so streaming continues when you leave the Stream screen; use the notification's Stop.
- `targetSdk` is 36 while `compileSdk` is 37.1 (a dependency requires it): I did not opt in to Android 17 runtime behaviour changes that cannot be tested here.
- Control JSON still uses the built-in `org.json`, not kotlinx-serialization, to keep behaviour identical and the dependency list short.

## Survey before the Kotlin + Compose switch (15 Dec 2026)
The app reached **M2** (PR open, owner tested the APK on the S7 Edge: stream starts, 30 fps, about 3.3 Mbps, queue 0 ms, dropped 0, with the PC app running; modes listed were 1440p30, 1080p30 in 1920x1080 and 1440x1080, 720p30, 480p30; no 60 fps and no 2160p modes appeared, so the switch adds a diagnostics view to find out why).

| Piece | Where it lives | Fate |
|---|---|---|
| Kotlin engine: `CapsProbe`, `CapsLogic`, `CameraController`, `VideoEncoder`, `AudioCapture`, `StreamEngine`, `net/*` (`StreamServer`, `OutQueue`, `PlainFraming`), `protocol/*` (crypto, frames, handshake) | `mobile/modules/phonecam-engine/android/src/main/java/com/phonecam/engine` | `git mv` to `android/engine` |
| Expo glue: `PhoneCamEngineModule.kt` (Module, events, promises, Records), `PreviewView.kt` (ExpoView + TextureView) | same dir | replaced by a plain Kotlin API (`StateFlow`s) and a `SurfaceView` in Compose |
| JS screens: Home (`app/index.tsx`), Stream (`app/stream.tsx`: preview, camera and quality pickers, mic switch, debug-plaintext switch, start/stop, stats) | `mobile/app` | rebuilt in Compose |
| JS wrapper `index.ts`, `app.config.ts`, Expo plugins (`expo-router`, `expo-build-properties`, `expo-system-ui`), permissions (CAMERA, RECORD_AUDIO) | `mobile/` | removed; permissions move to the manifest |
| Unit tests: 40 (caps logic, plain framing, send queue, protocol vectors, fuzz) | `.../src/test` | `git mv`, run as JVM tests; vectors from `protocol/vectors` |
| `android.yml` (Node, `expo prebuild`, Gradle, APK) | `.github/workflows` | rewritten |

Not present in the JS app, although the new prompt expects them: **Pair** (QR) and **Settings** screens, the foreground service, Keystore/DataStore pairing storage. Pairing and encryption are milestone M5 and the PC-side pairing UI does not exist yet, so owner checks 4 and 5 of the switch prompt cannot be run yet. I build what exists plus the foreground service and notification now, a Settings screen with diagnostics, and leave the QR scanner and key storage to M5 (see the PR).
