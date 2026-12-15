# Architecture

## 1. Repository layout

```
/
├─ android/                     plain Android project (Gradle Kotlin DSL, version catalog)
│  ├─ app/                      Compose UI: Home, Pair (QR scan), Stream, Settings; dark theme
│  ├─ engine/                   Android library module: capture, encode, audio, network, crypto, service
│  └─ settings.gradle.kts       minSdk 26, targetSdk/compileSdk current stable
├─ windows/
│  ├─ CMakeLists.txt, CMakePresets.json, vcpkg.json
│  ├─ core/        portable C++20: protocol, crypto interface, jitter buffer, mixer, A/V sync, settings (builds and tests on Linux)
│  ├─ platform/    Windows-only: net, BCrypt, MF decode, D3D11 video processor, capture, WASAPI
│  ├─ filter/      PhoneCam DirectShow filter (softcam fork), x64 and x86
│  ├─ app/         PhoneCam.exe: tray, settings window (Direct2D), hotkeys
│  └─ tools/       fake-phone (sends test pattern + tone), register-filter scripts
├─ protocol/       spec.md, test vectors (JSON + binary)
├─ docs/plan/      these files
└─ .github/workflows/  android.yml, windows.yml, core-tests.yml
```

## 2. Data flow

```
Phone: Camera2 ─► MediaCodec H.264 (Surface input) ─┐
       AudioRecord PCM 48k mono ───────────────────┼─► framer ─► AES-GCM ─► TCP server
       control (JSON) ◄────────────────────────────┘
PC:    TCP client ─► AES-GCM ─► deframer ─┬─► H.264 MFT (D3D11, low latency) ─► NV12 texture ─┐
                                          ├─► audio jitter buffer ─┐                          │
                                          └─► control             │                          │
       Desktop Duplication / WGC ─► BGRA texture ─────────────────┼──────────────► Source switch
                                                                  │                          │
       WASAPI loopback (chosen device) ─► resample 48k ─► Mixer ◄─┘                          ▼
                                          │                       D3D11 video processor: crop, scale, NV12/BGRA ─► RGB24 ─► softcam sender
                                          ▼                                                                         │
                                  WASAPI render ─► "CABLE Input"                             shared memory ─► PhoneCam filter in each app
                                          │
                                  apps record from "PhoneMic Output"
```

## 3. Wire protocol (v1)

All integers little-endian. One TCP connection. Phone is server (default port 47110), PC is client.

### 3.1 Handshake (plaintext, then keys)
1. PC → phone: `HELLO { magic "PCAM", version u16 = 1, pc_id[16], pc_nonce[32] }`
2. Phone → PC: `HELLO_ACK { magic, version, phone_id[16], phone_nonce[32], mac[32] }` where `mac = HMAC-SHA256(pair_key, "phone" || pc_nonce || phone_nonce)`
3. PC → phone: `AUTH { mac[32] }` where `mac = HMAC-SHA256(pair_key, "pc" || phone_nonce || pc_nonce)`
4. Both derive: `HKDF-SHA256(ikm = pair_key, salt = pc_nonce || phone_nonce, info = "phonecam v1")` → 32-byte `k_p2c`, 32-byte `k_c2p`, 4-byte `iv_p2c`, 4-byte `iv_c2p`.
5. Any failure closes the socket. Compare MACs in constant time.

### 3.2 Frames
```
u32 length            // bytes after this field
u8  type              // 1 video, 2 audio, 3 control, 4 ping, 5 pong
u8  flags             // bit0 keyframe, bit1 config (SPS/PPS)
u16 reserved
u64 seq               // per direction, starts at 0, never repeats
ciphertext[length - 12 - 16]
tag[16]
```
- Encryption: AES-256-GCM, nonce = `iv_dir(4) || seq(8)`, AAD = the 12 header bytes after `length`.
- Plaintext payload starts with `i64 pts_us` (phone monotonic clock, microseconds).
- Video: Annex-B access unit. SPS/PPS sent with every keyframe (`flags` bit1 also set).
- Audio: 480 samples s16le mono (10 ms at 48 kHz).
- Control: UTF-8 JSON, one object, `{"t": "<type>", ...}`. Types: `caps` (phone → PC: cameras, sizes, fps ranges, encoder limits), `config` (PC → phone: camera, size, fps, bitrate, mic on), `set` (single control: focus, zoom, torch, exposure, stabilisation, mirror), `keyframe`, `stats` (both ways: bitrate, fps, queue, temp, battery), `bye`.
- Ping/pong every 1 s carrying `pts_us` for RTT and clock offset estimate.
- Max frame size 4 MiB; larger closes the connection.

