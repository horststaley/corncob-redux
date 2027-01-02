#!/usr/bin/env python3
"""Checks emulator-test.py on a stand-in for Android's SDK: that it passes a game that plays, and tells one that fails, or never plays, from an emulator that fails.

    ports/android/emulator-test-checks.py
"""

import contextlib
import io
import itertools
import json
import os
import runpy
import socket
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from PIL import Image

TESTER = Path(__file__).resolve().parent / "emulator-test.py"

# The stand-in for the emulator: runs until it is told to go, or ends at once.
EMULATOR = '''#!{python}
import os, pathlib, sys, time
state = pathlib.Path(os.environ["STAND_IN"])
(state / "boots").open("a").write("x")
boots = len((state / "boots").read_text())
how = (state / "how").read_text()
if how == "never starts" or (how == "starts at the second try" and boots == 1):
    sys.exit(1)
(state / "up").touch()
if how == "is answered by another emulator":
    sys.exit(1)
while (state / "up").exists():
    time.sleep(0.05)
'''

# The stand-in for adb, with the app behind it: what each run says is as the app's own words are.
ADB = '''#!{python}
import base64, os, pathlib, sys, time
state = pathlib.Path(os.environ["STAND_IN"])
how = (state / "how").read_text()
words = sys.argv[3:]
line = " ".join(words)
up = (state / "up").exists()
log, session, front = state / "log", state / "session", state / "front"
# How often the record is read before it tells of a picture, where the first ones are slow.
SLOW = 3

def screen():
    """The game as it looks on a phone: few colours, the ground rising each time, buttons at each side, and the guns' red one. Or Android's Settings."""
    from PIL import Image, ImageDraw
    settings = front.read_text() == "settings"
    dark = how == "shows black from the start" or (how == "turns black" and (state / "played").exists())
    if settings or dark:
        picture = Image.new("RGB", (2400, 1080), "black" if dark else "white")
        if not dark:
            ImageDraw.Draw(picture).rectangle((900, 300, 1500, 500), "grey")
        return picture
    taken = len((state / "taken").read_text()) if (state / "taken").exists() else 0
    (state / "taken").open("a").write("x")
    # The shopping center has the snow's colours, and none of White Sands'.
    snowy = (state / "scripted").exists() and "snowmall" in (state / "scripted").read_text()
    picture = Image.new("RGB", (2400, 1080), {"draws black": "black", "draws one colour": "blue"}.get(how, (90, 100, 115) if snowy else (56, 28, 243)))
    draw = ImageDraw.Draw(picture)
    if how not in ("draws black", "draws one colour"):
        horizon = 500 - (0 if how == "stands still" else 20 * (taken % 8))
        draw.rectangle((0, horizon, 2400, 1080), (225, 230, 240) if snowy else (235, 247, 207))
    read = len((state / "read").read_text()) if (state / "read").exists() else 0
    if how == "shows a menu in flight" or how == "is slow with its first pictures" and read < SLOW:
        # The paused menu, in its own blues.
        draw.rectangle((0, 0, 2400, 1080), (0, 0, 170))
        draw.rectangle((270, 120, 2220, 436), (0, 0, 85), "white", 3)
        draw.rectangle((270, 460, 1232, 740), None, (85, 85, 255), 3)
        draw.text((430, 200), "Resume", (255, 255, 85), font_size=80)
    if how == "draws no sky or ground":
        # Clouds alone, as an emulator's GPU once drew it.
        draw.rectangle((0, 0, 2400, 1080), "black")
        draw.ellipse((900, horizon - 100, 1300, horizon + 50), (208, 206, 224))
    for left in range(100, 2400, 1900):
        for top in range(100, 900, 200):
            draw.rounded_rectangle((left, top, left + 240, top + 160), 40, "grey", "white", 5)
            draw.text((left + 60, top + 50), "BUTTON", "white", font_size=40)
    if how == "draws a speckled patch" or how == "draws a speckled patch once" and taken == 1:
        speckles = Image.effect_noise((600, 300), 100).point(lambda level: 251 if level > 128 else 90).convert("RGB")
        picture.paste(speckles, (900, 700))
    slow = how == "is slow with the buttons" and taken < 1
    scripted = (state / "scripted").exists() and how != "lets the player fly the landing"
    if not slow and not scripted and how != "never has the buttons":
        # Glass, as the game's buttons are: the guns' red, or a menu's dark.
        glass = Image.new("RGB", picture.size, (26, 26, 26) if how == "keeps the menu's buttons" else (204, 26, 38))
        shape = Image.new("L", picture.size, 0)
        ImageDraw.Draw(shape).ellipse((1575, 420, 1785, 630), 153)
        picture.paste(glass, (0, 0), shape)
        draw.ellipse((1575, 420, 1785, 630), None, "white", 5)
        draw.text((1610, 500), "GUNS", "white", font_size=40)
    return picture
if words[0] == "emu":
    if words[1] == "kill":
        (state / "up").unlink(missing_ok=True)
    sys.exit(0)
if not up:
    print("error: device not found", file=sys.stderr)
    sys.exit(1)
if "getprop sys.boot_completed" in line:
    print(1)
elif "dumpsys SurfaceFlinger" in line:
    print("" if how == "has no graphics" else "GLES: a stand-in, OpenGL ES 3.0")
    if how == "loses adb":
        pathlib.Path(__file__).unlink()
elif words[0] == "push" or "rm -rf" in line or "chmod" in line:
    pass
elif "gpu_pictures" in line:
    print("GPU renderer: a stand-in")
    sys.exit(how == "fails to draw the fixed scenes")
elif ".ppm" in line:
    from PIL import Image, ImageDraw
    scene = Image.open(state.parent / "desktops" / words[-1].rsplit("/", 1)[1])
    if how != "draws the fixed scenes":
        # A little off everywhere, as another driver may be, and further off at the places given.
        scene = scene.point(lambda level: max(level - 20, 0))
        ImageDraw.Draw(scene).point([(x, 5) for x in range(90, 100)], "red")
    if how == "leaves out the runway's end" and "horizon" in line:
        ImageDraw.Draw(scene).rectangle((100, 50, 109, 57), "white")
    if how == "draws the fixed scenes too small":
        scene = scene.reduce(2)
    if how == "hands back half a picture":
        import io
        whole = io.BytesIO()
        scene.save(whole, "PPM")
        sys.stdout.buffer.write(whole.getvalue()[:len(whole.getvalue()) // 2])
    else:
        scene.save(sys.stdout.buffer, "PPM")
elif "swipe" in words:
    if how == "hangs with a finger down":
        time.sleep(300)
    if how == "fails with a finger down":
        sys.exit("error: closed")
    with session.open("a") as into:
        into.write("9.100 touch control=gun held=%s\\n" % ("8.0" if how == "holds the guns as it folds" else "2.1"))
elif words[0] == "install":
    if how == "hangs as the app is installed":
        time.sleep(300)
    print("Failure [INSTALL_FAILED_NO_MATCHING_ABIS]" if how == "doesn't install" else "Success")
elif words[:2] == ["logcat", "-c"]:
    log.write_text("presented: the first frame\\nended with status 1\\n" if how == "keeps an earlier run's log" else "")
    session.write_text("")
elif words[:2] == ["logcat", "-d"]:
    if how == "loses the emulator at the end":
        sys.exit("error: device offline")
    print("Skipped 40 frames!  The application may be doing too much work on its main thread.")
    if how == "keeps Android waiting" and "--pid=123" in words:
        print("Skipped 280 frames!  The application may be doing too much work on its main thread.")
elif words[:2] == ["shell", "log"]:
    with log.open("a") as into:
        into.write(words[-1] + "\\n")
elif words[0] == "logcat":
    at = 0
    while (state / "up").exists():
        text = log.read_text()
        if text[at:]:
            sys.stdout.write(text[at:])
            sys.stdout.flush()
            at = len(text)
        time.sleep(0.05)
elif "am start" in line and "SETTINGS" in line:
    front.write_text("settings")
elif "dumpsys window" in line:
    print("  mCurrentFocus=Window{1 u0 " + ("com.example.another/.Main" if how == "is behind another app" else "io.github.horststaley.corncobredux/.GameActivity") + "}")
elif "am start" in line:
    front.write_text("game")
    if "--scene=" in line:
        (state / "scripted").write_text(line)
    (state / "played").touch()
    with log.open("a") as into:
        if how == "plays as another app crashes":
            into.write("FATAL EXCEPTION: main\\nProcess: com.example.another, PID: 99\\n")
            into.flush()
            # The game's own words come once that has been read.
            if os.fork():
                sys.exit(0)
            os.close(1)
            os.close(2)
            time.sleep(1)
        if how == "crashes":
            into.write("FATAL EXCEPTION: main\\nProcess: io.github.horststaley.corncobredux, PID: 123\\n")
        elif how == "takes the emulator with it":
            (state / "up").unlink()
        elif how == "never draws":
            into.write("screen drawn with a stand-in\\nscreen: 914x411 points at 2.625x, clear 40,0 834x411, buttons within\\nWARNING: the screen took no frame (EGL error 0x300d), so frames were dropped\\n")
        elif how == "never has a screen":
            into.write("screen drawn with a stand-in\\n")
        elif how == "gives the window no size":
            into.write("screen drawn with a stand-in\\nWARNING: Android gave the app's window no size, and is asked again\\n")
        elif how not in ("says nothing", "ends without a word", "is ended by Android"):
            into.write("flight controls: of 914x411 points, throttle 8.0 84.0 60.0 319.4, idle at 339.4, full 235.4 above, "
                       "rudder 84.0 208.6 180.0 52.0, guns 600.0 160.0 80.0 80.0\\n")
            if how in ("is slow with the buttons", "never has the buttons"):
                into.write("WARNING: the system is slow: what=buttons late=2.00\\n")
            # As the app does, it draws with the processor unless it is asked not to.
            drawing = "gpu" if "--renderer=gpu" in line else "cpu"
            if drawing == "gpu":
                into.write("The GPU renderer is unavailable, so the CPU renderer draws instead: a stand-in\\n" if how == "has no GPU" else "GPU renderer: a stand-in\\n")
            if how == "loses its GPU":
                into.write("The GPU renderer failed, so the CPU renderer draws instead: a stand-in\\n")
            into.write("presented: the first frame\\n" + ("" if how == "has no sound" else "PCM output: a stand-in\\n") + ("" if how == "never ends" else "ended with status " + ("1" if how == "ends badly" else "0") + "\\n"))
            into.write("screen: 914x411 points at 2.625x, clear 40,0 834x411, buttons within 40,0 834x387, landscape right, mounted 0 quarters, 60 Hz\\n")
            scene = "other_worlds/snowmall" if "--scene=snowmall-walk" in line else "white_sands"
            flown = "" if how == "never flies" else "".join(
                "%d.000 frames n=60 min=16.0 mean=16.7 max=18.0 dropped=0 work=5.0 work_max=6.0 ms=8:0,12:0,16:60 scene=%s:flying:cockpit:%s\\n"
                "%d.500 stick source=made_up x=%d y=1 steadied=1\\n"
                "%d.600 flight speed=100 alt=50 heading=0 pitch=0.0 roll=%d.0 throttle=100 flaps=0 ground=0 stalled=0 autopilot=0 brakes=0 rudder=0\\n"
                % (at, scene, drawing, at, 1 if how == "is flown by no tilt" else 15000 if at % 2 else -15000, at, 0 if how == "flies straight on" else 20 if at % 2 else -20)
                for at in range(1, 5))
            played = ""
            if "--scene=white-sands-landing" in line:
                down = "8.000 event name=touchdown speed=60\\n8.100 flight speed=60 alt=0 heading=180 pitch=0.0 roll=0.0 throttle=0 flaps=1 ground=1 stalled=0 autopilot=0 brakes=1 rudder=0\\n"
                played = ("0.910 context scene=white_sands:flying:cockpit:cpu page=none player=flying remote=0\\n"
                          "0.920 flight speed=100 alt=50 heading=180 pitch=0.0 roll=0.0 throttle=60 flaps=1 ground=0 stalled=0 autopilot=0 brakes=0 rudder=0\\n"
                          + ("" if how == "never lands" else down)
                          + ("8.200 event name=liftoff speed=50\\n8.300 event name=touchdown speed=50\\n" if how == "bounces as it lands" else "")
                          + ("8.400 context scene=white_sands:dead:cockpit:cpu page=none player=dead remote=0\\n9.000 frames n=60 scene=white_sands:dead:cockpit:cpu\\n" if how == "dies as it lands" else ""))
            if "--simulate-tilt=walk" in line:
                gone = {"walks the wrong way": 3, "walks but part of the way": 18}.get(how)
                into.write("".join("walking hand, stretch %d: turned: %s\\n" % (at, "NOT as meant" if at == gone else "as meant") for at in range(1, 19) if gone != 18 or at < 9))
                played = ("4.900 walk source=made_up roll=0.0 pitch=0.0 tilt=0.0 lean=0.0 turn=%s look=0.0 swing=22.5 lean_turn=0.0 swing_turn=%s\\n" % (("9.0", "9.0 by=tilt") if how == "turns round with the phone" else ("0.0", "0.0 by=none"))
                          + ("" if how == "ignores a push" else "5.000 walk source=made_up roll=0.0 pitch=0.0 tilt=7.0 lean=3.0 turn=9.0 look=0.0 swing=-25.0 lean_turn=0.0 swing_turn=9.0 by=tilt\\n")
                          + "5.100 walk source=made_up roll=0.0 by=key\\n"
                          "5.200 tilt event=centre cause=stepped_out quarters=0\\n" + ("" if how == "walks and stays out" else "8.000 tilt event=centre cause=boarded quarters=0\\n"))
            session.write_text("0.000 session format=1 began=2026-12-28T00:00:00Z\\n0.001 app version=1 build=1 uuid=-\\n0.002 device model=x kind=Android os=Android version=15 simulator=1\\n"
                               "0.003 layout screen=411x914 view=914x411\\n0.900 context scene=%s:flying:cockpit:%s page=none\\n" % (scene, drawing) + flown + played + "9.000 end\\n")
elif "wm size" in line and front.exists() and front.read_text() == "game":
    folded = "reset" not in line and how != "stays wide as it folds"
    with log.open("a") as into:
        if how == "starts again as it folds":
            into.write("screen drawn with a stand-in\\n")
        into.write("screen: %s points at 2.625x, clear 0,0 834x337, buttons within 0,0 834x337, landscape right, mounted 0 quarters, 60 Hz\\n" % ("841x337" if folded else "914x411"))
    with session.open("a") as into:
        # The second's line has pictures from before the change as well.
        into.write("9.200 layout screen=411x914 view=%s\\n9.300 frames n=20 scene=white_sands:flying:cockpit:cpu\\n" % ("841x337" if folded else "914x411"))
        if how != "draws nothing new as it folds":
            into.write("9.400 frames n=3 scene=white_sands:flying:cockpit:cpu\\n")
elif " ls /data/media" in line:
    if how == "loses the emulator in flight":
        sys.exit("error: device offline")
    print(("session-20261228-000000-2.log\\n" if how == "starts again within a second" else "") + "session-20261228-000000.log" if session.exists() and session.read_text() else "")
elif " cat /data/media" in line and how == "starts again within a second" and "-2.log" not in line:
    print("0.000 session format=1 began=2026-12-28T00:00:00Z\\n0.100 context scene=menu:menu page=none\\n0.200 app state=background\\n0.300 end")
elif " cat /data/media" in line:
    (state / "read").open("a").write("x")
    untold = how == "never tells of a picture" or how == "is slow with its first pictures" and len((state / "read").read_text()) < SLOW
    print("".join(each for each in session.read_text().splitlines(True) if not (untold and " frames n=" in each)), end="")
elif "screencap" in line:
    screen().save(sys.stdout.buffer, "PNG", compress_level=1)
elif "pidof" in line:
    print("" if how in ("ends without a word", "is ended by Android") else 123)
elif "exit-info" in line and how == "is ended by Android":
    print("        ApplicationExitInfo #0:\\n          process=io.github.horststaley.corncobredux reason=6 (ANR) subreason=0 (UNKNOWN) status=0\\n"
          "          importance=100 description=user request after error: Input dispatching timed out (Waited 5000ms for FocusEvent) state=empty trace=null")
'''

