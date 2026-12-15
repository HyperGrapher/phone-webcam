#!/usr/bin/env python3
"""Checks phonecam_proto.py against the shared vectors and a loopback handshake. Run: python3 test_proto.py"""
import json
import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(__file__))
import phonecam_proto as p  # noqa: E402

VEC = os.path.join(os.path.dirname(__file__), "..", "..", "..", "protocol", "vectors")


def load(name):
    with open(os.path.join(VEC, name)) as f:
        return json.load(f)


h = bytes.fromhex


class ProtoTest(unittest.TestCase):
    def test_handshake_vector(self):
        v = load("handshake.json")
        key, pc_id, phone_id = h(v["pair_key"]), h(v["pc_id"]), h(v["phone_id"])
        pc_nonce, phone_nonce = h(v["pc_nonce"]), h(v["phone_nonce"])
        ack, got_nonce = p.phone_hello_ack(key, phone_id, phone_nonce, h(v["hello"]), pc_id)
        self.assertEqual(ack, h(v["hello_ack"]))
        self.assertEqual(got_nonce, pc_nonce)
        p.check_auth(key, pc_nonce, phone_nonce, h(v["auth"]))
        k = p.derive(key, pc_nonce, phone_nonce)
        self.assertEqual(k["p2c"][0], h(v["keys"]["k_p2c"]))
        self.assertEqual(k["c2p"][0], h(v["keys"]["k_c2p"]))
        self.assertEqual(k["p2c"][1], h(v["keys"]["iv_p2c"]))
        self.assertEqual(k["c2p"][1], h(v["keys"]["iv_c2p"]))

    def test_bad_handshakes(self):
        v = load("handshake.json")
        key, pc_id, phone_id = h(v["pair_key"]), h(v["pc_id"]), h(v["phone_id"])
        with self.assertRaises(ValueError):
            p.phone_hello_ack(key, phone_id, h(v["phone_nonce"]), h(v["hello"]), bytes(16))
        with self.assertRaises(ValueError):
            p.phone_hello_ack(key, phone_id, h(v["phone_nonce"]), h(v["hello"])[:-1], pc_id)
        with self.assertRaises(ValueError):
            p.check_auth(key, h(v["pc_nonce"]), h(v["phone_nonce"]), bytes(32))

    def test_frame_vectors(self):
        v = load("frames.json")
        w = p.Writer(h(v["key"]), h(v["iv"]))
        for f in v["frames"]:
            self.assertEqual(w.seal(f["type"], f["flags"], f["pts_us"], h(f["body"])), h(f["wire"]))
        r = p.Reader(h(v["key"]), h(v["iv"]))
        r.push(h(v["stream"]))
        for f in v["frames"]:
            self.assertEqual(r.next(), (f["type"], f["flags"], f["pts_us"], h(f["body"])))
        self.assertIsNone(r.next())

    def test_bad_frames_are_rejected(self):
        v = load("frames.json")
        for name, wire in v["bad"].items():
            r = p.Reader(h(v["key"]), h(v["iv"]))
            r.push(h(wire))
            if name == "length_max_ok_prefix":  # a legal length with the body still to come
                self.assertIsNone(r.next(), name)
            else:
                with self.assertRaises(Exception, msg=name):
                    r.next()

    def test_pairing_vector(self):
        v = load("pairing.json")
        for c in v["uris"]:
            pc, k = p.parse_pairing_uri(c["uri"])
            self.assertEqual((pc, k), (h(v["pc_id"]), h(v["key"])))
        for bad in v["bad_uris"]:
            with self.assertRaises(Exception):
                p.parse_pairing_uri(bad)


if __name__ == "__main__":
    unittest.main()
