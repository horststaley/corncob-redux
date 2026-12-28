#!/usr/bin/env python3
"""Records what the timed flights had of the machine, to tell what held them up where they froze.

    watch.py record CSV RUNS [SECONDS]   adds a line to CSV every second, or SECONDS, until it is ended. RUNS is the folder
                                         of the runs' logs, whose newest one names the run in progress
    watch.py tell CSV RUNS               prints a table of the timed flights in RUNS, each with its freezes and what CSV has of it

Of the container: the processors it used, the time its cap on them held it back (all threads' together), the share of the
time that some or all of it waited for a processor, the disk or memory, and the pages it had to read from the disk. Of the
machine: its busy processors, and its own waiting. Of the graphics card, which others may use too: how busy it was, its
memory in use, and its clock. A line that comes late tells that the whole container stood still.
"""

import csv
import ctypes
import datetime
import os
import pathlib
import sys
import time

machine = pathlib.Path(os.environ.get("MACHINE") or "/")
FREEZE = 0.15                                                         # Seconds between two frames that count as a freeze.
WAITS = [f"{of}{what}_{how}_%" for of in ("", "machine_") for what in ("cpu", "io", "memory") for how in ("some", "full")]
COLUMNS = ["time", "run", "late_ms", "cpus", "held_back_ms", *WAITS, "pages_read", "machine_cpus", "card_%", "card_mib", "card_mhz"]


def numbers(path):
    """The lines "name number" of the file PATH, or none where there is no such file."""
    try:
        return {words[0]: int(words[1]) for words in map(str.split, (machine / path).read_text().splitlines()) if len(words) == 2}
    except OSError:
        return {}


def waited(path):
    """The time in millionths so far that some, and all, of what PATH, a pressure file, is of stood waiting."""
    try:
        return {line.split()[0]: int(line.rsplit("total=", 1)[1]) for line in (machine / path).read_text().splitlines()}
    except OSError:
        return {}


def counters():
    """What only grows, by the column it is for."""
    group = "sys/fs/cgroup/"
    used = numbers(group + "cpu.stat")
    found = {"cpus": used.get("usage_usec"), "held_back_ms": used.get("throttled_usec"),
             "pages_read": numbers(group + "memory.stat").get("pgmajfault")}
    for what in ("cpu", "io", "memory"):
        for of, path in (("", f"{group}{what}.pressure"), ("machine_", f"proc/pressure/{what}")):
            totals = waited(path)
            for how in ("some", "full"):
                found[f"{of}{what}_{how}_%"] = totals.get(how)
    try:
        ticks = list(map(int, (machine / "proc/stat").read_text().split("\n", 1)[0].split()[1:9]))
        found["machine_cpus"] = sum(ticks) - ticks[3] - ticks[4]
    except (OSError, IndexError):
        found["machine_cpus"] = None
    return found


# How much of a counter is one of its column's units, for a second: a processor's second, a millisecond, a hundredth.
UNITS = {"cpus": 1e6, "held_back_ms": 1e3, "pages_read": 1, "machine_cpus": 100, **dict.fromkeys(WAITS, 1e4)}


class Card:
    """The NVIDIA card, by its driver's own library, NVML; it says nothing where that can't be had."""

    def __init__(self):
        self.device = None
        try:
            self.library = ctypes.CDLL("libnvidia-ml.so.1")
            device = ctypes.c_void_p()
            if self.library.nvmlInit_v2() == 0 and self.library.nvmlDeviceGetHandleByIndex_v2(0, ctypes.byref(device)) == 0:
                self.device = device
        except (OSError, AttributeError):
            pass

    def now(self):
        if not self.device:
            return {}
        busy, memory, clock = (ctypes.c_uint * 2)(), (ctypes.c_ulonglong * 3)(), ctypes.c_uint()
        found = {}
        if self.library.nvmlDeviceGetUtilizationRates(self.device, busy) == 0:
            found["card_%"] = busy[0]
        if self.library.nvmlDeviceGetMemoryInfo(self.device, memory) == 0:
            found["card_mib"] = memory[2] >> 20
        if self.library.nvmlDeviceGetClockInfo(self.device, 0, ctypes.byref(clock)) == 0:
            found["card_mhz"] = clock.value
        return found


def in_progress(runs):
    """The run whose log was written last: a flight's frame times are only put there after it."""
    logs = []
    for log in runs.glob("*.log"):
        try:
            if not log.stem.endswith("-frame-times"):
                logs.append((log.stat().st_mtime, log.stem))
        except FileNotFoundError:
            pass  # A run that is taken again has its log renamed.
    return max(logs)[1] if logs else ""


def record(path, runs, seconds):
    card = Card()
    with open(path, "w", newline="") as out:
        lines = csv.DictWriter(out, COLUMNS, restval="")
        before, then = counters(), time.monotonic()
        lines.writeheader()
        out.flush()
        due = then
        while True:
            due += seconds
            time.sleep(max(due - time.monotonic(), 0))
            now = time.monotonic()
            line = {"time": datetime.datetime.now(datetime.timezone.utc).strftime("%H:%M:%S.%f")[:-3], "run": in_progress(runs),
                    "late_ms": round((now - due) * 1000), **card.now()}
            after = counters()
            for name, value in after.items():
                if value is not None and before[name] is not None:
                    each = 1 if name in ("held_back_ms", "pages_read") else now - then
                    line[name] = round((value - before[name]) / UNITS[name] / each, 1)
            lines.writerow(line)
            out.flush()
            before, then = after, now
            due = max(due, now)


def freezes(log):
    """The seconds between the frames of LOG, a flight's frame times, that count as freezes, but for its first second's."""
    rows = [(float(row["start_s"]), float(row["total_ms"]) / 1000)
            for row in csv.DictReader(line for line in log.read_text().splitlines() if not line.startswith("#"))]
    ends = [start for start, _ in rows[1:]] + [rows[-1][0] + rows[-1][1]] if rows else []
    return [end - start for (start, _), end in zip(rows, ends) if start > 1 and end - start > FREEZE]


def tell(path, runs):
    with open(path, newline="") as lines:
        lines = list(csv.DictReader(lines))

    def of(flight, name, how):
        values = [float(line[name]) for line in lines if line["run"] == flight and line[name] != ""]
        return f"{how(values):.0f}" if values else "?"

    def both(flight, name):
        return f"{of(flight, name, lambda values: sum(values) / len(values))} / {of(flight, name, max)}"

    print("Each timed flight's freezes (over 0.15 s), and what the container had of the machine, mean / worst second:")
    print()
    print("| Flight | Freezes | Longest s | All s | Held back by its cap, ms in all | % all waiting: processor | disk | memory "
          "| Latest line ms | Processors used | Machine's busy | Card % |")
    print("| --- |" + " --- |" * 11)
    for log in sorted(runs.glob("flight-*-frame-times.log")):
        flight = log.stem.removesuffix("-frame-times")
        froze = freezes(log)
        print("|", " | ".join([flight, str(len(froze)), f"{max(froze, default=0):.1f}", f"{sum(froze):.1f}", of(flight, "held_back_ms", sum),
                               *(both(flight, f"{what}_full_%") for what in ("cpu", "io", "memory")), of(flight, "late_ms", max),
                               both(flight, "cpus"), both(flight, "machine_cpus"), both(flight, "card_%")]), "|")


match sys.argv[1:]:
    case ["record", path, runs, *seconds] if len(seconds) < 2:
        record(path, pathlib.Path(runs), float(seconds[0]) if seconds else 1)
    case ["tell", path, runs]:
        tell(path, pathlib.Path(runs))
    case _:
        sys.exit(__doc__)
