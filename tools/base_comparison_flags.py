#!/usr/bin/env python3
"""Prints the corncob_capture flags that both sides of a byte-for-byte comparison with the base commit take.

CI's capture jobs draw each scene with the base commit's corncob_capture and with this commit's, and expect the same
bytes. A change that redraws part of the default picture on purpose names here the flags that leave that part out of
both, and what they leave out. A change that redraws a look itself names, in REDRAWN, the look flags whose comparisons
the jobs skip, which --redrawn prints; a flag written gpu:FLAG is skipped only in the GPU renderer's captures, those with
--renderer=gpu, and compared as ever on the CPU's; the every-look job lets only the scenes REDRAWN_SCENES names, which
--redrawn-scenes prints, draw them differently. A change that redraws a flight itself names it in REDRAWN_FLIGHTS: the
base comparison draws the captures that fly it beside the base's instead of comparing them, the every-look job keeps
them beside the base's when their picture or text differs, the render-threads job compares them only with this commit's
own, and the other jobs leave them out; --redrawn-flight tells whether a capture's flags fly one. These apply only while
this file differs from the base's copy, so they lapse by themselves once the change is the base, and every comparison is
whole again.
"""

import argparse
import filecmp
import os
import pathlib
import sys

# Nothing of the default picture is redrawn.
FLAGS = ""
LEFT_OUT = ""
# No look is redrawn.
REDRAWN = ()
REDRAWN_WHY = ""
REDRAWN_SCENES = ()
# The chase view's gunsight marks where the aircraft's rounds go, some kilometres on or where they meet the ground, in
# place of a point 300 m ahead of the nose, so the captures that show it are redrawn: the chase view of an aircraft
# flown, in a flight or a scene, but not of a pilot who has left it, whose pistol's sight is where it was; and the chase
# view from a theatre's own start, where every theatre but White Sands starts the pilot aboard, but not of a pilot
# shown walking. A capture flies one when it has every flag of an entry's first set and none of its second; a flag
# ending in = matches any value.
REDRAWN_FLIGHTS = (
    (("--flight", "--chase"), ("--eject-at=",)),
    (("--scene=", "--chase"), ("--eject-at=",)),
    (("--chase",), ("--flight", "--scene=", "--eject-at=", "--walk", "--walk-fast", "--world=white_sands")),
)


def has(flags, flag):
    return any(given.startswith(flag) if flag.endswith("=") else given == flag for given in flags)


def redrawn_flight(arguments):
    flags = arguments.split()
    return any(all(has(flags, flag) for flag in needed) and not any(has(flags, flag) for flag in absent)
               for needed, absent in REDRAWN_FLIGHTS)


def main():
    mine = pathlib.Path(__file__)
    base = pathlib.Path(ARGS.base_tree, "tools", mine.name)
    if base.is_file() and filecmp.cmp(mine, base, shallow=False):
        if ARGS.redrawn_flight is not None:
            sys.exit(1)
        return
    if ARGS.redrawn_flight is not None:
        sys.exit(0 if redrawn_flight(ARGS.redrawn_flight) else 1)
    if ARGS.redrawn_scenes:
        print(" ".join(REDRAWN_SCENES))
        return
    if ARGS.redrawn:
        printed = " ".join(REDRAWN)
        flags = " ".join(flag.removeprefix("gpu:") for flag in REDRAWN)
        where = "the GPU renderer's captures" if all(flag.startswith("gpu:") for flag in REDRAWN) else "the captures"
        note = f"This comparison with the base skipped {where} with `{flags}`, leaving out {REDRAWN_WHY}."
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
    parser.add_argument("--redrawn-scenes", action="store_true", help="print the every-look job's scenes that may draw those looks differently instead")
    parser.add_argument("--redrawn-flight", metavar="FLAGS",
                        help="exit with 0 if a capture with these flags flies a flight this change redraws, and 1 if not, instead")
    ARGS = parser.parse_args()
    main()
