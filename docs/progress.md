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

- **M2 (merged):** phone capture and encode, in `phonecam-engine` (Kotlin) plus the Stream screen.
  - `CapsProbe` + pure `CapsLogic`: camera sizes x AE fps ranges x min frame duration x `VideoCapabilities` (hardware AVC encoder preferred); only combinations both sides report are offered.
  - `CameraController` (Camera2, TEMPLATE_RECORD, encoder + preview targets), `VideoEncoder` (H.264 Baseline, Surface input, CBR else VBR, 2 s keyframes, SPS/PPS prepended to keyframes), `AudioCapture` (VOICE_COMMUNICATION 48 kHz mono, 10 ms blocks, NS/AEC optional).
  - `StreamServer` on TCP 47110 with the bounded `OutQueue` (video non-key dropped past 150 ms then wait for a keyframe, audio dropped only past 500 ms). **Debug plaintext framing only**, behind a default-off developer switch, until M5; documented in `protocol/spec.md`.
  - Stream screen: live preview, camera and quality pickers from caps, mic switch, start/stop, stats; streaming stops when the screen closes.
  - `protocol/tools/debug_receiver.py`: PC-side check tool that connects, prints fps/Mbps and can dump `video.h264` / `audio.wav`.
  - 40 Android unit tests pass locally with the real Gradle task (I installed an Android SDK in my sandbox, so this milestone compiled locally too).

- **Switch to plain Kotlin + Compose (merged):** `mobile/` (React Native + Expo) is gone; the app is now `android/` (Gradle Kotlin DSL, version catalog, AGP 9.5.3, Kotlin 2.4.21, Compose BOM 2026.12.00, Gradle 9.9.4).
  - `android/engine` (library): the Kotlin files moved with `git mv`; the Expo module and view were replaced by `PhoneCamEngine` (`caps()`, `start()`, `stop()`, `setControl()`, `StateFlow`s for state and stats, preview-surface hook) and a real foreground `StreamService` (notification with Stop, `camera|microphone` type with an API 29 check, partial wake lock). The capture session is rebuilt when the preview surface appears or disappears.
  - `android/app`: Compose + Material 3 dark theme, Navigation Compose, one ViewModel per screen: Home, Stream (preview in a `SurfaceView`, camera/quality pickers, mic switch, debug switch, permission explanations, stats), Settings (camera and encoder diagnostics with a Copy button).
  - CI `android.yml`: JDK 17, Gradle cache, `./gradlew test lint`, then `assembleRelease` signed from the four secrets or `assembleDebug` without them; APK artifact on every run; GitHub Release on `v*` tags.
  - Release APK is 1.2 MB unsigned (the Expo one was about 36 MB). 41 JVM tests pass; `lintRelease` and `assembleRelease` pass locally.
  - Left for later milestones: QR Pair screen, Keystore + DataStore key storage (M5, no PC pairing UI exists yet); screen-dim, battery exemption request, camera controls (M9).

- **M3 (merged; owner tested on the S7 Edge):** PC receive, decode, preview.
  - `windows/core` (tested on Linux, 42 cases): `PlainFrameReader/Writer` (debug plaintext framing), `ClockSync` (phone clock offset from ping/pong, median of 20, ignores slow replies), `RateMeter`/`WindowStat` for the overlay, `AuQueue` (bounded; when the decoder falls behind it drops everything, waits for a keyframe and asks the phone for one), CPU `nv12_to_bgra` (software fallback), `parse_caps`.
  - `windows/platform` (Windows only, compiled by CI): Winsock `TcpSocket`; `PhoneLink` (own thread: connect/retry, keyframe request, 1 s ping, parses frames, all socket I/O on one thread); `H264Decoder` (Media Foundation `CLSID_CMSH264DecoderMFT`, low latency, D3D11-aware so it decodes on the GPU, software fallback uploads BGRA); `PreviewRenderer` (flip-model swap chain, `ID3D11VideoProcessor` scales and converts into the back buffer with letterboxing, Direct2D/DirectWrite stats overlay).
  - `windows/app`: tray item "Debug: show phone preview..." opens an IP dialog (last IP remembered in `HKCU\Software\PhoneCam`); `PhoneCam.exe --phone IP` skips the dialog. One worker thread owns the window, the D3D device, the decoder and the renderer.
  - Overlay: requested mode, received fps and Mbit/s, shown fps, dropped access units, **receive to screen** delay (PC only, reliable) and **encoder to screen** delay (needs the clock offset; excludes camera exposure and encode time).
  - Phone: the `pong` body now carries the phone clock (spec updated) so the PC can estimate the offset.
  - `windows/tools/fake-phone/fake_phone.py`: a fake phone for developing without the real one (needs `ffmpeg`): 1280x720 test pattern with a burned-in millisecond clock plus a 1 kHz tone, over the plaintext protocol. Checked here against `debug_receiver.py` (30 fps, keyframes every 2 s, decodes in ffprobe, picture checked by eye).
  - Not run anywhere but CI's compiler: every Windows file compiled with MinGW syntax checks here and with MSVC in CI; no Windows machine was available to run the preview.

