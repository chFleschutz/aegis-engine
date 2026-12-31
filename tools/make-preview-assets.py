#!/usr/bin/env python3
"""Writes the engine content's sphere and the editor's preview sky: content/sphere.obj and content/editor/preview_sky.hdr.

The sphere has the cube's size (radius 0.5 around the origin), its poles on Z and smooth normals. The sky is an
equirectangular image of a neutral grey studio: brighter above than below, a large warm key light and a weaker cool fill
light on the other side. Both suit a camera that looks along +Y, as the engine's default one does: the key light comes
from its upper left, and the sphere's texture seam is on the far side. To change how materials look in a preview, change
the numbers below and run the script again; the same numbers give the same bytes.

Usage: python tools/make-preview-assets.py [--out <folder>]
"""

import argparse
import math
import pathlib

SEGMENTS = 48
RINGS = 24
RADIUS = 0.5

SKY_WIDTH = 512
SKY_HEIGHT = 256
# Linear radiance of the studio, by the height of the direction (its z). It suits an AmbientLight of intensity 1, under
# which a white surface facing the key light stays below white
FLOOR = 0.03
HORIZON = 0.1
CEILING = 0.24
# Each light: azimuth from +X towards +Y and elevation, in degrees; the angles from its middle at which its edge starts
# and ends to fade, in degrees; its linear color, added to the studio's
LIGHTS = (
    (-140.0, 42.0, 14.0, 28.0, (5.0, 4.5, 3.9)),  # Key: warm
    (-25.0, 18.0, 10.0, 24.0, (0.9, 1.05, 1.25)),  # Fill: cool
)


def number(value: float) -> str:
    """'value' with at most six decimals and no negative zero."""
    text = f"{value:.6f}".rstrip("0").rstrip(".")
    return "0" if text == "-0" else text


def sphere() -> bytes:
    """The OBJ of a UV sphere whose image reads the right way round from outside, its top row at the +Z pole."""
    lines = ["# A sphere as big as the unit cube, written by tools/make-preview-assets.py", "o sphere"]
    normals = [(0.0, 0.0, 1.0)]
    for ring in range(1, RINGS):
        polar = math.pi * ring / RINGS
        for segment in range(SEGMENTS):
            azimuth = math.pi / 2 + math.tau * segment / SEGMENTS  # The seam is at +Y
            normals.append((math.sin(polar) * math.cos(azimuth), math.sin(polar) * math.sin(azimuth), math.cos(polar)))
    normals.append((0.0, 0.0, -1.0))
    lines += ["v " + " ".join(number(RADIUS * axis) for axis in normal) for normal in normals]
    # Each segment has a pole corner of its own, in its middle; the other rings have one more corner than segments
    lines += [f"vt {number((segment + 0.5) / SEGMENTS)} 1" for segment in range(SEGMENTS)]
    for ring in range(1, RINGS):
        lines += [f"vt {number(segment / SEGMENTS)} {number(1 - ring / RINGS)}" for segment in range(SEGMENTS + 1)]
    lines += [f"vt {number((segment + 0.5) / SEGMENTS)} 0" for segment in range(SEGMENTS)]
    lines += ["vn " + " ".join(number(axis) for axis in normal) for normal in normals]

    def corner(ring: int, segment: int) -> str:
        """The corner on 'ring' (1 to RINGS - 1) at the start of 'segment', as a face names it."""
        vertex = 2 + (ring - 1) * SEGMENTS + segment % SEGMENTS
        return f"{vertex}/{SEGMENTS + (ring - 1) * (SEGMENTS + 1) + segment + 1}/{vertex}"

    bottom = len(normals)
    bottom_uv = SEGMENTS + (RINGS - 1) * (SEGMENTS + 1)
    for segment in range(SEGMENTS):
        lines.append(f"f 1/{segment + 1}/1 {corner(1, segment)} {corner(1, segment + 1)}")
    for ring in range(1, RINGS - 1):
        for segment in range(SEGMENTS):
            lines.append(f"f {corner(ring, segment)} {corner(ring + 1, segment)} {corner(ring + 1, segment + 1)}")
            lines.append(f"f {corner(ring, segment)} {corner(ring + 1, segment + 1)} {corner(ring, segment + 1)}")
    for segment in range(SEGMENTS):
        lines.append(f"f {corner(RINGS - 1, segment)} {bottom}/{bottom_uv + segment + 1}/{bottom} {corner(RINGS - 1, segment + 1)}")
    return ("\n".join(lines) + "\n").encode("ascii")


