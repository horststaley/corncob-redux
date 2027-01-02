#!/usr/bin/env python3
"""Reads a play session the iOS app recorded, as ports/ios/README.md describes, and prints what happened in it.

    ports/ios/read-telemetry.py SESSION.log... [--csv FOLDER] [--strict]

The summary: the app, device and screen; frame-time percentiles by scene, the worst seconds and the slowest frames;
time in each context; the controls used and never used; the game's events and results; the device's heat, power,
memory and the app's comings and goings; and any crash, with its backtrace. Several sessions are read as one, in order,
and must be parts of one play, which the app starts another of after each long absence. With --csv, each kind of line
is written to FOLDER/KIND.csv as well, a column for each field. With --strict, a session that has no beginning or no frames, or a line
that can't be read, fails. Python 3 alone, with nothing to install.
"""

import argparse
import collections
import csv
import math
import os
import re
import sys

LINE = re.compile(r"^(\d+\.\d{3}) ([a-z_]+)(?: (.*))?$")


class Session:
    def __init__(self, path):
        self.path = path
        self.lines = []  # (seconds, kind, fields)
        self.unreadable = []
        with open(path, encoding="utf-8", errors="replace") as text:
            for number, raw in enumerate(text, 1):
                raw = raw.rstrip("\r\n")
                if not raw:
                    continue
                found = LINE.match(raw)
                fields = {}
                if found:
                    for part in (found.group(3) or "").split():
                        name, equals, value = part.partition("=")
                        if not equals or not name:
                            found = None
                            break
                        fields[name] = value
                if not found:
                    self.unreadable.append((number, raw))
                    continue
                self.lines.append((float(found.group(1)), found.group(2), fields))
        self.end = max((line[0] for line in self.lines), default=0.0)

    def place(self):
        """The play's first session, by name, and which of its parts this is."""
        play = self.first("play")
        return play.get("first"), whole(play.get("part"), None)

    def follow(self, later):
        """Adds the play's next part, its time going on from the end of this one: the absence between them isn't in it."""
        self.lines += [(self.end + seconds, kind, fields) for seconds, kind, fields in later.lines]
        self.unreadable += later.unreadable
        self.end += later.end

    def kind(self, name):
        return [(seconds, fields) for seconds, kind, fields in self.lines if kind == name]

    def first(self, name):
        found = self.kind(name)
        return found[0][1] if found else {}

    def spans(self, name, key):
        """How long each value of a field lasted, from each line of the kind to the next, and the last to the end."""
        changes = [(seconds, fields.get(key, "-")) for seconds, fields in self.kind(name)]
        totals = collections.Counter()
        for index, (seconds, value) in enumerate(changes):
            until = changes[index + 1][0] if index + 1 < len(changes) else self.end
            totals[value] += max(0.0, until - seconds)
        return totals


def number(text, default=0.0):
    try:
        value = float(text)
    except (TypeError, ValueError):
        return default
    return value if math.isfinite(value) else default


def whole(text, default=0):
    try:
        return int(text)
    except (TypeError, ValueError):
        return default


def percentile(histogram, fraction):
    """The millisecond below which the fraction of frames fall, from counts by whole milliseconds."""
    total = sum(histogram.values())
    if total == 0:
        return None
    wanted = fraction * total
    seen = 0
    for milliseconds in sorted(histogram):
        seen += histogram[milliseconds]
        if seen >= wanted:
            return milliseconds
    return max(histogram)


def shown_ms(milliseconds):
    if milliseconds is None:
        return "-"
    return ">=100" if milliseconds >= 100 else str(milliseconds)


def duration(seconds):
    seconds = int(round(seconds))
    return f"{seconds // 60}:{seconds % 60:02d}"


def table(rows, header):
    widths = [max(len(str(row[column])) for row in [header] + rows) for column in range(len(header))]
    print("  " + "  ".join(str(cell).ljust(width) for cell, width in zip(header, widths)).rstrip())
    for row in rows:
        print("  " + "  ".join(str(cell).ljust(width) for cell, width in zip(row, widths)).rstrip())


