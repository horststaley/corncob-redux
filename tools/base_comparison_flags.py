#!/usr/bin/env python3
"""Prints the corncob_capture flags that both sides of a byte-for-byte comparison with the base commit take.

CI's capture jobs draw each scene with the base commit's corncob_capture and with this commit's, and expect the same
bytes. A change that redraws part of the default picture on purpose names here the flags that leave that part out of
both, and what they leave out. A change that redraws a look itself names, in REDRAWN, the look flags whose comparisons
the jobs skip, which --redrawn prints. Both apply only while this file differs from the base's copy, so they lapse by
themselves once the change is the base, and every comparison is whole again.
"""

import argparse
import filecmp
import os
import pathlib

# Nothing of the default picture is redrawn.
FLAGS = ""
LEFT_OUT = ""
# GEN-73 redraws both shadow looks as flat shades of what they fall on; their own jobs capture them.
REDRAWN = ("--aircraft-shadows", "--building-shadows")
REDRAWN_WHY = "the aircraft and building shadows, which this change redraws as flat shades of what they fall on"


def main():
    mine = pathlib.Path(__file__)
    base = pathlib.Path(ARGS.base_tree, "tools", mine.name)
    if base.is_file() and filecmp.cmp(mine, base, shallow=False):
        return
    if ARGS.redrawn:
        printed = " ".join(REDRAWN)
        note = f"This comparison with the base skipped the captures with `{printed}`, leaving out {REDRAWN_WHY}."
    else:
        printed = FLAGS
        note = f"Both sides of this comparison with the base drew with `{FLAGS}`, leaving out {LEFT_OUT}."
    if not printed:
        return
    print(printed)
    summary = os.environ.get("GITHUB_STEP_SUMMARY")
    if summary:
        with open(summary, "a", encoding="utf-8") as file:
            file.write(note + "\n\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("base_tree", help="the base commit's checked-out tree")
    parser.add_argument("--redrawn", action="store_true", help="print the look flags whose comparisons to skip instead")
    ARGS = parser.parse_args()
    main()
