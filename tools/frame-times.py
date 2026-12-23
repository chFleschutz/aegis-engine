#!/usr/bin/env python3
"""Summarizes a frame-time log, the CSV that an engine run with `--frame-times <csv>` writes.

Prints the frame count and the time they span, the median and the longest frame, and how many frames
took over 4x the median (the bar #549 measured against). Then each phase's median and maximum, and
the slow frames, each with the phase that took the most of it. A frame's time is its `interval_us`,
from its start to the next frame's start; the phases add up to it.

The phases, as `Engine::frame` marks them: `events` the window's events and input, `shell` the
shell's UI (`runShell`), `assets` the worlds' input and the asset library's update (the uploads),
`worlds` `updateWorlds`, `flush` `Device::flushUploads`, `prepare` the frame scene and
`FrameGraph::prepare`, `render` recording, submitting and presenting, and `limit` the rest: the wait for
the frame limit (`--frame-limit`), next to nothing without one. In a log from before `assets_us`, `worlds`
holds that phase too; in one from before `limit_us`, `render` does.

A log with the counters `wait_us`, `upload_bytes`, `job_us` and `loading` also gets its frames after
frame 1 in two groups: the loading frames, up to the one that published the last asset (the one after
the last that ended with assets still loading), and the settled frames after it. Each group lists the phases, the whole `frame`, `main` (the main
thread's own time, `interval_us - wait_us - limit_us`) and `wait` (the part of `render` that waited for the GPU
or the display), then the megabytes (2^20 bytes) uploaded per frame and the average number of threads
busy with jobs (`job_us / interval_us`; a job counts in the frame it ends in).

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

PHASES = ["events", "shell", "assets", "worlds", "flush", "prepare", "render", "limit"]
# The columns older logs lack
ADDED_PHASES = {"assets", "limit"}
COUNTERS = {"wait_us", "upload_bytes", "job_us", "loading"}
FIRST_GROUPED_FRAME = 2  # Frames 0 and 1 are the start-up's, whatever loads
SLOW_FACTOR = 4.0


def read_rows(path: str) -> list[dict[str, int]]:
    with open(path, newline="", encoding="utf-8") as file:
        reader = csv.DictReader(file)
        missing = {"frame", "interval_us", *(f"{phase}_us" for phase in PHASES if phase not in ADDED_PHASES)} - set(reader.fieldnames or [])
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


def split_loading(rows: list[dict[str, int]]) -> tuple[list[dict[str, int]], list[dict[str, int]]]:
    grouped = [row for row in rows if row["frame"] >= FIRST_GROUPED_FRAME]
    # Assets publish before the frame's end, so the frame that uploads the last one ends with none loading
    settled = max((index + 2 for index, row in enumerate(grouped) if row["loading"] > 0), default=0)
    return grouped[:settled], grouped[settled:]


def ms(us: float) -> str:
    return f"{us / 1000:.2f} ms"


def print_times(name: str, times: list[int]) -> None:
    print(f"{name:<8} {ms(statistics.median(times)):>9} {ms(max(times)):>11}")


def print_group(name: str, rows: list[dict[str, int]], phases: list[str]) -> None:
    if not rows:
        print(f"\n{name} frames: none")
        return
    span_us = sum(row["interval_us"] for row in rows)
    print(f"\n{name} frames: {len(rows)} (frame {rows[0]['frame']} to {rows[-1]['frame']}), {span_us / 1e6:.2f} s")
    print("phase    median      max")
    for phase in phases:
        print_times(phase, [row[f"{phase}_us"] for row in rows])
    print_times("frame", [row["interval_us"] for row in rows])
    print_times("main", [row["interval_us"] - row["wait_us"] - row.get("limit_us", 0) for row in rows])
    print_times("wait", [row["wait_us"] for row in rows])
    print(f"uploaded {sum(row['upload_bytes'] for row in rows) / len(rows) / 2**20:.2f} MB per frame")
    print(f"jobs     {sum(row['job_us'] for row in rows) / max(span_us, 1):.2f} threads busy on average")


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

    phases = [phase for phase in PHASES if f"{phase}_us" in rows[0]]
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
    for phase in phases:
        print_times(phase, [row[f"{phase}_us"] for row in rows])

    if COUNTERS <= rows[0].keys():
        loading, settled = split_loading(rows)
        print_group("loading", loading, phases)
        print_group("settled", settled, phases)

    if slow:
        shown = sorted(slow, key=lambda row: row["interval_us"], reverse=True)[: args.slow]
        more = f", the {len(shown)} longest" if len(shown) < len(slow) else ""
        print(f"\nslow frames{more}:")
        print("frame        time  phase    its time")
        for row in shown:
            phase = max(phases, key=lambda name: row[f"{name}_us"])
            print(f"{row['frame']:<7} {ms(row['interval_us']):>10}  {phase:<8} {ms(row[f'{phase}_us']):>9}")


if __name__ == "__main__":
    main()
