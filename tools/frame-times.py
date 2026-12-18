#!/usr/bin/env python3
"""Summarizes a frame-time log, the CSV that an engine run with `--frame-times <csv>` writes.

Prints the frame count and the time they span, the median and the longest frame, and how many frames
took over 4x the median (the bar #549 measured against). Then each phase's median and maximum, and
the slow frames, each with the phase that took the most of it. A frame's time is its `interval_us`,
from its start to the next frame's start; the phases add up to it.

The phases, as `Engine::frame` marks them: `events` the window's events and input, `shell` the
shell's UI (`runShell`), `worlds` the asset library's update and `updateWorlds`, `flush`
`Device::flushUploads`, `prepare` the frame scene and `FrameGraph::prepare`, and `render` the rest:
recording, submitting and waiting for the next frame.

A windowed run on a desktop picks up other apps' spikes: compare against a control run and a rerun
before calling a slow frame a regression (docs/agent-notes.md, "Frame timings need a control run").

Usage: tools/frame-times.py <csv> [--skip <seconds>] [--slow <n>]
       --skip leaves out the frames of the first <seconds> (start-up and loading), --slow lists at most
       <n> slow frames, the longest first (default 20).
"""

import argparse
import csv
import statistics
import sys

PHASES = ["events", "shell", "worlds", "flush", "prepare", "render"]
SLOW_FACTOR = 4.0


def read_rows(path: str) -> list[dict[str, int]]:
    with open(path, newline="", encoding="utf-8") as file:
        reader = csv.DictReader(file)
        missing = {"frame", "interval_us", *(f"{phase}_us" for phase in PHASES)} - set(reader.fieldnames or [])
        if missing:
            sys.exit(f"{path}: not a frame-time log, missing columns {', '.join(sorted(missing))}")
        return [{key: int(value) for key, value in row.items()} for row in reader]


def skip_start(rows: list[dict[str, int]], seconds: float) -> list[dict[str, int]]:
    elapsed_us = 0
    for index, row in enumerate(rows):
        if elapsed_us >= seconds * 1e6:
            return rows[index:]
        elapsed_us += row["interval_us"]
    return []


def ms(us: float) -> str:
    return f"{us / 1000:.2f} ms"


def main() -> None:
    parser = argparse.ArgumentParser(description="Summarizes a --frame-times CSV.")
    parser.add_argument("csv")
    parser.add_argument("--skip", type=float, default=0.0, metavar="seconds", help="leave out the first <seconds>")
    parser.add_argument("--slow", type=int, default=20, metavar="n", help="list at most <n> slow frames")
    args = parser.parse_args()

    rows = read_rows(args.csv)
    total = len(rows)
    rows = skip_start(rows, args.skip)
    if not rows:
        sys.exit(f"{args.csv}: no frames after the first {args.skip:g} s ({total} in all)")

    intervals = [row["interval_us"] for row in rows]
    median = statistics.median(intervals)
    slow = [row for row in rows if row["interval_us"] > SLOW_FACTOR * median]

    skipped = f", {total - len(rows)} skipped" if len(rows) < total else ""
    print(f"frames   {len(rows)} (frame {rows[0]['frame']} to {rows[-1]['frame']}{skipped})")
    print(f"span     {sum(intervals) / 1e6:.2f} s")
    print(f"median   {ms(median)}")
    print(f"max      {ms(max(intervals))} (frame {max(rows, key=lambda row: row['interval_us'])['frame']})")
    print(f"slow     {len(slow)} over {SLOW_FACTOR:g}x the median ({ms(SLOW_FACTOR * median)})")

    print("\nphase    median      max")
    for phase in PHASES:
        times = [row[f"{phase}_us"] for row in rows]
        print(f"{phase:<8} {ms(statistics.median(times)):>9} {ms(max(times)):>11}")

    if slow:
        shown = sorted(slow, key=lambda row: row["interval_us"], reverse=True)[: args.slow]
        more = f", the {len(shown)} longest" if len(shown) < len(slow) else ""
        print(f"\nslow frames{more}:")
        print("frame        time  phase    its time")
        for row in shown:
            phase = max(PHASES, key=lambda name: row[f"{name}_us"])
            print(f"{row['frame']:<7} {ms(row['interval_us']):>10}  {phase:<8} {ms(row[f'{phase}_us']):>9}")


if __name__ == "__main__":
    main()
