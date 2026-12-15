#!/usr/bin/env python3
"""Fake phone for developing the PC side without a phone (debug plaintext protocol).

    python3 fake_phone.py [--port 47110] [--size 1280x720] [--fps 30] [--bitrate 3000] [--no-audio]

Listens on TCP like the phone app does, then streams an H.264 test pattern (testsrc2 with a
burned-in clock in milliseconds) and a 1 kHz sine tone, encoded live by ffmpeg (must be on PATH).
Speaks the plaintext framing in protocol/spec.md and answers ping with pong + clock.
Because the end of an access unit is only known when the next one starts, video is sent about
one frame (33 ms at 30 fps) later than a real phone would; the pts is still the time the
access unit started arriving from the encoder.
"""
import argparse
import os
import shutil
import socket
import struct
import subprocess
import sys
import threading
import time

HDR = 12
VIDEO, AUDIO, CONTROL, PING, PONG = 1, 2, 3, 4, 5


def now_us():
    return time.monotonic_ns() // 1000


def encode(ftype, flags, seq, pts, body=b""):
    return struct.pack("<IBBHQq", HDR + 8 + len(body), ftype, flags, 0, seq, pts) + body


class Sender:
    def __init__(self, sock):
        self.sock = sock
        self.seq = 0
        self.lock = threading.Lock()
        self.alive = True
        self.bytes = 0

    def send(self, ftype, flags, pts, body=b""):
        with self.lock:
            if not self.alive:
                return
            data = encode(ftype, flags, self.seq, pts, body)
            self.seq += 1
            try:
                self.sock.sendall(data)
                self.bytes += len(data)
            except OSError:
                self.alive = False


def split_access_units(read, on_unit):
    """Annex-B stream with AUD (type 9) delimiters -> calls on_unit(bytes, started_us, key)."""
    buf = bytearray()
    cur_start = None
    cur_key = False
    cur = bytearray()
    first_seen = {}
    pos = 0
    while True:
        chunk = read(65536)
        if not chunk:
            break
        arrived = now_us()
        buf += chunk
        # find NAL starts (00 00 01); a 4-byte start code is 00 00 00 01
        starts = []
        i = 0
        while True:
            i = buf.find(b"\x00\x00\x01", i)
            if i < 0 or i + 3 >= len(buf):
                break
            starts.append(i)
            i += 3
        if not starts:
            continue
        # everything before the last start code is complete NALs
        done_upto = starts[-1]
        for k, s in enumerate(starts[:-1]):
            e = starts[k + 1]
            nal = bytes(buf[s:e])
            ntype = nal[3] & 0x1F
            if ntype == 9:
                if cur:
                    on_unit(bytes(cur), cur_start, cur_key)
                cur = bytearray()
                cur_key = False
                cur_start = arrived
            if ntype == 5:
                cur_key = True
            cur += _with_zero(buf, s, nal)
        del buf[:done_upto]
    if cur:
        on_unit(bytes(cur), cur_start or now_us(), cur_key)


def _with_zero(buf, s, nal):
    # normalise to 4-byte start codes like Android's encoder output
    prefix = b"\x00" if s == 0 or buf[s - 1:s] != b"\x00" else b""
    return prefix + nal


def fontfile():
    for p in ("C:/Windows/Fonts/consola.ttf", "/usr/share/fonts/truetype/dejavu/DejaVuSansMono-Bold.ttf",
              "/System/Library/Fonts/Menlo.ttc"):
        if os.path.exists(p):
            return p.replace(":", "\\:")
    return None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, default=47110)
    ap.add_argument("--size", default="1280x720")
    ap.add_argument("--fps", type=int, default=30)
    ap.add_argument("--bitrate", type=int, default=3000, help="kbit/s")
    ap.add_argument("--no-audio", action="store_true")
    ap.add_argument("--seconds", type=int, default=0, help="stop after N seconds (0 = until disconnect)")
    args = ap.parse_args()
    w, h = (int(x) for x in args.size.split("x"))
    ffmpeg = shutil.which("ffmpeg")
    if not ffmpeg:
        sys.exit("ffmpeg not found on PATH")

    srv = socket.socket()
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("0.0.0.0", args.port))
    srv.listen(1)
    print(f"fake phone listening on :{args.port}, {w}x{h}@{args.fps}", flush=True)

    while True:
        conn, addr = srv.accept()
        conn.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        print("client", addr, flush=True)
        run_session(conn, ffmpeg, w, h, args)
        if args.seconds:
            return