def summarise(session):
    began = session.first("session")
    app = next((fields for _, fields in session.kind("app") if "version" in fields), {})
    device = session.first("device")
    display = session.first("display")
    # Of several parts, how the last ended.
    last = [kind for _, kind, _ in session.lines]
    last = last[max((index for index, kind in enumerate(last) if kind == "session"), default=0):]
    ended = ("crashed" if session.kind("crash") else "stopped by an error in the game" if "stopped" in last
             else "stopped by the setting" if "telemetry" in last
             else "closed once the app had been left" if "left" in last else "ended" if "end" in last
             else "cut short at its size limit" if "limit" in last else "ended without a last line (the app was killed?)")
    print(f"Session began {began.get('began', '?')}, {duration(session.end)} long, {ended}")
    parts = [fields.get("part", "?") for _, fields in session.kind("play")]
    if parts and parts != ["1"]:
        print(f"  part{'s' if len(parts) > 1 else ''} {', '.join(parts)} of the play that began as {session.first('play').get('first')}")
    print(f"  app {app.get('version', '?')} build {app.get('build', '?')} ({app.get('uuid', '?')})")
    print(f"  device {device.get('model', '?')} ({device.get('kind', '?')}), {device.get('os', '?')} {device.get('version', '?')}"
          f"{', simulator' if device.get('simulator') == '1' else ''}")
    print(f"  display {display.get('points', '?')} points, {display.get('pixels', '?')} pixels, up to {display.get('max_fps', '?')} frames a second")
    if session.first("storage").get("backed_up") == "1":
        print("  the sessions' folder could not be left out of backups")
    screens = session.spans("layout", "screen")
    if screens:
        print("  screen sizes (a foldable's change as it folds): " + ", ".join(f"{size} for {duration(time)}" for size, time in screens.most_common()))
    for seconds, fields in session.kind("layout"):
        turnable = ", may be turned from the body" if fields.get("turnable") == "1" else ""
        print(f"    {seconds:9.1f} s  screen {fields.get('screen')} view {fields.get('view')} safe area {fields.get('safe')} {fields.get('orientation')}{turnable}")
    renderers = collections.Counter()
    for seconds, fields in session.kind("context"):
        renderers[f"{fields.get('renderer', '?')} (drawn by {fields.get('drawing', '?')})"] += 1
    if renderers:
        print("  renderers: " + ", ".join(renderers))

    print()
    print("Frame times by scene, in milliseconds between frames shown")
    by_scene = collections.defaultdict(lambda: {"histogram": collections.Counter(), "frames": 0, "total": 0.0, "max": 0.0, "dropped": 0, "seconds": 0})
    overall = by_scene["(all)"]
    for seconds, fields in session.kind("frames"):
        frames = whole(fields.get("n"))
        histogram = collections.Counter()
        if fields.get("ms", "-") != "-":
            for pair in fields["ms"].split(","):
                # A pair cut short, as the last line before a crash can be, is left out rather than stopping the summary.
                milliseconds, _, count = pair.partition(":")
                if whole(milliseconds, None) is not None and whole(count, None) is not None:
                    histogram[int(milliseconds)] += int(count)
        for scene in (by_scene[fields.get("scene", "-")], overall):
            scene["histogram"].update(histogram)
            scene["frames"] += frames
            scene["total"] += number(fields.get("mean")) * frames
            scene["max"] = max(scene["max"], number(fields.get("max")))
            scene["dropped"] += whole(fields.get("dropped"))
            scene["seconds"] += 1
    slow = collections.Counter(fields.get("scene", "-") for _, fields in session.kind("slow"))
    slow["(all)"] = sum(slow.values())
    rows = []
    for name, scene in sorted(by_scene.items(), key=lambda item: (item[0] != "(all)", -item[1]["frames"])):
        if scene["frames"] == 0:
            continue
        rows.append([name, scene["frames"], f"{scene['total'] / scene['frames']:.1f}", shown_ms(percentile(scene["histogram"], 0.5)),
                     shown_ms(percentile(scene["histogram"], 0.9)), shown_ms(percentile(scene["histogram"], 0.95)),
                     shown_ms(percentile(scene["histogram"], 0.99)), f"{scene['max']:.1f}", scene["dropped"], slow[name]])
    if rows:
        table(rows, ["scene", "frames", "mean", "p50", "p90", "p95", "p99", "max", "dropped", "over 50"])
    else:
        print("  no frames")

    worst = sorted(session.kind("frames"), key=lambda line: (-number(line[1].get("max")), -number(line[1].get("mean"))))[:5]
    if worst:
        print()
        print("The worst seconds")
        table([[f"{seconds:.1f}", fields.get("max"), fields.get("mean"), fields.get("n"), fields.get("dropped"), fields.get("work_max"), fields.get("scene")]
               for seconds, fields in worst], ["at s", "max", "mean", "frames", "dropped", "app's most", "scene"])
    slowest = sorted(session.kind("slow"), key=lambda line: -number(line[1].get("ms")))[:10]
    if slowest:
        print()
        print(f"The slowest frames, of {len(session.kind('slow'))} over 50 ms")
        table([[f"{seconds:.1f}", fields.get("ms"), fields.get("work"), fields.get("scene")] for seconds, fields in slowest], ["at s", "ms", "app's ms", "scene"])

    print()
    print("Time in each context")
    contexts = session.spans("context", "scene")
    activities = collections.Counter()
    changes = session.kind("context")
    for index, (seconds, fields) in enumerate(changes):
        until = changes[index + 1][0] if index + 1 < len(changes) else session.end
        activity = "menus" if fields.get("page") != "flight" else f"{fields.get('kind')} in {fields.get('world')}, {fields.get('player')}"
        activities[activity] += max(0.0, until - seconds)
    for name, time in activities.most_common():
        print(f"  {duration(time):>7}  {name}")
    print("  by scene:")
    for name, time in contexts.most_common():
        print(f"  {duration(time):>7}  {name}")

    print()
    print("Controls")
    named = session.first("controls").get("names", "")
    every = [name for name in named.split(",") if name]
    popped = [name for name in session.first("controls").get("more", "").split(",") if name]
    presses = collections.defaultdict(list)
    for _, fields in session.kind("touch"):
        presses[fields.get("control", "?")].append(number(fields.get("held")))
    rows = [[name, len(times), f"{sum(times) / len(times):.2f}", f"{max(times):.2f}", f"{sum(times):.1f}"] for name, times in sorted(presses.items(), key=lambda item: -len(item[1]))]
    if rows:
        table(rows, ["control", "presses", "mean held s", "longest s", "total s"])
    else:
        print("  no touch control pressed")
    # Since GEN-262 the throttle and the rudder are sliders: each drag of them, and each pull of the throttle onto the brakes.
    slides = collections.defaultdict(list)
    for _, fields in session.kind("slide"):
        slides[fields.get("control", "?")].append(fields)
    drags = [(whole(fields.get("from")), whole(fields.get("to")), number(fields.get("held"))) for fields in slides["throttle"]]
    if drags:
        moved = [(was, now) for was, now, _ in drags if was != now]
        print(f"  throttle slid {len(moved)} times, {sum(now > was for was, now in moved)} up and {sum(now < was for was, now in moved)} down, by "
              f"{sum(abs(now - was) for was, now in moved) / 1.8 / max(len(moved), 1):.0f}% of its travel at a time; touched {len(drags)} times, "
              f"{sum(held for _, _, held in drags):.1f} s in all")
    pulls = slides["brakes"]
    if pulls:
        held = [number(fields.get("held")) for fields in pulls]
        print(f"  brakes pulled {len(pulls)} times, {sum(held):.1f} s in all, the longest {max(held):.1f} s; steering with them "
              f"{sum(number(fields.get('steer')) != 0 for fields in pulls)} times")
    turns = slides["rudder"]
    if turns:
        furthest = [max(number(fields.get("left")), number(fields.get("right"))) for fields in turns]
        moved = [far for far in furthest if far > 0]
        print(f"  rudder slid {len(moved)} times, {sum(moved) / max(len(moved), 1):.0%} of the way over at a time, at full "
              f"{sum(far >= 0.99 for far in moved)} times; touched {len(turns)} times, {sum(number(fields.get('held')) for fields in turns):.1f} s in all")
    # Since GEN-285 a thumb stick walks, and a finger on the picture turns the view.
    pushes = slides["stick"]
    if pushes:
        print(f"  stick held {len(pushes)} times, {sum(number(fields.get('held')) for fields in pushes):.1f} s in all: "
              + ", ".join(f"{way} {sum(number(fields.get(way)) for fields in pushes):.1f} s" for way in ("forward", "back", "left", "right")))
    drags = slides["drag"]
    if drags:
        print(f"  the picture dragged {len(drags)} times, {sum(number(fields.get('held')) for fields in drags):.1f} s in all, by "
              + ", ".join(f"{sum(number(fields.get(way)) for fields in drags):.0f} degrees {way}" for way in ("left", "right", "up", "down")))
    print("  never used: " + (", ".join(name for name in every if name not in presses and not slides[name]) or "none"))
    if popped:
        print(f"  MORE pressed {len(presses.get('more', []))} times; in its pop-out, "
              + (", ".join(f"{name} pressed {len(presses[name])} times" for name in popped if name in presses) or "nothing pressed"))
    tapped = collections.Counter(f"{fields.get('page', '?')} {fields.get('item', '?')}" for _, fields in session.kind("touch") if fields.get("control") == "item")
    if tapped:
        print("  menu items tapped, by their page: " + ", ".join(f"{name} {count} time{'s' if count > 1 else ''}" for name, count in tapped.most_common()))
    scrolled = session.kind("scroll")
    if scrolled:
        print(f"  menus dragged {len(scrolled)} time{'s' if len(scrolled) > 1 else ''}, {sum(whole(fields.get('rows')) for _, fields in scrolled)} rows in all")
    centres = [fields for _, fields in session.kind("tilt") if fields.get("event") == "centre"]
    # The centre a session began with, taken before it.
    carried = [fields for _, fields in session.kind("tilt") if fields.get("event") == "carried"]
    # Since GEN-321 climbing in may take the lean then, as LEVEL does, where it is far from the level before; builds before kept what LEVEL took.
    leaning = [fields for fields in centres if "lean" in fields and fields.get("cause") != "level"]
    turns = [fields for _, fields in session.kind("tilt") if fields.get("event") == "turn"]
    # Builds up to 149.1 found the unfolded Duo's turn by gravity, and said so each time it changed.
    screen_turns = [fields.get("quarters", "?") for _, fields in session.kind("tilt") if fields.get("event") == "screen_turn"]
    causes = collections.Counter(fields.get("cause", "?") for fields in centres)
    kept = collections.Counter(fields.get("cause", "?") for _, fields in session.kind("tilt") if fields.get("event") == "kept")
    print(f"  tilt centred {len(centres)} times" + (" (" + ", ".join(f"{cause} {count}" for cause, count in causes.most_common()) + ")" if causes else "")
          + (f", last held {centres[-1].get('orientation')}" if centres else "")
          + (f"; {len(carried)} time{'s' if len(carried) > 1 else ''} a session began with the centre already in force" if carried else "")
          + (f"; {len(leaning)} of its centres other than LEVEL's had a lean for level" if leaning else "")
          + (f"; its centre kept {sum(kept.values())} times (" + ", ".join(f"{cause} {count}" for cause, count in kept.most_common()) + ")" if kept else "")
          + f"; turned over {len(turns)} times"
          + (f"; the screen found turned from the body by {', '.join(screen_turns)} quarter turns" if screen_turns else ""))
    settings = [f"{seconds:.0f} s: tilt {fields.get('tilt')}" for seconds, fields in session.kind("setting")]
    if settings:
        print("  tilt sensitivity: " + "; ".join(settings))
    sources = collections.defaultdict(list)
    for _, fields in session.kind("stick"):
        sources[fields.get("source", "?")].append(fields)
    for source, samples in sources.items():
        if source == "none":
            print(f"  {len(samples)} seconds in flight with no stick")
            continue
        scale = 1.0 if source == "controller" else 32767.0
        mean_x = sum(abs(number(sample.get("x"))) for sample in samples) / len(samples) / scale
        mean_y = sum(abs(number(sample.get("y"))) for sample in samples) / len(samples) / scale
        full = sum(1 for sample in samples if max(abs(number(sample.get("x"))), abs(number(sample.get("y")))) >= 0.99 * scale)
        print(f"  stick from {source}: {len(samples)} seconds sampled, mean deflection {mean_x:.0%} across and {mean_y:.0%} fore and aft, at full {full} times")
    walks = collections.defaultdict(list)
    for _, fields in session.kind("walk"):
        walks[fields.get("source", "?")].append(fields)
    # Since GEN-237 each says which of a key and the tilt turned the pilot, the tilt's swivel or swing included; since GEN-285 a finger's
    # drag too, with how far; and since GEN-321 the tilt turns nobody on foot, and every one has no source.
    turners = collections.Counter(fields["by"] for samples in walks.values() for fields in samples if "by" in fields)
    if turners:
        print("  turned on foot, in seconds sampled: " + ", ".join(f"by {by.replace('+', ' and ')} {count}" for by, count in sorted(turners.items())))
    drags = [(number(fields.get("drag_turn")), number(fields.get("drag_look"))) for samples in walks.values() for fields in samples if "drag_turn" in fields]
    if drags:
        print(f"    a finger's drags turned the pilot {sum(abs(turn) for turn, _ in drags):.0f} degrees and the view {sum(abs(look) for _, look in drags):.0f} up and down")
    for source, samples in walks.items():
        if source == "none":
            continue  # A key or a finger alone, with no tilt to sum up.
        turns = [number(sample.get("turn")) for sample in samples]
        looks = [number(sample.get("look")) for sample in samples]
        print(f"  on foot by the {'made-up ' if source == 'made_up' else ''}tilt: {len(samples)} seconds sampled, turning {sum(1 for turn in turns if turn != 0)} of them, "
              f"mean turn {sum(abs(turn) for turn in turns) / len(turns):.1f} deg/s, fastest {max(abs(turn) for turn in turns):.1f}; "
              f"looking {min(looks):+.1f} to {max(looks):+.1f} degrees")
        # Since GEN-273 the swing about the vertical only strengthens the lean.
        shares = [(number(sample.get("lean_turn")), number(sample.get("swing_turn")), number(sample.get("swing"))) for sample in samples if "swing_turn" in sample]
        if shares:
            against = sum(1 for lean, swing, _ in shares if lean * swing < 0)
            print(f"    the tilt turned the pilot {sum(abs(lean) for lean, _, _ in shares):.0f} degrees by the device's lean and {sum(abs(swing) for _, swing, _ in shares):.0f} more by its swing, "
                  f"one against the other in {against} seconds; the device swung {sum(abs(swung) for _, _, swung in shares):.0f} degrees in all")
        # Builds from GEN-203 to GEN-273 turned the pilot as far as the device swivelled.
        swivels = [(number(sample.get("swivel")), number(sample.get("swivel_turn"))) for sample in samples if "swivel" in sample]
        if swivels:
            print(f"    the device swivelled {sum(abs(swivel) for swivel, _ in swivels):.0f} degrees in all, a second at a time, at most {max(abs(swivel) for swivel, _ in swivels):.0f} in one, "
                  f"which turned the pilot {sum(abs(turn) for _, turn in swivels):.0f}")
    # Since GEN-273 each time the tilt starts or stops turning the pilot, or turns them to the other side.
    begun = collections.Counter()
    opposed = []
    turning = stopped = None
    for seconds, kind, fields in session.lines:
        # A play's next part begins after an absence that isn't in the times. A pause or the map leaves the walk, and the turn,
        # as they were.
        if kind == "session" or kind == "context" and (fields.get("page") != "flight" or fields.get("player") != "walking" or fields.get("remote") == "1"):
            turning = stopped = None
        elif kind == "turn":
            if turning:
                stopped = seconds, turning
            turning = fields.get("side") if fields.get("side") in ("left", "right") else None
            if turning:
                begun[turning] += 1
                if stopped and turning != stopped[1] and seconds - stopped[0] <= 1:
                    opposed.append((seconds, number(fields.get("lean")), number(fields.get("swing"))))
    if begun:
        print(f"  the tilt began to turn the pilot {begun['left']} times to the left and {begun['right']} to the right, {len(opposed)} of them within a second of a turn to the other side")
        for seconds, lean, swing in opposed[:10]:
            print(f"    {seconds:9.1f} s  leaning {lean:+.1f} degrees, the swing kept {swing:+.1f}")
    # The pilot's own turning, from any cause, between one second and the next on foot, with no change of context between
    # them. Half a turn or more in a second reads as less, so it is the least there was.
    facing = 0
    turned = []
    before = None
    for seconds, kind, fields in session.lines:
        if kind == "context":
            before = None
        elif kind == "pilot":
            heading = number(fields.get("heading"))
            if before and seconds - before[0] < 1.5:
                turned.append(abs((heading - before[1] + 180) % 360 - 180))
            before = seconds, heading
            facing += 1
    if facing:
        print(f"  on foot {facing} seconds sampled, the pilot turning at least {sum(turned):.0f} degrees in all, {sum(1 for turn in turned if turn >= 1)} of the seconds by a degree or more")
    for seconds, fields in session.kind("controller"):
        print(f"  {seconds:9.1f} s  controller {fields.get('state')}: {fields.get('category')}")

    print()
    print("The game")
    events = session.kind("event")
    if events:
        counts = collections.Counter(fields.get("name") for _, fields in events)
        print("  events: " + ", ".join(f"{name} {count}" for name, count in counts.most_common()))
        for seconds, fields in events:
            if fields.get("name") not in ("touchdown", "liftoff"):
                print(f"    {seconds:9.1f} s  " + " ".join(f"{name}={value}" for name, value in fields.items()))
    else:
        print("  no events")
    for seconds, fields in session.kind("result"):
        print(f"  {seconds:9.1f} s  result: {fields.get('kind')} in {fields.get('world')}, {fields.get('status')}, score {fields.get('score')}, "
              f"{fields.get('objectives')} objectives, {fields.get('aircraft_lost')} aircraft lost, {fields.get('seconds')} s")
    flights = [fields for _, fields in session.kind("flight")]
    if flights:
        print(f"  aircraft sampled {len(flights)} seconds: up to {max(number(f.get('speed')) for f in flights):.0f} mph and "
              f"{max(number(f.get('alt')) for f in flights):.0f} ft; flaps down {sum(f.get('flaps') == '1' for f in flights)} s, "
              f"stalled {sum(f.get('stalled') == '1' for f in flights)} s, on the ground {sum(f.get('ground') == '1' for f in flights)} s")

    print()
    print("The device")
    thermal = session.spans("thermal", "state")
    if thermal:
        print("  heat: " + ", ".join(f"{state} {duration(time)}" for state, time in thermal.most_common()))
        hot = thermal.get("serious", 0) + thermal.get("critical", 0)
        print(f"  throttled (serious or critical) for {duration(hot)}" if hot > 0 else "  never throttled for heat")
    power = session.spans("power", "low")
    if power.get("1"):
        print(f"  in low power mode for {duration(power['1'])}")
    memory = session.kind("memory")
    print(f"  {len(memory)} memory warnings" + (f", the last with {memory[-1][1].get('available_mb')} MB left" if memory else ""))
    for seconds, fields in session.kind("chip"):
        if fields.get("state") == "late" and "lost" in fields:
            print(f"  {seconds:9.1f} s  the graphics chip fell behind: the last {fields['lost']} pictures for the screen ended in an error")
        elif fields.get("state") == "failed":
            print(f"  {seconds:9.1f} s  the graphics chip failed to draw, so the processor drew from then on: {fields.get('reason')}")
        elif fields.get("state") == "late":
            print(f"  {seconds:9.1f} s  the graphics chip fell behind: the wait for {fields.get('wait')} ran out after {fields.get('waited')} s")
        elif fields.get("state") == "renewed":
            drawn = ", with the processor drawing from then on" if fields.get("processor") == "1" else ""
            print(f"  {seconds:9.1f} s  the graphics chip stayed stuck, so the graphics were set up again{drawn}")
        elif fields.get("state") == "not_renewed":
            print(f"  {seconds:9.1f} s  the graphics chip stayed stuck, and the graphics could not be set up again")
        else:
            print(f"  {seconds:9.1f} s  the graphics chip came back, {fields.get('after')} s after that")
    states = [fields.get("state") for _, fields in session.kind("app") if "state" in fields]
    away = 0.0
    left = None
    for seconds, fields in session.kind("app"):
        if fields.get("state") == "background" and left is None:
            left = seconds
        elif fields.get("state") == "foreground" and left is not None:
            away += seconds - left
            left = None
    if left is not None:
        away += session.end - left
    print(f"  went to the background {states.count('background')} times, for {duration(away)} in all, counted in the context it left in"
          + (", but for the time between parts" if len(parts) > 1 else ""))
    for seconds, fields in session.kind("stopped"):
        print(f"  {seconds:9.1f} s  the game stopped: {fields.get('reason')}")

    crashes = session.kind("crash")
    print()
    if not crashes:
        print("No crash")
    else:
        print("Crash")
        for seconds, fields in crashes:
            print(f"  {seconds:9.1f} s  " + " ".join(f"{name}={value}" for name, value in fields.items()))
        for seconds, fields in session.kind("bt"):
            where = fields.get("symbol", "-")
            if where != "-" and "offset" in fields:
                where += f" + {fields['offset']}"
            print(f"    {fields.get('n', '?'):>3} {fields.get('image', '?'):<28} {fields.get('addr', '?'):<18} base {fields.get('base', '?'):<18} {where}")
        print(f"  To name the app's frames: atos -o Corncob.app.dSYM/Contents/Resources/DWARF/Corncob -l BASE ADDRESS, with the build whose UUID is "
              f"{app.get('uuid', '?')}")
    if session.unreadable:
        print()
        print(f"{len(session.unreadable)} lines could not be read, the first at line {session.unreadable[0][0]}: {session.unreadable[0][1][:120]}")