# What the stand-in does, how the test is to end, what it is to say, and the part played, where it isn't the flight.
CASES = (
    ("plays", 0, "every part passed"),
    ("plays as another app crashes", 0, "every part passed"),
    ("starts at the second try", 0, "tried once more"),
    ("keeps an earlier run's log", 0, "every part passed"),
    ("starts again within a second", 0, "every part passed"),
    ("is slow with the buttons", 0, "the emulator kept the app waiting: what=buttons late=2.00"),
    ("keeps the menu's buttons", 1, "not so: flight has the buttons to fly by"),
    ("never has the buttons", 1, "not so: flight has the buttons to fly by"),
    ("has no GPU", 1, "without the GPU renderer"),
    ("loses its GPU", 1, "so: the GPU drew to the end: The GPU renderer failed"),
    ("crashes", 1, "FATAL EXCEPTION"),
    ("says nothing", 1, "the app never drew: it never said that it can use OpenGL ES"),
    ("ends without a word", 1, "the app never drew: it isn't running"),
    ("is ended by Android", 1, "the app never drew: it isn't running: ANR, user request after error: Input dispatching timed out (Waited 5000ms for FocusEvent)"),
    ("keeps Android waiting", 1, "not so: the app answers Android within 4 s, not 4.7"),
    ("never has a screen", 1, "the app never drew: Android never gave it a screen"),
    ("never draws", 1, "the app never drew: it has a screen, and put no frame on it: WARNING: the screen took no frame"),
    ("draws black", 1, "the app says that it draws, but its picture is black"),
    ("draws one colour", 1, "its picture is all one colour"),
    ("draws no sky or ground", 1, "not so: flight shows White Sands' sky and ground, not 0% of them"),
    ("shows a menu in flight", 1, "not so: flight shows White Sands' sky and ground, not 0% of them"),
    ("is slow with its first pictures", 0, "every part passed"),
    ("never tells of a picture", 1, "not so: the record tells of three pictures of what the game shows in flight"),
    ("draws a speckled patch", 1, "has no speckled patch that stays"),
    ("draws a speckled patch once", 0, "a speckled patch showed in flight"),
    ("stands still", 1, "its picture stands still"),
    ("is behind another app", 1, "com.example.another"),
    ("never flies", 1, "that the aircraft flies"),
    ("is flown by no tilt", 1, "not so: the tilt moves the stick both ways"),
    ("flies straight on", 1, "not so: the aircraft rolls both ways, not [0.0, 0.0, 0.0, 0.0]"),
    ("has no sound", 1, "without sound"),
    ("ends badly", 1, "not 1"),
    ("never ends", 1, "without an end of its own"),
    ("draws the fixed scenes", 0, "horizon has 0 pixels at most", "pictures"),
    ("draws the fixed scenes a little differently", 0, "horizon has 10 pixels at most", "pictures"),
    ("leaves out the runway's end", 1, "horizon isn't as on the desktop: 80 pixels are far from it in the square at 80,40", "pictures"),
    ("draws the fixed scenes too small", 1, "runway is (120, 60), not (240, 120)", "pictures"),
    ("hands back half a picture", 3, "the emulator doesn't hand back the picture of runway whole", "pictures"),
    ("fails to draw the fixed scenes", 1, "the fixed scenes aren't drawn: status 1", "pictures"),
    ("plays", 0, "every part passed", "landing"),
    ("never lands", 1, "that the aircraft touched down", "landing"),
    ("bounces as it lands", 1, "not so: it touched down once, and stayed down", "landing"),
    ("dies as it lands", 1, "not so: the pilot sat in a whole aircraft throughout, not dead, flying", "landing"),
    ("plays", 0, "every part passed", "mall"),
    ("loses its GPU", 1, "not so: the GPU goes on drawing: The GPU renderer failed", "mall"),
    ("stands still", 1, "its picture stands still", "mall"),
    ("plays", 0, "every part passed", "walking"),
    ("walks the wrong way", 1, "not so: the pilot did as was meant: stretch 3: turned: NOT as meant", "walking"),
    ("walks but part of the way", 1, "not so: 18 stretches of the walk were measured, not 8", "walking"),
    ("turns round with the phone", 1, "that turning round with the phone turned nobody", "walking"),
    ("ignores a push", 1, "that a side pushed away, held nearly upright, turned the pilot", "walking"),
    ("walks and stays out", 1, "that the pilot climbed back in", "walking"),
    ("lets the player fly the landing", 1, "not so: landing has no buttons to fly by", "landing"),
    ("plays", 0, "every part passed", "folding"),
    ("stays wide as it folds", 1, "not so: the game has the narrow screen outside in folding-folded, not 914x411 points", "folding"),
    ("starts again as it folds", 1, "not so: the same game goes on in folding-folded", "folding"),
    ("draws nothing new as it folds", 1, "not so: the record tells of three pictures of what the game shows in folding-folded", "folding"),
    ("holds the guns as it folds", 1, "not so: the guns are let go of as the phone folds, not held for 8.0 s", "folding"),
    ("hangs with a finger down", 3, "adb shell input took over", "folding"),
    ("fails with a finger down", 3, "adb shell input touchscreen swipe", "folding"),
    ("doesn't install", 1, "NO_MATCHING_ABIS"),
    ("never starts", 3, "the emulator ended as it started"),
    ("is answered by another emulator", 3, "the emulator ended as it started"),
    ("has no graphics", 3, "SurfaceFlinger names no OpenGL ES"),
    ("shows black from the start", 3, "the emulator has no graphics: Android's own Settings are black"),
    ("gives the window no size", 3, "Android never gave the app's window a size, however often the app asked"),
    ("turns black", 3, "Android's own Settings are black too"),
    ("takes the emulator with it", 3, "emulator"),
    ("hangs as the app is installed", 3, "adb install -r took over"),
    ("loses adb", 3, "adb can't be run"),
    ("loses the emulator in flight", 3, "device offline"),
    ("loses the emulator at the end", 3, "device offline"),
)


