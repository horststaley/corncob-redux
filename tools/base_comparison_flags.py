#!/usr/bin/env python3
"""Prints the corncob_capture flags that both sides of a byte-for-byte comparison with the base commit take.

CI's capture jobs draw each scene with the base commit's corncob_capture and with this commit's, and expect the same
bytes. A change that redraws part of the default picture on purpose names here the flags that leave that part out of
both, and what they leave out. The flags apply only while this file differs from the base's copy, so they lapse by
themselves once the change is the base, and every comparison is whole again.
"""

import argparse
import filecmp
import os
import pathlib

# No ground dots: they are chosen by where the camera is now, with more of them towards the horizon, and sized anew.
FLAGS = "--detail=0"
LEFT_OUT = "the ground dots, which this change places and sizes anew"


def main():
    mine = pathlib.Path(__file__)
    base = pathlib.Path(ARGS.base_tree, "tools", mine.name)
    if base.is_file() and filecmp.cmp(mine, base, shallow=False):
        return
    print(FLAGS)
    summary = os.environ.get("GITHUB_STEP_SUMMARY")
    if summary:
        with open(summary, "a", encoding="utf-8") as file:
            file.write(f"Both sides of this comparison with the base drew with `{FLAGS}`, leaving out {LEFT_OUT}.\n\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("base_tree", help="the base commit's checked-out tree")
    ARGS = parser.parse_args()
    main()
