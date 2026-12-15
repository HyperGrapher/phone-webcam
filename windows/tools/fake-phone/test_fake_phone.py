#!/usr/bin/env python3
"""End to end: a Python "PC" talks to fake_phone.py over loopback (needs ffmpeg). Run: python3 test_fake_phone.py"""
import base64
import hashlib
import hmac
import os
import secrets
import shutil
import socket
import struct
import subprocess
import sys
import time
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import phonecam_proto as p  # noqa: E402

b64 = lambda b: base64.urlsafe_b64encode(b).rstrip(b"=").decode()


def free_port(kind=socket.SOCK_STREAM):
    s = socket.socket(socket.AF_INET, kind)
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
    s.close()
    return port


class PcClient:
    """The PC side of the handshake, written independently from the app's C++ code."""

    def __init__(self, port, key, pc_id):
        self.sock = socket.create_connection(("127.0.0.1", port), timeout=5)
        self.pc_nonce = secrets.token_bytes(32)
        self.sock.sendall(b"PCAM" + struct.pack("<H", 1) + pc_id + self.pc_nonce)
        ack = self.read_exact(86)
        phone_nonce = ack[22:54]
        want = hmac.new(key, b"phone" + self.pc_nonce + phone_nonce, hashlib.sha256).digest()
        assert hmac.compare_digest(want, ack[54:]), "phone MAC"
        self.sock.sendall(hmac.new(key, b"pc" + phone_nonce + self.pc_nonce, hashlib.sha256).digest())
        k = p.derive(key, self.pc_nonce, phone_nonce)
        self.reader, self.writer = p.Reader(*k["p2c"]), p.Writer(*k["c2p"])

    def read_exact(self, n):
        b = b""
        while len(b) < n:
            c = self.sock.recv(n - len(b))
            if not c:
                raise ConnectionError("closed")
            b += c
        return b

    def next_frame(self):
        while True:
            f = self.reader.next()
            if f:
                return f
            data = self.sock.recv(65536)
            if not data:
                raise ConnectionError("closed")
            self.reader.push(data)


@unittest.skipUnless(shutil.which("ffmpeg"), "ffmpeg not installed")
class FakePhoneTest(unittest.TestCase):
    def setUp(self):
        self.key, self.pc_id = secrets.token_bytes(32), secrets.token_bytes(16)
        self.port, self.udp = free_port(), free_port(socket.SOCK_DGRAM)
        qr = f"phonecam://pair?v=1&pc={b64(self.pc_id)}&k={b64(self.key)}&n=Test&h="
        self.proc = subprocess.Popen(
            [sys.executable, os.path.join(HERE, "fake_phone.py"), "--qr", qr, "--port", str(self.port),
             "--discovery-port", str(self.udp), "--size", "320x240", "--no-audio"],
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        for _ in range(100):
            try:
                socket.create_connection(("127.0.0.1", self.port), timeout=0.1).close()
                break
            except OSError:
                time.sleep(0.05)
        time.sleep(0.2)

    def tearDown(self):
        self.proc.kill()
        self.proc.wait()

    def test_session(self):
        pc = PcClient(self.port, self.key, self.pc_id)
        ftype, _flags, _pts, body = pc.next_frame()
        self.assertEqual(ftype, p.CONTROL)
        self.assertIn(b'"caps"', body)
        pc.sock.sendall(pc.writer.seal(p.PING, 0, 1234))
        got_video = got_pong = False
        deadline = time.time() + 10
        while time.time() < deadline and not (got_video and got_pong):
            ftype, flags, pts, body = pc.next_frame()
            if ftype == p.VIDEO:
                got_video = True
            if ftype == p.PONG:
                got_pong = True
                self.assertEqual(pts, 1234)
                self.assertEqual(len(body), 8)
        self.assertTrue(got_video and got_pong)

    def test_wrong_pc_is_refused(self):
        with self.assertRaises(Exception):
            PcClient(self.port, self.key, secrets.token_bytes(16))

    def test_discovery(self):
        u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        u.settimeout(2)
        u.sendto(b"PCAM?" + self.pc_id, ("127.0.0.1", self.udp))
        data, _ = u.recvfrom(256)
        self.assertEqual(data[:5], b"PCAM!")
        self.assertEqual(struct.unpack("<H", data[21:23])[0], self.port)
        u.sendto(b"PCAM?" + bytes(16), ("127.0.0.1", self.udp))
        u.settimeout(0.5)
        with self.assertRaises(socket.timeout):
            u.recvfrom(256)


if __name__ == "__main__":
    unittest.main()
