# PhoneCam wire protocol v1

Copied from `docs/plan/architecture.md` §3. This file is the normative spec from now
on; change it together with the C++ and Kotlin code and the vectors in `protocol/vectors/`.

## Overview

All integers little-endian. One TCP connection. Phone is server (default port 47110), PC is client.

### 1. Handshake (plaintext, then keys)
1. PC → phone: `HELLO { magic "PCAM", version u16 = 1, pc_id[16], pc_nonce[32] }`
2. Phone → PC: `HELLO_ACK { magic, version, phone_id[16], phone_nonce[32], mac[32] }` where `mac = HMAC-SHA256(pair_key, "phone" || pc_nonce || phone_nonce)`
3. PC → phone: `AUTH { mac[32] }` where `mac = HMAC-SHA256(pair_key, "pc" || phone_nonce || pc_nonce)`
4. Both derive: `HKDF-SHA256(ikm = pair_key, salt = pc_nonce || phone_nonce, info = "phonecam v1")` → 32-byte `k_p2c`, 32-byte `k_c2p`, 4-byte `iv_p2c`, 4-byte `iv_c2p`.
5. Any failure closes the socket. Compare MACs in constant time.

### 2. Frames
```
u32 length            // bytes after this field
u8  type              // 1 video, 2 audio, 3 control, 4 ping, 5 pong
u8  flags             // bit0 keyframe, bit1 config (SPS/PPS)
u16 reserved
u64 seq               // per direction, starts at 0, never repeats
ciphertext[length - 12 - 16]
tag[16]
```
- Encryption: AES-256-GCM, nonce = `iv_dir(4) || seq(8)`, AAD = the 12 header bytes after `length`.
- Plaintext payload starts with `i64 pts_us` (phone monotonic clock, microseconds).
- Video: Annex-B access unit. SPS/PPS sent with every keyframe (`flags` bit1 also set).
- Audio: 480 samples s16le mono (10 ms at 48 kHz).
- Control: UTF-8 JSON, one object, `{"t": "<type>", ...}`. Types: `caps` (phone → PC: cameras, sizes, fps ranges, encoder limits), `config` (PC → phone: camera, size, fps, bitrate, mic on), `set` (single control: focus, zoom, torch, exposure, stabilisation, mirror), `keyframe`, `stats` (both ways: bitrate, fps, queue, temp, battery), `bye`.
- Ping/pong every 1 s carrying `pts_us` for RTT and clock offset estimate.
- Max frame size 4 MiB; larger closes the connection.

### 3. Discovery
UDP broadcast to port 47111: `"PCAM?" || pc_id[16]`. A phone that is paired with that pc_id and in "ready" state answers unicast `"PCAM!" || phone_id[16] || u16 port || name (UTF-8, ≤ 64 bytes)`. Unpaired phones stay silent.

### 4. Pairing QR
Text: `phonecam://pair?v=1&pc=<base64url pc_id>&k=<base64url key>&n=<url-encoded PC name>&h=<pc LAN IPs, comma>`. The phone stores pc_id and key; the PC stores the phone_id it learns on first connect.

`protocol/` holds the spec and test vectors (handshake transcript, a sample encrypted frame) used by both the Kotlin and C++ tests.

