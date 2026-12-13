#!/usr/bin/env python3
"""Checks a log written by the game's --frame-times against its format, and its summary against its frames."""

import argparse
import math
import re
import sys

PARTS = ["input", "simulation", "other", "scene", "geometry", "draw", "readback", "shadows", "glow", "cockpit", "copy",
         "overlay", "upload", "swap", "wait"]
HEADER = ["frame", "start_s", "width", "height", "renderer", "total_ms"] + [part + "_ms" for part in PARTS]
WARM_UP = 1.0


def fail(message):
    sys.exit(f"{ARGS.log}: {message}")


def main():
    with open(ARGS.log, encoding="utf-8") as file:
        lines = file.read().splitlines()
    if not lines or lines[0] != "# corncob-frame-times 1":
        fail("the first line is not the version line")
    comments = [line for line in lines[1:] if line.startswith("#")]
    rows = [line for line in lines[1:] if not line.startswith("#")]
    if not rows or rows[0].split(",") != HEADER:
        fail("the header line is missing or wrong")
    description = comments[0] if comments else ""
    for text in ARGS.describes:
        if text not in description:
            fail(f"the description does not say {text!r}: {description}")
    frames = []
    for number, line in enumerate(rows[1:]):
        fields = line.split(",")
        if len(fields) != len(HEADER):
            fail(f"frame line {number} has {len(fields)} fields")
        if int(fields[0]) != number:
            fail(f"frame line {number} is numbered {fields[0]}")
        if fields[4] != ARGS.renderer:
            fail(f"frame {number} was drawn by {fields[4]}, not {ARGS.renderer}")
        start, total = float(fields[1]), float(fields[5])
        parts = dict(zip(PARTS, map(float, fields[6:])))
        if int(fields[2]) <= 0 or int(fields[3]) <= 0 or total <= 0 or min(parts.values()) < 0:
            fail(f"frame {number} has a size or time out of range")
        if abs(sum(parts.values()) - total) > 0.01:
            fail(f"frame {number}'s parts add up to {sum(parts.values()):.3f} ms, not {total:.3f} ms")
        if frames and start < frames[-1][0]:
            fail(f"frame {number} starts before the frame before it")
        frames.append((start, total, parts))
    if not frames:
        fail("there are no frames")
    if frames[-1][0] < ARGS.lasting:
        fail(f"the last frame starts at {frames[-1][0]:.1f} s, before {ARGS.lasting} s")
    for part in ARGS.timed:
        if not any(parts[part] > 0 for _, _, parts in frames):
            fail(f"no frame timed {part}")
    for part in ARGS.untimed:
        if any(parts[part] > 0 for _, _, parts in frames):
            fail(f"a frame timed {part}")
    # The summary, worked out again from the frames, whose times the log rounds to a microsecond.
    counted = sorted((total for start, total, _ in frames if start >= WARM_UP), reverse=True)
    if not counted:
        fail("no frames came after the warm-up")
    mean = sum(counted) / len(counted)

    def low(per):
        taken = max(1, math.ceil(len(counted) / per))
        return sum(counted[:taken]) / taken

    over = sum(1 for total in counted if total > 1000 / 30)
    part_means = {part: sum(parts[part] for start, _, parts in frames if start >= WARM_UP) / len(counted) for part in PARTS}
    summary = {}
    for line in comments:
        if match := re.fullmatch(r"# summary: (\d+) frames after the first 1 s", line):
            summary["frames"] = int(match[1])
        elif match := re.fullmatch(r"# (mean|1% low|0\.1% low): ([\d.]+) ms \(([\d.]+) fps\)", line):
            summary[match[1]] = float(match[2])
            # The frame rate is the time's, to the tenth shown.
            if abs(float(match[3]) - 1000 / float(match[2])) > 0.05 + 1000 / float(match[2]) ** 2 * 0.005:
                fail(f"the summary's {match[1]} rate {match[3]} fps does not match {match[2]} ms")
        elif match := re.fullmatch(r"# worst: ([\d.]+) ms", line):
            summary["worst"] = float(match[1])
        elif match := re.fullmatch(r"# over 33 ms: (\d+) \(([\d.]+)%\)", line):
            summary["over"] = int(match[1])
            summary["over share"] = float(match[2])
        elif line.startswith("# mean parts (ms): "):
            fields = line.removeprefix("# mean parts (ms): ").split()
            summary["parts"] = fields[::2]
            summary.update({f"{part} part": float(value) for part, value in zip(fields[::2], fields[1::2])})
    expected = {"frames": len(counted), "mean": mean, "1% low": low(100), "0.1% low": low(1000), "worst": counted[0], "over": over,
                "parts": PARTS} | {f"{part} part": value for part, value in part_means.items()}
    for key, want in expected.items():
        if key not in summary:
            fail(f"the summary has no {key}")
        have = summary[key]
        if isinstance(want, float):
            matches = abs(have - want) <= 0.011
        elif key == "over":
            matches = abs(have - want) <= sum(1 for total in counted if abs(total - 1000 / 30) < 0.001)
        elif key == "frames":
            matches = abs(have - want) <= sum(1 for start, _, _ in frames if abs(start - WARM_UP) < 1e-6)
        else:
            matches = have == want
        if not matches:
            fail(f"the summary's {key} is {have}, not {want}")
    if abs(summary["over share"] - 100 * summary["over"] / summary["frames"]) > 0.006:
        fail(f"the summary's share over 33 ms, {summary['over share']}%, does not match its counts")
    print(f"{ARGS.log}: {len(frames)} frames, {len(counted)} after the warm-up, mean {mean:.2f} ms, 1% low {low(100):.2f} ms, "
          f"over 33 ms {over}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log")
    parser.add_argument("--renderer", choices=["cpu", "gpu"], required=True, help="the renderer every frame must name")
    parser.add_argument("--describes", action="append", default=[], help="text the log's description must contain; repeatable")
    parser.add_argument("--lasting", type=float, default=0, help="seconds by which the last frame must start")
    parser.add_argument("--timed", nargs="*", default=[], help="parts some frame must time")
    parser.add_argument("--untimed", nargs="*", default=[], help="parts no frame may time")
    ARGS = parser.parse_args()
    main()
