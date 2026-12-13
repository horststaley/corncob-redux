#!/usr/bin/env python3
"""Prints the corncob_capture flags that both sides of a byte-for-byte comparison with the base commit take.

CI's capture jobs draw each scene with the base commit's corncob_capture and with this commit's, and expect the same
bytes. A change that redraws part of the default picture on purpose names here the flags that leave that part out of
both, and what they leave out. A change that redraws a look itself names, in REDRAWN, the look flags whose comparisons
the jobs skip, which --redrawn prints; a flag written gpu:FLAG is skipped only in the GPU renderer's captures, those with
--renderer=gpu, and compared as ever on the CPU's; the every-look job lets only the scenes REDRAWN_SCENES names, which
--redrawn-scenes prints, draw them differently. These apply only while this file differs from the base's copy, so they
lapse by themselves once the change is the base, and every comparison is whole again.
"""

import argparse
import filecmp
import os
import pathlib

# Nothing of the default picture is redrawn.
FLAGS = ""
LEFT_OUT = ""
# On the GPU, building shadows fade out along the ground, and time-of-day skies keep Dusk's red sun red; the every-look
# job shows them beside the base's.
REDRAWN = ("gpu:--building-shadows", "gpu:--time-of-day-skies")
REDRAWN_WHY = ("building shadows and time-of-day skies on the GPU renderer, where this change fades long building shadows out along "
               "the ground and keeps Dusk's red sun red")
# Of the every-look job's scenes, those under a low sun, Morning's and Dusk's; the rest still match the base.
REDRAWN_SCENES = ("morning-view", "morning-sun", "morning-chase", "dusk-view", "dusk-sun", "pull-dusk", "airfield", "dusk-chase",
                  "morning-tower", "dusk-tower", "other-morning-chase", "other-dusk-sun")


def main():
    mine = pathlib.Path(__file__)
    base = pathlib.Path(ARGS.base_tree, "tools", mine.name)
    if base.is_file() and filecmp.cmp(mine, base, shallow=False):
        return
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
    ARGS = parser.parse_args()
    main()