- **M4 (merged; owner tested on an online camera test site):** PhoneCam virtual camera. (Windows camera privacy setting must be on, and Chrome restarted once.)
  - `windows/filter`: fork of tshino/softcam (commit a483180, licence kept in `LICENSE-softcam`) plus Microsoft's DirectShow base classes unchanged. New CLSID and name "PhoneCam", shared objects `PhoneCam/...`. Standalone CMake project, built for x64 and x86 without vcpkg, static CRT.
  - Changes from softcam: the camera exists without the tray app and then shows a built-in "PHONECAM / NO SOURCE" picture (also after 1 s without frames); preferred format comes from shared memory (default 1280x720 @30), a few standard sizes are offered and the filter scales with letterboxing if an app picks another one; a new frame is delivered as soon as it arrives and repeated if late; open security descriptor on the shared objects for sandboxed hosts; the filter releases the shared memory when the sender closes or dies; no sender DLL exports.
  - `windows/core` (Linux-tested, 46 cases): `compose_dib` (flip, pad, letterbox) and `render_no_source` (5x7 bitmap font, no GDI).
  - App: `PhoneSession` replaces the preview-only session. It decodes, converts on the GPU (video processor scales to the camera size, readback, BGRA to BGR24) and writes to the shared memory at most at the camera fps, repeats the last picture if the phone is late, stops after 1 s without one, and skips the work when no app has the camera open. Closing the preview window only hides it; tray menu: Connect to phone / Show phone preview / Disconnect phone / Quit. `--out 1920x1080` changes the camera size.
  - `register.cmd` / `unregister.cmd` (ask for administrator rights, register x64 and x86). `PhoneCamTestSender.exe` feeds a test pattern without a phone.
  - **CI now tests the camera for real** on `windows-latest`: it registers the x64 filter, checks DirectShow lists "PhoneCam", captures with ffmpeg through DirectShow with no sender (no-source picture), with the test sender (colour bars, right way up) and at 640x480 (scaled). The pictures are in the `virtual-camera-e2e` artifact.
  - Not tested anywhere: the phone to camera path in the app (GPU converter and output), and any real application (Zoom, Meet in Chrome, Discord, OBS), x86 loading.