### 3.3 Discovery
UDP broadcast to port 47111: `"PCAM?" || pc_id[16]`. A phone that is paired with that pc_id and in "ready" state answers unicast `"PCAM!" || phone_id[16] || u16 port || name (UTF-8, ≤ 64 bytes)`. Unpaired phones stay silent.

### 3.4 Pairing QR
Text: `phonecam://pair?v=1&pc=<base64url pc_id>&k=<base64url key>&n=<url-encoded PC name>&h=<pc LAN IPs, comma>`. The phone stores pc_id and key; the PC stores the phone_id it learns on first connect.

`protocol/` holds the spec and test vectors (handshake transcript, a sample encrypted frame) used by both the Kotlin and C++ tests.

## 4. Android app (`android/app` + `android/engine`)

- **StreamService** (foreground, `foregroundServiceType="camera|microphone"`): owns capture, encoder, audio and the TCP server. Started only while the activity is visible.
- **CameraController** (Camera2): opens the chosen camera, one repeating request with two targets: encoder input Surface and an optional small preview Surface (a `SurfaceView` hosted in Compose with `AndroidView`). Applies controls from the UI or the PC.
- **VideoEncoder** (MediaCodec async mode): `video/avc`, `COLOR_FormatSurface`, profile Baseline (or Constrained Baseline), `KEY_I_FRAME_INTERVAL = 2`, bitrate mode CBR when supported else VBR, `setParameters(PARAMETER_KEY_VIDEO_BITRATE)` for adaptation, `PARAMETER_KEY_REQUEST_SYNC_FRAME` for keyframes.
- **AudioCapture**: AudioRecord VOICE_COMMUNICATION 48 kHz mono, NoiseSuppressor and AcousticEchoCanceler if available.
- **Transport**: ServerSocket on a worker thread, `TCP_NODELAY`, bounded send queue (video drops non-key frames first when queue > 150 ms; audio never dropped unless queue > 500 ms).
- **Crypto**: `javax.crypto` AES/GCM/NoPadding, HMAC-SHA256, HKDF implemented over HMAC (small, tested against vectors).
- **CapsProbe**: lists cameras, `StreamConfigurationMap` output sizes for `MediaCodec`/`SurfaceTexture`, AE target fps ranges, hardware level, and `MediaCodecInfo.VideoCapabilities` limits; only combinations both support are offered.
- Engine API (Kotlin): `start(config)`, `stop()`, `setControl(name, value)`, `caps()`, and `StateFlow`s for `state`, `stats`, `paired`. The UI binds to the service and collects these flows.
- UI: Jetpack Compose with Material 3, dark colour scheme matching the Windows app palette, Navigation Compose for Home, Pair, Stream and Settings, one `ViewModel` per screen.
- QR scanner: zxing-android-embedded (Apache-2.0) or CameraX + ZXing core; no Google Play services dependency.
- Pairing key storage: an AES key in Android Keystore wraps the pairing key; the wrapped key and settings live in DataStore.
- Dependencies stay small: AndroidX core, lifecycle, Compose BOM, Navigation Compose, DataStore, the QR library, kotlinx-serialization for control JSON, kotlinx-coroutines.

## 5. Windows components

### 5.1 `core` (portable, unit tested on Linux in CI)
Protocol framer/parser, handshake state machine (crypto behind an interface), jitter buffer, A/V sync clock, mixer (sum, gain, limiter), linear resampler for loopback rate conversion, settings model (JSON via nlohmann-json), ring buffers. Tests with doctest or GoogleTest; a Linux OpenSSL-backed crypto implementation for tests only.

