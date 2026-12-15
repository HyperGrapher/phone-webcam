Developer tools.

- `fake-phone/fake_phone.py` (M3): pretends to be the phone for PC development. Needs Python 3 and `ffmpeg` on PATH.

      python fake_phone.py            # 1280x720 @30, listens on TCP 47110
      python fake_phone.py --size 1920x1080 --bitrate 6000 --no-audio

  Then run `PhoneCam.exe --phone 127.0.0.1` (or tray menu, "Debug: show phone preview...") on the same PC.
- register-filter scripts arrive in M4.
