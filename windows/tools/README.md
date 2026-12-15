Developer tools.

- `fake-phone/fake_phone.py`: pretends to be a paired phone for PC development. Needs Python 3, `pip install cryptography`, and `ffmpeg` on PATH.
  Pass the text of the PC's pairing QR code (any QR reader shows it):

      python fake_phone.py --qr "phonecam://pair?v=1&pc=...&k=..."
      python fake_phone.py --qr "..." --size 1920x1080 --bitrate 6000 --no-audio

  It answers UDP discovery and runs the encrypted handshake, so the PC app finds it by itself on the same PC.
  `python test_proto.py` and `python test_fake_phone.py` check it against `protocol/vectors` and over loopback.
- register-filter scripts arrive in M4.
