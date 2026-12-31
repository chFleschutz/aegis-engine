#!/usr/bin/env python3
"""Updates the reference images (tests/device/golden/) of the golden tests whose names match a regex.

Renders each test's frame with the build of a preset (build it first), as the test does but with
--screenshot, and compares it with aegis-test, by the rule the test uses. A reference that still
matches stays as it is; one that doesn't is replaced, and the tool prints its path, the numbers and
the path of an image of the differences. Look at each replaced reference before committing it. The
references hold on the dev GPU only (tests/README.md, "Reference images").

A game's golden test compares the screenshot its smoke test saves, so the tool runs that one through
ctest. A test with a TOLERANCE of its own borrows another test's reference: it is checked, and never
replaces the image. Neither does a second test of a reference this run has replaced: when the frames
of all its tests don't match the new image, the tool reports it, and it names the tests left out.

The frames and the images of the differences are kept in build/<preset>/update-golden/ (a game's
beside its screenshot). The references are written as RGB PNGs, small ones: a filter chosen for each
row and the strongest deflate. Without alpha, they suit a TOLERANCE, which counts it, only when the
frame is opaque. Needs Python alone.

Usage: tools/update-golden.py [--preset <name>] [--force] <regex>
       --preset  the build to render with (default: windows-clang-debug)
       --force   replace the references that match too
Exits with 1 when a test couldn't be run or its reference is left not matching.
"""

import argparse
import json
import struct
import subprocess
import sys
import zlib
from dataclasses import dataclass
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"
# A filtered byte's distance from 0, as a signed value: what a row's filter is chosen by
DISTANCE = bytes(min(value, 256 - value) for value in range(256))


class Failure(Exception):
    pass


# --- PNG ---------------------------------------------------------------------------------------------


def paeth(a: int, b: int, c: int) -> int:
    to_a, to_b, to_c = abs(b - c), abs(a - c), abs(a + b - c - c)
    return a if to_a <= to_b and to_a <= to_c else b if to_b <= to_c else c


def read_png(path: Path) -> tuple[int, int, list[bytes]]:
    """The size and the rows, as RGB, of an 8-bit RGB or RGBA PNG (what stb_image_write writes)."""
    data = path.read_bytes()
    if not data.startswith(PNG_SIGNATURE):
        raise Failure(f"{path} is no PNG")
    header, packed, at = b"", b"", len(PNG_SIGNATURE)
    while at < len(data):
        length, kind = struct.unpack_from(">I4s", data, at)
        body = data[at + 8:at + 8 + length]
        if kind == b"IHDR":
            header = body
        elif kind == b"IDAT":
            packed += body
        at += length + 12
    width, height, depth, color, _, _, interlaced = struct.unpack(">IIBBBBB", header)
    if depth != 8 or color not in (2, 6) or interlaced:
        raise Failure(f"{path} is no 8-bit RGB or RGBA PNG")

    texel = 3 if color == 2 else 4
    stride = width * texel
    raw = zlib.decompress(packed)
    above = bytes(stride)
    rows = []
    for y in range(height):
        start = y * (stride + 1)
        kind = raw[start]
        row = bytearray(raw[start + 1:start + 1 + stride])
        if kind == 1:
            for i in range(texel, stride):
                row[i] = (row[i] + row[i - texel]) & 255
        elif kind == 2:
            row = bytearray([(x + b) & 255 for x, b in zip(row, above)])
        elif kind == 3:
            for i in range(stride):
                left = row[i - texel] if i >= texel else 0
                row[i] = (row[i] + ((left + above[i]) >> 1)) & 255
        elif kind == 4:
            for i in range(texel):
                row[i] = (row[i] + above[i]) & 255
            for i in range(texel, stride):
                row[i] = (row[i] + paeth(row[i - texel], above[i], above[i - texel])) & 255
        above = bytes(row)
        if texel == 4:
            rgb = bytearray(width * 3)
            for channel in range(3):
                rgb[channel::3] = row[channel::4]
            rows.append(bytes(rgb))
        else:
            rows.append(above)
    return width, height, rows