def begin(within, how, part):
    """The test on a stand-in that does so, at a pace of its own: its clock runs fast."""
    folder = Path(within) / part / how.replace(" ", "-").replace("'", "")
    sdk = folder / "sdk"
    for path, text in ((sdk / "emulator" / "emulator", EMULATOR), (sdk / "platform-tools" / "adb", ADB)):
        path.parent.mkdir(parents=True)
        path.write_text(text.replace("{python}", sys.executable))
        path.chmod(0o755)
    (sdk / "system-images" / "android-35" / "default" / "x86_64").mkdir(parents=True)
    state = folder / "state"
    state.mkdir()
    (state / "how").write_text(how)
    (folder / "app.apk").touch()
    (folder / "gpu_pictures").touch()
    (folder / "desktops").mkdir()
    for scene in ("runway", "approach", "buildings", "departure", "horizon"):
        Image.new("RGB", (240, 120), (90, 90, 90)).save(folder / "desktops" / f"{scene}.ppm")
    # Waits that are to run out do so twenty times as fast, but not those for adb, which a busy computer may well need: subprocess has its clock by then.
    # The waits for the app to be installed and for a finger are shorter ones, as a stand-in's take no time.
    fast = ("import runpy, subprocess, sys, time; real = time.monotonic; began = real(); time.monotonic = lambda: began + (real() - began) * 20; "
            "run = subprocess.run; subprocess.run = lambda told, timeout=None, **how: run(told, timeout=20 if 'install' in told or 'swipe' in told else timeout, **how); "
            "sys.argv = sys.argv[1:]; runpy.run_path(sys.argv[0], run_name='__main__')")
    return folder, subprocess.Popen([sys.executable, "-c", fast, str(TESTER), str(folder / "app.apk"), str(folder / "out"), "--parts", part,
                                     "--pictures", str(folder / "gpu_pictures"), str(folder / "desktops")],
                                    env={**os.environ, "ANDROID_HOME": str(sdk), "STAND_IN": str(state)}, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)


