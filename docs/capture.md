# Developer screenshots

`corncob_capture` renders PNGs with Redux's scene renderer and live game session.
It runs without a window, audio device or save directory. It uses the embedded
worlds and models, including the original destruction and particle effects.

The tool is optional, excluded from the normal build and never installed. It
requires libpng development files and a `Debug` or `RelWithDebInfo` build:

```sh
cmake -B build-rel -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCORNCOB_BUILD_CAPTURE=ON
cmake --build build-rel --target corncob_capture --parallel
./build-rel/corncob_capture --help
./build-rel/corncob_capture --list-theatres
```

On a multi-configuration generator, build with `--config Debug` or
`--config RelWithDebInfo`. Compiling the tool with `NDEBUG` is an error.

A close encounter with the White Sands ground crew, at the default 3840×2160:

```sh
./build-rel/corncob_capture --world=white_sands \
  --eye=-7220,6,2.5 --at=-7212.9,15.3,2.2 \
  --advance=.1 --hold --fov=70 --output=crew.png
```

An aircraft attacking the Atkinsville fuel dumps:

```sh
./build-rel/corncob_capture --world=morning --flight \
  --eye=-4150,-7120,250 --at=-3590,-6740,10 --bank=-35 \
  --fire=both --advance=2 --hold --output=attack.png
```

Positions are **metres** in the game's X/Y/Z coordinate system, with Z upwards.
Angles are **degrees**; positive pitch looks down. `--at` aims the camera at a
world position; `--bank` adds roll to that view. `--mission N` selects a
zero-based mission start, and begins a mission on foot there, and `--slalom` selects the recovered slalom course.
Use `--size=1280x720` for quick previews and omit it for native 4K output.
`--world=other_worlds/cobworks` loads COBWORKS, Home & Yard, the store that
the fork adds to Other Worlds; see [cobworks](cobworks).
`--world=other_worlds/snowmall` loads Stanfrost Shopping Center, where snow falls; see
[snowmall](snowmall).

The player starts at the mission or theatre spawn unless `--eye` or `--pilot`
sets their position. An explicit `--pilot` separates the player from the
camera; `--attitude heading,pitch,roll` then controls the aircraft's initial
orientation. `--external` makes the controlled aircraft visible to that
separate camera. `--cockpit` includes the instruments; clear views are the
default. `--gunsight` adds the gunsight without the panel.

`--advance SECONDS` runs the normal simulation at 60 updates per second before
capture. `--hold` keeps the player's position and attitude fixed while enemies,
weapons, timers and particles continue. The player is invulnerable and radio
message interruptions are disabled. `--fire=pistol|cannon|missile|both` holds
weapons during that interval; ammunition rules still apply. `--rocket` holds
boost. `--bomb-at`, `--eject-at`, `--parachute-at`, `--rescue-at`, `--charge-at`
and `--detonate-at` schedule the corresponding in-game action, in seconds.

`--destroy=51,52 --destroy-at=1.75` applies a destruction hit through the original
object damage handler at the specified time. Native restrictions still apply:
for example, hitting a forcefield reveals it, and certain enemies require
specific weapons. This can catch a particular destruction stage without
waiting for a lucky collision. No geometry or effects are added by the capture
renderer itself.

For arranged screenshots, `--place-object=168:-7180,0,0:0,0,0` moves an existing
actor and optionally sets its heading, pitch and roll. `--copy-object` uses the
same format to add a copy of an existing actor. Both options can be repeated;
moves are applied first, then copies, before simulation starts. Original models,
colours and behaviour are retained. These changes exist only in the capture's
session; embedded maps and saved games are untouched. Use `--advance=0` to
capture an arrangement without letting normal object behaviour move it again.