def write_png(path: Path, width: int, height: int, rows: list[bytes]) -> None:
    """Writes RGB rows, each with the filter whose bytes are nearest to 0 in sum."""
    filtered = bytearray()
    above = bytes(width * 3)
    for row in rows:
        left = bytes(3) + row[:-3]
        corner = bytes(3) + above[:-3]
        candidates = [
            row,
            bytes([(x - a) & 255 for x, a in zip(row, left)]),
            bytes([(x - b) & 255 for x, b in zip(row, above)]),
            bytes([(x - ((a + b) >> 1)) & 255 for x, a, b in zip(row, left, above)]),
            bytes([(x - paeth(a, b, c)) & 255 for x, a, b, c in zip(row, left, above, corner)]),
        ]
        costs = [sum(candidate.translate(DISTANCE)) for candidate in candidates]
        best = costs.index(min(costs))
        filtered.append(best)
        filtered += candidates[best]
        above = row

    def chunk(kind: bytes, body: bytes) -> bytes:
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))

    path.write_bytes(PNG_SIGNATURE + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
                     + chunk(b"IDAT", zlib.compress(bytes(filtered), 9)) + chunk(b"IEND", b""))


# --- The golden tests --------------------------------------------------------------------------------


@dataclass
class GoldenTest:
    name: str
    program: str           # aegis-test
    args: list[str]        # Its arguments without the comparison
    reference: Path
    tolerance: str | None  # Of a test with TOLERANCE (--compare); None: --reference
    folder: str            # The working directory
    timeout: float
    skip_code: int | None
    fixtures: list[str]    # The tests that run first: a game's, which saves the screenshot --image names

    def comparison(self, reference: Path) -> list[str]:
        if self.tolerance is None:
            return ["--reference", reference.as_posix()]
        return ["--compare", reference.as_posix(), "--tolerance", self.tolerance]


def list_tests(preset: str, *filters: str) -> list[GoldenTest]:
    listed = subprocess.run(["ctest", "--preset", preset, "-L", "golden", *filters, "--show-only=json-v1"],
                            cwd=ROOT, capture_output=True, text=True, encoding="utf-8")
    if listed.returncode != 0:
        raise Failure(f"ctest can't list the tests of {preset}:\n{listed.stderr.strip()}")
    entries = []
    for test in json.loads(listed.stdout)["tests"]:
        entries.append((test, {p["name"]: p["value"] for p in test.get("properties", [])}))

    tests = []
    for test, properties in entries:
        if "golden" not in properties.get("LABELS", []):
            continue  # A fixture, listed with the test that needs it
        if "command" not in test:
            raise Failure(f"{test['name']} has no program: build {preset} first")
        program, *args = test["command"]
        values = {}
        for option in ("--reference", "--compare", "--tolerance"):
            if option in args:
                at = args.index(option)
                values[option] = args[at + 1]
                del args[at:at + 2]
        required = set(properties.get("FIXTURES_REQUIRED", []))
        tests.append(GoldenTest(
            name=test["name"], program=program, args=args,
            reference=Path(values.get("--reference") or values["--compare"]),
            tolerance=None if "--reference" in values else values.get("--tolerance", "0"),
            folder=properties.get("WORKING_DIRECTORY", str(ROOT)),
            timeout=properties.get("TIMEOUT", 600.0),
            skip_code=properties.get("SKIP_RETURN_CODE"),
            fixtures=[t["name"] for t, p in entries if required & set(p.get("FIXTURES_SETUP", []))]))
    return tests


def menu_path(path: Path) -> Path:
    """Where --gameplay keeps the pause menu's frame (menuPath in tests/device/checks/gameplay.cpp)."""
    return path.with_name(f"{path.stem}-menu{path.suffix}")


def run(command: list[str], folder: str, timeout: float) -> tuple[int, str]:
    try:
        done = subprocess.run(command, cwd=folder, timeout=timeout, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                              text=True, encoding="utf-8", errors="replace")
    except subprocess.TimeoutExpired:
        raise Failure(f"ran longer than {timeout:.0f} s") from None
    except OSError as error:
        raise Failure(f"{command[0]} didn't start: {error}") from None
    return done.returncode, done.stdout.strip()


def render(test: GoldenTest, preset: str, frames: Path) -> list[tuple[Path, Path]]:
    """Runs the test's program and returns the frames it saved, each with its reference."""
    if "--image" in test.args:
        shot = Path(test.args[test.args.index("--image") + 1])
        shot.unlink(missing_ok=True)
        names = "|".join(name.replace(".", "[.]") for name in test.fixtures)
        code, output = run(["ctest", "--preset", preset, "-R", f"^({names})$", "--output-on-failure"], str(ROOT), test.timeout)
        pairs = [(shot, test.reference)]
    else:
        shot = frames / f"{test.name}.png"
        pairs = [(shot, test.reference)]
        if "--gameplay" in test.args:
            pairs.append((menu_path(shot), menu_path(test.reference)))
        for saved, _ in pairs:
            saved.unlink(missing_ok=True)
        code, output = run([test.program, *test.args, "--screenshot", shot.as_posix()], test.folder, test.timeout)
    if code != 0 and code == test.skip_code:
        raise Failure("was skipped: this device lacks a feature it needs")
    if code != 0:
        raise Failure(f"the run failed (exit code {code}), its reference stays:\n{output}")
    for saved, _ in pairs:
        if not saved.exists():
            raise Failure(f"the run saved no {saved}")
    return pairs


