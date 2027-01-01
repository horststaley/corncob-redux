#!/usr/bin/env python3
"""Plays the Android app on an emulated phone and checks what it did, by its own log and the session it records.

    ports/android/emulator-test.py Corncob.apk OUTPUT_FOLDER [--parts flight,menus] [--android 35] [--pictures PROGRAM DESKTOPS_FOLDER]

The app is worked as a player would: by Android's own touches, keys, sensors and Home button. The output folder, which must
be new or empty, gets each run's log, session and stills, the emulator's own log, and results.json. It needs Android's SDK
at ANDROID_HOME with the emulator and the system image of that Android, a processor the emulator can run on, and Pillow. It installs
nothing. An emulator says whether the game works, and nothing of how fast a phone runs it.

Exits with 0 if every part passed, 1 if the game failed, 2 if it was asked for something it can't do, and 3 if the emulator
failed, which says nothing of the game.
"""

import argparse
import io
import json
import math
import os
import re
import shlex
import shutil
import signal
import socket
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from PIL import Image, ImageChops

PACKAGE = "io.github.horststaley.corncobredux"
# Each Android by its number, 35 being Android 15; the app is for 30, Android 11, and later.
IMAGE = "system-images;android-{};default;x86_64"
# The app's folder on the shared storage, where it really is. Android 11 lets not even adb into it, but such an image has su.
FILES = f"/data/media/0/Android/data/{PACKAGE}/files"
ROOT = ("su", "0")
# The app's own word that it failed, or Android's that it crashed, which other apps may do too.
BROKEN = rf"^(ERROR: .*|FATAL EXCEPTION.*\nProcess: {re.escape(PACKAGE)},.*|Fatal signal .*\(\S*corncobredux\).*)$"
HERE = Path(__file__).resolve().parent
READER = HERE.parent / "ios" / "read-telemetry.py"

# The most squares of a picture that speckled() may count: 39 in the one broken picture seen, none in some 270 right ones.
SPECKLED = 20
# What the app says when Android 12, now and then, gives its new window no size.
UNSIZED = "WARNING: Android gave the app's window no size"

# The fixed scenes that tests/gpu_pictures.cpp draws; how far a pixel of one may be from the desktop's, in levels of 255; and
# how many of a square's 40 by 40 pixels may be further: 12 are at the most in a right picture, 46 where a far radar's dome
# was left out, and 85 where the runway's end was.
SCENES = ("runway", "approach", "buildings", "departure", "horizon")
NEAR, SQUARE, STRAYS = 32, 40, 25

GAME_FAILED, UNUSABLE, EMULATOR_FAILED = 1, 2, 3


class GameFailure(Exception):
    """The game did something wrong, or nothing at all."""


class EmulatorFailure(Exception):
    """The emulator, not the game, went wrong."""


def say(text):
    print(f"{time.strftime('%H:%M:%S')} {text}", flush=True)


def middle(picture, clear, scale):
    """The middle of the game's picture on a screenshot, where no button ever is: the buttons are drawn over the picture, and so would show over none."""
    left, top, across, down = (part * scale for part in clear)
    return picture.crop((round(left + across * 0.36), round(top + down * 0.2), round(left + across * 0.64), round(top + down * 0.6)))


def fault(picture):
    """What is wrong with a picture, or nothing. The game's own have as few as three colours in the middle, and up to a quarter of it black."""
    counted = picture.getcolors(picture.width * picture.height)
    whole = picture.width * picture.height
    if sum(count for count, colour in counted if max(colour) < 16) > 0.98 * whole:
        return "black"
    if max(count for count, _ in counted) > 0.995 * whole:
        return "all one colour"
    return ""


