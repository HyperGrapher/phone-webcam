"""PhoneCam wire protocol v1, phone side, for the fake phone and its tests (needs `cryptography`).

Mirrors protocol/spec.md. Not used by the apps; it exists so the PC app can be developed and tested
without a phone.
"""
import hashlib
import hmac
import struct
from urllib.parse import parse_qs, unquote, urlparse
import base64

from cryptography.hazmat.primitives.ciphers.aead import AESGCM

HDR = 12
VIDEO, AUDIO, CONTROL, PING, PONG = 1, 2, 3, 4, 5
MAX_LENGTH = 4 * 1024 * 1024
HELLO_SIZE, AUTH_SIZE = 54, 32


def hkdf_sha256(ikm, salt, info, length):
    prk = hmac.new(salt, ikm, hashlib.sha256).digest()
    out, t = b"", b""
    i = 1
    while len(out) < length:
        t = hmac.new(prk, t + info + bytes([i]), hashlib.sha256).digest()
        out += t
        i += 1
    return out[:length]


def derive(key, pc_nonce, phone_nonce):
    okm = hkdf_sha256(key, pc_nonce + phone_nonce, b"phonecam v1", 72)
    return {"p2c": (okm[0:32], okm[64:68]), "c2p": (okm[32:64], okm[68:72])}


def parse_pairing_uri(text):
    """Returns (pc_id, key) from a phonecam://pair?... code, or raises ValueError."""
    u = urlparse(text.strip())
    if u.scheme != "phonecam" or u.netloc != "pair":
        raise ValueError("not a pairing code")
    q = parse_qs(u.query)
    if q.get("v") != ["1"]:
        raise ValueError("unsupported version")
    dec = lambda s: base64.urlsafe_b64decode(s + "=" * (-len(s) % 4))
    pc, k = dec(q["pc"][0]), dec(q["k"][0])
    if len(pc) != 16 or len(k) != 32:
        raise ValueError("bad sizes")
    return pc, k


def phone_hello_ack(key, phone_id, phone_nonce, hello, expected_pc_id=None):
    """Checks a HELLO and returns (ack_bytes, pc_nonce) or raises ValueError."""
    if len(hello) != HELLO_SIZE or hello[:4] != b"PCAM" or struct.unpack("<H", hello[4:6])[0] != 1:
        raise ValueError("bad hello")
    pc_id, pc_nonce = hello[6:22], hello[22:54]
    if expected_pc_id is not None and not hmac.compare_digest(pc_id, expected_pc_id):
        raise ValueError("unexpected pc")
    mac = hmac.new(key, b"phone" + pc_nonce + phone_nonce, hashlib.sha256).digest()
    return b"PCAM" + struct.pack("<H", 1) + phone_id + phone_nonce + mac, pc_nonce


def check_auth(key, pc_nonce, phone_nonce, auth):
    want = hmac.new(key, b"pc" + phone_nonce + pc_nonce, hashlib.sha256).digest()
    if not hmac.compare_digest(want, auth):
        raise ValueError("bad auth")


class Writer:
    def __init__(self, key, iv):
        self.aes, self.iv, self.seq = AESGCM(key), iv, 0

    def seal(self, ftype, flags, pts, body=b""):
        header = struct.pack("<BBHQ", ftype, flags, 0, self.seq)
        sealed = self.aes.encrypt(self.iv + struct.pack("<Q", self.seq), struct.pack("<q", pts) + body, header)
        self.seq += 1
        return struct.pack("<I", HDR + len(sealed)) + header + sealed


class Reader:
    def __init__(self, key, iv):
        self.aes, self.iv, self.seq, self.buf = AESGCM(key), iv, 0, bytearray()

    def push(self, data):
        self.buf += data

    def next(self):
        """Returns (type, flags, pts, body) or None when more bytes are needed. Raises ValueError."""
        if len(self.buf) < 4:
            return None
        (length,) = struct.unpack_from("<I", self.buf)
        if length < HDR + 8 + 16 or length > MAX_LENGTH:
            raise ValueError("bad length")
        if len(self.buf) < 4 + length:
            return None
        header = bytes(self.buf[4:4 + HDR])
        ftype, flags, reserved, seq = struct.unpack("<BBHQ", header)
        if reserved or seq != self.seq or not 1 <= ftype <= 5:
            raise ValueError("bad header")
        plain = self.aes.decrypt(self.iv + struct.pack("<Q", seq), bytes(self.buf[4 + HDR:4 + length]), header)
        del self.buf[:4 + length]
        self.seq += 1
        return ftype, flags, struct.unpack_from("<q", plain)[0], plain[8:]
