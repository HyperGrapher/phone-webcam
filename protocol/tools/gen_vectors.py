#!/usr/bin/env python3
"""Generate protocol test vectors (protocol/vectors/*.json).

Independent of the C++ and Kotlin implementations: uses only hashlib/hmac and the
`cryptography` package. Output is deterministic. Run from anywhere:

    python3 protocol/tools/gen_vectors.py
"""
import hashlib
import hmac
import json
import os
import base64
import struct
import urllib.parse

from cryptography.hazmat.primitives.ciphers.aead import AESGCM

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "vectors")
MAX_FRAME = 4 * 1024 * 1024
T_VIDEO, T_AUDIO, T_CONTROL, T_PING, T_PONG = 1, 2, 3, 4, 5


def h(b):
    return b.hex()


def seq_bytes(start, n, salt=0):
    return bytes((start + i * 7 + salt) & 0xFF for i in range(n))


def hkdf(ikm, salt, info, length):
    prk = hmac.new(salt, ikm, hashlib.sha256).digest()
    okm, t, i = b"", b"", 1
    while len(okm) < length:
        t = hmac.new(prk, t + info + bytes([i]), hashlib.sha256).digest()
        okm += t
        i += 1
    return okm[:length]


def write(name, obj):
    os.makedirs(OUT, exist_ok=True)
    with open(os.path.join(OUT, name), "w") as f:
        json.dump(obj, f, indent=2)
        f.write("\n")


# ---------------------------------------------------------------- primitives
def primitives():
    hm = []
    for key, data in [
        (b"\x0b" * 20, b"Hi There"),  # RFC 4231 case 1
        (b"Jefe", b"what do ya want for nothing?"),  # RFC 4231 case 2
        (b"\xaa" * 131, b"Test Using Larger Than Block-Size Key - Hash Key First"),  # case 6
    ]:
        hm.append({"key": h(key), "data": h(data), "mac": h(hmac.new(key, data, hashlib.sha256).digest())})
    hk = []
    for ikm, salt, info, n in [
        (bytes([0x0B] * 22), bytes(range(13)), bytes(range(0xF0, 0xFA)), 42),  # RFC 5869 case 1
        (bytes([0x0B] * 22), b"", b"", 42),  # RFC 5869 case 3
        (seq_bytes(1, 32), seq_bytes(9, 64), b"phonecam v1", 72),
    ]:
        hk.append({"ikm": h(ikm), "salt": h(salt), "info": h(info), "length": n, "okm": h(hkdf(ikm, salt, info, n))})
    gcm = []
    for klen, nlen, alen, plen in [(32, 12, 0, 0), (32, 12, 12, 17), (32, 12, 12, 480 * 2 + 8)]:
        key, nonce, aad, pt = seq_bytes(3, klen), seq_bytes(5, nlen), seq_bytes(11, alen), seq_bytes(13, plen)
        ct = AESGCM(key).encrypt(nonce, pt, aad)
        gcm.append({"key": h(key), "nonce": h(nonce), "aad": h(aad), "plaintext": h(pt),
                    "ciphertext": h(ct[:-16]), "tag": h(ct[-16:])})
    write("primitives.json", {"hmac_sha256": hm, "hkdf_sha256": hk, "aes_256_gcm": gcm})


# ---------------------------------------------------------------- handshake
def derive(pair_key, pc_nonce, phone_nonce):
    okm = hkdf(pair_key, pc_nonce + phone_nonce, b"phonecam v1", 72)
    return {"k_p2c": okm[0:32], "k_c2p": okm[32:64], "iv_p2c": okm[64:68], "iv_c2p": okm[68:72]}


def handshake():
    pair_key = seq_bytes(0x40, 32)
    pc_id, phone_id = seq_bytes(0x10, 16), seq_bytes(0x20, 16)
    pc_nonce, phone_nonce = seq_bytes(0x50, 32), seq_bytes(0x90, 32)
    hello = b"PCAM" + struct.pack("<H", 1) + pc_id + pc_nonce
    mac_phone = hmac.new(pair_key, b"phone" + pc_nonce + phone_nonce, hashlib.sha256).digest()
    ack = b"PCAM" + struct.pack("<H", 1) + phone_id + phone_nonce + mac_phone
    mac_pc = hmac.new(pair_key, b"pc" + phone_nonce + pc_nonce, hashlib.sha256).digest()
    keys = derive(pair_key, pc_nonce, phone_nonce)

    def flip(b, i):
        return b[:i] + bytes([b[i] ^ 1]) + b[i + 1:]

    write("handshake.json", {
        "pair_key": h(pair_key), "pc_id": h(pc_id), "phone_id": h(phone_id),
        "pc_nonce": h(pc_nonce), "phone_nonce": h(phone_nonce),
        "hello": h(hello), "hello_ack": h(ack), "auth": h(mac_pc),
        "keys": {k: h(v) for k, v in keys.items()},
        "bad": {
            "hello_bad_magic": h(b"PCAN" + hello[4:]),
            "hello_bad_version": h(hello[:4] + struct.pack("<H", 2) + hello[6:]),
            "hello_truncated": h(hello[:-1]),
            "ack_bad_mac": h(flip(ack, len(ack) - 1)),
            "ack_bad_magic": h(b"XCAM" + ack[4:]),
            "ack_bad_version": h(ack[:4] + struct.pack("<H", 0) + ack[6:]),
            "ack_truncated": h(ack[:-1]),
            "auth_bad_mac": h(flip(mac_pc, 0)),
            "auth_truncated": h(mac_pc[:-1]),
        },
    })
    return keys