def play(within, case):
    folder, process = begin(within, case[0], *(case[3:] or ["flight"]))
    return folder, process, process.communicate(timeout=120)[0]


def misjudged():
    """The backgrounds over which the test would miss the guns' button, or take a dark one for it: every mix of none, half and all of red, green and blue."""
    reddened = runpy.run_path(str(TESTER), run_name="tester")["reddened"]
    wrong = []
    for behind in itertools.product((0, 128, 255), repeat=3):
        for what, glass, wanted in (("the guns", (204, 26, 38), True), ("a dark button", (26, 26, 26), False)):
            seen = tuple(round(0.6 * over + 0.4 * under) for over, under in zip(glass, behind))
            if (reddened(Image.new("RGB", (100, 100), seen), 10, 10, 80) > 0.5) != wanted:
                wrong.append(f"{what} over {behind}")
    return wrong


def missed():
    """The edges of a screen along which the test would miss a speckled band, one of its squares deep."""
    tester = runpy.run_path(str(TESTER), run_name="tester")
    wrong = []
    for width, height in ((2400, 1080), (2400, 1090), (1080, 2400), (2208, 1840), (1280, 800)):
        side = round(width / 60)
        for edge, box in (("top", (0, 0, width, side)), ("foot", (0, height - side, width, height)), ("left", (0, 0, side, height)), ("right", (width - side, 0, width, height))):
            picture = Image.new("RGB", (width, height), (90, 90, 90))
            for left in range(box[0], box[2], 2):
                picture.paste("white", (left, box[1], left + 1, box[3]))
            if tester["speckled"](picture) <= tester["SPECKLED"]:
                wrong.append(f"{width} by {height} at the {edge}")
    return wrong


