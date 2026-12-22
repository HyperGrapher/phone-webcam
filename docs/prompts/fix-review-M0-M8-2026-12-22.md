# Fix prompt: review M0 to M8 (2026-12-22)

Paste this into Claude Code Web on the `phone-webcam` repo.

---

Read `docs/reviews/review-M0-M8-2026-12-22.md` first. It lists every finding with an id (C-1, H-1, M-1, L-1 ...) and file:line for commit `2d7a755`; lines may have moved, so find the code by its description. Fix the findings in the order below.

Rules:
- Work on a new branch `fix/review-M0-M8-2026-12-22` from `master` and open one PR to `master`. Commit after each numbered step, with the finding ids in the commit message (for example `C-1: bound shared-memory copies`).
- Don't change the wire protocol (handshake MACs, frame format) in this PR; M-7 waits for the owner's decision. Don't change which key signs which build (part of M-27) either; only narrow where the secrets are visible.
- Keep the softcam and DirectShow baseclasses licence rules in `windows/filter/README.md`; don't edit files under `windows/filter/baseclasses`.
- Every behaviour change in `windows/core` or `android/engine` gets a unit test. Keep CI green (`core-tests`, `windows`, `android`).
- Update `docs/progress.md` with a short "Review fixes (M0-M8)" entry, and in the PR description list the owner checks from step 9 and anything you could not fix, with the reason.

## 1. Shared memory and the virtual camera (C-1, H-6, H-7, M-10 to M-13, L-10 to L-13)
- C-1: in `FrameBuffer`, keep the sender's own width/height/offset in the object; `write()` uses only those. On the receiver (`snapshot`, `transferToDIB`, `peekFormat`), under the lock, re-check `kMinDim <= w,h <= kMaxDim` and `image_offset + 3*w*h <= mapping size` on every call and return "no frame" if it fails. Cap the filter's `m_src` allocation at `kMaxDim` and catch `std::bad_alloc`.
- C-1: replace the SDDL in `Misc.cpp` with full access for the current user (build the SID string at runtime with `GetTokenInformation(TokenUser)`) and SYSTEM, read-only (`GR`, plus `SYNCHRONIZE`) on the mapping for app containers, restricted app containers and low integrity, and `SYNCHRONIZE | MUTEX_MODIFY_STATE` on the mutex for them. Because the filter must still register as a receiver, move any receiver-written fields into a second small mapping the filter may write, or confirm by test that the filter writes nothing else to the main header. CI's ffmpeg capture test must still pass; add a check that a low-integrity process (`icacls`-lowered copy of the test sender or a small test exe started with a low-IL token) cannot open the mapping for write.
- H-6: in `FrameBuffer::create`, under the mutex, refuse when the header says active and the sender heartbeat changed within the watchdog timeout; store the owner PID in the header and clear "active" in `DeleteCamera` only if it is ours. Give the too-small-mapping case its own error text ("Close all video apps once, then start PhoneCam again"). Make `PhoneCam.exe` single-instance with a named mutex; a second launch shows the first one's tray menu or a short message.
- H-7: `DecideBufferSize` uses `dib_size(w, abs(h))`; `validRgb24` accepts `biSizeImage == 0` or `>= dib_size`, rejects smaller.
- M-10: `GetFormat` returns a copy of the connected `m_mt` when connected; `SetFormat` stores `AvgTimePerFrame` (clamp 1..120 fps), returns `VFW_E_WRONG_STATE` when connected unless `QueryAccept` passes (then reconnect), and after `SetFormat` `GetStreamCaps` offers only that format.
- M-11: accept negative `biHeight`; copy rows top-down without the flip in that case.
- M-12: stamp samples with the filter's reference clock time minus `m_tStart` (fall back to the current clock when there is no reference clock).
- M-13: `FrameBuffer::open/create` fail when the mutex handle is null; the filter waits at most 100 ms for the mutex and skips the frame on timeout.
- L-10: replace the 1 ms spin with a named auto-reset "new frame" event that the sender sets after each write (same security rules as C-1), waited on with the frame interval as timeout.
- L-11: open the frame buffer lazily when the pin starts streaming, not in the filter constructor.
- L-12: cap the preferred size from the sender at `kMaxDim`.
- L-13: roll back the COM registration if `RegisterFilter` fails, and continue unregistering the category entry when the COM step fails.

