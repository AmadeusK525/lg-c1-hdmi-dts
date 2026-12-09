#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
import importlib.util
import os
import unittest

spec = importlib.util.spec_from_file_location(
    "edid_dts", os.path.join(os.path.dirname(__file__), "..", "scripts", "edid-dts.py")
)
edid_dts = importlib.util.module_from_spec(spec)
spec.loader.exec_module(edid_dts)


def make_synthetic_edid(sads, trailing_blocks=b"", dtd_bytes=b""):
    """Build a valid synthetic 256-byte EDID (Block 0 + CEA-861 Block 1)."""
    b0 = bytearray(128)
    b0[0:8] = b"\x00\xff\xff\xff\xff\xff\xff\x00"
    b0[126] = 1
    b0[127] = (256 - (sum(b0[:127]) % 256)) % 256

    b1 = bytearray(128)
    b1[0] = 0x02
    b1[1] = 0x03
    adb = bytearray([(1 << 5) | len(sads)]) + bytearray(sads)
    data = adb + bytearray(trailing_blocks)
    dtd = 4 + len(data)
    assert dtd + len(dtd_bytes) <= 127
    b1[2] = dtd
    b1[3] = 0x70
    b1[4:dtd] = data
    b1[dtd : dtd + len(dtd_bytes)] = dtd_bytes
    b1[127] = (256 - (sum(b1[:127]) % 256)) % 256
    return b0 + b1


class TestEdidPatcher(unittest.TestCase):
    def test_appends_dts_sad_and_preserves_checksums(self):
        raw = make_synthetic_edid(
            sads=bytes([0x09, 0x57, 0x07, 0x15, 0x07, 0x50]),
            trailing_blocks=bytes([(3 << 5) | 5, 0x03, 0x0C, 0x00, 0x10, 0x00]),
        )
        patched, changed = edid_dts.patch_edid(raw)
        self.assertTrue(changed)
        self.assertEqual(sum(patched[:128]) % 256, 0)
        self.assertEqual(sum(patched[128:256]) % 256, 0)
        b1 = patched[128:256]
        self.assertEqual(b1[2], raw[130] + 3)
        self.assertEqual(b1[4], (1 << 5) | 9)
        self.assertEqual(list(b1[11:14]), [0x3D, 0x07, 0x50])
        self.assertEqual(b1[14:20], raw[128 + 11 : 128 + 17])

    def test_idempotent_when_dts_already_present(self):
        raw = make_synthetic_edid(sads=bytes([0x09, 0x57, 0x07, 0x3D, 0x07, 0x50]))
        patched, changed = edid_dts.patch_edid(raw)
        self.assertFalse(changed)
        self.assertEqual(patched, raw)

    def test_shifts_dtd_bytes_when_present(self):
        fake_dtd = bytes([0x02, 0x3A, 0x80, 0x18, 0x71] + [0x11] * 13)
        raw = make_synthetic_edid(sads=bytes([0x09, 0x57, 0x07]), dtd_bytes=fake_dtd)
        patched, changed = edid_dts.patch_edid(raw)
        self.assertTrue(changed)
        self.assertEqual(sum(patched[128:256]) % 256, 0)
        new_dtd = patched[130]
        self.assertEqual(patched[128 + new_dtd : 128 + new_dtd + 18], fake_dtd)

    def test_refuses_when_no_padding_left(self):
        raw = make_synthetic_edid(
            sads=bytes([0x09, 0x57, 0x07]),
            dtd_bytes=bytes([0xAA] * (125 - 8)),
        )
        with self.assertRaises(ValueError):
            edid_dts.patch_edid(raw)

    def test_roundtrip_txt_format(self):
        raw = make_synthetic_edid(sads=bytes([0x09, 0x57, 0x07]))
        txt = edid_dts.format_edid_txt(raw)
        self.assertEqual(edid_dts.parse_edid_txt(txt), raw)


if __name__ == "__main__":
    unittest.main()
