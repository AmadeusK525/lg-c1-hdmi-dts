#!/usr/bin/env python
# SPDX-License-Identifier: GPL-2.0-only
# edid-dts.py -- surgically append a DTS 5.1 (48 kHz) SAD to a webOS edid_file_rw dump.
# Works on both Python 2.7 (webOS 6) and Python 3.
import sys

DTS_SAD = [0x3D, 0x07, 0x50]  # Format 7 (DTS), 6 ch (5.1), 32/44.1/48 kHz, max 1536 kbps


def parse_edid_txt(text):
    out = bytearray()
    for tok in text.split():
        out.append(int(tok, 16))
    return out


def format_edid_txt(buf):
    lines = []
    for row in range(0, len(buf), 16):
        lines.append(" ".join("0x%02x" % b for b in buf[row : row + 16]))
    return "\n".join(lines) + "\n"


def patch_edid(raw):
    buf = bytearray(raw)
    if len(buf) < 256 or (len(buf) % 128) != 0:
        raise ValueError("unexpected EDID length: %d" % len(buf))
    if sum(buf[:128]) % 256 != 0:
        raise ValueError("block 0 checksum invalid")
    b1 = bytearray(buf[128:256])
    if sum(b1) % 256 != 0:
        raise ValueError("block 1 checksum invalid")
    if b1[0] != 0x02:
        raise ValueError("block 1 is not CEA-861 (tag=0x%02x)" % b1[0])

    dtd = b1[2]
    if dtd < 4 or dtd > 127:
        raise ValueError("invalid CEA DTD offset: %d" % dtd)

    adb_off = None
    adb_len = 0
    i = 4
    while i < dtd:
        hdr = b1[i]
        tag = (hdr >> 5) & 0x7
        ln = hdr & 0x1F
        if i + 1 + ln > dtd:
            raise ValueError("corrupt CEA data block at %d" % i)
        if tag == 1:
            adb_off = i
            adb_len = ln
            for j in range(0, ln, 3):
                if j + 3 <= ln and ((b1[i + 1 + j] >> 3) & 0xF) == 7:
                    return buf, False
        i += 1 + ln

    if adb_off is None:
        raise ValueError("no CEA Audio Data Block found")
    if adb_len + 3 > 31:
        raise ValueError("Audio Data Block too large to extend (%d bytes)" % adb_len)
    if b1[124:127] != bytearray([0, 0, 0]):
        raise ValueError("not enough free padding in CEA block 1 (need 3 zero bytes before checksum)")

    insert_at = adb_off + 1 + adb_len
    new_b1 = bytearray(128)
    new_b1[:adb_off] = b1[:adb_off]
    new_b1[adb_off] = (1 << 5) | (adb_len + 3)
    new_b1[adb_off + 1 : insert_at] = b1[adb_off + 1 : insert_at]
    new_b1[insert_at : insert_at + 3] = bytearray(DTS_SAD)
    new_b1[insert_at + 3 : 127] = b1[insert_at:124]
    new_b1[2] = dtd + 3
    new_b1[127] = (256 - (sum(new_b1[:127]) % 256)) % 256

    if sum(new_b1) % 256 != 0:
        raise ValueError("recomputed block 1 checksum failed")

    buf[128:256] = new_b1
    return buf, True


def main(argv):
    if len(argv) != 3:
        sys.stderr.write("usage: %s <in_edid_txt> <out_edid_txt>\n" % argv[0])
        return 2
    with open(argv[1], "r") as f:
        raw = parse_edid_txt(f.read())
    patched, changed = patch_edid(raw)
    with open(argv[2], "w") as f:
        f.write(format_edid_txt(patched))
    sys.stdout.write("patched=%d bytes=%d\n" % (1 if changed else 0, len(patched)))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
