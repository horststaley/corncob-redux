#!/usr/bin/env python3
"""Plays a set of the Android app's tests, each on an emulated phone of its own: emulator-test.py on several screens and Androids.

    ports/android/emulator-set.py Corncob.apk OUTPUT_FOLDER --pictures PROGRAM DESKTOPS_FOLDER [--runs whole] [--at-once 2]

The short set is what a change is tested with, and the whole set is that and all the rest. A run whose emulator failed says
nothing of the game, and is made once more; one that the game failed is not. It needs what emulator-test.py needs, and installs
nothing. With --list, it only names the runs and the Android of each, by the number of its system image, as JSON.

Exits with 0 if every run passed, 1 if the game failed in one, 2 if it was asked for something it can't do, and 3 if no more
than an emulator failed, twice.
"""

import argparse
import json
import subprocess
import sys
import threading
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

TESTER = Path(__file__).resolve().with_name("emulator-test.py")
PHONE = "1080x2400@420"
# 800x360 points, a common size that is low enough for the buttons to need the top's edge.
LOW_PHONE = "1080x2400@480"
# The parts, the screen and the Android of each run: 35 is Android 15, 31 is Android 12, and 30 is Android 11, the oldest the app takes. Those of the short set come first.
SHORT = {
    "flight-tilt": ("flight,classic,tilt,pictures,hole", PHONE, 35),
    "touches-leaving": ("menus,controls,away,away_gpu", LOW_PHONE, 31),
}
WHOLE = {
    **SHORT,
    "landing-walking": ("landing,mall,walking", PHONE, 35),
    "folding": ("folding", "1768x2208@420", 35),
    "small-phone": ("flight,classic,menus,controls,tilt,away,away_gpu,hole", "720x1280@320", 30),
    "tablet": ("flight,classic,menus,controls,tilt,away,away_gpu,hole", "1600x2560@320", 35),
}
SETS = {"short": SHORT, "whole": WHOLE}
PASSED, GAME_FAILED, UNUSABLE, EMULATOR_FAILED = 0, 1, 2, 3
saying = threading.Lock()


def say(name, line):
    with saying:
        # GitHub shows an error or a warning as one only where the line begins with it.
        kind = next((kind for kind in ("::error::", "::warning::") if line.startswith(kind)), "")
        print(f"{kind}{name}: {line.removeprefix(kind)}", flush=True)


def play(name, apk, out, pictures, port):
    parts, screen, android = WHOLE[name]
    for folder in (name, f"{name}-again"):
        playing = subprocess.Popen([sys.executable, TESTER, apk, out / folder, "--parts", parts, "--screen", screen, "--android", str(android), *(["--pictures", *pictures] if "pictures" in parts.split(",") else []),
                                    *(["--port", str(port)] if port else [])],
                                   stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace")
        for line in playing.stdout:
            say(name, line.rstrip("\n"))
        if playing.wait() != EMULATOR_FAILED:
            break
        if folder == name:
            say(name, "::warning::the emulator failed, so it is played once more")
    return playing.returncode


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("apk", type=Path, nargs="?")
    parser.add_argument("out", type=Path, nargs="?")
    parser.add_argument("--pictures", type=Path, nargs=2, metavar=("PROGRAM", "DESKTOPS"), help="what emulator-test.py takes for its pictures, which the runs with them need")
    parser.add_argument("--runs", default="whole", help=f"short, whole, or some of {', '.join(WHOLE)}")
    parser.add_argument("--at-once", type=int, default=1, help="how many emulators run at a time, each with four processors and 3 GB")
    parser.add_argument("--list", choices=SETS)
    given = parser.parse_args()
    if given.list:
        print(json.dumps([{"name": name, "android": android} for name, (_, _, android) in SETS[given.list].items()]))
        return PASSED
    runs = list(SETS[given.runs]) if given.runs in SETS else given.runs.split(",")
    if not given.apk or not given.out or set(runs) - set(WHOLE) or len(set(runs)) < len(runs) or given.at_once < 1 or (not given.pictures and any("pictures" in WHOLE[name][0].split(",") for name in runs)):
        parser.print_usage(sys.stderr)
        return UNUSABLE
    # Emulators that start together would each take the same free port, so they are told theirs.
    with ThreadPoolExecutor(given.at_once) as pool:
        ended = dict(zip(runs, pool.map(lambda each: play(each[1], given.apk, given.out, given.pictures, 5560 + 2 * each[0] if given.at_once > 1 else None), enumerate(runs))))
    for name, status in ended.items():
        say(name, {PASSED: "passed", GAME_FAILED: "the game failed", EMULATOR_FAILED: "the emulator failed, twice"}.get(status, f"not played: status {status}"))
    # Whatever isn't one of these is a test that broke off, and never counts as passed, nor as no more than an emulator's failure.
    told = {status if status in (PASSED, UNUSABLE, EMULATOR_FAILED) else GAME_FAILED for status in ended.values()}
    return next((status for status in (GAME_FAILED, UNUSABLE, EMULATOR_FAILED) if status in told), PASSED)


if __name__ == "__main__":
    sys.exit(main())
