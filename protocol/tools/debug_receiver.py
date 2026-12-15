#!/usr/bin/env python3
"""Debug receiver for the phone's plaintext mode (M2-M4). Not part of the product.

    python3 debug_receiver.py PHONE_IP [--port 47110] [--seconds 30] [--out video.h264] [--wav audio.wav]
    python3 debug_receiver.py --selftest

Connects, prints per-second stats, and optionally dumps the H.264 stream (play with
`ffplay video.h264` or VLC) and the 48 kHz mono audio (WAV).
"""
import argparse
import json
import socket
import struct
import sys
import time
import wave

HDR = 12


def encode(ftype, flags, seq, pts, body=b""):
    length = HDR + 8 + len(body)
    return struct.pack("<IBBHQq", length, ftype, flags, 0, seq, pts) + body


class Reader:
    def __init__(self):
        self.buf = bytearray()
        self.seq = 0

    def push(self, data):
        self.buf += data

    def frames(self):
        while len(self.buf) >= 4:
            (length,) = struct.unpack_from("<I", self.buf)
            if length < HDR + 8 or length > 4 * 1024 * 1024:
                raise ValueError(f"bad length {length}")
            if len(self.buf) < 4 + length:
                return
            ftype, flags, reserved, seq, pts = struct.unpack_from("<BBHQq", self.buf, 4)
            if not 1 <= ftype <= 5 or reserved or seq != self.seq:
                raise ValueError(f"bad header type={ftype} reserved={reserved} seq={seq} expected={self.seq}")
            body = bytes(self.buf[4 + HDR + 8 : 4 + length])
            del self.buf[: 4 + length]
            self.seq += 1
            yield ftype, flags, pts, body


def selftest():
    r = Reader()
    wire = encode(3, 0, 0, 5, b'{"t":"caps"}') + encode(1, 3, 1, 7, b"\x00\x00\x00\x01abc") + encode(4, 0, 2, -1)
    for chunk in (wire[:5], wire[5:40], wire[40:]):
        r.push(chunk)
    got = list(r.frames())
    assert [g[0] for g in got] == [3, 1, 4] and got[1][1] == 3 and got[2][2] == -1, got
    print("selftest ok")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("host", nargs="?")
    ap.add_argument("--port", type=int, default=47110)
    ap.add_argument("--seconds", type=float, default=30)
    ap.add_argument("--out")
    ap.add_argument("--wav")
    ap.add_argument("--selftest", action="store_true")
    a = ap.parse_args()
    if a.selftest:
        return selftest()
    if not a.host:
        ap.error("PHONE_IP is required")

    sock = socket.create_connection((a.host, a.port), timeout=10)
    sock.settimeout(5)
    out = open(a.out, "wb") if a.out else None
    wav = None
    if a.wav:
        wav = wave.open(a.wav, "wb")
        wav.setnchannels(1)
        wav.setsampwidth(2)
        wav.setframerate(48000)
    r, seq_out = Reader(), 0
    counts = {1: 0, 2: 0, 3: 0, 4: 0, 5: 0}
    nbytes = keyframes = 0
    t0 = last = time.time()
    last_counts, last_bytes = dict(counts), 0
    sock.sendall(encode(3, 0, seq_out, 0, b'{"t":"keyframe"}'))
    seq_out += 1
    print("connected; Ctrl+C to stop")
    try:
        while time.time() - t0 < a.seconds:
            try:
                data = sock.recv(65536)
            except socket.timeout:
                continue
            if not data:
                print("phone closed the connection")
                break
            nbytes += len(data)
            r.push(data)
            for ftype, flags, pts, body in r.frames():
                counts[ftype] += 1
                if ftype == 3:
                    print("control:", json.loads(body))
                elif ftype == 1:
                    keyframes += flags & 1
                    if out:
                        out.write(body)
                elif ftype == 2 and wav:
                    wav.writeframes(body)
            now = time.time()
            if now - last >= 1:
                dt = now - last
                print(
                    f"video {(counts[1]-last_counts[1])/dt:5.1f} fps  audio {(counts[2]-last_counts[2])/dt:5.1f}/s  "
                    f"{(nbytes-last_bytes)*8/dt/1e6:5.2f} Mbps  keyframes {keyframes}"
                )
                last, last_counts, last_bytes = now, dict(counts), nbytes
                sock.sendall(encode(4, 0, seq_out, int(now * 1e6)))  # ping, phone answers pong
                seq_out += 1
    except KeyboardInterrupt:
        pass
    finally:
        try:
            sock.sendall(encode(3, 0, seq_out, 0, b'{"t":"bye"}'))
        except OSError:
            pass
        sock.close()
        if out:
            out.close()
        if wav:
            wav.close()


if __name__ == "__main__":
    sys.exit(main())