def outdoors(picture):
    """How much of a picture is White Sands' blue sky, or its pale ground, in every look; clouds, neither yellow nor so blue, are none of it, and nor are the menus, whose blues have as much red as green."""
    colours = picture.resize((picture.width // 4, picture.height // 4), Image.Resampling.NEAREST).getdata()
    return sum((blue > red + 50 and blue > green + 50 and abs(red - green) > 3) or (min(red, green) > 150 and red >= blue + 8) for red, green, blue in colours) / len(colours)


# How many stretches of the made-up hand's walk are measured: all of made_up_tilt.h's but the last, which climbs in.
STRETCHES = 18
# The narrow screen on the outside of a phone that folds, for the folding part, in pixels as it is mounted.
OUTSIDE = "884x2208"

# The guns' button is glass over the picture, and no other of the game's is of this colour: pad_drawing.cpp has it.
GUNS_GLASS, GUNS_SHARE = (0.8 * 255, 0.1 * 255, 0.15 * 255), 0.6


def speckled(picture):
    """In how many squares, 60 across and nothing left over at the edges, white comes and goes from one pixel to the next, as a broken surface shows. The game's own lettering does it in a quarter of a square at the most."""
    white = ImageChops.darker(ImageChops.darker(*picture.split()[:2]), picture.split()[2]).point(lambda level: 255 if level >= 249 else 0)
    changes = ImageChops.difference(white, ImageChops.offset(white, 1, 0))
    lefts = [picture.width * each // 60 for each in range(61)]
    down = max(1, round(60 * picture.height / picture.width))
    tops = [picture.height * each // down for each in range(down + 1)]
    return sum(changes.crop((left, top, right, foot)).histogram()[255] > 0.3 * (right - left) * (foot - top)
               for top, foot in zip(tops, tops[1:]) for left, right in zip(lefts, lefts[1:]))


def strays(picture, wanted):
    """The square of a picture that is least like the one wanted: how many of its pixels are far off, and where it is."""
    red, green, blue = ImageChops.difference(picture, wanted).split()
    far = ImageChops.lighter(ImageChops.lighter(red, green), blue).point(lambda level: 255 if level > NEAR else 0)
    return max((far.crop((left, top, left + SQUARE, top + SQUARE)).histogram()[255], left, top)
               for top in range(0, picture.height, SQUARE) for left in range(0, picture.width, SQUARE))


def reddened(picture, left, top, side):
    """How much of a round button can be the guns' red glass, whatever colour is behind it: 0.9 of the guns', for its drawing and its word are white, and none of a dark one."""
    radius = side * 0.45
    inside = [(x, y) for y in range(round(top), round(top + side), 3) for x in range(round(left), round(left + side), 3)
              if math.hypot(x - left - side / 2, y - top - side / 2) < radius and 0 <= x < picture.width and 0 <= y < picture.height]
    colours = [picture.getpixel(each) for each in inside]
    # What the glass adds to each of red, green and blue, and at most what is seen through it besides.
    least = [GUNS_SHARE * part - 2 for part in GUNS_GLASS]
    most = (1 - GUNS_SHARE) * 255 + 4
    return sum(all(low <= part <= low + most for low, part in zip(least, colour)) for colour in colours) / max(len(colours), 1)


class Emulator:
    """An emulated phone of its own, made in the output folder and gone with it."""

    def __init__(self, out, sdk, port=None):
        self.sdk, self.out, self.process = sdk, out, None
        self.android = 0
        # The program that draws the fixed scenes, and the folder of the desktop's, where they were given.
        self.scenes = None
        self.home = out / "device"
        self.port = port or self.free_port()
        self.serial = f"emulator-{self.port}"
        self.environment = {**os.environ, "ANDROID_AVD_HOME": str(self.home), "ANDROID_EMULATOR_HOME": str(self.home)}

    @staticmethod
    def is_free(port):
        """Whether an emulator can have that port, which is an even one for its console, and the one after it for adb."""
        try:
            for each in (port, port + 1):
                with socket.socket() as probe:
                    # An emulator that has just gone leaves its ports waiting for a while, which keeps no other from them.
                    probe.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
                    probe.bind(("127.0.0.1", each))
            return True
        except OSError:
            return False

    @classmethod
    def free_port(cls):
        if port := next(filter(cls.is_free, range(5560, 5680, 2)), None):
            return port
        raise EmulatorFailure("no port is free for an emulator")

    def make(self, android, width, height, density, folds=False):
        """A phone with that Android and a screen of so many pixels, as it is mounted, and perhaps one that folds down its middle."""
        self.android = android
        image = IMAGE.format(android)
        if not (self.sdk / image.replace(";", "/")).is_dir():
            raise EmulatorFailure(f"the SDK has no {image}")
        device = self.home / "phone.avd"
        device.mkdir(parents=True)
        (self.home / "phone.ini").write_text(f"avd.ini.encoding=UTF-8\npath={device}\ntarget=android-{android}\n")
        (device / "config.ini").write_text("\n".join([
            "AvdId=phone", "PlayStore.enabled=false", "abi.type=x86_64", "avd.ini.encoding=UTF-8", "disk.dataPartition.size=2G", "hw.accelerometer=yes",
            "hw.audioInput=no", "hw.audioOutput=yes", "hw.cpu.arch=x86_64", "hw.cpu.ncore=4", "hw.gpu.enabled=yes", "hw.gyroscope=yes", "hw.keyboard=no",
            "hw.lcd.density=%d" % density, "hw.lcd.height=%d" % height, "hw.lcd.width=%d" % width, "hw.mainKeys=no", "hw.ramSize=3072", "hw.sensors.orientation=yes",
            f"image.sysdir.1={image.replace(';', '/')}/", "tag.id=default", "vm.heapSize=256",
            *(["hw.sensor.hinge=yes", "hw.sensor.hinge.count=1", "hw.sensor.hinge.type=1", "hw.sensor.hinge.sub_type=1", "hw.sensor.hinge.ranges=0-180", "hw.sensor.hinge.defaults=180",
               f"hw.sensor.hinge.areas={width // 2}-0-1-{height}", "hw.sensor.hinge_angles_posture_definitions=0-30, 30-150, 150-180", "hw.sensor.posture_list=1, 2, 3"] if folds else []),
            ""]))

    def boot(self):
        say(f"starting the emulator, {self.serial}")
        log = open(self.out / "emulator.log", "ab")
        self.process = subprocess.Popen(
            [self.sdk / "emulator" / "emulator", "-avd", "phone", "-port", str(self.port), "-no-window", "-no-snapshot", "-no-boot-anim", "-no-audio", "-no-metrics",
             "-gpu", "swiftshader_indirect", "-accel", "on"],
            env=self.environment, stdout=log, stderr=log, stdin=subprocess.DEVNULL, start_new_session=True)
        until = time.monotonic() + 300
        while self.ask("shell", "getprop", "sys.boot_completed").strip() != "1":
            self.runs_on()
            if time.monotonic() > until:
                raise EmulatorFailure("the emulator had not started in 300 s")
            time.sleep(1)
        # Nothing of Android's own over the game: no lock, no words about full screen, and no system app's troubles.
        for command in ("wm dismiss-keyguard", "svc power stayon true", "settings put secure immersive_mode_confirmations confirmed",
                        "settings put global hide_error_dialogs 1", "settings put global window_animation_scale 0", "settings put global transition_animation_scale 0"):
            self.adb("shell", command)
        drawn = re.search(r"GLES: (.+)", self.ask("shell", "dumpsys", "SurfaceFlinger", timeout=60))
        if not drawn:
            raise EmulatorFailure("the emulator has no graphics: SurfaceFlinger names no OpenGL ES")
        self.adb("shell", "cmd", "uimode", "night", "no")
        if wrong := self.own_fault(60):
            raise EmulatorFailure(f"the emulator has no graphics: Android's own Settings are {wrong}")
        # Were it gone, another one would have answered in its place.
        self.runs_on()
        say(f"the emulator is up, drawing with {drawn.group(1).strip()}")

    def runs_on(self):
        if self.process.poll() is not None:
            raise EmulatorFailure(f"the emulator ended as it started, with status {self.process.returncode}")

    def picture(self):
        """The whole screen as it is now."""
        taken = self.adb("exec-out", "screencap", "-p", binary=True)
        try:
            return Image.open(io.BytesIO(taken)).convert("RGB")
        except OSError:
            raise EmulatorFailure("the emulator gives no screenshot") from None

    def own_fault(self, seconds):
        """What is wrong with an app of Android's own on this screen, or nothing: where that shows, the emulator can draw."""
        self.adb("shell", "am", "start", "-a", "android.settings.SETTINGS", timeout=120)
        until = time.monotonic() + seconds
        while True:
            time.sleep(1)
            wrong = fault(self.picture())
            if not wrong or time.monotonic() > until:
                return wrong

    def stop(self):
        if not self.process:
            return
        if self.process.poll() is None:
            try:
                self.tell("emu", "kill", timeout=20)
                self.process.wait(30)
            except (EmulatorFailure, subprocess.TimeoutExpired):
                os.killpg(self.process.pid, signal.SIGKILL)
                self.process.wait(30)
        self.process = None

    def command(self, *arguments):
        return [self.sdk / "platform-tools" / "adb", "-s", self.serial, *arguments]

    def tell(self, *arguments, timeout):
        """What came of telling adb something: that it can't be, or has no answer in time, is the emulator's failure."""
        try:
            return subprocess.run(self.command(*arguments), capture_output=True, timeout=timeout)
        except subprocess.TimeoutExpired:
            raise EmulatorFailure(f"adb {arguments[0]} {arguments[1] if len(arguments) > 1 else ''} took over {timeout} s") from None
        except OSError as error:
            raise EmulatorFailure(f"adb can't be run: {error}") from None

    def ask(self, *arguments, timeout=20):
        """What adb says, or nothing if it fails: for where that is no reason to judge the game."""
        try:
            return self.tell(*arguments, timeout=timeout).stdout.decode(errors="replace")
        except EmulatorFailure:
            return ""

    def adb(self, *arguments, timeout=60, binary=False):
        """What adb says, which must work: where it doesn't, the emulator is what failed."""
        done = self.tell(*arguments, timeout=timeout)
        if done.returncode != 0:
            raise EmulatorFailure(f"adb {' '.join(map(str, arguments))[:120]} failed: {done.stderr.decode(errors='replace').strip()[:300]}")
        return done.stdout if binary else done.stdout.decode(errors="replace")

    def look(self, command, timeout=60):
        """What a command says on the phone, whether or not it finds anything: an emulator that can't be asked is what failed, and never the game."""
        return self.adb("shell", f"{command} || true", timeout=timeout)

    def answers(self):
        return self.process and self.process.poll() is None and self.ask("shell", "getprop", "sys.boot_completed").strip() == "1"

    def install(self, apk):
        done = self.tell("install", "-r", str(apk), timeout=180)
        said = (done.stdout + done.stderr).decode(errors="replace").strip()
        if "Success" in said:
            return
        if not self.answers():
            raise EmulatorFailure("the emulator went away as the app was installed")
        raise GameFailure(f"the app doesn't install: {said[:500]}")


class Run:
    """The app, started once with options of its own, and what it said."""

    def __init__(self, phone, out, name, *arguments):
        self.phone, self.out, self.name, self.checks = phone, out, name, 0
        self.log_path = out / f"{name}.log"
        phone.adb("shell", "am", "force-stop", PACKAGE)
        phone.adb("shell", *ROOT, "rm", "-rf", f"{FILES}/telemetry")
        phone.adb("logcat", "-c")
        # Android 11 may give an earlier run's last lines even so, and this one's begin after its own mark.
        self.mark = f"test-{time.time_ns()}"
        phone.adb("shell", "log", "-t", "Corncob", self.mark)
        self.reader = subprocess.Popen(phone.command("logcat", "-v", "raw", "-s", "Corncob:V", "AndroidRuntime:E", "libc:F", "DEBUG:F"), stdout=open(self.log_path, "wb"),
                                       stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL)
        say(f"{name}: {' '.join(arguments) or 'no options'}")
        extras = f"-e arguments {shlex.quote(' '.join(arguments))}" if arguments else ""
        self.start(extras)
        self.drawn()

    def start(self, extras=""):
        said = self.phone.adb("shell", f"am start -W -n {PACKAGE}/.GameActivity {extras}", timeout=120)
        if "Error" in said:
            raise GameFailure(f"{self.name}: the app doesn't start: {said.strip()[:300]}")

    def drawn(self, seconds=90):
        """The app draws its first frame, or says how far it got."""
        try:
            self.wait(r"^presented: ", seconds, "a first frame")
            self.process = self.pid()
        except GameFailure as failure:
            if re.search(BROKEN, self.log(), re.MULTILINE):
                raise
            log = self.log()
            self.phone.picture().save(self.out / f"{self.name}-never-drew.png")
            self.keep_state()
            how_far = (f"it isn't running{self.fate()}" if not self.pid() else "it never said that it can use OpenGL ES" if "screen drawn with " not in log
                       else "Android never gave it a screen" if not re.search(r"^screen: ", log, re.MULTILINE) else "it has a screen, and put no frame on it")
            warned = re.findall(r"^WARNING: .*", log, re.MULTILINE)
            if UNSIZED in log and not re.search(r"^screen: ", log, re.MULTILINE):
                raise EmulatorFailure(f"{self.name}: Android never gave the app's window a size, however often the app asked") from failure
            if self.pid() and (own := self.phone.own_fault(20)):
                raise EmulatorFailure(f"{self.name}: the app never drew: {how_far}, but Android's own Settings are {own} too") from failure
            raise GameFailure(f"{self.name}: the app never drew: {how_far}" + (f": {warned[-1]}" if warned else "")) from failure
        self.check(self.process != "", "the app runs on after its first frame")

    def keep_state(self):
        """What Android has of an app that draws nothing: where each of its threads is, Android's windows, and all that was logged."""
        root, pid = shlex.join(ROOT), self.pid()
        for what, command in (("threads", f"{root} debuggerd -b {pid or 0}"), ("windows", "dumpsys window"), ("activities", "dumpsys activity activities"),
                              ("everything", "logcat -d -b all -v threadtime")):
            (self.out / f"{self.name}-{what}.txt").write_text(self.phone.ask("shell", command, timeout=60))

    def close(self):
        self.reader.terminate()
        self.reader.wait(10)
        # No failure: the app goes on without a screen or a sound that is late, and a busy machine's emulator may be.
        for each in re.findall(r"^WARNING: the system is slow: (.*)", self.log(), re.MULTILINE):
            say(f"{self.name}: the emulator kept the app waiting: {each}")
        if UNSIZED in self.log():
            say(f"{self.name}: Android gave the app's window no size at first")

    def log(self):
        return self.log_path.read_text(errors="replace").partition(f"{self.mark}\n")[2]

    def pid(self):
        return self.phone.look(f"pidof {PACKAGE}").strip()

    def fate(self):
        """Why the app ended, as Android has it, which ends one that doesn't answer without a word in the log."""
        said = self.phone.ask("shell", "dumpsys", "activity", "exit-info", PACKAGE)
        why = [found.group(1) for wanted in (r"reason=\d+ \(([^)]*)\)", r"description=(.*?)(?: state=|$)") if (found := re.search(wanted, said, re.MULTILINE))]
        return f": {', '.join(why)}" if why else ""

    def answered(self):
        """Android's main thread, which brings the touches, was never kept busy for long: Android ends an app that keeps it so for five seconds."""
        said = self.phone.adb("logcat", "-d", "-v", "raw", f"--pid={self.process}", "-s", "Choreographer:I")
        longest = max((int(count) for count in re.findall(r"Skipped (\d+) frames", said)), default=0) / 60
        self.check(longest < 4, f"the app answers Android within 4 s, not {longest:.1f}")

    def wait(self, wanted, seconds, what):
        """The line of the log that says so, which must come."""
        until = time.monotonic() + seconds
        while True:
            log = self.log()
            if found := re.search(wanted, log, re.MULTILINE):
                self.checks += 1
                return found
            if broken := re.search(BROKEN, log, re.MULTILINE):
                raise GameFailure(f"{self.name}: waiting for {what}, the app failed: {broken.group()}")
            if time.monotonic() > until:
                break
            time.sleep(0.25)
        if not self.phone.answers():
            raise EmulatorFailure(f"{self.name}: the emulator went away before {what}")
        raise GameFailure(f"{self.name}: {seconds} s went by without {what}" + ("" if self.pid() else f", and the app is no longer running{self.fate()}"))

    def session(self):
        """The session's record so far, as it was last written out."""
        names = self.phone.look(f"{shlex.join(ROOT)} ls {FILES}/telemetry").split()
        # Of two that began in the same second, the app gives the later one a -2.
        sessions = [found for name in names if (found := re.fullmatch(r"session-(\d+-\d+)(?:-(\d+))?\.log", name))]
        sessions = [found.group() for found in sorted(sessions, key=lambda found: (found.group(1), int(found.group(2) or 1)))]
        if not sessions:
            return ""
        text = "".join(self.phone.adb("shell", *ROOT, "cat", f"{FILES}/telemetry/{name}") for name in sessions)
        (self.out / f"{self.name}-session.log").write_text(text)
        return text

    def recorded(self, wanted, what, seconds=15):
        """The line of the session's record that says so, after its time: the last one, which must come."""
        until = time.monotonic() + seconds
        while True:
            found = list(re.finditer(rf"^[0-9]+\.[0-9]{{3}} {wanted}", self.session(), re.MULTILINE))
            if found:
                self.checks += 1
                return found[-1]
            if time.monotonic() > until:
                break
            time.sleep(0.5)
        if not self.phone.answers():
            raise EmulatorFailure(f"{self.name}: the emulator went away before {what} was recorded")
        raise GameFailure(f"{self.name}: the session doesn't say {what}: no line '{wanted}'")

    def wait_scene(self, wanted, what, seconds=15):
        """What the game shows is, by its latest word, this."""
        until = time.monotonic() + seconds
        while True:
            found = re.findall(r"^[0-9.]+ context scene=(\S+)", self.session(), re.MULTILINE)
            shown = found[-1] if found else "nothing"
            if re.match(wanted, shown):
                self.checks += 1
                return
            if time.monotonic() > until:
                break
            time.sleep(0.5)
        if not self.phone.answers():
            raise EmulatorFailure(f"{self.name}: the emulator went away before {what}")
        raise GameFailure(f"{self.name}: not so: {what}: the game shows {shown}")

    def check(self, passed, what):
        self.checks += 1
        if not passed:
            raise GameFailure(f"{self.name}: not so: {what}")

    def ended(self, seconds):
        """The app ends itself, and says that all was well."""
        status = self.wait(r"^ended with status (\d+)", seconds, "an end of its own").group(1)
        self.check(status == "0", f"the app ends with status 0, not {status}")
        done = subprocess.run([sys.executable, str(READER), "--strict", str(self.out / f"{self.name}-session.log")] if self.session() else ["false"], capture_output=True,
                              text=True)
        (self.out / f"{self.name}-session.txt").write_text(done.stdout + done.stderr)
        self.check(done.returncode == 0, "read-telemetry.py can read the session")

    def screen(self):
        """The app's screen as it last said: pixels a point, and the picture's part of it in points."""
        found = re.findall(r"^screen: (\d+)x(\d+) points at ([\d.]+)x, clear (-?\d+),(-?\d+) (\d+)x(\d+),", self.log(), re.MULTILINE)
        self.check(bool(found), "the app says what screen it has")
        width, height, scale, left, top, across, down = map(float, found[-1])
        return width, height, scale, (left, top, across, down)

    def armed(self, picture):
        """Whether the guns' button is on a screenshot, where the app said last that it is: in flight, and in no menu."""
        found = re.findall(r"^flight controls: .* guns ([\d.]+) ([\d.]+) ([\d.]+) [\d.]+", self.log(), re.MULTILINE)
        self.check(bool(found), "the app says where the guns' button is")
        scale = self.screen()[2]
        return reddened(picture, *(float(part) * scale for part in found[-1])) > 0.5

    def front(self):
        """The window in front, as Android names it."""
        found = re.search(r"mCurrentFocus=(.*)", self.phone.look("dumpsys window"))
        return found.group(1) if found else "nothing"

    def pictured(self, seconds=30):
        """Whether the game has drawn what it shows, by its record: three pictures since its latest scene began or its screen changed, as the two before may still be on their way through the GPU."""
        until = time.monotonic() + seconds
        while True:
            scene, drawn, mixed = "", 0, False
            for kind, told in re.findall(r"^[0-9.]+ (app|layout|context|frames) (.*)", self.session(), re.MULTILINE):
                if kind == "frames":
                    drawn += 0 if mixed else int(re.search(r"n=(\d+)", told).group(1))
                    mixed = False
                elif kind != "context":
                    # The next line of frames may count some from before this, which only a new scene sets apart.
                    drawn, mixed = 0, True
                elif told.split()[0] != scene:
                    scene, drawn, mixed = told.split()[0], 0, False
            if drawn >= 3 or time.monotonic() > until:
                return drawn >= 3
            time.sleep(0.5)

    def still(self, name, flying=None, whole=True, outside=False):
        """A picture of the whole screen, which must be the game's, with something in it: the middle of it. And with the buttons for what it shows, flight's or a menu's.
        Android itself gives a game that lies on its side only a part of a big screen that is held upright."""
        pictured = self.pictured()
        front = self.front()
        picture = self.phone.picture()
        if flying is not None:
            until = time.monotonic() + 10
            # Only where the app has said that Android was too slow with them may the buttons come after the picture.
            while not (right := self.armed(picture) == flying) and "what=buttons late" in self.log() and time.monotonic() < until:
                time.sleep(0.5)
                picture = self.phone.picture()
        picture.save(self.out / f"{name}.png")
        width, height, scale, clear = self.screen()
        self.check(PACKAGE in front, f"the app is in front for {name}, not {front}")
        # Its points are whole ones here, each some pixels.
        self.check(not whole or abs(picture.width - width * scale) <= scale and abs(picture.height - height * scale) <= scale,
                   f"the app fills the screen in {name}: it says {width:.0f}x{height:.0f} points at {scale}x, and the screen is {picture.width}x{picture.height}")
        self.check(pictured, f"the record tells of three pictures of what the game shows in {name}")
        seen = middle(picture, clear, scale)
        if wrong := fault(seen):
            if own := self.phone.own_fault(20):
                raise EmulatorFailure(f"{self.name}: the game's picture is {wrong} in {name}, but Android's own Settings are {own} too")
            raise GameFailure(f"{self.name}: the app says that it draws, but its picture is {wrong} in {name}, where Android's own Settings show")
        if (speckles := speckled(picture)) > SPECKLED:
            # Seen once in some 1,500 pictures, and not told yet whether by the game or by the emulator's graphics, so a passing one is said and no more.
            time.sleep(1)
            again = self.phone.picture()
            again.save(self.out / f"{name}-speckled.png")
            self.check(speckled(again) <= SPECKLED, f"{name} has no speckled patch that stays: white comes and goes from pixel to pixel in {speckles} squares of it")
            print(f"::warning::{self.name}: a speckled patch showed in {name} for a moment, in {speckles} squares of it", flush=True)
        self.check(flying is None or right, f"{name} has {'the' if flying else 'no'} buttons to fly by")
        if flying or outside:
            # All of the test's flights are there: 0.62 of the middle and more in every right picture so far, and the rest scenery and clouds.
            self.check((shown := outdoors(seen)) > 0.5, f"{name} shows White Sands' sky and ground, not {shown:.0%} of them")
        self.checks += 1
        return seen

    def moves(self, name, seconds=10, flying=True, outside=True):
        """The picture changes as the game goes on, rather than one frame staying on the screen. A scripted flight has no buttons to fly it by."""
        first = self.still(name, flying=flying, outside=outside)
        until = time.monotonic() + seconds
        while True:
            time.sleep(1)
            now = self.still(f"{name}-later", flying=flying, outside=outside)
            changed = ImageChops.difference(first, now).convert("L").point(lambda each: 255 if each else 0).histogram()[255] / (now.width * now.height)
            if changed > 0.02:
                self.checks += 1
                return
            if time.monotonic() > until:
                raise GameFailure(f"{self.name}: the app draws, but its picture stands still: {name} and {name}-later are the same")

    def touch(self, *points, seconds=0.0):
        """A tap at a point, or a drag from one to another over so long, in the app's points."""
        scale = self.screen()[2]
        pixels = [str(round(part * scale)) for point in points for part in point]
        if len(points) == 1:
            self.phone.adb("shell", "input", "touchscreen", "tap", *pixels)
        else:
            self.phone.adb("shell", "input", "touchscreen", "swipe", *pixels, str(round(seconds * 1000)))

    def tap(self, page, target):
        """A tap on one of the page's own buttons, where the app said last that it is."""
        told = self.wait(rf"^to tap: on {page} of [^;]*;(?:.*;)? {target} ([\d.]+) ([\d.]+)(?:;.*)?$(?![\s\S]*^to tap: )", 15, f"{target} on {page}")
        self.touch((float(told.group(1)), float(told.group(2))))

    def key(self, name):
        self.phone.adb("shell", "input", "keyevent", f"KEYCODE_{name}")

    def pace(self):
        """How often the game drew, by its record: said, and no reason to fail, as it is the machine's and not a phone's."""
        found = re.findall(r"^[0-9.]+ frames n=(\d+) ", self.session(), re.MULTILINE)
        if found:
            say(f"{self.name}: {sum(map(int, found)) / len(found):.0f} frames a second on this machine's emulator, which says nothing of a phone's speed")


def hold(phone, turned, roll, back):
    """Holds the phone in the air: which landscape it is in, 1 or -1, the screen turned clockwise by roll and tilted back from upright by back, in degrees."""
    roll, back = math.radians(roll), math.radians(back)
    # The way up, as the screen has it: across it to the right, up it, and out of it. A screen turned clockwise has up to its left.
    right, up, out = -math.sin(roll) * math.cos(back), math.cos(roll) * math.cos(back), math.sin(back)
    # Android's axes are the body's, which is taller than wide. In the first landscape its right side is up, and its top is to the left.
    x, y = (up, -right) if turned == 1 else (-up, right)
    # At rest, an accelerometer measures what holds the phone up.
    phone.adb("emu", "sensor", "set", "acceleration", ":".join(f"{9.81 * part:.4f}" for part in (x, y, out)))


# The parts of the test, each by itself.


def flight(phone, out, name="flight", drawing="gpu"):
    """A flight by a made-up tilt, with sound: drawn, recorded and read, and the app ends by itself. By the GPU, as a player may choose in the menus."""
    run = Run(phone, out, name, "--theatre=white_sands", "--skip-intro", "--throttle-up=25", "--simulate-tilt=wave", "--telemetry=on", "--seconds=30", *(["--renderer=gpu"] if drawing == "gpu" else []))
    try:
        run.recorded(r"flight speed=[1-9]", "that the aircraft flies")
        run.moves(name)
        run.ended(60)
        run.answered()
        session = run.session()
        run.recorded(rf"context scene=white_sands:flying:cockpit:{drawing} ", f"a flight drawn by the {drawing}")
        if drawing == "gpu":
            say(f"{name}: drawn by {run.wait(r'^GPU renderer: (.*)', 1, 'the GPU renderer').group(1)}")
            run.check(not (gone := re.search(r"^The GPU renderer (?:is unavailable|failed).*", run.log(), re.MULTILINE)), f"the GPU drew to the end: {gone and gone.group()}")
        run.recorded(r"stick source=made_up ", "the tilt it is flown by")
        run.recorded(r"device model=\S+ kind=Android ", "the device")
        run.recorded(r"layout screen=\d+x\d+ ", "the screen")
        run.recorded(r"end$", "its end")
        # Drawn slowly, it may lean to one side throughout; what counts is that the tilt rolls it one way and then the other.
        rolls = [float(each) for each in re.findall(r"^[0-9.]+ flight .* roll=(-?[0-9.]+)", session, re.MULTILINE)]
        turns = [(after - before + 180) % 360 - 180 for before, after in zip(rolls, rolls[1:])]
        # An emulator may show as little as a frame a second, and what lies between two readings of the roll is then cut short.
        sticks = [int(each) for each in re.findall(r"^[0-9.]+ stick source=made_up x=(-?\d+)", session, re.MULTILINE)]
        run.check(sticks and max(sticks) > 5000 and min(sticks) < -5000, "the tilt moves the stick both ways")
        run.check(turns and max(turns) > 1 and min(turns) < -1, f"the aircraft rolls both ways, not {rolls}")
        run.wait(r"^PCM output: ", 5, "sound")
        run.pace()
        return run.checks
    finally:
        run.close()


def classic(phone, out):
    """The same flight drawn by the processor, as the app starts."""
    return flight(phone, out, "classic", "cpu")


def menus(phone, out):
    """A finger, a keyboard and Android's Back in the menus, and a career begun there, which is kept as Android ends the game."""
    run = Run(phone, out, "menus", "--skip-intro", "--telemetry=on", "--no-music", "--seconds=600")
    try:
        time.sleep(2)
        run.still("menu")
        _, _, _, (left, top, across, down) = run.screen()
        # A third of the way across and three quarters down is one of the main menu's lines, from a small phone to a tablet.
        run.touch((left + across * 0.32, top + down * 0.76))
        tapped = run.recorded(r"touch control=item held=[0-9.]+ page=menu item=(\d+)$", "that a finger tapped a line of the menu")
        page = run.recorded(r"context scene=menu:(?!menu )(\S+) ", "the page behind it").group(1)
        say(f"menus: a finger on line {tapped.group(1)} opened {page}")
        run.still(f"menu-{page}")
        run.key("BACK")
        run.wait_scene(r"menu:menu$", "Back leads to the main menu")
        run.key("DPAD_DOWN")
        run.key("ENTER")
        run.wait_scene(r"(?!menu:menu$)", "a keyboard chooses a line of the menu")
        run.check(run.pid() != "", "the app runs on")
        career(run)
        return run.checks
    finally:
        run.close()


def career(run):
    """From the page behind the main menu's last line, a pilot is made with the keyboard, and Android ends the app as soon as the player has left it: the career is in its file."""
    name = "ada"
    run.key("BACK")
    run.wait_scene(r"menu:menu$", "Back leads to the main menu again")
    for page, *keys in (("roster", "DPAD_UP", "DPAD_UP", "ENTER"), ("pilot_name", "ENTER"), ("pilot_activate", *name.upper(), "ENTER"), ("roster", "ENTER")):
        for each in keys:
            run.key(each)
        run.wait_scene(rf"menu:{page}$", f"the keys {' '.join(keys)} lead to {page}")
    run.still("career")
    leave_and_end(run)
    kept = pilots(run.phone.adb("exec-out", "run-as", PACKAGE, "cat", "files/saves/PILOT.SCR", binary=True))
    run.check(name.encode() in kept, "the new pilot's career is kept")


def pilots(file):
    """What the original's file of pilots holds: after four bytes, whose last two are the seed, each byte is masked by the next of Borland's random numbers."""
    state = int.from_bytes(file[2:4], "little")
    plain = bytearray()
    for byte in file[4:]:
        state = (state * 0x015A4E35 + 1) % 2**32
        plain.append(byte ^ ((state >> 16 & 0x7FFF) >> 7))
    return bytes(plain)


def leave_and_end(run):
    """The player leaves for the home screen, and Android then ends the app."""
    left = run.session().count(" app state=background\n")
    run.key("HOME")
    until = time.monotonic() + 15
    while run.session().count(" app state=background\n") == left and time.monotonic() < until:
        time.sleep(0.5)
    run.check(run.session().count(" app state=background\n") > left, f"the app is left, with {run.front()} in front")
    until = time.monotonic() + 15
    while run.pid() and time.monotonic() < until:
        run.phone.adb("shell", "am", "kill", PACKAGE)
        time.sleep(2)
    run.check(run.pid() == "", f"Android can end the app in the background, with {run.front()} in front")


def controls(phone, out):
    """The sliders and the guns under a finger, in an aircraft on the ground, and Back, which opens the menu."""
    run = Run(phone, out, "controls", "--theatre=white_sands", "--skip-intro", "--parked", "--telemetry=on", "--tell-taps", "--no-music", "--seconds=600")
    try:
        number = r"([\d.]+)"
        place = " ".join([number] * 4)
        found = run.wait(rf"^flight controls: of {number}x{number} points, throttle {place}, idle at {number}, full {number} above, rudder {place}, guns {place}", 30,
                         "place of the flight controls")
        _, _, left, _, width, _, idle, travel, rudder_left, rudder_top, rudder_width, rudder_height, guns_left, guns_top, guns, _ = map(float, found.groups())
        time.sleep(1)
        run.still("controls", flying=True)
        top_edge(run)
        middle = rudder_top + rudder_height / 2
        run.touch((rudder_left + rudder_width / 2, middle), (rudder_left + rudder_width * 0.85, middle), seconds=1.5)
        run.recorded(r"slide control=rudder left=0\.00 right=0\.[5-9]\d* held=", "that the rudder went right")
        run.recorded(r"flight .* rudder=-[1-9]\d*$", "that the aircraft had it")
        run.touch((guns_left + guns / 2, guns_top + guns / 2))
        run.recorded(r"touch control=gun held=", "the touch on the guns")
        thumb = left + width / 2
        run.touch((thumb, idle - travel / 2), (thumb, idle - travel / 2 + 70), seconds=1.5)
        run.recorded(r"slide control=brakes held=", "that the brakes were pulled")
        run.recorded(r"flight .* brakes=1 ", "that the aircraft had them")
        run.touch((thumb, idle), (thumb, idle - travel * 0.6), seconds=1.5)
        # The slide on the brakes is one of the throttle's too, from 20 to 20.
        opened = int(run.recorded(r"slide control=throttle from=20 to=(?!20 )(\d+) held=", "that the throttle opened").group(1))
        run.check(100 <= opened <= 140, f"six tenths of the throttle's way sets it to about 120, not {opened}")
        run.key("BACK")
        run.wait_scene(r"menu:menu$", "Back opens the menu")
        run.still("controls-menu", flying=False)
        run.check(run.pid() != "", "and doesn't leave the game")
        keys_page(run)
        return run.checks
    finally:
        run.close()


def keys_page(run):
    """The page about the controls, opened by a finger from the paused flight, has the keyboard's keys while a keyboard is connected, and not once it is unplugged."""
    phone, driver = run.phone, "/sys/bus/serio/drivers/atkbd"
    # The PC's, which an emulator has whatever its settings say. With hw.keyboard it would have another, for good.
    found = re.search(r"\bserio\d+\b", phone.look(f"{shlex.join(ROOT)} ls {driver}"))
    if not found:
        raise EmulatorFailure("the emulator has no keyboard to unplug")

    def tell_driver(what):
        """Plugs it in or out, as Android then has it: its keyboards with letters, but for the one it makes up."""
        said = phone.adb("shell", f"{shlex.join(ROOT)} sh -c {shlex.quote(f'echo -n {found.group()} > {driver}/{what}')} 2>&1")
        until = time.monotonic() + 15
        while True:
            devices = phone.look("dumpsys input")
            (run.out / f"input-{what}.txt").write_text(devices)
            keyboards = re.findall(r"^  Device \d+: (.*)\n(?:    .*\n)*?    KeyboardType: 2$", devices, re.MULTILINE)
            if bool(keyboards) == (what == "bind"):
                return
            if time.monotonic() > until:
                raise EmulatorFailure(f"the emulator's keyboard {found.group()} was told to {what}, and Android has {keyboards or 'none'}: {said.strip()}")
            time.sleep(0.5)

    time.sleep(1.5)
    run.tap("menu", "item 2")
    run.wait_scene(r"menu:bindings$", "a finger opens the page about the controls")
    # What the app said last.
    last = r"$(?![\s\S]*^to tap: )"
    keys, no_keys = rf"^to tap: on bindings of .*; item k .*{last}", rf"^to tap: on bindings of (?!.*; item k ).*{last}"
    run.wait(keys, 15, "the keyboard's keys on the page")
    run.still("controls-keyboard", flying=False)
    tell_driver("unbind")
    try:
        run.wait(no_keys, 15, "the page without a keyboard's keys, as it is unplugged")
        run.still("controls-page", flying=False)
    finally:
        tell_driver("bind")
    run.wait(keys, 15, "the keys again, as the keyboard is back")


def top_edge(run):
    """MORE near its upper edge, where a low screen has it in the strip that Android watches for a swipe: every tap reaches it, and a swipe from there does no harm."""
    run.wait(r"^MORE: ", 15, "place of MORE")
    left, top, width, _ = map(float, re.findall(r"^MORE: (.*)", run.log(), re.MULTILINE)[-1].split())
    edge = (left + width / 2, top + 3)
    run.check(run.screen()[1] >= 375 or edge[1] < 24, f"on a low screen it is in Android's strip, not {edge[1]:.0f} points down")
    # Four taps open the pop-out and close it, twice over, and the swipe ends off the button, which leaves it closed.
    for touches in range(1, 6):
        if touches < 5:
            run.touch(edge)
        else:
            run.touch(edge, (edge[0], top + 150), seconds=0.4)
        until = time.monotonic() + 15
        while (known := len(re.findall(r"^[0-9.]+ touch control=more held=", run.session(), re.MULTILINE))) < touches and time.monotonic() < until:
            time.sleep(0.5)
        run.check(known == touches, f"{'the swipe' if touches == 5 else f'tap {touches}'} reaches MORE: it had {known} touches")
        if touches == 1:
            # The pop-out covers much of the scenery, so this is only kept to be looked at.
            run.phone.picture().save(run.out / "controls-more.png")
    run.still("controls-swiped", flying=True)
    since = run.session().split(" touch control=more ", 1)[1]
    others = re.findall(r"^[0-9.]+ ((?:touch|slide) control=(?!more )\S+|app .*|context .*)", since, re.MULTILINE)
    run.check(not others, f"it works nothing else, and the flight is neither paused nor left: {'; '.join(others)}")


def tilt(phone, out):
    """The phone's own sensors: turned clockwise as the player sees it, the aircraft rolls right, in both landscapes."""
    checks = 0
    for turned, name, orientation in ((1, "tilt", "landscape right"), (-1, "tilt-turned-over", "landscape left")):
        hold(phone, turned, 0, 40)
        time.sleep(2)
        run = Run(phone, out, name, "--theatre=white_sands", "--skip-intro", "--parked", "--telemetry=on", "--no-sound", "--no-music", "--seconds=600")
        try:
            run.wait(rf"^screen: .*, {orientation}, mounted ", 10, f"{orientation} screen")
            run.recorded(r"tilt event=centre cause=flight ", "that the tilt is centred")
            run.still(name, flying=True)
            for roll in (20, -20):
                hold(phone, turned, roll, 40)
                time.sleep(3)
                stick = int(run.recorded(r"stick source=tilt x=(-?\d+) ", "a stick held by the tilt").group(1))
                run.check(stick * roll > 0 and abs(stick) > 3000, f"{orientation}, turned {roll} degrees clockwise, the stick is to that side, not {stick}")
                say(f"{name}: turned {roll} degrees clockwise, the stick is at {stick}")
        finally:
            run.close()
        checks += run.checks
    hold(phone, 1, 0, 40)
    return checks


def away(phone, out):
    """The player leaves the game in flight for the home screen and comes back, everything on the screen is made smaller, and Android ends the game in the background."""
    run = Run(phone, out, "away", "--theatre=white_sands", "--skip-intro", "--parked", "--telemetry=on", "--seconds=600")
    try:
        run.recorded(r"context scene=white_sands:flying:", "a flight")
        before = run.pid()
        run.key("HOME")
        run.recorded(r"app state=background$", "that the app was left")
        frames = len(re.findall(r" frames n=", run.session()))
        time.sleep(4)
        run.check(len(re.findall(r" frames n=", run.session())) == frames, "nothing is drawn while the app is away")
        run.start()
        run.recorded(r"app state=foreground$", "that the player came back")
        run.wait_scene(r"menu:menu$", "the flight is paused")
        run.check(run.pid() == before, "the app went on, rather than started again")
        time.sleep(1)
        run.still("came-back", flying=False)
        called(run)
        run.key("BACK")
        run.wait_scene(r"white_sands:flying:", "the flight goes on")
        run.still("flies-on", flying=True)
        smaller(run)
        leave_and_end(run)
        # The screen may yet turn to how the home screen has it, and a wait for it end, which are noted.
        run.check(re.search(r" app state=background\n([0-9.]+ (?:layout|wait) .*\n)*\Z", run.session()), "all that was recorded was kept")
        return run.checks
    finally:
        run.close()


def away_gpu(phone, out):
    """The player leaves for the home screen while the GPU draws, and comes back: the GPU draws on, and the time away isn't taken for a wait."""
    gone = 6
    run = Run(phone, out, "away_gpu", "--theatre=white_sands", "--skip-intro", "--parked", "--telemetry=on", "--seconds=600", "--renderer=gpu")
    try:
        run.recorded(r"context scene=white_sands:flying:\S*:gpu", "a flight that the GPU draws")
        run.key("HOME")
        run.recorded(r"app state=background$", "that the app was left")
        time.sleep(gone)
        run.start()
        run.recorded(r"app state=foreground$", "that the player came back")
        run.wait_scene(r"menu:menu$", "the flight is paused")
        run.key("BACK")
        run.wait_scene(r"white_sands:flying:\S*:gpu", "the flight goes on, and the GPU draws it")
        run.still("gpu-flies-on", flying=True)
        waits = [float(took) for took in re.findall(r" wait what=gpu took=([0-9.]+)$", run.session(), re.MULTILINE)]
        run.check(max(waits, default=0) < gone, f"no wait for the GPU is as long as the time away, not {waits}")
        run.check(not (failed := re.search(r"^The GPU renderer (?:is unavailable|failed).*", run.log(), re.MULTILINE)), f"the GPU draws on: {failed and failed.group()}")
        return run.checks
    finally:
        run.close()


def called(run):
    """The player takes a call away from the game, and comes back to it before the call ends: the sound is the call's until then, and the game's after."""
    phone, caller = run.phone, "5550100"
    opened = lambda: len(re.findall(r"^PCM output: ", run.log(), re.MULTILINE))

    def calling(state, what, key=None):
        until = time.monotonic() + 15
        while not re.search(rf"mCallState={state}\b", phone.look("dumpsys telephony.registry")):
            if time.monotonic() > until:
                raise EmulatorFailure(f"Android's phone has no {what}")
            # Android may miss a key that comes as soon as the phone rings.
            if key:
                run.key(key)
            time.sleep(1)

    run.key("HOME")
    phone.adb("emu", "gsm", "call", caller)
    try:
        calling(1, "call that rings")
        calling(2, "call that was taken", "CALL")
        time.sleep(2)
        before = opened()
        run.start()
        time.sleep(4)
        run.check(PACKAGE in (front := run.front()), f"the game is in front during a call, not {front}")
        run.check(opened() == before, "the game is silent during a call")
    finally:
        phone.ask("emu", "gsm", "cancel", caller)
    calling(0, "end of a call")
    run.wait(rf"(?:^PCM output: [\s\S]*?){{{before + 1}}}", 15, "the sound after a call")
    run.still("after-a-call", flying=False)


def smaller(run):
    """Everything is made a little smaller in flight, as by Android's setting for the size of things or a folding phone's other screen: the buttons are drawn where a finger finds them."""
    density = round(run.screen()[2] * 160 * 0.9)
    presses = len(re.findall(r"^[0-9.]+ touch control=more held=", run.session(), re.MULTILINE))
    run.phone.adb("shell", "wm", "density", str(density))
    try:
        run.wait(rf"^screen: \d+x\d+ points at {re.escape(format(density / 160, '.6g'))}x", 15, "a screen with smaller points")
        time.sleep(3)
        run.still("smaller", flying=True)
        left, top, width, height = map(float, re.findall(r"^MORE: (.*)", run.log(), re.MULTILINE)[-1].split())
        for each in (1, 2):
            run.touch((left + width / 2, top + height / 2))
            time.sleep(1.5)
        known = len(re.findall(r"^[0-9.]+ touch control=more held=", run.session(), re.MULTILINE)) - presses
        run.check(known == 2, f"two taps in the middle of MORE reach it, not {known}")
    finally:
        run.phone.ask("shell", "wm", "density", "reset")
    time.sleep(3)


def holed(phone, seconds):
    """Whether Android's window manager, which tells the apps, comes to have a hole in the screen."""
    until = time.monotonic() + seconds
    while True:
        if any(int(side) for sides in re.findall(r"mDisplayCutout=.*?insets=Rect\((\d+), (\d+) - (\d+), (\d+)\)", phone.look("dumpsys window displays")) for side in sides):
            return True
        if time.monotonic() > until:
            return False
        time.sleep(0.5)


def hole(phone, out):
    """Android puts a camera's hole into the screen in flight, which goes on. Android 12's own bars keep failing beside such a hole, after which Home may do nothing, so it is a part of its own, after those."""
    look = "com.android.internal.display.cutout.emulation.hole"
    run = Run(phone, out, "hole", "--theatre=white_sands", "--skip-intro", "--parked", "--telemetry=on", "--seconds=600")
    try:
        run.recorded(r"context scene=white_sands:flying:", "a flight")
        before = run.pid()
        # A change of the system's look, after which Android makes an activity anew that hasn't said it needn't be: the flight would be lost.
        # Android 11's window manager misses the hole in one time of three, and then no app can know of it.
        for _ in range(6):
            phone.adb("shell", "cmd", "overlay", "enable", "--user", "0", look)
            if holed(phone, 5):
                break
            phone.adb("shell", "cmd", "overlay", "disable", "--user", "0", look)
            time.sleep(3)
        else:
            raise EmulatorFailure("Android puts no camera's hole into its windows' screen")
        run.wait(r"^screen: (\d+)x\d+ points at [\d.]+x, clear (?:[1-9]\d*,\d+ |0,\d+ (?!\1x))", 15, "a screen with a hole for a camera")
        time.sleep(3)
        # Android 11 makes every activity anew for it, whatever the app says, and there the game begins again.
        begun = run.log().count("screen drawn with ")
        run.check(run.pid() == before and (begun == 1 if phone.android > 30 else begun > 1), "the game goes on as Android's look changes, or on Android 11 begins again")
        # Android 12's failing bars take the front from the game now and then, which pauses it.
        run.still("hole", flying=True if phone.android > 32 else None)
        return run.checks
    finally:
        phone.ask("shell", "cmd", "overlay", "disable", "--user", "0", look)
        run.close()


def pictures(phone, out):
    """Fixed scenes with every look on, drawn by the emulator's GPU as the app draws, held to the same ones drawn on the desktop: square by square, for a sky and ground that look right say nothing of what stands on them."""
    program, desktops = phone.scenes
    there = "/data/local/tmp/corncob"
    phone.adb("shell", "rm", "-rf", there)
    phone.adb("push", str(program), f"{there}/gpu_pictures", timeout=120)
    phone.adb("shell", "chmod", "755", f"{there}/gpu_pictures")
    try:
        done = subprocess.run(phone.command("shell", f"{there}/gpu_pictures {there}/drawn"), capture_output=True, text=True, errors="replace", timeout=300)
    except subprocess.TimeoutExpired:
        raise (GameFailure if phone.answers() else EmulatorFailure)("the fixed scenes took over 300 s to draw") from None
    said = (done.stdout + done.stderr).strip()
    if done.returncode != 0:
        raise (GameFailure if phone.answers() else EmulatorFailure)(f"the fixed scenes aren't drawn: status {done.returncode}: {said[-500:]}")
    say(f"pictures: {said[:300]}")
    folder = out / "pictures"
    folder.mkdir()
    failures = []
    for name in SCENES:
        drawn = phone.adb("exec-out", "cat", f"{there}/drawn/{name}.ppm", timeout=60, binary=True)
        try:
            picture = Image.open(io.BytesIO(drawn)).convert("RGB")
        except (OSError, ValueError) as error:
            raise EmulatorFailure(f"the emulator doesn't hand back the picture of {name} whole: {error}") from None
        picture.save(folder / f"{name}.png")
        wanted = Image.open(desktops / f"{name}.ppm").convert("RGB")
        if picture.size != wanted.size:
            failures.append(f"{name} is {picture.size}, not {wanted.size}")
            continue
        far, left, top = strays(picture, wanted)
        say(f"pictures: {name} has {far} pixels at most that are far from the desktop's, in the square at {left},{top}")
        if far > STRAYS:
            wanted.save(folder / f"{name}-desktop.png")
            failures.append(f"{name} isn't as on the desktop: {far} pixels are far from it in the square at {left},{top}, where {STRAYS} may be")
    if failures:
        raise GameFailure("; ".join(failures))
    return len(SCENES)


def landing(phone, out):
    """The scripted landing at White Sands, drawn by the processor: down on the runway and rolling along it, and nothing broken."""
    run = Run(phone, out, "landing", "--scene=white-sands-landing", "--telemetry=on", "--no-music", "--seconds=600")
    try:
        run.recorded(r"flight speed=[1-9].* flaps=1 ground=0 ", "that the aircraft comes in")
        run.moves("landing", 20, flying=False)
        # No still of it on the runway: the app ends two seconds later, and a slow emulator may take longer over one.
        run.recorded(r"event name=touchdown speed=[1-9]", "that the aircraft touched down", 150)
        run.ended(90)
        run.answered()
        session = run.session()
        run.check(session.count(" event name=touchdown ") == 1 and " event name=liftoff " not in session, "it touched down once, and stayed down")
        run.check(re.findall(r"^[0-9.]+ flight .* ground=(\d)", session, re.MULTILINE)[-1:] == ["1"], "it is on the ground in the end")
        players = set(re.findall(r"^[0-9.]+ context scene=.* player=(\S+)", session, re.MULTILINE))
        run.check(players == {"flying"}, f"the pilot sat in a whole aircraft throughout, not {', '.join(sorted(players)) or 'anywhere'}")
        run.pace()
        return run.checks
    finally:
        run.close()


def mall(phone, out):
    """The start of the scripted flight at the snowed-in shopping center, drawn by the GPU with every look. An emulator takes minutes over the whole of it."""
    run = Run(phone, out, "mall", "--scene=snowmall-walk", "--telemetry=on", "--no-music", "--seconds=600", "--renderer=gpu")
    try:
        run.recorded(r"context scene=other_worlds/snowmall:flying:\S*:gpu ", "a flight at the shopping center that the GPU draws")
        # Its colours are the snow's, and not White Sands'.
        run.moves("mall", 15, flying=False, outside=False)
        run.check(not (gone := re.search(r"^The GPU renderer (?:is unavailable|failed).*", run.log(), re.MULTILINE)), f"the GPU goes on drawing: {gone and gone.group()}")
        return run.checks
    finally:
        run.close()


def walking(phone, out):
    """The pilot on foot, by a made-up hand: turned and looking about by the tilt, turned by keys, strafed by the stick, and back aboard."""
    run = Run(phone, out, "walking", "--theatre=white_sands", "--skip-intro", "--simulate-tilt=walk", "--telemetry=on", "--no-music", "--seconds=600")
    try:
        # The app itself measures each stretch of the walk, and says how it went.
        run.wait(r"^walking hand, .*: as meant", 60, "a first stretch of the walk")
        run.still("walking")
        run.recorded(r"tilt event=centre cause=boarded ", "that the pilot climbed back in, at the walk's end, and the tilt was centred there", 240)
        said = re.findall(r"^walking hand, (.*)", run.log(), re.MULTILINE)
        wrong = [each for each in said if not each.endswith(": as meant")]
        run.check(not wrong, f"the pilot did as was meant: {'; '.join(wrong)}")
        run.check(len(said) == STRETCHES, f"{STRETCHES} stretches of the walk were measured, not {len(said)}")
        # A line tells of the swing since the one before, which is less where the app draws but a few frames a second.
        run.recorded(r"walk source=made_up .* swing=(?:[5-9]|[12][0-9])\.[0-9] lean_turn=0\.0 swing_turn=0\.0 by=none$", "that turning round with the phone turned nobody")
        run.recorded(r"walk source=made_up .* lean_turn=0\.0 swing_turn=[1-9][0-9.]* by=tilt$", "that a side pushed away, held nearly upright, turned the pilot")
        run.recorded(r"walk source=made_up .* by=key$", "that a key turned the pilot")
        run.recorded(r"tilt event=centre cause=stepped_out ", "that the tilt was centred on stepping out")
        run.pace()
        return run.checks
    finally:
        run.close()


def folding(phone, out):
    """A phone that folds, in flight: twice folded and opened again, the first time with a finger on the guns. The emulator has one screen, which is made the narrow one outside as the hinge closes."""
    run = Run(phone, out, "folding", "--theatre=white_sands", "--skip-intro", "--parked", "--telemetry=on", "--no-music", "--seconds=600")
    try:
        run.recorded(r"context scene=white_sands:flying:", "a flight")
        before, drawn = run.pid(), run.log().count("screen drawn with ")
        run.still("folding-open", flying=True, whole=False)
        guns = re.findall(r"^flight controls: .* guns ([\d.]+) ([\d.]+) ([\d.]+) [\d.]+", run.log(), re.MULTILINE)[-1]
        middle_of_it = [str(round((float(part) + float(guns[2]) / 2) * run.screen()[2])) for part in guns[:2]]
        # Told beside the rest, as the phone folds meanwhile.
        finger = ThreadPoolExecutor(1).submit(phone.adb, "shell", "input", "touchscreen", "swipe", *middle_of_it, *middle_of_it, "8000", timeout=40)
        time.sleep(2)
        for name in ("folding-folded", "folding-opened", "folding-folded-again", "folding-opened-again"):
            folded = "folded" in name
            phone.adb("emu", "fold" if folded else "unfold")
            # On its big screen alone does Android keep a game that lies on its side to a part of it.
            phone.adb("shell", "wm", "set-ignore-orientation-request", "false" if folded else "true")
            phone.adb("shell", "wm", "size", *([OUTSIDE] if folded else ["reset"]))
            until = time.monotonic() + 20
            while (min(run.screen()[:2]) < 400) != folded and time.monotonic() < until:
                time.sleep(0.5)
            # Android settles in steps, and the last of them counts.
            time.sleep(4)
            now = run.screen()[:2]
            say(f"{name}: {now[0]:.0f}x{now[1]:.0f} points")
            run.check((min(now) < 400) == folded and now[0] > now[1], f"the game has the {'narrow screen outside' if folded else 'big screen inside'} in {name}, not {now[0]:.0f}x{now[1]:.0f} points")
            run.check(run.pid() == before and run.log().count("screen drawn with ") == drawn, f"the same game goes on in {name}")
            run.still(name, flying=True, whole=False)
            if finger:
                finger.result()
                held = float(run.recorded(r"touch control=gun held=([0-9.]+)", "that the guns were let go of").group(1))
                run.check(held < 7, f"the guns are let go of as the phone folds, not held for {held} s")
                finger = None
        run.answered()
        return run.checks
    finally:
        phone.ask("shell", "wm", "size", "reset")
        phone.ask("emu", "unfold")
        run.close()


PARTS = {part.__name__: part for part in (flight, classic, menus, controls, tilt, away, away_gpu, hole, landing, mall, walking, folding, pictures)}
# What a change is tested with; the rest take longer, and are for the whole test. The pictures are played where they are asked for.
SHORT = (flight, classic, menus, controls, tilt, away, away_gpu, hole)


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("apk", type=Path)
    parser.add_argument("out", type=Path)
    parser.add_argument("--parts", default=",".join(part.__name__ for part in SHORT), help=f"which to play, of {', '.join(PARTS)}, or all; the pictures need --pictures too")
    parser.add_argument("--pictures", type=Path, nargs=2, metavar=("PROGRAM", "DESKTOPS"), help="what draws the fixed scenes on the emulator, and the folder of the desktop's")
    parser.add_argument("--screen", default="1080x2400@420", help="the phone's screen, as mounted: its pixels, and how many of them there are to an inch")
    parser.add_argument("--android", type=int, default=35, help="which Android the phone has, by the number of its system image: 30 is Android 11")
    parser.add_argument("--port", type=int, help="the emulator's, an even one from 5554 to 5680, rather than the first that is free")
    given = parser.parse_args()
    parts = list(PARTS) if given.parts == "all" else given.parts.split(",")
    screen = re.fullmatch(r"(\d+)x(\d+)@(\d+)", given.screen)
    sdk = Path(os.environ.get("ANDROID_HOME", ""))
    problem = (f"there is no part {', '.join(set(parts) - set(PARTS))}" if set(parts) - set(PARTS) else "--screen is WIDTHxHEIGHT@DENSITY" if not screen
               else f"there is no {given.apk}" if not given.apk.is_file() else "ANDROID_HOME names no SDK with an emulator" if not (sdk / "emulator" / "emulator").is_file()
               else "ANDROID_HOME names no SDK with adb" if not (sdk / "platform-tools" / "adb").is_file()
               else f"an emulator can't have port {given.port}: it is in use, or not an even one from 5554 to 5680" if given.port is not None and not (given.port in range(5554, 5681, 2) and Emulator.is_free(given.port))
               else "the pictures need --pictures" if "pictures" in parts and not given.pictures
               else f"there is no {missing[0]}" if (missing := [each for each in (given.pictures or [])[:1] + [given.pictures[1] / f"{name}.ppm" for name in SCENES if given.pictures] if not each.is_file()])
               else f"{given.out} has files in it already" if given.out.exists() and any(given.out.iterdir()) else "")
    if problem:
        print(problem, file=sys.stderr)
        return UNUSABLE
    out = given.out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    # What isn't reached counts as neither passed nor failed, and never as passed.
    results = {part: {"result": "not played"} for part in parts}
    phone = None
    status = 0
    try:
        phone = Emulator(out, sdk, given.port)
        phone.make(given.android, *map(int, screen.groups()), folds="folding" in parts)
        try:
            phone.boot()
        except EmulatorFailure as trouble:
            say(f"{trouble}: tried once more")
            phone.stop()
            phone.boot()
        phone.scenes = given.pictures
        phone.install(given.apk)
        for part in parts:
            began = time.monotonic()
            try:
                checks = PARTS[part](phone, out)
                results[part] = {"result": "passed" if checks else "not played", "checks": checks, "seconds": round(time.monotonic() - began)}
            except GameFailure as failure:
                results[part] = {"result": "failed", "why": str(failure), "seconds": round(time.monotonic() - began)}
                print(f"::error::{failure}", flush=True)
                try:
                    phone.picture().save(out / f"{part}-failed.png")
                except EmulatorFailure:
                    pass
                status = GAME_FAILED
            say(f"{part}: {results[part]}")
    except GameFailure as failure:
        print(f"::error::{failure}", flush=True)
        status = GAME_FAILED
    except EmulatorFailure as failure:
        print(f"::error::The emulator failed, which says nothing of the game: {failure}", flush=True)
        status = status or EMULATOR_FAILED
    finally:
        if phone:
            phone.stop()
            shutil.rmtree(phone.home, ignore_errors=True)
    if status == 0 and any(each["result"] != "passed" for each in results.values()):
        print("::error::Not every part was played", flush=True)
        status = GAME_FAILED
    (out / "results.json").write_text(json.dumps({"status": status, "parts": results}, indent=2) + "\n")
    say({0: "every part passed", GAME_FAILED: "the game failed", EMULATOR_FAILED: "the emulator failed"}[status])
    return status


if __name__ == "__main__":
    sys.exit(main())