def compare(test: GoldenTest, shot: Path, reference: Path) -> tuple[bool, str]:
    """Whether the frame matches, by aegis-test, and the numbers it prints."""
    if not reference.exists():
        return False, "there was no reference"
    code, output = run([test.program, "--image", shot.as_posix(), *test.comparison(reference)], test.folder, test.timeout)
    if code not in (0, 1):
        raise Failure(f"comparing {shot} failed (exit code {code}):\n{output}")
    return code == 0, output.split(f"{reference.as_posix()}: ")[-1]


def shown(path: Path) -> str:
    return path.relative_to(ROOT).as_posix() if path.is_relative_to(ROOT) else path.as_posix()


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("regex", help="the names of the tests, as ctest -R takes them")
    parser.add_argument("--preset", default="windows-clang-debug", help="the build to render with (default: %(default)s)")
    parser.add_argument("--force", action="store_true", help="replace the references that match too")
    options = parser.parse_args()

    # The tests that own a reference come first, so that one with a TOLERANCE is compared with the new image
    tests = sorted(list_tests(options.preset, "-R", options.regex), key=lambda test: test.tolerance is not None)
    if not tests:
        raise Failure(f"no golden test of {options.preset} matches '{options.regex}' (only Debug builds have them)")
    golden = list_tests(options.preset)
    owned = {test.reference for test in golden if test.tolerance is None}

    frames = ROOT / "build" / options.preset / "update-golden"
    frames.mkdir(parents=True, exist_ok=True)
    replaced: list[Path] = []
    left: list[tuple[GoldenTest, Path, Path]] = []  # The frames that matched a reference as it was, and that reference
    failed = False
    for test in tests:
        try:
            for shot, reference in render(test, options.preset, frames):
                matches, numbers = compare(test, shot, reference)
                name = shown(reference)
                borrowed = test.tolerance is not None and test.reference in owned
                if reference in replaced or borrowed:
                    if matches:
                        print(f"{test.name}: matches {name}\n    {numbers}", flush=True)
                    else:
                        why = "another test's, which this run replaced" if reference in replaced else "another test's"
                        print(f"{test.name}: DOESN'T MATCH {name}, {why}\n    {numbers}", flush=True)
                        failed = True
                elif matches and not options.force:
                    print(f"{test.name}: matches {name}, left as it is\n    {numbers}", flush=True)
                    left.append((test, shot, reference))
                else:
                    before = f"{reference.stat().st_size:,}" if reference.exists() else "0"
                    try:
                        image = read_png(shot)
                    except (zlib.error, struct.error, IndexError) as error:
                        raise Failure(f"{shot} is damaged: {error}") from None
                    write_png(reference, *image)
                    replaced.append(reference)
                    print(f"{test.name}: replaced {name}, {before} -> {reference.stat().st_size:,} bytes\n    {numbers}", flush=True)
                    for other, frame, _ in [entry for entry in left if entry[2] == reference]:
                        matches, numbers = compare(other, frame, reference)
                        if not matches:
                            print(f"{other.name}: DOESN'T MATCH {name} any more\n    {numbers}", flush=True)
                            failed = True
        except Failure as failure:
            print(f"{test.name}: {failure}", flush=True)
            failed = True

    if replaced:
        print("\nLook at each replaced image before you commit it:")
        for reference in replaced:
            print(f"    {shown(reference)}")
        selected = {test.name for test in tests}
        others = [test.name for test in golden if test.reference in replaced and test.name not in selected]
        if others:
            print("\nThese tests share a replaced image and weren't checked against it:")
            for name in others:
                print(f"    {name}")
    return 1 if failed else 0


if __name__ == "__main__":
    # A run's output may hold any character, and a pipe on Windows takes the code page's alone
    sys.stdout.reconfigure(encoding="utf-8")
    sys.stderr.reconfigure(encoding="utf-8")
    try:
        sys.exit(main())
    except Failure as failure:
        sys.exit(f"update-golden.py: {failure}")
