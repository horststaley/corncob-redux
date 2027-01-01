# Corncob Redux on Android

The whole game, menus, campaigns, missions, COBWORKS, the mall and sound
included, on Android phones and tablets, flown by tilting the device. It is
built from the same sources as the PC and Mac games, and shares the phones' app
with the iPhone: how the tilt flies, where the buttons are and what a finger on
them does are one and the same, in plain C++, in [ports/ios/src](../ios/src).
What is Android's own is in [src/](src) and [java/](java).

It needs Android 11 or later, OpenGL ES 3 and a 64-bit processor, ARM as nearly
every phone's is, or x86. Like the PC game, it starts in the original's look,
drawn by the processor. The graphics menu changes to the GPU, and there every
modern look is on until you turn it off. Any OpenGL ES from 3.0 up can draw them
all, if it can draw into textures of floating-point numbers
(`GL_EXT_color_buffer_float`, which 3.2 has built in). On a device whose GPU
can't, or whose GPU mode fails, the processor goes on drawing: the menu says so,
and the log says why.

The app asks for no permission, not even the internet's: nothing about you or
your play leaves the device.

## Installing

The app isn't in Google Play. It is a test build, an APK that you install
yourself:

1. On GitHub, open the newest successful run of the
   [Android workflow](../../.github/workflows/android.yml) and download
   **corncob-redux-android**, for which you need to be signed in. Unzip it to
   get `Corncob.apk`.
2. Get the file onto the device, and open it there. Android asks whether the
   app you opened it with, such as Files, may install apps: allow it, and
   confirm. Or, from a computer with Android's platform tools and USB debugging
   on in the device's developer options: `adb install Corncob.apk`.

**Updating.** Android updates an app only with one signed by the same key. This
repository holds no signing key, so each of GitHub's builds is signed with a
debug key made for it alone, and a newer one doesn't install over an older one.
Remove the old app first; as you do, Android asks whether to keep the app's
data, and a build with another key can't use what is kept, so **your careers go
with the old app**. Builds you make on one computer share that computer's debug
key, and update one another with everything kept.

A debug key also means that the build says nothing of who made it. Take it from
this repository's own workflow runs, and from nowhere else.

## Playing