### 5.2 `platform` (Windows)
- **Net**: Winsock TCP client, UDP discovery, reconnect with backoff.
- **Crypto**: BCrypt AES-GCM, HMAC-SHA256.
- **Decode**: Media Foundation H.264 decoder MFT with `MF_TRANSFORM_ASYNC` off, D3D11 device manager, `CODECAPI_AVLowLatencyMode = TRUE`, output NV12 textures. Software fallback if no hardware MFT.
- **Desktop capture**:
  - Monitor and region: `IDXGIOutputDuplication` on the adapter that owns the output; draw cursor from pointer shape when enabled; recreate on `DXGI_ERROR_ACCESS_LOST`.
  - Window: Windows.Graphics.Capture via C++/WinRT (`GraphicsCaptureItem` from `IGraphicsCaptureItemInterop::CreateForWindow`), `Direct3D11CaptureFramePool::CreateFreeThreaded`, `IsCursorCaptureEnabled` when available (Win10 2004+). The yellow border cannot be removed on Windows 10.
- **Video processor**: `ID3D11VideoProcessor` for crop, scale (fit/fill), colour conversion to BGRA; a small compute or CPU step packs BGRA to RGB24 for softcam. Staging texture readback once per output frame.
- **Audio**: WASAPI shared-mode loopback on the chosen render endpoint; WASAPI shared-mode render to "CABLE Input" with event callback; MMDevice enumeration and default-change notifications; endpoint friendly name read through `PKEY_Device_FriendlyName` to check the rename.

### 5.3 `filter` (softcam fork)
- Keep softcam's architecture: the filter DLL is loaded in each consumer process and reads frames from a named shared memory region written by `scSendFrame`.
- Changes: new CLSID and name "PhoneCam"; default "no source" frame when the sender is absent or stale for over 1 s; read the configured size and fps from shared memory so the tray app controls the format; build x64 and x86; `register.cmd` / `unregister.cmd` calling `regsvr32`.
- Keep the MIT licence notice.

### 5.4 `app` (PhoneCam.exe)
- Single instance (named mutex). Message-only window for tray and hotkeys.
- Threads: network+decode, desktop capture, video output (pacing at output fps), audio render (event driven), UI thread.
- Source switch is atomic at frame boundaries; the output thread always sends a frame at the configured fps (repeats the last one if the source is late, "no source" frame after 1 s).
- Settings window: one Direct2D HWND render target, DirectWrite text, custom controls (buttons, toggles, sliders, dropdowns, list, meters), keyboard focus and Tab order, DPI aware (Per-Monitor V2). Dark title bar with `DwmSetWindowAttribute(DWMWA_USE_IMMERSIVE_DARK_MODE)` (attribute 20, fallback 19 on older Windows 10). Dark tray menu through the undocumented uxtheme `SetPreferredAppMode` (ordinal 135) guarded by a build check, light menu otherwise.
- Palette: background #15171a, surface #1e2125, border #2c3036, text #e8eaed, muted #9aa0a6, accent #7ee0a8. Segoe UI Variable where present, Segoe UI otherwise.

## 6. A/V sync

- PC estimates phone clock offset from ping/pong (median of last 20).
- Video presentation delay = measured decode + processing; audio jitter buffer target = max(40 ms, video delay − audio path delay) + user offset.
- PC-sound path has no sync and goes straight to the mixer.

## 7. Build and CI

- `windows.yml`: `windows-latest`, MSVC, vcpkg manifest mode, build x64 app + x64/x86 filter, run core tests, upload a zip artifact.
- `android.yml`: `ubuntu-latest`, JDK 17, Gradle cache, `./gradlew test assembleRelease` in `android/`. Signs with the keystore from secrets (`ANDROID_KEYSTORE_BASE64`, `ANDROID_KEYSTORE_PASSWORD`, `ANDROID_KEY_ALIAS`, `ANDROID_KEY_PASSWORD`); builds unsigned debug APKs on PRs from forks or when secrets are missing. Uploads the APK as a workflow artifact, and on a `v*` tag attaches it to a GitHub Release.
- `core-tests.yml`: Linux build of `windows/core` with GCC/Clang and run tests; Kotlin unit tests for protocol and crypto against `protocol/` vectors.
- Claude Code Web cannot run Windows or the phone. Every Windows or Android change must compile in CI; behaviour on real devices is checked by the owner using the manual checks in `milestones.md`.