`--list-objects` prints present actor indices, types and positions after the
simulation. `--track N` shifts the camera and aim with an existing world object,
useful for following a moving saucer. `--seed N` makes a setup repeatable;
`--fov`, `--detail` and `--range` adjust the view and ground detail, and
`--runway-detail` draws the optional runway detail mode, `--haze` the optional
haze and sky gradient, `--sun-lighting` the optional sun lighting,
`--smooth-edges` the optional smooth edges and `--glow` the optional glow
around lights, each with or without `--haze`, `--living-people` the optional
living people, `--aircraft-shadows` the optional aircraft shadows,
`--building-shadows` the optional building shadows and
`--sharp-instruments` the optional sharp instruments in the cockpit panel, with
either renderer, `--clouds` the optional [clouds](clouds), which only the GPU
renderer draws, `--time-of-day-skies` the optional
[time-of-day skies](time-of-day-skies), which only the GPU renderer draws, over
`--haze`, `--prop-vapour` the optional
[propeller discs and wingtip vapour](prop-vapour) on the flown aircraft, which
only the GPU renderer draws; vapour forms from the frames drawn before it, so
it shows only in a sequence (`--frames`), `--dust-smoke` the optional
[dust and smoke](dust-smoke), which only the GPU renderer draws, and
`--ground-texture` the optional [ground texture](ground-texture), which only the
GPU renderer draws. `--damage N`
draws the aircraft's smoke as if it had taken N hits, 0 to 200; the
simulation's own damage, which collisions read, is unchanged. `--stick
ROLL,PITCH` holds the stick at that deflection throughout the simulation, each
-512 to 512 as the game's full deflection, positive roll to the right and
positive pitch pulling up, for the aircraft without a scripted pilot;
`--stick ROLL,PITCH,RUDDER` holds the pedals too, positive rudder to the left.
`--flaps` starts the flight, which `--flight` begins, with the flaps down.
`--scene` refuses both. `--throttle-up` holds the throttle-up control
throughout the simulation, opening the throttle as the game's key does, as for
a takeoff from a world's start on foot, whose aircraft is boarded at idle;
`--scene` refuses it too. The GPU renderer's replacement model of the player's
aircraft shows them on its
[control surfaces](replacement-models.md#control-surfaces), once the simulation
has advanced and taken the stick. `--walk`
holds the walk-forward control throughout the simulation and `--walk-fast`
holds it with accelerated walking, for the pilot on foot, whom `--stick` then
turns a tenth as fast, since a second simulated is a tenth of fast forward's.
`--instrument-readings` prints, after the counts line or after each frame's
line, an `instruments` line naming each needle, horizon line and control mark the
panel drew, with its ends in the 640x350 panel's pixels: whole pixels as the
panel draws them, or exactly where the readings fall with
`--sharp-instruments`. `--without-panel-indicators` leaves the cockpit panel's
carried bombs unlit and its throttle knob undrawn, in the image and in the
`instruments` line, so that captures can be compared across a change to how
they are drawn. `--without-types TYPES` leaves the objects of those types,
comma-separated and numbered as `--list-objects` prints them, undrawn while the
session still simulates them, for the same purpose: `--without-types=11,23,24,57`
leaves out the KLA sites, AAA sites, KLAs and aliens. That includes the camera's
own aircraft or walker, its shadow and its propeller disc, and the cockpit
radar's dots for those objects. With `--dust-smoke`, a left-out object's own
fire and explosion smoke go with it, and a left-out runway no longer keeps
vehicles from raising dust on it; the dust and smoke of the player's aircraft
still show. In the cockpit, the propeller the panel draws at low throttle stays.
`--renderer=gpu` draws the 3D views with the GPU renderer, through a headless
EGL context that needs no display; on Linux, Mesa's software OpenGL
(llvmpipe) serves where there is no graphics card. On macOS, built with
`-DCORNCOB_METAL=ON`, it draws them with the Metal renderer the iOS game uses
instead. It fails, rather than falling back, if it cannot make one or the GPU
renderer fails while drawing, refuses `--monochrome`, whose display keeps the
CPU renderer, and is only built where EGL is found or, on macOS, with Metal. It draws `--haze`, `--sun-lighting`,
`--smooth-edges`, `--glow`, `--aircraft-shadows`, `--building-shadows`,
`--runway-detail` and `--living-people` as the CPU renderer does, but that
long building shadows fade out along the ground. With it, `--replacement-models=off` draws the
original models in place of the [replacement models](replacement-models.md),
which the tool draws unless told not to, as the game does while the GPU draws;
the CPU renderer draws no replacement models. It finishes each frame on the
graphics card, as the game does to [present it from there](gpu-renderer/README.md#presenting-each-frame-from-the-graphics-card),
and reads the finished frame back; `--direct-present=off` reads the views back
for the processor to finish instead, as the game does with `--direct-present off`.
Both give the same picture, byte for byte.
`--brightness N` fades the palette as the game's fades do,
`--palette-phase R,G,B` cycles it as the mindbender does, and `--monochrome`
renders for the monochrome display. After any object
listing, stdout reports resolution and render/combat counts on one line. The
only file written is the requested PNG; an existing output file is overwritten.

`--time-frames N` then renders the same scene N more times and prints one line
of frame times in milliseconds: the mean and the 50th, 90th and 99th
percentiles, minimum and maximum. The captured frame serves as the warm-up.
With `--frames` it times the last frame of the sequence, after its line.
To compare runway detail off and on from the same camera:

```sh
for mode in off on; do
  ./build-rel/corncob_capture --world=white_sands --flight --cockpit --hold \
    --eye=-5100,-80,50 --at=-9400,-80,0 --seed=7 --time-frames=200 \
    $([ $mode = on ] && echo --runway-detail) --output=runway-$mode.png
