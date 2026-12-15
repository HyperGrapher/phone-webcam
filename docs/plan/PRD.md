# PRD: PhoneCam

## 1. Summary

PhoneCam is a pair of apps:

- **PhoneCam for Android** (React Native + Expo, with a local Kotlin module) captures the phone camera and microphone, encodes video with the hardware H.264 encoder, and streams video, audio and control messages over an encrypted TCP connection on the local Wi-Fi.
- **PhoneCam for Windows** (C++20 Win32 tray app) receives the stream, decodes it, and exposes:
  - a virtual camera named **PhoneCam** that Zoom, Teams, Google Meet (Chrome/Edge), Discord, OBS, WhatsApp desktop and similar apps can select;
  - a microphone named **PhoneMic Output** (VB-CABLE, renamed) carrying the phone mic, the PC's own sound, or both mixed.

The Windows app can also feed the virtual camera from the **desktop**: a whole monitor, one window, or a region. The user picks the camera source and the mic source in the tray app.

## 2. Users and scope

- One user for now: the owner, on his own PC and phone. Not published to stores in v1.
- Target PC: **Windows 10** x64 (must work), Windows 11 (should work).
- Target phone: **Samsung Galaxy S7 Edge, Android 8.0 (API 26)**. Minimum Android version is 8.0.
- Network: same Wi-Fi/LAN. No internet relay, no accounts, no USB.

## 3. Goals

1. Select "PhoneCam" in Zoom and see the phone camera with under 150 ms added delay at 1080p30 on 5 GHz Wi-Fi.
2. Select "PhoneMic Output" in Zoom and be heard through the phone mic, in sync with the video.
3. Switch the camera to a monitor, a window or a region without the meeting app noticing a device change.
4. Send PC sound alone, or mixed with the phone mic, as the microphone.
5. Run light: Windows app under 20 MB RAM idle and a few percent CPU while streaming.
6. A dark, good-looking settings window built with plain Win32.

## 4. Non-goals for v1

- USB connection.
- iOS app.
- Windows 11 Media Foundation virtual camera (planned later).
- A custom signed audio driver (VB-CABLE is used instead).
- Phone camera picture-in-picture over the desktop (later option, see `decisions.md`).
- Internet/remote use, multiple phones at once, recording.

## 5. Functional requirements

### 5.1 Pairing and connection
- F1. The PC shows a QR code with a random 256-bit pairing key, a PC ID and a name. The phone scans it once and stores the key in Android Keystore-protected storage.
- F2. The phone listens on a TCP port; the PC connects. Discovery: PC sends a UDP broadcast; paired phones answer with name, port and phone ID. Manual IP:port entry as a fallback.
- F3. Every connection runs a key handshake (see `architecture.md`); anything that fails it is dropped.
- F4. The link reconnects automatically after Wi-Fi drops, phone screen lock, or PC sleep and resume.

### 5.2 Phone camera
- F5. Rear or front camera; resolution and frame rate chosen from what Camera2 and the H.264 encoder both report as supported (on the S7 Edge rear: 3840×2160@30, 1920×1080@30/60, 1280×720@30/60).
- F6. Controls on the phone and from the PC: tap to focus, focus lock, exposure compensation, zoom, torch, stabilisation on/off, mirror, bitrate auto/fixed.
- F7. Adaptive bitrate: lower the bitrate when the send queue grows; drop non-key frames rather than add delay.
- F8. Keyframe on request and every 2 seconds.

### 5.3 Phone mic
- F9. AudioRecord, source VOICE_COMMUNICATION, 48 kHz mono 16-bit PCM in 10 ms blocks; noise suppressor and echo canceller toggles where the device has them.
- F10. Mic mute on phone and PC.

### 5.4 Phone app behaviour
- F11. Streaming runs in a foreground service with a persistent notification showing that camera and/or mic is live, with a Stop action.
- F12. Screen-dim mode while streaming. Request the battery optimisation exemption with an explanation.
- F13. Temperature and battery shown on phone and PC; warn when the phone is hot.

### 5.5 Windows virtual camera
- F14. DirectShow source filter "PhoneCam" (fork of tshino/softcam), x64 and x86 builds, registered once by an elevated setup step.
- F15. Output format fixed in settings: 1920×1080 or 1280×720, 30 or 60 fps. All sources are scaled to it with fit (letterbox) or fill (crop).
- F16. When no source is active, the camera shows a dark "PhoneCam: no source" frame instead of freezing.

### 5.6 Desktop source
- F17. Monitor (DXGI Desktop Duplication), region of a monitor (Desktop Duplication, cropped, chosen by dragging a rectangle), single window (Windows.Graphics.Capture, picker list of top-level windows).
- F18. Cursor on/off; desktop frame rate 15 or 30 fps.
- F19. The tray app excludes its own windows from capture (`SetWindowDisplayAffinity(WDA_EXCLUDEFROMCAPTURE)` where available) and shows a red "desktop live" indicator.

### 5.7 Microphone output
- F20. Mic source modes: **Phone mic**, **PC sound**, **Both (mixed)**, with a volume slider per input and a soft limiter.
- F21. PC sound = WASAPI loopback of an output device the user picks. VB-CABLE endpoints are never offered for loopback.
- F22. Output = WASAPI render into "CABLE Input". If VB-CABLE is missing, show install guidance (link to vb-cable.com, user installs it).
- F23. First-run guide to rename the VB-CABLE recording endpoint to "PhoneMic Output" in Sound settings; detect the name at start and offer the guide again if it changed.
- F24. Echo warning when mode is PC sound or Both: tells the user to play the meeting on a different output device than the captured one.
- F25. A/V sync: audio is held to match video delay; a manual offset slider (−200..+200 ms).

### 5.8 Windows UI
- F26. Tray icon with menu: Camera source (Phone / Monitor N / Window… / Region…), Mic source (Phone / PC sound / Both), Mute mic, Pause camera, Settings, Quit.
- F27. Settings window: custom-drawn dark UI (Direct2D/DirectWrite), dark title bar, sidebar sections: Connection, Camera, Desktop, Audio, Output, About. Preview of the outgoing frame, level meters, stats (fps, bitrate, delay, dropped frames).
- F28. Global hotkeys (configurable): switch camera source, mute mic, pause camera.
- F29. Start at login option. Settings saved as JSON in `%APPDATA%\PhoneCam`.
- F30. Log file with rotation in `%LOCALAPPDATA%\PhoneCam\logs`.

## 6. Quality requirements

| Item | Target |
|---|---|
| Added glass-to-filter delay, phone 1080p30, 5 GHz | under 100 ms median, under 150 ms p95 |
| Audio-video offset after sync | within ±40 ms |
| Windows app RAM | under 20 MB idle, under 80 MB streaming |
| Windows app CPU | under 5% on a 4-core desktop CPU while streaming 1080p30 |
| Reconnect after Wi-Fi drop | within 3 s of the network returning |
| Long run | 60 min at 1080p30 without crash or growing delay (phone on charger) |

## 7. Acceptance

v1 is done when every check in `milestones.md` passes, including the owner's manual tests on his Windows 10 PC and Galaxy S7 Edge in Zoom, Google Meet (Chrome) and Discord.

## 8. Later

- Windows 11 Media Foundation virtual camera (MFCreateVirtualCamera) so MF-only apps see PhoneCam.
- Per-app audio exclusion on Windows 11 (process loopback).
- Phone camera picture-in-picture over the desktop source.
- Own signed virtual audio driver, if the app is ever published.
- USB.