# ---------------------------------------------------------------- frames
def frame(key, iv, seq, ftype, flags, pts, body, reserved=0, corrupt_tag=False):
    hdr = struct.pack("<BBHQ", ftype, flags, reserved, seq)
    pt = struct.pack("<q", pts) + body
    ct = AESGCM(key).encrypt(iv + struct.pack("<Q", seq), pt, hdr)
    if corrupt_tag:
        ct = ct[:-1] + bytes([ct[-1] ^ 1])
    return struct.pack("<I", len(hdr) + len(ct)) + hdr + ct


def frames(keys):
    key, iv = keys["k_p2c"], keys["iv_p2c"]
    spec = [  # type, flags, pts_us, body
        (T_PING, 0, 1_000_000, b""),
        (T_VIDEO, 0b11, 33_333, seq_bytes(1, 300)),  # keyframe + config
        (T_AUDIO, 0, 40_000, seq_bytes(2, 960)),  # 480 s16 samples
        (T_CONTROL, 0, 50_000, b'{"t":"stats","fps":30}'),
        (T_VIDEO, 0b01, 66_666, seq_bytes(3, 1)),
        (T_PONG, 0, -5, b""),  # negative pts is legal
    ]
    valid = []
    stream = b""
    for seq, (t, f, pts, body) in enumerate(spec):
        w = frame(key, iv, seq, t, f, pts, body)
        valid.append({"seq": seq, "type": t, "flags": f, "pts_us": pts, "body": h(body), "wire": h(w)})
        stream += w
    big_len = struct.pack("<I", MAX_FRAME + 1)
    ok_max = struct.pack("<I", MAX_FRAME)
    write("frames.json", {
        "key": h(key), "iv": h(iv), "max_frame": MAX_FRAME,
        "frames": valid, "stream": h(stream),
        "bad": {
            "tampered_tag": h(frame(key, iv, 0, T_VIDEO, 0, 1, b"abc", corrupt_tag=True)),
            "wrong_seq_first": h(frame(key, iv, 1, T_VIDEO, 0, 1, b"abc")),
            "wrong_key": h(frame(seq_bytes(0, 32), iv, 0, T_VIDEO, 0, 1, b"abc")),
            "bad_type_0": h(frame(key, iv, 0, 0, 0, 1, b"abc")),
            "bad_type_6": h(frame(key, iv, 0, 6, 0, 1, b"abc")),
            "reserved_nonzero": h(frame(key, iv, 0, T_VIDEO, 0, 1, b"abc", reserved=1)),
            "too_large_length": h(big_len + bytes(64)),
            "length_too_small": h(struct.pack("<I", 35) + bytes(64)),
            "length_zero": h(struct.pack("<I", 0) + bytes(64)),
            "length_max_ok_prefix": h(ok_max),  # valid length; needs more data, not an error
        },
    })


def b64u(b):
    return base64.urlsafe_b64encode(b).rstrip(b"=").decode()


def pairing():
    """Pairing QR text and UDP discovery packets (architecture 3.3 and 3.4)."""
    pc_id = seq_bytes(0x10, 16)
    key = seq_bytes(0x40, 32)
    cases = []
    for name, ips in (("Office PC", ["192.168.1.20"]),
                      ("B\u00fcro-PC & Co / 1", ["192.168.1.20", "10.0.0.5"]),
                      ("", [])):
        uri = "phonecam://pair?v=1&pc=%s&k=%s&n=%s&h=%s" % (
            b64u(pc_id), b64u(key), urllib.parse.quote(name, safe="-._~"), ",".join(ips))
        cases.append({"name": name, "ips": ips, "uri": uri})
    phone_id = seq_bytes(0x80, 16)
    phone_name = "Galaxy S7 edge \u00e9"
    nb = phone_name.encode()
    write("pairing.json", {
        "pc_id": h(pc_id), "key": h(key), "uris": cases,
        "bad_uris": [
            "http://pair?v=1&pc=%s&k=%s" % (b64u(pc_id), b64u(key)),
            "phonecam://pair?v=2&pc=%s&k=%s" % (b64u(pc_id), b64u(key)),
            "phonecam://pair?v=1&pc=%s&k=%s" % (b64u(pc_id[:15]), b64u(key)),
            "phonecam://pair?v=1&pc=%s&k=%s" % (b64u(pc_id), b64u(key[:31])),
            "phonecam://pair?v=1&pc=%s" % b64u(pc_id),
            "phonecam://pair?v=1&pc=***&k=%s" % b64u(key),
            "",
        ],
        "discovery": {
            "query": h(b"PCAM?" + pc_id),
            "phone_id": h(phone_id), "phone_port": 47110, "phone_name": phone_name,
            "reply": h(b"PCAM!" + phone_id + struct.pack("<H", 47110) + nb),
            "bad_replies": [h(b"PCAM!" + phone_id[:10]), h(b"XXXX!" + phone_id + b"\x00\x00"),
                            h(b"PCAM!" + phone_id + b"\x00\x00" + bytes(65))],
        },
    })


if __name__ == "__main__":
    primitives()
    frames(handshake())
    pairing()
    print("vectors written to", os.path.normpath(OUT))
