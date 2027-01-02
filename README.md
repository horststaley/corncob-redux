# Corncob Redux

![An aircraft banking low over the White Sands runway past the control tower, its shadow on the runway and two ground crew waving, drawn in GPU mode with every modern look on but building shadows, the clouds, time-of-day skies, the propeller disc and vapour, dust and smoke and the ground texture](docs/readme/hero.jpg)

Fly, land anywhere, explore on foot, plant bombs, steal planes and remotely
control your aircraft in **Corncob 3D** and **The Other Worlds Campaign**, the
wonderfully strange alien-invasion flight game of 1991, rebuilt as a native
game for today's computers.

This is a fork of the **Lost Engines Project**'s
[Corncob Redux](https://github.com/Lost-Engines/corncob-redux), their enhanced
version of [a faithful C++ reconstruction](https://github.com/Lost-Engines/corncob-cpp)
of the original. The fork adds optional modern looks, a GPU renderer that
draws all of them, more detailed models for White Sands and its aircraft, and
sharp cockpit instruments. They change only what you see: flight, enemies,
missions and saved games stay as they were. One gameplay option,
[sustained gunfire](#sustained-gunfire), is off unless you turn it on. All artwork, worlds, music and
sound effects are embedded; no DOS installation or separate game files are
required.

## Gallery

The original look on the left; on the right the same moment in GPU mode, with
the replacement models and every modern look on but building shadows, the
[clouds](docs/clouds), [time-of-day skies](docs/time-of-day-skies), the
[propeller disc and vapour](docs/prop-vapour), [dust and smoke](docs/dust-smoke) and the
[ground texture](docs/ground-texture).

**Haze and sun lighting.** Full colour fades into the air with distance, the sky
shades towards the horizon, and every face of the aircraft and buildings takes
the sun.

![The Dusk airfield's parked aircraft and control tower: a flat dark sky and flat colours on the left; a pink dusk sky, shaded aircraft and a shaded tower on the right](docs/readme/haze-sun-lighting.jpg)

**Glow at night.** Explosions, fires and the countryside's lights glow, while
the night stays dark.

![Cannon and missiles hitting a runway at night on Midnight: flat red explosions on the left; glowing explosions and countryside lights on the right](docs/readme/glow.jpg)

**Aircraft shadows.** Your aircraft's shadow on the ground, a darker shade of
whatever it falls on, shows how high you are and when you will touch down.

![The chase view behind an aircraft landing at White Sands: no shadow on the left; its shadow on the runway beside it on the right](docs/readme/aircraft-shadows.jpg)

**Living people.** The original's flat crew and pilot, jointed: the pilot
walks and runs; the ground crew turn to face you and wave.

![The pilot on foot running up to a White Sands crew member: the original's stiff flat figures on the left; on the right the same flat figures jointed, the pilot in mid-stride with arms see-sawing and the crew member turning to gesture](docs/readme/living-people.jpg)

**Replacement models.** White Sands' aircraft, radar and generator orbs gain
canopies, curves and detail, while the tower, the platform and the other
buildings and markings keep the original's look with a little more detail. They
start on with the GPU renderer; turn them off in Options.

![The White Sands control tower, a plain grey block on the left and the same grey block on the right with a dark plinth, faint joints between its courses and a hatch and red light on its roof](docs/readme/replacement-models.jpg)

**Sharp instruments.** The cockpit's gauges are drawn at your screen's
resolution instead of enlarged pixels.

![The cockpit's left gauges on a 4K screen: blocky enlarged pixels on the left, smooth dials and needles on the right](docs/readme/sharp-instruments.jpg)

[docs/readme](docs/readme) lists the scenes these were captured from and how
CI regenerates them.

## Getting it

This fork publishes no releases. Its CI builds a package for each system every
time code changes on `master`, and keeps it for 7 days. To download one you
must be signed in to GitHub.

1. Open the [Build workflow's successful runs on master](https://github.com/horststaley/corncob-redux/actions/workflows/build.yml?query=branch%3Amaster+is%3Asuccess)
   and choose the newest.
2. Under **Artifacts**, at the bottom of the run's summary, download the package
   for your computer:
   - macOS on Apple Silicon: `corncob-redux-macos-arm64-Release`
   - Windows on x86-64: `corncob-redux-windows-x86_64-Release`
   - Linux on x86-64: `corncob-redux-linux-x86_64-Release`

   The `-Debug` packages are slower builds for developers.

If the newest successful run is more than 7 days old, its packages have
expired: someone with write access to the fork can start a new run with
**Run workflow** on that page, or you can build from source below.

Each download is a zip file holding the package, an archive with a `corncob`
folder inside; the game is `Corncob.app` in that folder on macOS, the
`corncob.exe` program on Windows and the `corncob` program on Linux.

With the [GitHub CLI](https://cli.github.com/), signed in, the same download is:

```sh
run=$(gh run list -R horststaley/corncob-redux -w build.yml -b master -s success -L 1 --json databaseId -q '.[0].databaseId')
gh run download "$run" -R horststaley/corncob-redux -n corncob-redux-macos-arm64-Release
```

That leaves the package itself, `corncob-redux-macos.tar.gz`, in the current
folder; name `corncob-redux-windows-x86_64-Release` or
`corncob-redux-linux-x86_64-Release` instead for the others.

### macOS

If an older `Corncob.app` is in Applications, move it to the Bin first. Then,
in Terminal, if the download went to your Downloads folder:

```sh
cd ~/Downloads
unzip corncob-redux-macos-arm64-Release.zip
tar -xzf corncob-redux-macos.tar.gz
xattr -dr com.apple.quarantine corncob
mv corncob/Corncob.app /Applications/
open /Applications/Corncob.app
```

Skip the `unzip` line if Safari has already unzipped the download, leaving
`corncob-redux-macos.tar.gz`. The game is not signed by an Apple developer, so
without the `xattr` line macOS refuses to open it, or says it is damaged; that
line removes the "downloaded from the internet" mark from the `corncob` folder
and everything in it. From then on, Corncob is in Launchpad and Applications
like any other app. If macOS still refuses to open it, open
**System Settings**, then **Privacy & Security**, and choose **Open Anyway**
beside the message about Corncob.

To give it command-line options, run the program inside the app from Terminal,
for example `/Applications/Corncob.app/Contents/MacOS/Corncob --renderer gpu`.
Saves and settings are in `~/Library/Application Support/CorncobRedux`, however
the game is started.

### Windows

Extract `corncob-redux-windows-x86_64-Release.zip`, then extract the
`corncob-redux-windows.zip` inside it, and run `corncob\corncob.exe`. If
Windows SmartScreen says it protected your PC, choose **More info**, then
**Run anyway**: the game is not signed.

### Linux

```sh
unzip corncob-redux-linux-x86_64-Release.zip
tar -xzf corncob-redux-linux.tar.gz
./corncob/corncob
```

It needs OpenGL and an X11 or Wayland desktop; CI builds it on Ubuntu 24.04.
To add it, with its icon, to your desktop's applications, from the same
folder:

```sh
mkdir -p ~/.local/bin ~/.local/share
ln -sf "$PWD/corncob/corncob" ~/.local/bin/corncob
cp -r corncob/share/. ~/.local/share/
```

The menu entry runs `corncob`, so it needs `~/.local/bin` on your `PATH`:
Ubuntu and Fedora put it there when you log in, if the folder exists then.

### iPhone and iPad

The game runs on iPhone and iPad too, flown by tilting the device. Apple only
lets an app you build yourself onto your own device: see
[ports/ios](ports/ios/README.md) for installing it from Xcode with a free
Apple ID, and for its controls.

### Android

The game runs on Android phones and tablets as well, as a test build that you
install yourself: see [ports/android](ports/android/README.md).

### Building from source

Requires CMake 3.30+, a C++26 compiler (such as GCC 16), Boost 1.85+ with
Program_options, and OpenGL and window-system development headers.

```sh
cmake -B build-rel -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build-rel --parallel
./build-rel/corncob
```

On macOS the build is an app, so the last line is
`open build-rel/Corncob.app`, or `./build-rel/Corncob.app/Contents/MacOS/Corncob`
with options.

`Release` is also supported. On Windows with a multi-configuration generator,
select the desired configuration when building and running. The
[build workflow](.github/workflows/build.yml) installs or builds every
dependency on Linux, Windows (MSYS2 UCRT64) and macOS, and is the exact recipe
for each. For other build options and dependencies, see
[Corncob C++](https://github.com/Lost-Engines/corncob-cpp#build-and-run).
Tests are off by default; enable `-DBUILD_TESTING=ON` when developing.

## Modern looks

Each look is optional and changes only what is drawn. Turn it on or off in
**Options**, under Graphics (Escape or P during play), where it is saved, or with
its flag for one run.

| Look | Flag | Options row | What it does |
| --- | --- | --- | --- |
| [Runway detail](docs/runway-detail) | `--runway-detail on\|off` | Runway detail | Pavement joints, side stripes and edge lines on runways. |
| [Haze and sky gradient](docs/haze) | `--haze on\|off` | Haze and sky | The 3D view in full colour, fading into the air with distance, under a shaded sky. |
| [Sun lighting](docs/sun-lighting) | `--sun-lighting on\|off` | Sun lighting | Shades each face of the models by the sun, for a low-poly look. |
| [Smooth edges](docs/smooth-edges) | `--smooth-edges on\|off` | Smooth edges | Smooths the edges of polygons, lines and discs in the 3D view. |
| [Glow around lights](docs/glow) | `--glow on\|off` | Glow around lights | A soft glow around the sun, explosions, flames and lights. |
| [Living people](docs/living-people) | `--living-people on\|off` | Living people | The ground crew and the pilot on foot as the original's flat figures, jointed so that they walk, turn and wave. |
| [Aircraft shadows](docs/aircraft-shadows) | `--aircraft-shadows on\|off` | Aircraft shadows | Aircraft, vehicles and people on foot cast flat shadows on the ground, a darker shade of what they fall on. |
| [Building shadows](docs/building-shadows) | `--building-shadows on\|off` | Building shadows | The control tower, radar, platform and other structures cast flat shadows on the ground and runways, a darker shade of what they fall on. |
| [Sharp instruments](docs/sharp-instruments) | `--sharp-instruments on\|off` | Sharp instruments | The cockpit's gauges drawn sharp at the window's resolution instead of enlarged pixels. |
| [Clouds](docs/clouds) | `--clouds on\|off` | Clouds | A sparse layer of soft cumulus drifting with the wind, drawn by the GPU renderer only; a cloud thins to clear in front of nearby buildings and aircraft. |
| [Time-of-day skies](docs/time-of-day-skies) | `--time-of-day-skies on\|off` | Time-of-day skies | A warm sunrise or sunset around a low sun and along the horizon, and faint stars by night, over haze's sky gradient, drawn by the GPU renderer only. |
| [Propellers and vapour](docs/prop-vapour) | `--prop-vapour on\|off` | Propellers and vapour | A blurred propeller disc on your aircraft that follows the throttle, and faint vapour from its wingtips in hard turns, drawn by the GPU renderer only. |
| [Dust and smoke](docs/dust-smoke) | `--dust-smoke on\|off` | Dust and smoke | Dust from wheels at touchdown and on the roll-out and from vehicles on sand, a smoke trail from a damaged aircraft, and plumes over burning wrecks and explosions, drawn by the GPU renderer only. |
| [Ground texture](docs/ground-texture) | `--ground-texture on\|off` | Ground texture | A subtle texture on the flat ground, drawn by the GPU renderer only: sand with ripples and low dunes at White Sands, grass in Atkinsville and Dusk, earth in Wasteland, fading with distance, so that height and speed read better near the ground. |
| [Replacement models](docs/replacement-models) | `--replacement-models on\|off` | Replacement models | More detailed White Sands objects and aircraft, in the original's look, drawn by the GPU renderer only. The player's aircraft moves its ailerons, elevators, rudder and flaps with the controls. |

**GPU mode.** The [GPU renderer](docs/gpu-renderer) draws the 3D views with
OpenGL 3.3 (4.1 on macOS) on the graphics card. Choose it with the **Renderer**
row in **Options**, where it is saved and takes effect at once, or
with `--renderer gpu`. While it draws, every look above starts on, as each new
look will, and Options shows a look you have not chosen that the GPU turns on
as "On", with "GPU default" under it. A look you turn off stays off, and one you turn on stays on, with either renderer; a flag such as
`--glow off` chooses for that run only. With the original CPU renderer, looks
you never chose stay off, and it never draws the clouds, time-of-day skies, the
propeller discs and vapour, dust and smoke, the ground texture or the replacement
models. If the
GPU renderer cannot start, the CPU renderer draws instead and Options shows
that the GPU is unavailable; the map and the monochrome display always use the
CPU renderer.

Each look's folder describes it in full, with CI's captures of it off and on.

## Sustained gunfire

Held down, the aircraft's machine gun and cannon start at full rate, then fall
to half rate after about 32 rounds, and recover only when you let go. This is
the original game's own firing-rate limit, not a shortage of bullets: it keeps
an average that each round raises by two and each firing period lowers by one,
and holds fire while the average is above 32. With that limit its 32-round
bullet pool never runs out.

Turn **Sustained gunfire** on in **Options**, or use
`--sustained-fire on` for one run, and both guns keep their full rate (about 9
rounds a second for the machine gun, 18 for the cannon) for as long as you
hold the trigger. The bullet pool holds either gun's full-rate stream on its
own, but not both at once: switch from the machine gun to the cannon mid-burst
and the cannon fires at about half rate for its first two seconds, until the
machine gun's rounds run out. It changes nothing else: the pistol, missiles,
bombs and recorded demonstrations keep the original limits. It is off by
default.

## Playing

What Redux improves over the original:

- The 3D view renders at your window's resolution, with adjustable field of view.
  Model proportions stay consistent on modern displays.
  Original cockpit artwork stays crisp with nearest-neighbour scaling. Live
  movement updates on each frame, with consistent game speed across frame rates.
  The gunsight scales with resolution and has an adjustable size.
- Unlimited draw distance by default, with full-detail models and depth testing
  that fixes the tower door showing through walls and other overlapping objects.
- WASD movement and mouse look outside the aircraft; Space jumps and Q opens the
  parachute. The arrow keys, or the keypad's 4, 6, 8 and 2, which fly the
  aircraft, turn you there too, left and right, and look up and down; with Ctrl
  held the arrow keys look around instead. In the list of bindings the two are
  apart: **Roll left** is for flight, and **Turn left** for walking. Stepping out
  places you just behind the wing. Keyboard and mouse bindings are configurable in
  the menu.
- F7 follows behind your aircraft or on-foot character; F6 returns to the cockpit
  or first-person view. Both keys can be rebound. The cockpit's rear display
  now acts as a mirror.
- Behind your aircraft, a green HUD shows its airspeed and altitude, which that
  view otherwise lacks, a sight that marks where the guns' rounds go, and a
  rear-view mirror that R turns off and on. Turn **Third-person HUD** off in
  **Options**, or with `--chase-hud off`.
- Separate, saved music and sound-effects volumes. Alt+Enter switches fullscreen
  and restores the previous window size when returning.
- Adjustable ground detail and field range give a clearer sense of movement,
  with coverage close by and detail that stays visible at aircraft altitude.
  Nearby dots and lines scale with resolution, becoming fine single-pixel details
  in the distance.
- Hold T for tenfold fast-forward while flying or walking. Enemies, projectiles
  and production keep pace, and distant enemies remain active. On foot, turning
  and looking stay at their usual speed.
- Lingering bomb craters no longer damage the player or their aircraft. Explosions
  and debris still do.
- Menus work with the mouse: click an item to choose it, and drag or turn the
  wheel to scroll lists, documentation and tower briefings.
- A short main menu: **Fly again**, there and on the reports after a flight,
  flies the last mission again from the same airfield; **Missions** has every
  world in one list, with a tab for training and for each campaign, marks those
  begun and finished, and opens on the last one flown; **Pilots**; **Options**,
  in groups, each with a line on what it does; and **More** for all the rest.
  **Classic menus**, among the options for the game, brings the original menus
  back.
- The same large boxes on every other page: a paused flight, the tower's
  briefing, the controls and the reports after a flight; pilots and their
  records, saved worlds, airfields, training, high scores and the manual. Ending
  a sortie asks first, and says what it scores, and so does deleting a world.
- Reviewed manuals with corrected spelling, updated controls and more complete key
  descriptions. PDF export includes clickable contents and chapter bookmarks.
- The 3D view is drawn on several processor cores at once, so that high
  resolutions such as 4K stay smooth; [docs/redux.md](docs/redux.md) says how.

Press **Escape** or **P** during play for the pause menu and options, or **F4** for
current control bindings. Changes in the options menu save automatically.
Losing window focus releases the mouse and pauses play.

### Two players on one screen

**Two players on one screen**, under **More** on the main menu, or at the end
of the main menu with **Classic menus** on, puts two aircraft at the two ends
of White Sands' runway, the first player's view above the second's. It needs a
controller: with one, the second player has it and the first the keyboard;
with two, each has one, and the first can use the keyboard as well, but on foot
turns with the mouse, not the arrow keys. The iPhone
app doesn't have it; the [N64 port](ports/n64/README.md#two-players) has its
own.

![Two players over White Sands' runway: above, the first behind the second's aircraft; below, the second's from behind](docs/two-players/gpu.jpg)

| Controller | In the aircraft | On foot |
| --- | --- | --- |
| Left stick | Pitch and roll | Walk and turn |
| A / B | Throttle up / down | A jumps |
| Right / left trigger | Guns / missiles | Right trigger fires the pistol |
| X, Y | Drop a bomb, flaps | |
| Bumpers | Rudder | |
| Left stick pressed | Brakes | |
| Right stick pressed | Eject | Open the parachute |
| D-pad | Look around | Look around |
| Back | Next view: open, from behind, from behind with the mirror, instrument panel | From behind, and back |
| Start | Pause both players | The same |

A line along the top of each view gives that player's speed, height, throttle,
bombs and damage, after the wins, theirs first. There is no map, radio, tower
or fast-forward, and nothing of the game goes into a career or a saved theater.

The two fight: whoever loses their aircraft gives the other a win, and starts
again three seconds later at the end of the runway farther from the other. An
aircraft is lost when it is shot down, at a damage of 20 (the line shows
11/20), when it crashes, and when its pilot leaves it, whatever caused it: the
other player, White Sands' own defences, or the ground. A player's own blasts
hurt them too: a missile fired while standing on the runway falls just ahead,
and costs 5 or 6 of the 20. Both losing theirs at the same moment win one each.
The first to five wins has won, but at five all the next loss decides. Then
Start or P begins another match, and Back or Escape leaves; before that, the
Escape menu leaves. Either way the menus go back to where the game was chosen;
**Fly again** still flies the last mission of your own.

| Option | Purpose |
| --- | --- |
| `--resolution window` | Match the 3D view to the window; the default. |
| `--resolution 1920x1080` | Use a fixed 3D rendering resolution. |
| `--fullscreen` / `--windowed` | Choose fullscreen or override a saved fullscreen setting. |
| `--gunsight-size 1.5` | Gunsight size multiplier, from 0.5 to 3; default 1. |
| `--music-volume 75` | Music volume, from 0 to 100 percent. |
| `--effects-volume 75` | Sound-effects volume, from 0 to 100 percent. |
| `--fov 110` | Set horizontal FOV, from 30 to 150 degrees; default 94. |
| `--draw-distance 0` | Unlimited visibility; a positive number sets a limit in kilometres. |
| `--ground-detail 8` | Ground-point density relative to DOS; default 8, zero disables it. |
| `--ground-detail-range 8` | Ground-field spread relative to DOS; default 8, use 1 for the original range. |
| `--renderer cpu\|gpu` | Draw the 3D views on the processor or with OpenGL 3.3 on the graphics card, which turns every modern look on unless turned off; default cpu. |
| `--render-threads auto\|N` | Threads drawing each 3D frame, from 1 to 64; default auto, the machine's cores up to 8, fewer at small resolutions. |
| `--direct-present on\|off` | Whether the GPU renderer finishes each flight frame on the graphics card, shadows, glow and cockpit and all, and the window shows it from there without reading it back; off reads the views back for the processor to finish, as before; default on. |
| `--deferred-readback on\|off` | With `--direct-present off`, whether the GPU renderer reads each frame back just before it draws the next, rather than waiting at once for the graphics card, showing each frame a frame (about 17 ms) later; default off. |
| `--mouse-sensitivity 24` | Walking mouse sensitivity, from 1 to 200; default 24. |
| `--joystick auto\|none\|N` | Automatically select a joystick, use keyboard only, or select a device index. |
| `--skip-intro` | Open the main menu immediately. |
| `--slalom` | Play the recovered experimental flying course. |
| `--save-dir PATH` | Choose the directory for careers, settings and exported manuals. |

The modern looks' flags are in [the table above](#modern-looks). Use `--help`
for all options, including world selection and alternate colour modes.
Command-line options override saved display settings for that run.

A wider ground-detail range adds more distant coverage while retaining nearby
dots. Increase `--ground-detail` for a denser field. Both settings are
available in **Options** and save automatically when changed there.

Create a named pilot to save your career; the default trainee is temporary.
Redux uses its own save directory, separate from Corncob C++. Display and binding
preferences live in `redux.cfg` there, independently of the active pilot.

## Manuals

[Earth campaign](assets/documentation/earth.pdf) ·
[Other Worlds](assets/documentation/other_worlds.pdf) ·
[Flying hints](assets/documentation/hints.pdf) ·
[Mission builder](assets/documentation/mission_builder.pdf)

**Manuals as PDF**, under **More** on the main menu, writes all four to a
`documentation` subdirectory inside your save directory and shows its location.
Historical DOS hardware requirements and contact details are retained for
reference and clearly labelled.

## Development

CI builds and tests Debug and Release on Linux, Windows and macOS, and uploads
the packages as workflow artifacts. Its capture jobs draw each modern look off
and on with the screenshot tool and check that the looks change nothing but
the picture; a pull request that leaves the capture tools byte for byte as
they were, and changes nothing outside `src/`, `tests/`, `cmake/` and
`CMakeLists.txt`, skips them. Documentation-only changes skip CI.
Packages contain the game executable with its embedded assets; tests and the
screenshot tool are excluded.

GitHub has few Mac runners to give, so a pull request's pushes start only a
light set of Mac jobs: `macos-arm64 / Release`, once the game has built and
passed its tests on Linux, and `ios / simulator app` for a change to the
iPhone app or the sources it shares. The build workflow starts no Mac job for
a change that can't reach the Mac builds, such as one to `ports/n64/` alone, or
to files of `ports/android/` that no desktop test builds;
[mac-jobs.sh](.github/scripts/mac-jobs.sh) decides. The
jobs left out show as skipped. Run the full set once, on the pull request's
final head, before marking it ready:

- if its `macos-arm64 / Release` job ran:
  `gh workflow run build.yml --ref BRANCH -f mac_only=true`
- if its iOS workflow ran: `gh workflow run ios.yml --ref BRANCH`, and the app's
  runs in the simulator, which are made on a Linux machine or asked for with that
  command too: see [From CI](ports/ios/README.md#from-ci)

Both work on a draft and need write access. `BRANCH` is a branch of this
repository: a fork's pull request needs its head pushed to one first. They
test the branch's head as it is, not merged with `master`, and their jobs show
among that commit's checks; a later push needs them again. Pushes to `master`
run every job but those runs in the simulator.

- [docs/redux.md](docs/redux.md): how Redux departs from the DOS game, and why.
- [ports/ios/README.md](ports/ios/README.md): the iOS app, its Metal
  renderer, its CI builds and its TestFlight upload.
- [ports/android/README.md](ports/android/README.md): the Android app, how to
  install it, and its test on an emulated phone.
- [docs/capture.md](docs/capture.md): the developer-only screenshot tool,
  which is off by default and not shipped, and the scripted White Sands landing.
- [docs/frame-times.md](docs/frame-times.md): measuring frame times in the
  game, Alt+F's readout and `--frame-times`, and how to compare the renderers
  on your own computer.
- [docs/replacement-models.md](docs/replacement-models.md): the replacement
  models' format.
- [docs/reconstruction.md](docs/reconstruction.md): the original
  reconstruction's reference notes; Redux deliberately departs from some DOS
  behaviour.
- [docs/other_worlds.md](docs/other_worlds.md): the Other Worlds Campaign's
  worlds and careers.
- [docs/source-and-rights.md](docs/source-and-rights.md): what public sources
  say about the original game's makers, source code and rights.

### The workspace image

[loop/Containerfile](loop/Containerfile) makes the image that V3 Studio's
workspaces for this repository run in, where there is no network and no root.
On top of the workspace's own image, which is Ubuntu 24.04 on x86-64, it holds:

- GCC 16, CMake, Ninja, ccache, Boost's Program_options and the OpenGL and
  window-system headers;
- the sources that `CMakeLists.txt` downloads: GLFW, at one commit of its
  `master`, miniaudio and Nuked OPL3;
- the N64 toolchain and libdragon;
- Python with NumPy and Pillow, libpng, Mesa's software OpenGL and Xvfb.

In it, `cmake -B build` and `make -C ports/n64` work as they are: variables name
the compiler, Boost, the N64 toolchain and
[offline.cmake](loop/offline.cmake), which gives CMake the sources. Outside the
image nothing reads them, and the normal build is the same as without it.

Every download is pinned. To update one, change its version and its checksum
or commit together:

| What | Where |
| --- | --- |
| Ubuntu's image and packages, GCC 16 | the digest, `UBUNTU_SNAPSHOT` and `PPA_SNAPSHOT` in `loop/Containerfile`. V3 Studio gives its own `UBUNTU_SNAPSHOT`. |
| CMake, Boost | `loop/Containerfile` |
| GLFW, miniaudio, Nuked OPL3 | `loop/fetch-sources.sh`; for the last two, as `CMakeLists.txt` has them |
| The N64 toolchain and libdragon | `ports/n64/install-toolchain.sh`, which CI uses too. libdragon replaces the toolchain's file now and then; the script then stops and says what to do. |

The `workspace image / build and try` job builds the image on a plain Ubuntu,
then runs [check-workspace.sh](loop/check-workspace.sh) in it with no network:
the Release build, every test, a flight, a picture and the three ROMs. It runs
when what the image is made from changes, and every Monday, so that a download
that has gone is noticed. A quicker job checks, whenever `CMakeLists.txt`
changes, that the image still has the sources it names. It also checks,
whenever `loop/Containerfile` changes, that V3 Studio can show it whole on its
owner's card: only tabs and printable ASCII, no backtick, `**` or `__`, and
16,000 characters at most.

## Credits and licence

- **Corncob 3D** (1991) and **The Other Worlds Campaign** (1992) are by Pie in
  the Sky Software. Kevin Stokes wrote Corncob, "with a lot of additional
  programming done by George Welch", and MVP Software later published it. The
  music is by James L. Collymore.
- **Corncob C++**, the faithful reconstruction, and **Corncob Redux** are by the
  [Lost Engines Project](https://lostengines.com), which has reconstructed
  other games too.
- **This fork**, [horststaley/corncob-redux](https://github.com/horststaley/corncob-redux),
  adds the modern looks, the GPU renderer, the replacement models and sharp
  instruments. It is not part of the Lost Engines Project.

The upstream repository has no licence, and this fork adds none: nothing here
grants a licence to its code. The original game's art, worlds, sound and music
keep their copyrights; the music may not be used outside Corncob 3D. Libraries
from elsewhere keep their own licences, in [third_party](third_party).
[assets/README.md](assets/README.md) and
[docs/source-and-rights.md](docs/source-and-rights.md) give the details.