def run_session(conn, ffmpeg, w, h, args):
    tx = Sender(conn)
    font = fontfile()
    ff = f"fontfile='{font}':" if font else ""
    vf = (f"drawtext={ff}text='%{{pts\\:hms}}':fontsize={h // 6}:fontcolor=white:box=1:"
          f"boxcolor=black@0.6:x=(w-text_w)/2:y=h-text_h-{h // 12}")
    vproc = subprocess.Popen(
        [ffmpeg, "-loglevel", "error", "-re", "-f", "lavfi", "-i", f"testsrc2=size={w}x{h}:rate={args.fps}",
         "-vf", vf, "-c:v", "libx264", "-profile:v", "baseline", "-preset", "ultrafast", "-tune", "zerolatency",
         "-pix_fmt", "yuv420p", "-b:v", f"{args.bitrate}k", "-maxrate", f"{args.bitrate}k",
         "-bufsize", f"{args.bitrate // 2}k", "-g", str(args.fps * 2), "-bf", "0",
         "-x264-params", "aud=1:repeat-headers=1", "-flush_packets", "1", "-f", "h264", "pipe:1"],
        stdout=subprocess.PIPE)
    aproc = None
    if not args.no_audio:
        aproc = subprocess.Popen(
            [ffmpeg, "-loglevel", "error", "-re", "-f", "lavfi", "-i", "sine=frequency=1000:sample_rate=48000",
             "-ac", "1", "-f", "s16le", "-flush_packets", "1", "pipe:1"], stdout=subprocess.PIPE)

    caps = ('{"t":"caps","version":1,"debugPlaintext":true,"camera":"fake","width":%d,"height":%d,'
            '"fps":%d,"bitrate":%d,"audio":%s}' % (
                w, h, args.fps, args.bitrate * 1000,
                'null' if args.no_audio else '{"rate":48000,"channels":1,"samples":480}'))
    tx.send(CONTROL, 0, now_us(), caps.encode())

    def video_unit(data, started, key):
        tx.send(VIDEO, 3 if key else 0, started, data)

    def video_thread():
        split_access_units(lambda n: vproc.stdout.read1(n), video_unit)

    def audio_thread():
        while tx.alive:
            data = aproc.stdout.read(960)
            if len(data) < 960:
                return
            tx.send(AUDIO, 0, now_us(), data)

    threading.Thread(target=video_thread, daemon=True).start()
    if aproc:
        threading.Thread(target=audio_thread, daemon=True).start()

    deadline = time.time() + args.seconds if args.seconds else None
    conn.settimeout(0.5)
    buf = bytearray()
    try:
        while tx.alive and (deadline is None or time.time() < deadline):
            try:
                data = conn.recv(4096)
            except socket.timeout:
                continue
            if not data:
                break
            buf += data
            while len(buf) >= 4:
                (length,) = struct.unpack_from("<I", buf)
                if length < HDR + 8 or length > 1 << 22:
                    raise ValueError("bad length from client")
                if len(buf) < 4 + length:
                    break
                ftype, flags, _res, seq, pts = struct.unpack_from("<BBHQq", buf, 4)
                body = bytes(buf[4 + HDR + 8:4 + length])
                del buf[:4 + length]
                if ftype == PING:
                    tx.send(PONG, 0, pts, struct.pack("<q", now_us()))
                elif ftype == CONTROL and b'"bye"' in body:
                    return
    except (OSError, ValueError) as e:
        print("session ended:", e, flush=True)
    finally:
        tx.alive = False
        for p in (vproc, aproc):
            if p:
                p.kill()
        conn.close()
        print("session closed", flush=True)


if __name__ == "__main__":
    main()