Hold the device in landscape, either way up. The tilt, the buttons, the menus
and what a game controller's buttons do are the iPhone's: see
[Playing](../ios/README.md#playing) there. What is different:

- **Back**, the gesture or the button, does what Escape does: it opens the menu
  from flight, and leads from a page of the menu to the one before it. It never
  leaves the game. For that, go to the home screen, or choose to quit in the
  menu.
- The back gesture isn't taken from the sliders, stick and buttons at the screen's
  edges, as far as Android lets an app ask for that.
- The system's bars are hidden: swipe from an edge to see them.
- The buttons stay clear of camera holes, round corners and the edges that
  Android's own gestures need, but for the top edge of a low screen, where there
  is no height to spare.
- On foot, a device without a gyroscope goes by its lean alone: held nearly
  upright, turn its screen like a wheel, and nearly flat, push a side away.
- Leaving the game, a call, or pulling down the notifications pauses the flight
  and lets go of everything held. The sound stops while you are away or another
  app has it, and comes back after a call. Where another app has taken it for
  good, as music beside the game does, leave the game and come back, or touch the
  other app and then the game.
- A change of Android's own look, such as the shape of its icons, leaves the
  flight as it is from Android 12 on. Android 11 starts the game again for it, at
  the menu; the career is kept.
- There is no **SEND** button: sessions that **LOG** records stay on the device,
  in `Android/data/io.github.horststaley.corncobredux/files/telemetry`, where a
  computer can read them.

A screen of 60, 90 or 100 Hz has a new frame at every refresh. One of 120, 144
or 165 Hz has one at every second refresh, and one of 240 Hz at every fourth: as
few as still make about 60 a second, if the device keeps up.

## Building

[build-apk.sh](build-apk.sh) builds the APK on Linux or a Mac:

```sh
ANDROID_HOME=~/Android/Sdk ports/android/build-apk.sh build-android
adb install build-android/Corncob.apk
```

It needs CMake 3.30+, Ninja, a JDK from version 17 on, `zip`, and Android's SDK
with the platform `android-36`, build tools from version 36 on and the NDK,
version 30 or later. It installs none of them: they come under Google's licence,
which is yours to accept. With the SDK's command-line tools there too, Android's
`lint` checks that the app calls nothing that Android 11 doesn't have; without
them, the build says that it wasn't checked. There is no Gradle, and the app has
no library but Android's own and those that the PC game is built with, which
CMake downloads. `build-android/symbols` has the app's library with the names
that a crash's calls are told by, for `ndk-stack` or `llvm-symbolizer`; a
session's record of a crash names the library by its build ID.

## Testing

What is plain C++ is checked by the desktop build's tests: `android_parts`,
`android_facts` and `android_fingers` for Android's own parts, and those that
begin with `ios_` for what the phones share. `android_fingers`, which plays the
whole game and goes through the menus' pages by finger, isn't run on Windows.

[emulator-test.py](emulator-test.py) plays the app itself on an emulated phone,
by Android's own touches, keys, sensors and Home button, and checks what it did
by its log, the session it records and stills of the screen:

```sh
ANDROID_HOME=~/Android/Sdk ports/android/emulator-test.py build-android/Corncob.apk played
```

| Part | What is played |
| --- | --- |
| `flight` | A flight by a made-up tilt, with sound, drawn by the GPU; its session is read by [read-telemetry.py](../ios/read-telemetry.py). Android was answered within four seconds throughout: it ends an app that keeps it waiting for five. |
| `classic` | The same as the app starts, drawn by the processor. |
| `menus` | A finger, a keyboard and Back in the menus, and a career begun there, which is kept when Android ends the app. |
| `controls` | MORE at its upper edge, tapped and swiped down from, the rudder, the guns, the brakes and the throttle under a finger, Back, and the page about the controls as a keyboard is unplugged and plugged in. |
| `tilt` | The device's own sensors, in both landscapes: turned clockwise, the stick goes right. |
| `away` | The home screen and back, a call that ends after the player has come back to the game, everything on the screen made smaller, and Android ending the app in the background. |
| `away_gpu` | The home screen and back while the graphics chip draws: it draws on afterwards, and the time away isn't taken for a wait. |
| `hole` | A camera's hole that Android puts into the screen in flight. |
| `landing` | The game's own scripted landing at White Sands: down on the runway once, and the aircraft whole at the end. |
| `mall` | The start of the game's own scripted flight at the snowed-in shopping center, drawn by the graphics chip with every look: its picture is there, and it moves. |
| `walking` | The pilot on foot by a made-up hand: turned and looking about by the tilt, not by turning round with the phone, turned by keys, strafed by the stick, and back aboard. |
| `folding` | A phone that folds, in flight: twice folded and opened again, the first time with a finger on the guns, which are let go of. |
| `pictures` | Five fixed scenes with every look on, the runway, the buildings and a banked horizon among them, drawn by the emulator's GPU and held to the desktop's, square by square. |

It plays the first eight unless `--parts` names others, or says `all`; `--screen`
gives the phone another screen. The pictures need the program that draws them,
which build-apk.sh leaves in `build-android/tests`, and the same scenes as the
desktop build draws them:

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build --target gpu_pictures
build/gpu_pictures desktop
ANDROID_HOME=~/Android/Sdk ports/android/emulator-test.py build-android/Corncob.apk played --parts pictures --pictures build-android/tests/gpu_pictures desktop
```

[emulator-set.py](emulator-set.py) plays a set of such tests, each on an
emulated phone of its own, and one whose emulator failed once more:

```sh
ANDROID_HOME=~/Android/Sdk ports/android/emulator-set.py build-android/Corncob.apk played --pictures build-android/tests/gpu_pictures desktop --at-once 2
```

Its short set (`--runs short`) is the first eight parts and the pictures, some on
Android 15 and the others on a lower screen with Android 12. The whole set has
the other four too, one of them on a folding phone's screen, and the first eight
again on a small phone with Android 11 and on a tablet.

A phone has Android 15, or for emulator-test.py another with `--android 31`, by
the number of its system image: 31 is Android 12, and 30 is Android 11. Both
scripts need the emulator, the images of the phones they play on, such as
`system-images;android-35;default;x86_64`, a processor that the emulator may use
(KVM on Linux) and Pillow. They end with 1 if the game failed, and with 3 if the
emulator did, which says nothing of the game; a part that wasn't played is never
counted as passed. An app that never drew is told from one that says it draws
while its picture is black, one colour or standing still: the test looks at the
middle of the picture, where no button is, and at Android's own Settings, which
tell whether the emulator can draw at all. A still waits until the session's
record tells of three pictures of what the game shows, and one taken in the air
over White Sands must show its sky or ground, which the menus' blues aren't taken
for. [emulator-test-checks.py](emulator-test-checks.py) checks that on a
stand-in for the SDK.

An emulator shows whether the game works, and not how fast a phone runs it or
how the tilt feels in the hand. Any speed it says is that computer's.

The game runs on a thread of its own ([game_thread.h](src/game_thread.h)), and
Android's main thread only hands it the touches, keys and sensors as they come:
Android ends an app whose main thread doesn't answer for five seconds. The main
thread waits for the game only as the app is left, until its surface is let go of
and all is written, for two seconds at the most in all.

The game in turn never waits for the system without a limit. Android may hold up
the screen, the GPU or the sound for as long as it likes, so each has a thread of
its own, and the game goes on without one that is late: a frame that isn't on the
screen after a quarter of a second is no longer waited for, or after a second if
it is the first on a new surface. The log and the session's record say so, in a
`wait` line, `what=screen late=0.25`, and how long it took once it is over,
`what=screen took=1.52`. `what=game` is a frame of the game's own, or anything
else it does, that took over a second.
In GPU mode the game stays at most two frames ahead of the GPU, and skips a
refresh rather than go further (`what=gpu`). Where it needs a frame back from the
GPU it waits for two seconds at the most (`what=readback`), and the processor
draws from then on. Should Android take the graphics away, as when it resets the
GPU, the screen is drawn on with new ones, and the processor draws the game until
the app is next started. Each time the processor takes over so, the game tells
the player, `GRAPHICS TROUBLE: SIMPLER LOOKS UNTIL RESTART`, and the record says
why, in a `chip` line, `state=failed`.
While the GPU neither draws nor is reset, the game stands still, and looks again at
each refresh. It doesn't set the graphics up again itself, as the iPhone's does.

The game's picture and the buttons over it are two surfaces, which Android puts
on the screen each when it is ready. So where a flight begins or a menu opens,
the first frames wait until the screen has taken the new buttons' drawing, for
two seconds at most (`what=buttons late=2.00`): no scene shows under another's
buttons.

The [workflow](../../.github/workflows/android.yml) builds the APK and plays the
short set for each pull request that touches the game or this port, and the whole
set every Monday on `master`. The whole set can be run by hand on any branch, with
**Run workflow** on the workflow's page or `gh workflow run android.yml --ref
BRANCH`; do that before merging a change to this port. It uses Linux machines
alone, and no Mac.

The app takes the iPhone app's [launch options](../ios/README.md#launch-options),
separated by spaces, from `adb`, as it is a debuggable build:

```sh
adb shell "am start -n io.github.horststaley.corncobredux/.GameActivity -e arguments '--theatre=white_sands --simulate-tilt=wave'"
```