done
```

[runway-detail](runway-detail) holds this pair as CI captured it, with a pair from
800 metres up (`--eye=-1500,-80,800 --at=-6400,-80,0`) and enlarged crops.

[haze](haze) holds CI's haze captures, off beside on, from 120 metres up 4.8 km
east of the home airfield (`--flight --cockpit --hold --eye=-4600,-80,120
--at=-9400,-80,0 --seed=7`) in Atkinsville, Dusk, Midnight and Arrakis, with
the full frames of those four, and a banked view, a fade, colour cycling and the
monochrome display.

[sun-lighting](sun-lighting) holds CI's sun lighting captures, off beside on,
both with haze, 14 metres up beside the home airfield's parked aircraft
(`--flight --cockpit --hold --eye=-8790,-130,14 --at=-8600,-20,9 --seed=7`) and
close to each theatre's enemies, in Atkinsville, Dusk, Midnight and Arrakis,
with enlarged aircraft by day and at dusk and the monochrome display.

[smooth-edges](smooth-edges) holds enlarged crops from CI's smooth edges captures,
haze alone beside haze with `--smooth-edges`: the White Sands runway and the
lines beside it from GEN-21's short-final camera, the Atkinsville airfield and
its parked aircraft and an aircraft high over Arrakis from the haze view above,
the chase camera's aircraft, and the Midnight airfield. `lit-airfield.png` and
`lit-night.png` add sun lighting to both sides, with the parked aircraft from
the sun lighting camera above in Atkinsville and Midnight, so that each fringe
blends its face's lit colour.

[without-haze](without-haze) holds crops from CI's captures of each look
without haze, three to a strip: everything off, the look alone, and the look
with haze. `day.png` and `night.png` show `--sun-lighting` from the sun lighting
camera above in Atkinsville and Midnight; `runway.png` shows `--smooth-edges` on
the White Sands runway from GEN-21's short-final camera, at full size.

[aircraft-shadows](aircraft-shadows) holds CI's captures of aircraft shadows off
and on, with the cameras that took them.

[building-shadows](building-shadows) holds CI's captures of building shadows
off and on, in sixteen colours, in full colour and in GPU mode, with the
cameras that took them.

[sharp-instruments](sharp-instruments) holds CI's captures of the cockpit panel
with sharp instruments off and on, at 1920x1080 and 3840x2160.

[ground-texture](ground-texture) describes CI's `ground-texture` job, which
captures the ground texture off and on low over White Sands and in each theatre,
and flies the White Sands landing with it.

[clouds](clouds) describes CI's `clouds` job, which captures the clouds off and
on from below, beside, above and inside them, flies the White Sands landing with
them.

[time-of-day-skies](time-of-day-skies) describes CI's `time-of-day-skies` job,
which captures time-of-day skies off and on under a low sun, by night and under
a high sun, and flies the White Sands landing with them.

[dust-smoke](dust-smoke) describes CI's `dust-smoke` job, which captures dust
and smoke off and on over wrecks, a crater, damaged aircraft, the landing's
roll-out and a vehicle on sand, and flies the White Sands landing and a bombing
with them.

[prop-vapour](prop-vapour) describes CI's `prop-vapour` job, which captures the
propeller disc and wingtip vapour off and on from the chase camera and from
outside, in hard pulls, and on the White Sands landing.

CI's `base-comparison` job checks that a change leaves the captures of the
looks as they were: it draws the still cameras of the other capture jobs, 125
cameras with six stills from the landing among them, with the base commit's
capture tool and with the change's, and expects the same bytes. Only sequences,
such as the propeller and vapour pulls, are not among them. It draws them with
each look alone, with all of those before time-of-day skies but clouds and with
all of those together at 3840×2160, and with none, all but clouds and all of
those at 1920×1080, 1366×768 and 640×350, on the CPU renderer and on the GPU
renderer with the original and the replacement models, or the original models
alone while a change redraws the replacement models (the monochrome display on
the CPU, which alone draws it). A look the base's capture tool does not know
yet, as dust and smoke and the ground texture until they are in the base, is
left out, and its summary says so; so are COBWORKS's 17 cameras and the
mall's 4 while the base does not know the world, or while a change redraws it,
its files in `assets/worlds` differing from the base's, as the world's own job
shows. While a change redraws a look on purpose,
as GEN-73 redraws the aircraft and building shadows, the comparison skips the
combinations that turn the look on, and its summary counts what it skipped. Its
artifact, `base-comparison`, holds the count and any capture that differs. The
clouds, time-of-day sky, propeller and vapour, dust and smoke and ground texture
jobs each ran a copy of this comparison until it became one job; a new look
adds its cameras and its look to it.

CI's `capture-tools` job builds the capture tool and `render_thread_checks`
once for all of these jobs, with the base commit's beside them, and runs the
test suite with the GPU renderer on software OpenGL. A pull request that
leaves both tools byte for byte the base's, and changes nothing outside
`src/`, `tests/`, `cmake/` and `CMakeLists.txt`, skips the capture jobs: they
would draw what the base's own run drew. A push to master runs them all, and
when `capture-tools` fails they fail with it.

[readme](readme) holds the README's screenshots, original look beside GPU
mode, with the scenes CI's `readme-screenshots` job captures them from.

`--chase` uses the live F7 camera and player model, both in flight and on foot.
It needs no `--eye`, `--at` or `--external` setup; use `--flight` for the aircraft.
`--chase-hud` draws the third-person view's HUD over it in flight, as the game
does unless it is turned off; without the flag a capture shows none.

[glow](glow) holds crops from the glow captures, haze alone beside haze with
`--glow`, from the cameras in the `glow` job of
[the build workflow](../.github/workflows/build.yml): the sun by day in
Atkinsville and at Dusk, the Dusk sun in the rear-view mirror, an aircraft and
a KLA in front of the Dusk sun, cannon and missiles hitting an anti-aircraft
site in Atkinsville, and the Midnight countryside's lights and airfield at
night. `dusk-sun-without-haze.png` and `night-without-haze.png` show glow alone,
without haze, beside everything off.

[living-people](living-people) holds crops from the living people captures,
with haze, sun lighting and smooth edges, without and with `--living-people`,
from the cameras in the `living-people` job of
[the build workflow](../.github/workflows/build.yml): the pilot running along
the White Sands runway in the chase view (`walk.png`) and up to a crew member
who turns and gestures (`walk-up.png`), falling after ejecting over Atkinsville
(`fall.png`) and under the parachute (`parachute.png`), crew turning to the
aircraft on GEN-21's short final and waving it in (`approach.png`), and a crew
member 30 metres away facing the aircraft (`close.png`).

## Frame sequences and the White Sands landing

`--frames N` renders N frames instead of one, `--fps` (default 30, and a divisor
of 60) apart in simulated time, starting at the capture time (`--advance`).
`--output` then takes a pattern with one `%d` or `%04d`-style field for the
frame number. Between frames the session runs its usual 60 updates per
second, so a sequence follows the live flight, weapons, enemies and particles,
and `--destroy-at` and the scheduled actions may fall at any time up to the
last frame.
Each frame prints one line to stdout: the camera's position and attitude
(heading 0 to 360, pitch and bank -180 to 180 degrees), the
aircraft's speed and climb in metres per second, whether its wheels are on the
ground, and the object and polygon counts. The PNGs are the only files written;
`--list-objects` lists the objects at frame 0.

`--scene NAME` flies a named scene from the cockpit. `white-sands-landing`
approaches White Sands' runway from the east: about 157 m up and 1.5 km
before the threshold at frame 0, it passes the control tower on the right,
flares and touches down just past the tower at about 29.4 s (frame 883). A
scripted pilot moves the stick and throttle from the aircraft's state alone,
through the normal flight model and landing gear, so every run flies the same
path. The scene sets its theatre, start, seed, flaps and throttle, and the
camera is the cockpit with its panel, which shows the stick position and
warning lights as the game does. `--world`, `--slalom`, `--mission`, `--pilot`,
`--attitude`, `--speed`, `--seed`, `--experimental`, `--hold`, `--stick`, `--flaps` and `--throttle-up` are refused
with it; the look options, `--eye`, `--at` and `--chase` apply as usual.
Weapons, `--rocket`, scheduled actions and object placement apply too, but
they change the flight, so the named landing is the scene without them; after
`--eject-at` the scripted pilot lets go, the aircraft flies on alone and the
camera follows the player without the cockpit panel. With a scene, the times
for `--advance` and scheduled actions count from the end of its lead-in, and
held weapons and `--rocket` start there too, so frame 0 is at the `--advance`
time on that clock.

`cobworks-aisle` flies east down the main aisle of COBWORKS, the GEN-94 store,
holding 150 m: from just outside the garden doors, over the airstrip, in
through them and past the departments' shelving, signs and cages, to about
500 m short of the east wall after 31 seconds. Its pilot holds the height with
the stick alone, the throttle at half, and never flares.

`snowmall-walk` flies south down the long walk of [Stanfrost Shopping Center](snowmall) in
the falling snow, holding 90 m: from over the car park, in between the shops and
under the canopy, to about 200 m short of the pavilion after 19 seconds.

The landing in stock Redux and with the modern looks (haze, sun lighting, smooth
edges and glow), at 1920x1080 and 30 fps, 32 seconds long, encoded with ffmpeg:

```sh
for look in stock modern; do
  mkdir -p frames/$look
  ./build-rel/corncob_capture --scene=white-sands-landing --frames=960 --size=1920x1080 \
    $([ $look = modern ] && echo --haze --sun-lighting --smooth-edges --glow) \
    --output=frames/$look/%04d.png > track-$look.txt
  ffmpeg -framerate 30 -i frames/$look/%04d.png \
    -vf scale=out_color_matrix=bt709:out_range=tv,format=yuv420p,setparams=range=tv:colorspace=bt709:color_primaries=bt709:color_trc=iec61966-2-1 \
    -c:v libx264 -preset slow -crf 16 -movflags +faststart landing-$look.mp4
