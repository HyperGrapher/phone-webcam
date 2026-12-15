# Decisions

Made with the owner on 15 December 2026. Change only with his agreement.

| # | Decision | Why |
|---|---|---|
| D1 | Windows target is Windows 10 x64 first; Windows 11 must also work. | His PC runs Windows 10. |
| D2 | Virtual camera = DirectShow source filter forked from tshino/softcam (MIT), x64 and x86. | Only user-mode camera that works on Windows 10. Zoom, Chrome/Edge, Discord, OBS, Teams read DirectShow. MF-only apps (Windows Camera, Settings) will not see it; accepted. |
| D3 | Windows 11 MF virtual camera is a later option. | Not usable on his PC. |
| D4 | Virtual mic = VB-CABLE, installed by the user, renamed once to "PhoneMic Output". | Every virtual mic needs a kernel driver; signing one needs an EV certificate and Microsoft attestation. Personal use makes VB-CABLE fine. Apps may show "PhoneMic Output (VB-Audio Virtual Cable)". |
| D5 | Android minimum 8.0 (API 26); test phone Galaxy S7 Edge. | His phone. Compose and current AndroidX support it. |
| D6 | Audio sent as raw PCM 48 kHz mono s16. | No MediaCodec Opus encoder before Android 10; PCM is only 0.77 Mbps. |
| D7 | H.264 Baseline, hardware encoder, Surface input. | No B-frames without the API 29 key; lowest latency. |
| D8 | Android app is plain Kotlin with a Jetpack Compose UI; no React Native or Expo. Changed 15 Dec 2026 (was Expo + local Kotlin module). | The engine was Kotlin anyway. Plain Kotlin gives faster CI builds, a smaller APK, no JS engine running beside the camera on an old phone, and one language to debug. |
| D9 | Transport: one TCP connection, custom framing, phone listens and PC connects. | Simple; no firewall rule on Windows. |
| D10 | Security: QR pre-shared key + HMAC handshake + HKDF + AES-256-GCM, no TLS. | Android 8 lacks TLS 1.3; avoids certificate handling; built-in crypto on both sides. |
| D11 | Quality picker shows only combinations the phone reports; default 1080p30. Camera output fixed to 1080p or 720p at 30/60 fps. | "Whatever it supports, but selectable." |
| D12 | No USB. | His answer. |
| D13 | Windows app: C++20 Win32 tray, custom-drawn dark UI with Direct2D/DirectWrite. No FLTK, no WinUI. | Lightest; he asked for plain Win32 with good dark styling. |
| D14 | Desktop sources: monitor and region via DXGI Desktop Duplication; window via Windows.Graphics.Capture. | No capture border for monitor/region on Windows 10; WGC is the only good window capture (border shows on Windows 10). |
| D15 | Mic modes: phone mic, PC sound, or both mixed. PC sound = loopback of a chosen output device. | His answer. Per-process exclusion needs Windows 11. |
| D16 | Phone camera picture-in-picture over the desktop: not in v1. | He did not ask for it; easy later because the video processor already composes frames. |
| D17 | Repo is a monorepo: `android/`, `windows/`, `protocol/`, `docs/`. | One place for protocol changes. |
| D18 | Personal use, sideloaded APK and a zip/installer for Windows; no store release in v1. | "For me for now." |
