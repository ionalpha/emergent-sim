#!/usr/bin/env python3
"""Removes metadata chunks from PNG files in place (tIME, tEXt, zTXt, iTXt, eXIf and the like).
Only the chunks a decoder needs are kept, so a published picture carries no timestamp.

    python -I tools/media/strip_png.py <file.png> [<file.png> ...]
"""
import struct
import sys

KEEP = {b"IHDR", b"PLTE", b"IDAT", b"IEND", b"tRNS", b"gAMA", b"cHRM", b"sRGB", b"iCCP", b"sBIT",
        b"pHYs", b"acTL", b"fcTL", b"fdAT"}
SIGNATURE = b"\x89PNG\r\n\x1a\n"


def strip(path):
    with open(path, "rb") as f:
        data = f.read()
    if data[:8] != SIGNATURE:
        raise ValueError(f"{path} is not a PNG")
    out = [SIGNATURE]
    removed = []
    pos = 8
    while pos < len(data):
        (length,) = struct.unpack(">I", data[pos:pos + 4])
        kind = data[pos + 4:pos + 8]
        if kind in KEEP:
            out.append(data[pos:pos + 12 + length])
        else:
            removed.append(kind.decode("ascii", "replace"))
        pos += 12 + length
    with open(path, "wb") as f:
        f.write(b"".join(out))
    return removed


if __name__ == "__main__":
    for p in sys.argv[1:]:
        gone = strip(p)
        print(f"{p}: removed {gone if gone else 'nothing'}")