def sets(within):
    """What emulator-set.py makes of runs that end as they may, each with the statuses its first and second try end with."""
    runner = runpy.run_path(str(TESTER.with_name("emulator-set.py")), run_name="set")
    runs = runner["WHOLE"]
    for case, (what, wanted, tries, ends) in enumerate((
            ("passes", 0, 6, {}), ("has a run that the game fails", 1, 6, {"tablet": (1, 0)}), ("has an emulator that fails once", 0, 7, {"folding": (3, 0)}),
            ("has an emulator that fails twice", 3, 7, {"folding": (3, 3)}), ("has a run that can't be played", 2, 6, {"tablet": (2, 0)}),
            ("has a run that is killed", 1, 6, {"tablet": (-9, 0)}), ("has both an emulator and the game fail", 1, 7, {"folding": (3, 3), "tablet": (1, 0)}),
            ("has an emulator that fails twice and a run that is killed", 1, 7, {"folding": (3, 3), "tablet": (-9, 0)}))):
        folder = Path(within) / f"set-{case}"
        folder.mkdir()
        # A stand-in for the test, which ends as it is told and leaves its arguments behind.
        stand_in = folder / "test.py"
        stand_in.write_text("import json, os, pathlib, sys\nout = pathlib.Path(sys.argv[2])\nout.mkdir(parents=True)\n(out / 'given').write_text(json.dumps(sys.argv[3:]))\n"
                            f"status = {ends!r}.get(out.name.removesuffix('-again'), (0, 0))[out.name.endswith('-again')]\n"
                            "sys.stdout.flush()\nos.kill(os.getpid(), -status) if status < 0 else sys.exit(status)\n")
        runner["main"].__globals__["TESTER"] = stand_in
        was, sys.argv = sys.argv, ["emulator-set.py", str(folder / "app.apk"), str(folder / "out"), "--pictures", "draws", "desktops", "--at-once", "3"]
        try:
            with contextlib.redirect_stdout(io.StringIO()):
                status = runner["main"]()
        finally:
            sys.argv = was
        played = {each.parent.name: json.loads(each.read_text()) for each in folder.glob("out/*/given")}
        ports = {name: given[-1] for name, given in played.items() if not name.endswith("-again")}
        yield what, status == wanted and len(played) == tries and set(ports) == set(runs) and len(set(ports.values())) == len(runs) \
            and all(("--pictures" in given) == ("pictures" in given[given.index("--parts") + 1].split(",")) for given in played.values()) \
            and all(tuple(given[given.index(option) + 1] for option in ("--parts", "--screen", "--android")) == tuple(map(str, runs[name.removesuffix("-again")])) for name, given in played.items()), wanted