## 2. Install and diagnostics (M-17, plus the Dec 15 items that never landed)
- `register.cmd`: detect admin with `fltmc >nul 2>&1` and pass an `elevated` argument to stop relaunch loops; refuse to run from under `%TEMP%` ("Unzip the whole folder first, then run register.cmd from there."); copy the x64 DLL to `%ProgramFiles%\PhoneCam\filter\x64\` and the x86 DLL to `%ProgramFiles(x86)%\PhoneCam\filter\x86\`, register from there; verify with `reg query ... /reg:64` and `/reg:32` that the CLSID's `InprocServer32` exists and the PhoneCam instance is in the video input category; end with "Fully close and reopen browsers and video apps (Chrome and Edge keep their camera list until restarted)". Pass the path to PowerShell with `-ArgumentList` so an apostrophe in the folder name works. Must work from `C:\Users\x\Downloads\PhoneCam (1)\PhoneCam`.
- `unregister.cmd`: unregister both, delete the Program Files copies, and on "file in use" tell the user to close video apps and run it again.
- `dllmain.cpp`: write `HKCR\CLSID\{clsid}` (default "PhoneCam") and `InprocServer32` (default = full path from `GetModuleFileNameW`, `ThreadingModel = Both`) with `RegSetValueExW` yourself, then call `IFilterMapper2::RegisterFilter` for the video input category. Unregister mirrors it.
- New `windows/tools/camera-check` (`PhoneCamCheck.exe`, x64 and x86, standalone CMake, static CRT, no vcpkg): list devices in the video input category, print the registered DLL path and whether it exists, bind PhoneCam and print its caps, pull 10 frames through a minimal renderer and report "no source" or "live", save one BMP. Exit code 0 only if all pass. Ship x64 in the zip root and x86 under `tools\x86\`.
- Tray: replace the grey "Camera source" title line with a status line "Camera: installed" / "Camera: NOT installed - run register.cmd" (registry check), and add "Check camera..." that runs the same checks and shows the result with the browser-restart hint.

## 3. App threading and robustness (H-2, H-3, H-4, H-5, M-1, M-8, L-1, L-3, L-6, L-8)
- H-2: add a `generation` counter to `SourceSpec`; the worker copies the generation it applied into `SourceStatus`; `PollSource` only treats a status as a fallback when its generation equals the latest request's. Add a "fell back to phone" reason so the tray says why.
- H-3: after any failed D3D or MF call, and once a second, check `GetDeviceRemovedReason()`. On removal rebuild device, decoder, converter, desktop/window capture and renderer inside the worker, keep the camera shared memory open and request a keyframe. A failed `present()` only hides the preview; it never ends the worker. If a rebuild fails three times, show the reason in the tray status and retry every 5 s.
- H-4: make the tray owner a hidden top-level window (not `HWND_MESSAGE`); handle `RegisterWindowMessageW(L"TaskbarCreated")` by re-adding the icon; if `NIM_ADD` fails, retry every 2 s until it succeeds.
- H-5: set `SO_SNDTIMEO` (2000 ms) on the connected socket in `TcpSocket`; a send timeout ends the link with the reason "phone stopped reading". `PhoneLink::stop()` must return within 3 s in every state; add a fake-phone test that connects and never reads.
- M-1: `PhoneSession::stop()` sets an atomic flag and posts `WM_QUIT` to the worker thread with `PostThreadMessageW` (retry until the thread has a queue) as well as `kMsgStop`; the loop checks the flag each pass.
- M-8: check `RegisterHotKey`; show "(hotkey unavailable)" next to the menu items when it failed.
- L-1: the region picker re-posts `WM_QUIT`, refuses a second picker, and paints from a back buffer.
- L-3: "Pair a new phone..." keeps the new key pending and only replaces the old pairing after the first successful handshake; cancelling keeps the old one.
- L-6: stop the phone link from a helper thread (or make `stop()` non-blocking) so camera output and the preview don't freeze.
- L-8: catch exceptions on the link thread (report as a link error); cache the BCrypt AES key handle per session.

## 4. Audio and A/V sync (H-1, M-2, M-5, M-6, M-14, M-15, L-7, L-14)
- H-1 and M-2: rework `AudioJitterBuffer` so the fill follows the target while primed: below target by more than 5 ms, stretch (insert a few ms of interpolated audio, or silence if simpler); above by more than 10 ms, shorten. Prefer a slow ratio controller (resample ratio within +/-0.1 % from the smoothed fill error) and use the hard trim only past +40 ms. Apply the same controller to the PC-sound queue in `AudioMixer`, with a 20-30 ms starting cushion before mixing it in. Core tests: the target changes mid-stream (raise 60 -> 150, lower 150 -> 30) and the fill reaches the new target within 2 s; a phone clock 0.05 % fast and 0.05 % slow runs for 10 simulated minutes with no underrun and no trim.
- M-5: keep a small ring of (pts, receive time) and compute receive-to-screen and encoder-to-screen from the decoded frame's `pts_us`.
- M-6: accept only `rate == 48000 && channels == 1` from the phone's caps (or resample/downmix); otherwise drop audio and show "phone audio format not supported: ..." in the overlay and tray mic line.
- M-14: on `WAIT_TIMEOUT` in `WasapiRender`, call `GetCurrentPadding`; on `AUDCLNT_E_DEVICE_INVALIDATED` mark failed so the session reopens the cable.
- M-15: when capturing the default playback device, read its friendly name; if `is_vb_cable_name` matches, refuse with "Windows' default speaker is the VB-CABLE; pick your real speakers under PC sound from".
- L-7: lower the A/V target floor so the lip-sync setting has real range (or clamp the user offset to the range that actually changes the target and show it in the menu).
- L-14: pass the ready event into the thread and close it after the join; guard `error_` with the start result.

## 5. Video path performance (M-3, M-4, M-16, L-4, L-5, L-15 to L-17)
- M-3: remember a pending decoded frame and send the newest one at the next slot (`now - last_send_us >= out_interval_us`); never exceed the camera fps.
- M-4: use a ring of 3 staging textures and map the one from two frames ago (or `D3D11_MAP_FLAG_DO_NOT_WAIT` with fallback); cache the video processor input views per texture.
- M-16: read `DXGI_OUTDUPL_DESC.Rotation`, map the copy box into the panel orientation and rotate with `VideoProcessorSetStreamRotation`.
- L-4: cache the clock offset when a pong arrives instead of sorting per frame; reuse the audio and frame buffers; create the Direct2D render target once per swap-chain buffer.
- L-5: wait 100 ms instead of 10 ms when no app has the camera open and the source is not the desktop.
- L-15: read the decoder's real pitch with `IMF2DBuffer::Lock2D`.
- L-16: clamp the window-capture copy box to the surface texture's size.
- L-17: treat other `AcquireNextFrame` failures (device removed, invalid call) as errors shown in the tray.

## 6. Android engine (H-8, H-9, M-18 to M-26, L-20 to L-30)
- H-9 and M-19 and M-24: give `StreamEngine` one engine `HandlerThread`; `start`, `stop`, `fail`, `onCameraReady` and `updatePreview` all run there; state is re-checked after every step of `start()`. `StreamService` calls `startForeground` on the main thread, then posts start/stop to the engine thread and posts `shutdown()` back to main. `VideoEncoder.stop()` runs `codec.stop()/release()` on the encoder's own thread and waits; the output callback catches `IllegalStateException` and returns when a `@Volatile stopped` flag is set. `PhoneCamEngine.stop()` publishes IDLE when there is no active engine.
- H-8: `OutQueue` calls a `requestKeyframe` callback the moment it enters wait-for-keyframe (at most one per 500 ms); when a keyframe is offered, drop the stale video still queued ahead of it. Test: a 300 ms stall produces exactly one request and the first keyframe after it clears the wait.
- M-18: start with `mic = s.mic && RECORD_AUDIO granted` and show "Mic off: permission refused" on the Stream screen.
- M-20: when a session rebuild runs, drop a preview Surface that is no longer `isValid`; if `createCaptureSession` fails with the preview, retry encoder-only instead of failing the stream; `surfaceDestroyed` waits up to 500 ms for the encoder-only session.
- M-21: at most 3 connections in the handshake at once (refuse new ones beyond that), a 3 s total handshake deadline, and transient `accept()` errors are logged and retried after 100 ms instead of failing the stream.
- M-22: video pts from `info.presentationTimeUs` (convert from `System.nanoTime` base to `elapsedRealtime` when `SENSOR_INFO_TIMESTAMP_SOURCE` is UNKNOWN); audio pts from `AudioRecord.getTimestamp(..., TIMEBASE_BOOTTIME)` anchored once plus a running frame count. Keep both on the `elapsedRealtime` microsecond clock the PC already expects. Lower the PC's `kPhoneVideoExtraLatencyMs` only if measurements support it; note it in the PR.
- M-23: `FrameWriter` keeps one `Cipher` and key per direction and writes header, pts and ciphertext into one reused output buffer (`updateAAD` / `update` / `doFinal(out, offset)`); `VideoEncoder` writes SPS/PPS and the frame into one array without `cfg + data`. Existing vector tests must still pass.
- M-25: hold a `WifiLock` (`WIFI_MODE_FULL_HIGH_PERF` on API 26-28, `WIFI_MODE_FULL_LOW_LATENCY` on 29+) while streaming; release it in `shutdown()`.
- M-26: set `sock.sendBufferSize` to about `bitrate / 8 * 0.15` bytes, clamped 64-256 KB.
- L-20: under congestion evict the oldest audio, and cap the queue at 2 MB total (then drop to the next keyframe).
- L-21: put PONG and CONTROL frames at the front of the queue.
- L-22, L-23, L-24: release the codec if the fallback `configure` throws; `encoderSurface?.release()` in teardown; assign `record` before creating NS/AEC, use `Process.setThreadPriority(THREAD_PRIORITY_URGENT_AUDIO)`, skip the join when called from the audio thread.
- L-25: `PairingStore.load()` checks lengths (pc_id 16, key 32, phone_id 16), regenerates a bad `phone_id` and treats a bad pairing as unpaired; `PhoneCamEngine.pair()` catches Keystore errors and returns false with a message.
- L-26: rate-limit discovery replies to 2 per second.
- L-27: `pair()` while streaming restarts the stream (or tells the user it applies at the next start).
- L-28: remember the latest preview Surface and apply it in `onCameraReady`.
- L-29: `stopSelf(startId)` with the id from `onStartCommand`.
- L-30: read sizes and min frame durations for `MediaCodec::class.java`, falling back to `SurfaceTexture` if empty.

## 7. Windows UI scaling and settings safety (M-9, L-2)
- M-9: scale the pair window, command palette, live label and region picker by `GetDpiForWindow(hwnd) / 96.0`, recreate fonts on `WM_DPICHANGED`, and use the suggested rect it gives.
- L-2: `FlushFileBuffers` the temp file before `MoveFileExW(..., MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)`; keep `settings.json.bak` from the last good save and load it when the main file fails to parse (tell the user once in the tray balloon).

## 8. CI, packaging and versions (M-27 part, L-9, L-31 to L-38)
- M-27 (only this part): in `android.yml`, move the four keystore secrets from job-level `env` to the signing step and the `assembleRelease` step only; delete `$RUNNER_TEMP/release.jks` in an `if: always()` step. Don't change which builds get signed; that is the owner's decision (see the review).
- L-9: store the loaded JSON in a local variable in `crypto_test.cpp` (and anywhere else with the same pattern); add an ASan + UBSan job to `core-tests.yml` on Linux.
- L-31: give local builds a high versionCode (for example 900000) and document it; leave the CI formula alone unless you also fix PR runs sharing the counter (then use separate ranges for PR and master).
- L-32: remove `REQUEST_IGNORE_BATTERY_OPTIMIZATIONS` until M9 uses it.
- L-33 to L-35: add `permissions: contents: read` to `core-tests.yml`; pin third-party actions by commit SHA with the tag in a comment; add a `builtin-baseline` to `windows/vcpkg.json`.
- L-36: run `regsvr32` with `Start-Process -Wait -PassThru` and check `.ExitCode` in `windows.yml`.
- L-37: keep the test sender and the Python tools out of the user zip (put them in a separate `PhoneCam-devtools.zip` artifact).
- L-38: pass the release version from `release.yml` into CMake (`-DPHONECAM_VERSION=...`) and use it in `version.cpp` and the exe's version resource, so the app reports the same version as the release.

## 9. Owner checks to list in the PR description
- Windows: run `register.cmd` from a folder with spaces and parentheses, then move or delete that folder: PhoneCam still appears in Chrome after a restart. `PhoneCamCheck.exe` says "live" with the phone streaming.
- Restart Explorer (Task Manager > Windows Explorer > Restart): the PhoneCam tray icon comes back.
- Switch phone -> monitor -> phone quickly several times: the red tray icon and "DESKTOP LIVE" are always shown while the desktop is on camera.
- Start a second `PhoneCam.exe`: it does not take over the camera.
- With the phone mic on, change "Lip sync correction" by +50 ms and -50 ms: the delay in the overlay's microphone line follows within about 2 s.
- Phone: start streaming, refuse the mic permission: video still streams. Turn the screen off and on with live view on: the stream keeps going. Walk to the edge of Wi-Fi for a moment: the picture recovers within about half a second.
- Disconnect the phone's Wi-Fi while streaming: Disconnect and Quit on the PC still respond.