def write_csv(session, folder):
    os.makedirs(folder, exist_ok=True)
    streams = collections.defaultdict(list)
    for seconds, kind, fields in session.lines:
        streams[kind].append((seconds, fields))
    for kind, lines in sorted(streams.items()):
        columns = []
        for _, fields in lines:
            columns.extend(name for name in fields if name not in columns)
        with open(os.path.join(folder, f"{kind}.csv"), "w", newline="", encoding="utf-8") as out:
            writer = csv.writer(out)
            writer.writerow(["t"] + columns)
            for seconds, fields in lines:
                writer.writerow([f"{seconds:.3f}"] + [fields.get(name, "") for name in columns])
    return sorted(streams)


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("session", nargs="+", help="a session-*.log file from the app's Documents/telemetry folder, or several of one play")
    parser.add_argument("--csv", metavar="FOLDER", help="also write each kind of line to FOLDER/KIND.csv")
    parser.add_argument("--strict", action="store_true", help="fail on a session with no beginning or frames, or a line that can't be read")
    arguments = parser.parse_args()
    parts = [Session(path) for path in arguments.session]
    if len(parts) > 1:
        places = [part.place() for part in parts]
        if None in places[0] or len({first for first, _ in places}) > 1 or len(set(places)) < len(places) or any(number is None for _, number in places):
            parser.error("the sessions are not different parts of one play")
        parts.sort(key=lambda part: part.place()[1])
    problems = []
    for part in parts:
        # Each by itself, as one's lines would hide what another lacks.
        of = f" of {os.path.basename(part.path)}" if len(parts) > 1 else ""
        if not part.kind("session"):
            problems.append(f"the session{of} has no beginning")
        if not part.kind("frames"):
            problems.append(f"the session{of} has no frames")
        if part.unreadable:
            problems.append(f"{len(part.unreadable)} lines{of} could not be read")
    session = parts[0]
    for part in parts[1:]:
        session.follow(part)
    summarise(session)
    if arguments.csv:
        streams = write_csv(session, arguments.csv)
        print()
        print(f"Wrote {len(streams)} CSV files to {arguments.csv}: {', '.join(streams)}")
    if arguments.strict and problems:
        print("FAILED: " + "; ".join(problems), file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