def main():
    failures = 0
    wrong = misjudged()
    print(f"{'::error::not so' if wrong else 'ok'}: it tells the guns' button over every background" + (f", but not {', '.join(wrong)}" if wrong else ""))
    failures += bool(wrong)
    unseen = missed()
    print(f"{'::error::not so' if unseen else 'ok'}: it sees a speckled band along every edge" + (f", but not {', '.join(unseen)}" if unseen else ""))
    failures += bool(unseen)
    # They mostly wait, but too many at once would keep each other waiting.
    with tempfile.TemporaryDirectory() as within, ThreadPoolExecutor(4 * (os.cpu_count() or 1)) as players:
        for what, good, status in sets(within):
            print(f"{'ok' if good else '::error::not so'}: a set that {what} ends with {status}")
            failures += not good
        for (how, wanted, words, *part), (folder, process, said) in zip(CASES, players.map(lambda case: play(within, case), CASES)):
            results = json.loads((folder / "out" / "results.json").read_text()) if (folder / "out" / "results.json").exists() else {}
            passed = results.get("parts", {}).get(*(part or ["flight"]), {}).get("result") == "passed"
            good = process.returncode == wanted and words in said and passed == (wanted == 0) and results.get("status") == wanted
            print(f"{'ok' if good else '::error::not so'}: one that {how} ends with {wanted}" + (f" in {part[0]}" if part else ""))
            if not good:
                failures += 1
                print(f"it ended with {process.returncode}, {results}, and said:\n{said}")
        # What it can't do, it says, and plays nothing.
        folder = Path(within) / "flight" / "plays"
        app, new = folder / "app.apk", folder / "new"
        free_port, taken = runpy.run_path(str(TESTER), run_name="test")["Emulator"].free_port, socket.socket()
        taken.bind(("127.0.0.1", free_port()))
        taken.listen()
        for what, words, arguments in (("no such part", "there is no part none", [app, new, "--parts", "flight,none"]), ("no such app", "none.apk", [folder / "none.apk", new]),
                                       ("a folder in use", "has files in it already", [app, folder / "out", "--port", str(free_port())]),
                                       ("a port in use", "an emulator can't have port", [app, new, "--port", str(taken.getsockname()[1])]), ("an odd port", "an emulator can't have port 5561", [app, new, "--port", "5561"]),
                                       ("pictures with none to hold them to", "the pictures need --pictures", [app, new, "--parts", "pictures"]),
                                       ("a folder without the desktop's pictures", "runway.ppm", [app, new, "--pictures", folder / "gpu_pictures", folder])):
            done = subprocess.run([sys.executable, TESTER, *arguments], env={**os.environ, "ANDROID_HOME": str(folder / "sdk")}, capture_output=True, text=True)
            good = done.returncode == 2 and words in done.stderr
            print(f"{'ok' if good else '::error::not so'}: {what} ends with 2" + ("" if good else f", not {done.returncode}: {done.stderr}"))
            failures += not good
        taken.close()
        for what, names in (("with no pictures to hold the emulator's to", "short"), ("that names a run twice", "folding,folding"), ("with no such run", "folding,none")):
            done = subprocess.run([sys.executable, TESTER.with_name("emulator-set.py"), app, new, "--runs", names], capture_output=True, text=True)
            good = done.returncode == 2 and not done.stdout
            print(f"{'ok' if good else '::error::not so'}: a set {what} ends with 2, and plays nothing")
            failures += not good
    print("Every check passed." if not failures else f"{failures} checks failed.")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