done
```

Every run gives byte-identical frames, and the looks change only the picture:
both tracks match line for line apart from the object and polygon counts.
A still from `--scene` with `--advance` shows the same flight, but not exactly
the pixels of the matching sequence frame, since the renderer's own random
dither carries on from frame to frame. With an `--advance` that is not a whole
number of 1/60 s updates, the shorter update falls at a different point in the
two runs, so the flight itself can differ very slightly too.

The same landing with the GPU renderer and the original models, and stock
Redux on the left beside it on the right, after the stock frames above:

```sh
mkdir -p frames/gpu
./build-rel/corncob_capture --scene=white-sands-landing --frames=960 --size=1920x1080 --renderer=gpu \
  --replacement-models=off --output=frames/gpu/%04d.png > track-gpu.txt
ffmpeg -framerate 30 -i frames/stock/%04d.png -framerate 30 -i frames/gpu/%04d.png \
  -filter_complex "[0][1]hstack,scale=out_color_matrix=bt709:out_range=tv,format=yuv420p,setparams=range=tv:colorspace=bt709:color_primaries=bt709:color_trc=iec61966-2-1" \
  -c:v libx264 -preset slow -crf 16 -movflags +faststart landing-cpu-gpu.mp4
```

The GPU renderer changes only the picture: its track matches stock's line for
line, counts included, and with the same OpenGL driver every run gives
byte-identical frames. They differ from stock's in a few pixels a frame: single
pixels at the edges of shapes and, now and then, a row of a face seen almost
edge on, where an edge passes within a fraction of a pixel of a pixel's centre,
which the graphics card and the original renderer decide differently. With
the replacement models on, the track still matches apart from the object and
polygon counts; CI's `replacement-models` job flies the landing with them off
and on, side by side.

CI's `landing` job renders the three looks twice each, checks all of that,
counts the pixels the GPU renderer draws differently in every frame, times both
renderers at the key moments, and uploads the videos, the two side-by-side
videos, the key frames, the tracks and those counts and times as the
`landing-videos` artifact. Its GPU renderer is Mesa's software OpenGL on the
runner's processor, so its times are not a graphics card's.

CI's `gpu-looks` job does the same for each modern look the GPU renderer
draws, alone and all together, aircraft shadows among them: it captures key
scenes at 3840x2160 and flies the landing with each look and each renderer,
counts the pixels that differ, shows each look on the replacement models, and
times both renderers at 1920x1080 and 3840x2160, uploading all of it as the
`gpu-looks` artifact.