def smoothstep(start: float, end: float, value: float) -> float:
    t = min(max((value - start) / (end - start), 0.0), 1.0)
    return t * t * (3 - 2 * t)


def direction(azimuth: float, elevation: float) -> tuple[float, float, float]:
    """The unit vector of two angles in radians."""
    return (math.cos(elevation) * math.cos(azimuth), math.cos(elevation) * math.sin(azimuth), math.sin(elevation))


def radiance(towards: tuple[float, float, float]) -> list[float]:
    """The linear color of the sky in the direction 'towards'."""
    height = towards[2]
    if height > 0:
        grey = HORIZON + (CEILING - HORIZON) * smoothstep(0, 1, height)
    else:
        grey = HORIZON + (FLOOR - HORIZON) * smoothstep(0, 0.5, -height)  # Darkens within 30 degrees
    color = [grey, grey, grey]
    for azimuth, elevation, start, end, light in LIGHTS:
        middle = direction(math.radians(azimuth), math.radians(elevation))
        angle = math.degrees(math.acos(min(max(sum(a * b for a, b in zip(towards, middle)), -1.0), 1.0)))
        strength = 1 - smoothstep(start, end, angle)
        color = [below + strength * channel for below, channel in zip(color, light)]
    return color


def rgbe(color: list[float]) -> bytes:
    """'color' as Radiance stores it: three mantissas and their shared exponent."""
    exponent = math.frexp(max(color))[1]
    return bytes(min(round(math.ldexp(channel, 8 - exponent)), 255) for channel in color) + bytes([exponent + 128])


def run_length(channel: bytes) -> bytes:
    """One channel of a row in Radiance's run-length encoding: runs of four and more, the rest as it is."""
    packed = bytearray()
    literal = bytearray()

    def flush() -> None:
        for start in range(0, len(literal), 128):
            part = literal[start : start + 128]
            packed.append(len(part))
            packed.extend(part)
        literal.clear()

    at = 0
    while at < len(channel):
        run = 1
        while run < 127 and at + run < len(channel) and channel[at + run] == channel[at]:
            run += 1
        if run >= 4:
            flush()
            packed += bytes((128 + run, channel[at]))
        else:
            literal += channel[at : at + run]
        at += run
    flush()
    return bytes(packed)


def sky() -> bytes:
    """The Radiance HDR of the studio, laid out as shaders/ibl/equirect_to_cube.slang reads it: the zenith (+Z) in the
    top row, +X in the middle column and +Y to the right of it."""
    data = bytearray(f"#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y {SKY_HEIGHT} +X {SKY_WIDTH}\n".encode("ascii"))
    for y in range(SKY_HEIGHT):
        elevation = math.pi * (0.5 - (y + 0.5) / SKY_HEIGHT)
        texels = [rgbe(radiance(direction(math.tau * ((x + 0.5) / SKY_WIDTH - 0.5), elevation))) for x in range(SKY_WIDTH)]
        data += bytes((2, 2, SKY_WIDTH >> 8, SKY_WIDTH & 0xFF))
        for channel in range(4):
            data += run_length(bytes(texel[channel] for texel in texels))
    return bytes(data)


def main() -> None:
    root = pathlib.Path(__file__).resolve().parent.parent
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--out", type=pathlib.Path, default=root / "content", help="the content folder to write to (default content/)")
    args = parser.parse_args()
    for path, data in ((args.out / "sphere.obj", sphere()), (args.out / "editor" / "preview_sky.hdr", sky())):
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
        print(f"Wrote {path} ({len(data)} bytes)")


if __name__ == "__main__":
    main()