- **M5 (merged; owner tested):** pairing, discovery, encryption. The debug plaintext mode is gone everywhere.
  - Protocol (`protocol/spec.md`, `protocol/vectors/pairing.json`): QR text `phonecam://pair?v=1&pc&k&n&h`, UDP discovery on 47111 (`PCAM?` + pc_id, `PCAM!` + phone_id + port + name), one PC at a time with the newest authenticated connection replacing the old one, 5 s liveness both ways.
  - Phone (`android/engine`, 47 JVM tests): `PairingQr` parser, `PairingStore` (pairing key wrapped by an Android Keystore AES-GCM key; the blob lives in private SharedPreferences, which avoids a DataStore dependency), `DiscoveryResponder` (answers only the paired PC; holds a Wi-Fi multicast lock), `StreamServer` rewritten (per-connection thread, PhoneHandshake with the paired pc_id, encrypted frames, idle timeout, replace-on-reconnect; tested with a Kotlin PC client over real loopback sockets: wrong key, wrong PC, tampering, silence, replacement). Not paired = the stream refuses to start. UI: Pair screen (zxing QR scanner plus a paste field), pairing status on Home, "Forget pairing" in Settings, debug switch removed.
  - PC core (`windows/core`, Linux-tested, 51 cases): base64url/percent/hex, pairing URI and discovery packets (vectors shared with Kotlin), `Settings` JSON model, and `PcChannel`, the socket-free PC side of a connection (handshake and frames, byte-split and leftover handling, wrong key / wrong phone / tampering). Plain framing deleted.
  - PC platform (compiled and, for the shared parts, tested by Windows CI): DPAPI + `BCryptGenRandom`, adapter enumeration for the QR and per-subnet broadcasts, UDP discovery client, `PhoneLink` rewritten (last address first with 0.8 s timeout, then discovery, about one attempt a second, ping every second, 5 s silence limit, reasons for failure).
  - PC app: first run shows no connection until "Pair phone..." (draws the QR with nayuki qrcodegen, MIT, vendored; status line updates when the phone connects). Settings in `%APPDATA%\PhoneCam\settings.json` (key only as a DPAPI blob). When paired, PhoneCam starts searching at launch with the preview hidden. Tray menu: status line, Pair phone / Pair a new phone, Forget pairing, Show phone preview, Connect by IP address (manual fallback), Search automatically, Quit; the tray tooltip shows the status.
  - `fake_phone.py` now speaks the encrypted protocol and answers discovery (`--qr` takes the pairing text); `phonecam_proto.py` checked against all vectors; end-to-end Python test over loopback runs in CI.
  - Not tested anywhere: the Windows app on a real PC (pair window drawing, tray, DPAPI file), discovery on a real LAN, the S7 Edge pairing UI, Wi-Fi off/on timing.

- **Releases (merged):** `release.yml` replaces the separate PR/dev triggers of `android.yml` and `windows.yml` (now reusable workflows). A pull request to master publishes a pre-release `dev-pr-N` (replaced on every push, deleted when the PR closes); a push to master publishes `v<VERSION>.<n>` (`VERSION` file holds `0.0`; bump it to start a new 0.x line). Assets: a bare `.apk` and one Windows zip (the Actions artifact holds plain files, so nothing is a zip inside a zip). Without signing secrets the APK is debug-signed and the release notes say so.

