#!/usr/bin/env python3
"""Writes the neutral color lookup table, the one a look is graded from: content/neutral_lut.png.

An N×N×N table in an N²×N image (N = 32 by default): N slices side by side, red across a slice, green down it and blue
picking the slice, each texel its own color, so the renderer maps every color to itself through it. Grade a screenshot
that holds it in an image editor, cut the graded table back out, and name it in a PostProcess's colorLut (imported
with "srgb": false in its sidecar).

Usage: python tools/make-neutral-lut.py [--size N] [--out <png>]
"""

import argparse
import pathlib
import struct
import zlib


def chunk(kind: bytes, data: bytes) -> bytes:
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)


def neutral_lut(size: int) -> bytes:
    """The PNG of the neutral table of 'size' (8-bit RGB)."""
    level = [round(i * 255 / (size - 1)) for i in range(size)]
    rows = []
    for green in range(size):
        row = bytearray([0])  # Filter type: none
        for blue in range(size):
            for red in range(size):
                row += bytes((level[red], level[green], level[blue]))
        rows.append(bytes(row))
    header = struct.pack(">IIBBBBB", size * size, size, 8, 2, 0, 0, 0)  # 8-bit RGB
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(b"".join(rows), 9)) + chunk(b"IEND", b"")


def main() -> None:
    root = pathlib.Path(__file__).resolve().parent.parent
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--size", type=int, default=32, help="N, from 2 to 64 (default 32)")
    parser.add_argument("--out", type=pathlib.Path, default=root / "content" / "neutral_lut.png")
    args = parser.parse_args()
    if not 2 <= args.size <= 64:
        parser.error("--size must be from 2 to 64")
    args.out.write_bytes(neutral_lut(args.size))
    print(f"Wrote {args.out} ({args.size * args.size}x{args.size})")


if __name__ == "__main__":
    main()