- **M6 (merged; owner will test later):** phone microphone to "PhoneMic Output".
  - Core (Linux-tested, 58 cases): `AudioJitterBuffer` (primes to a target delay, silence on underrun then re-prime, trims excess back to the target so clock drift cannot grow the delay, bounded queue), `audio_target_ms` (lip-sync estimate: measured video path + camera hand-off + a phone-side estimate - audio output path + the user's offset, clamped 40..400 ms), `classify_mic_setup` (VB-CABLE missing / needs rename / ready from endpoint names), `audio_offset_ms` in settings.json.
  - Platform: MMDevice endpoint listing, `WasapiRender` (shared mode, event driven, 48 kHz mono s16 with Windows converting to the cable's format, MMCSS "Pro Audio", detects a removed device and is reopened).
  - App: audio frames go from `PhoneLink` into the jitter buffer and out to "CABLE Input"; the session retries opening the cable every 3 s, so installing or renaming it while running works. Tray menu: a microphone status line, "Set up microphone..." (step-by-step guide that opens the VB-CABLE download page or the Recording tab of Windows sound settings), and "Lip sync correction" (+10 / -10 ms / reset, saved). The preview overlay has a microphone line (delay, underruns, trimmed).
  - Not tested anywhere: WASAPI on a real machine (CI has no audio device), VB-CABLE, and the lip-sync constants. The phone-side camera latency is an estimate (`kPhoneVideoExtraLatencyMs = 40`); the owner's correction setting is the way to tune it.

- **M7 (merged; owner tested, all good):** desktop as the camera picture.
  - Core (Linux-tested, 62 cases): `layout.h` (`place_frame` fit/fill with even sizes, `region_on_monitor` turns a dragged rectangle into monitor + local rectangle), desktop settings in `settings.json` (`source` phone/monitor/region, monitor, region, cursor, fit/fill, 15/30 fps; windows are never remembered).
  - Platform: DXGI Desktop Duplication (`DesktopCapture`, cursor drawn with GDI onto a GDI-compatible copy, reopens after access loss), Windows.Graphics.Capture for windows (`WindowCapture`, C++/WinRT, needs Windows 10 1903), monitor and window lists, `SetWindowDisplayAffinity(WDA_EXCLUDEFROMCAPTURE)` helper. The video processor now honours fit/fill.
  - App: the session runs with or without a pairing. Desktop frames use the same convert/scale/camera-output path as phone frames, so the camera size never changes and apps do not notice a switch. Phone video is dropped while the desktop is the source and a keyframe is requested when switching back. Tray menu "Camera source": Phone, Monitor N, Screen region..., Window list; options: pointer, fit/fill, 15/30 fps. Hotkey Ctrl+Alt+P toggles phone and the last desktop source. Red tray icon and a red "DESKTOP LIVE" label (top centre of the captured monitor, click-through) while the desktop is live. PhoneCam's own windows (preview, region picker, pair window with the QR, the label) are excluded from capture.
  - Limits: Desktop Duplication works only for monitors on the same graphics adapter as the one PhoneCam renders on (a monitor on another GPU gives a message). Window capture draws a yellow border on Windows 10. Capture exclusion and the label need Windows 10 2004; before that the label is not shown (tray icon only) and PhoneCam windows may appear. Protected (DRM) video is black.
  - Not tested anywhere: everything at runtime (CI compiles it; the WinRT window capture was only compiled by MSVC in CI).

- **M7 follow-ups (in review):**
  - **Command menu** (Ctrl+Win+Alt+P, again or Esc closes): a dark centred palette on the monitor with the mouse. Type to search, Up/Down + Enter, 1-9 for the first nine rows, click. Commands: phone camera, each monitor, screen region, every capturable window, stop all streams, pointer / fit-fill / 15-30 fps, show phone preview, lip-sync +/-10 ms, quit. Hidden from capture. Search logic is `core/command_filter` (Linux-tested, 64 cases).
  - **Stop all streams:** new source "Off" (tray: Camera source > Stop all streams, or the palette). The phone link is stopped (the phone sees a disconnect and the PC stops searching), the sound stops, desktop capture stops, and the camera shows "no source" after 1 s. Choosing any source again restarts the search for the phone. Not remembered across restarts.
  - **Desktop without the phone:** already worked since M7 (the session runs unpaired or with the phone absent); confirmed and unchanged.
  - **Flicker of "DESKTOP LIVE":** the label was destroyed and recreated on every 500 ms poll, and again on any transient capture error. It now stays; it only moves when the target monitor changes (and for a window source it sits on the monitor holding the window). If capture exclusion is unavailable it is never shown (the tray icon still turns red).

## Next
- Owner runs the M7 checks (PR description) and the pending M6 checks. Then M8 (PC sound and mixer).

## Open questions
- M3 on the S7 Edge: at 1440x1080 the preview showed 17 fps while 30 fps arrived (delay avg 39 ms, max 111 ms). Only the newest decoded picture of a batch is shown, so this may be batching; unmeasured: decode and render time. Worth adding timings to the overlay if it shows up in the camera path too.
- Windows CI pins no vcpkg baseline yet; add one if vcpkg updates break the build.
- 60 fps and 2160p: the owner's diagnostics show the S7 Edge camera exposes no AE range above 30 and no 3840x2160 size, so it is correct that they are not offered; closed.
- Not testable here and a likely source of device surprises: the S7 Edge encoder might reject an explicit Baseline profile (code retries without it), and 1080p60 / 4K30 are offered only if Camera2 and the encoder both report them.
- The phone only listens (and answers discovery) while its stream is running, so after both restart the user still taps Start streaming on the phone; the PC then connects by itself. Starting the listener without the camera (so the PC can wake it) would be a later improvement; decide with the owner.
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
