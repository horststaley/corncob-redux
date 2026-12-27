# Corncob Redux on the Nintendo 64

GEN-106 tried the game on the Nintendo 64, to see whether a port would be
worth making, and GEN-109 is making it run at 20 frames a second. The ROM is
free flight in White Sands, from the runway start through flying around,
built with the open-source
[libdragon](https://github.com/DragonMinded/libdragon) toolkit and measured in
the [ares](https://ares-emu.net) emulator. Missions, COBWORKS, the snowy mall,
the menus and sound are left out: see [what a full port would take](#what-a-full-port-would-take).

GEN-109's first step draws the world, the cockpit panel and the frame's last
pass on the N64's graphics hardware, the RSP and RDP, rather than in the game's
CPU renderer. Its second made the simulation, the scene and the frame's
finishing faster, to 12.6 frames a second over the airfield, from 4.3, and the
game at its real speed. Its third made all of it faster again, to 22.1 frames a
second on the runway and 18.0 over the airfield. Its fourth has the RSP turn
and project the world's models itself, from their polygons as the game keeps
them: 27.1 frames a second on the runway and 23.3 over the airfield, and the
landing's slowest second at 21.7, in ares. GEN-134, the fifth step, makes
choosing the ground dots, the palette's colours for each object, turning the
models' lines and the collision search faster, drawing just what step 4 drew:
27.5 frames a second on the runway and 24.3 over the airfield, and the
landing's slowest second at 22.9, in ares. Its second part, step 5b, draws a
disc as one fan and repeats less of the scene's and the backend's work, again
drawing just what step 4 drew: 27.7 frames a second on the runway and 25.2 over
the airfield, and the landing's slowest second at 23.5, in ares. GEN-199, the
sixth, leaves the world's empty places for objects, and the models out of view,
out of the work, again drawing just what step 4 drew: the ROM now runs at 36.8
frames a second on the runway and 30.6 over the airfield, and the landing's
slowest second at 28.3, in ares. Step 5 also sends the benchmark's results over
a SummerCart64's USB port, for a program on a computer to read from a console,
an Analogue 3D among them. To get on a console, see [playing it on a Mac or a
console](#playing-it-on-a-mac-or-a-console).

The ROM runs the game's own code, the same sources the PC and Mac builds
compile, with a platform layer of its own in [src/](src) in place of the PC's
window, keyboard and files. The PC and Mac builds don't use anything here. The
second, third, fifth and sixth steps made some of the shared sources faster, for both,
without changing anything the PC computes or draws (below); the fourth's changes
to them, and some of the sixth's, are the N64's alone.

## Playing

The ROM needs the Expansion Pak (8 MB); without it, it says so and stops. It
starts in the aircraft, on the White Sands runway at the world's start with
the engine idling, as the PC's free flight does when the pilot takes a reserve
aircraft. The PC's plain free flight in White Sands starts the pilot on foot
beside the runway, where the only aircraft is the experimental one, which the
game doesn't put the pilot in.

| Control | In flight | On foot |
| --- | --- | --- |
| Stick | Pitch and roll: pull back to climb | Walk forward and back, turn |
| A | Throttle up (hold) | Jump |
| B | Throttle down (hold) | |
| Z | Machine guns | Pistol |
| R | Missiles | |
| L | Wheel brakes | |
| C left / C right | Rudder | |
| C up | Flaps | |
| C down | Cockpit or third-person view | Cockpit or third-person view |
| D-pad | Look around (hold) | Look around (hold) |
| Start | Pause menu; after a crash, fly again | |

The pause menu has five items: resume, fly again from the runway, two players,
the frame rate readout on or off, and the benchmark.

### Two players

**Two players**, in the pause menu, begins the PC's dogfight over White Sands,
the first player's view above the second's, with the controllers in ports 1 and
2; without one in port 2 the item says `Plug in pad 2`. The rules are the PC's
([Two players on one screen](../../README.md#two-players-on-one-screen)):
whoever loses their aircraft gives the other a win and starts again three
seconds later on the runway, and the first to five wins has won. Then Start
begins another match and B leaves. Each player has the controls above, as in
flight, and either works the pause menu, which stops both; its third item is
then `One player`, back to a flight alone.

![Two players on the N64, seen from behind: above, the first with blasts beside their aircraft, below, the second](../../docs/two-players/n64.png)

A line on each half has that player's readings: the wins, theirs first, the
speed, the height, the throttle in percent and the damage, as in
`2-1 240 mph 1200 ft T80 D11/20`; an aircraft is lost at 20.

So that two views fit, a two-player game draws less than one player's, on the
N64 alone:

- the open view, without the cockpit's panel or the rear view (C down changes
  between it and the view from behind);
- 28 ground dots in each view rather than 80, and none in the last two pixels
  or so below the horizon;
- for what is less than 8 pixels from its middle to its edge, the simpler model
  the original shows at middle distances;
- steps of the game of up to 34 ms, about the original's own, rather than 17.

One player's flights keep all of these as they were.

## Playing it on a Mac or a console

CI's `n64 / ROMs` job builds the ROMs on every pull request that changes the
code or the port (`src/`, `ports/` and the like) and keeps them for a week: on
the pull request's **Checks** tab, open the job's run, and its **Artifacts**
list has `corncob-redux-n64`, a zip of `corncob.z64` (the game),
`corncob-benchmark.z64` and `corncob-stills.z64`. With GitHub's CLI,
`gh run download RUN-ID -n corncob-redux-n64` fetches it. To keep a ROM longer,
[build it](#building).

**In ares on macOS**: the figures here were measured in ares v148 on Linux, and
its macOS build of the same version is on
[ares's download page](https://ares-emu.net/download) (and its
[GitHub releases](https://github.com/ares-emulator/ares/releases/tag/v148)),
for Apple silicon and Intel Macs alike. Unzip it and move `ares.app` to
Applications; macOS asks before opening an app from the web the first time:
if it refuses, open it from System Settings, Privacy & Security, **Open
Anyway**. ares's Settings, Options, has **4MB Expansion Pak** ticked to begin
with: leave it so, as the ROM needs it. Then, in the **Load** menu, choose
**Nintendo**, then **Nintendo 64**, and pick `corncob.z64`. ares maps a
controller, or the keyboard, to the N64's pad in Settings, Input. To read the
benchmark's results in a log as well as on the screen, start ares from
Terminal, where they are printed:
`/Applications/ares.app/Contents/MacOS/ares corncob-benchmark.z64`.

**On a console, from a flash cartridge**: the console needs the Expansion Pak
in its memory slot, in place of the jumper pak; without it the ROM says so and
stops. Copy `corncob.z64` to the flash cartridge's SD card (FAT32 suits both
below), put the card in the cartridge and the cartridge in the console, and
choose the ROM in the cartridge's menu:

- **SummerCart64**: the card carries the cartridge's menu,
  [N64FlashcartMenu](https://github.com/Polprzewodnikowy/N64FlashcartMenu):
  as its setup guide says, `sc64menu.n64` goes in the card's top folder, and
  the ROM in any folder but the menu's own `menu` folder. The menu lists the
  card's folders, and the ROM is chosen from where it was put.
- **EverDrive 64** (X7 and X5, and the older V3 and 2.5): anywhere on the card
  beside the OS folder its setup put there.

The ROM's header is libdragon's, the "advanced homebrew" one these cartridges
read: it says the ROM needs the Expansion Pak, takes a standard controller in
the first port and saves nothing, so the cartridge needs no settings for it.
The rates on a console haven't been measured yet (below).

**On an Analogue 3D**, with a SummerCart64 (Kaico's, among others; its menu
set up as above). The 3D has no memory slot: it gives a game the Expansion
Pak's memory only with its **Virtual Expansion Pak**, a setting of each game's
own, among its Hardware settings; the 3D has none made ready for homebrew, as
it has for the games it knows. Since its firmware 1.2.4 the 3D keeps each ROM
chosen from a flash cartridge as a game of its own in its Library, with its own
settings, so this is set once for each ROM, `corncob.z64` and
`corncob-benchmark.z64` alike:

1. In the 3D's Settings, System, set **Startup Action** to start the
   cartridge, with a controller in the first port, or start it from the
   Library; the cartridge's menu comes up.
2. Choose the ROM in the menu. Without the Expansion Pak's memory it says so,
   and that the 3D's Virtual Expansion Pak turns it on, and stops.
3. Back in the 3D's menu, open that ROM's entry in the Library, turn
   **Virtual Expansion Pak** on in its Hardware settings, and start it again.

None of this has been tried on a 3D yet: it is from Analogue's guide to the
3D's menus, [3DOS](https://www.analogue.co/support/3d/guide/3dos), and
reports of SummerCart64s in it. The 3D runs the N64's code on an FPGA, so its
rates should be a console's rather than ares's.

## The benchmark

The benchmark, in the pause menu, or flown as soon as it starts by
`corncob-benchmark.z64`, times every frame, part by part, with the PC's own
frame timer (`--frame-times` on the PC), over four flights:

1. **Runway start**: a new free flight, sitting on the runway for 12 seconds,
   from the cockpit.
2. **Over the airfield**: the PC's scripted `white-sands-landing` flight, from
   1.5 km out, low over the airfield's buildings, past the tower, to the
   touchdown and rollout: 32 seconds of game time, which the N64 flies in 32
   seconds since step 2 (in step 1 they took about 73).
3. **Two players**: two aircraft flown at each other over the airfield from its
   two ends, for 22 seconds, one view above the other. Both fire as people do:
   two seconds of guns in every five, and a missile each every three.
4. **Two, all firing**: the same with both players' guns and missiles held down
   all the way, the hardest there is.

Each flight's first 2 seconds are left out. The results stay on the screen
until Start: each flight's mean frame rate, its slowest whole second, its mean
and busiest frame's polygons, and the mean milliseconds of the frame's parts.

They also go out as text, through libdragon's `debugf`: to the emulator's log
(ares prints it where it was started from, through the ISViewer that
emulators read), and on a console over a SummerCart64's USB port, which
`sc64deployer debug`, the SummerCart64's own tool, prints on a computer
(libdragon's USB log; EverDrives' too, through UNFLoader). With nothing reading
the USB port, a write waits up to 100 ms for it: on a SummerCart64 only the
first, libdragon's own as the ROM starts, before anything is drawn, after which
the rest are dropped at once; on an EverDrive, each. `corncob-benchmark.z64`
writes nothing while it times its frames, only as each flight starts and once
all are done, so none of its figures waits, unless the RDP stops drawing,
which it reports in the frame it happens; `corncob-stills.z64` writes a line
for every frame, and the stills, so its figures are an emulator's alone.
Besides the lines written for reading, the results are written once more as
lines for a program to read, one for each flight, between a `BENCH begin` and a
`BENCH end` line:

```
BENCH begin stages=4
BENCH stage=runway frames=369 mean_ms=27.08 fps=36.93 low1_ms=27.69 worst_ms=27.77 slowest_second_fps=36.68 polygons_mean=224 polygons_max=224 rdp_lag_ms=0.29 input_ms=0.02 simulation_ms=4.41 ...
BENCH stage=airfield frames=934 mean_ms=32.11 fps=31.14 low1_ms=36.93 worst_ms=37.75 slowest_second_fps=28.72 ...
BENCH stage=two_players frames=525 mean_ms=38.07 fps=26.27 low1_ms=54.67 worst_ms=58.55 slowest_second_fps=21.38 ...
BENCH stage=two_players_firing frames=421 mean_ms=47.48 fps=21.06 low1_ms=82.24 worst_ms=89.70 slowest_second_fps=14.80 ...
BENCH end
```

`low1_ms` is the 1% low, the mean of the slowest 1% of frames; `rdp_lag_ms`
how long after the CPU handed the RDP the last of a frame it finished; and
each `<part>_ms` a part's mean, the frame timer's parts, all of them, those the
N64 doesn't use at 0.

## Results

Measured in ares v148 on Linux, with the Expansion Pak, by the benchmark ROM:
the GEN-106 trial's ROM, drawing on the CPU; GEN-109's first step, drawing on
the RDP; its second; its third; its fourth, in the same build of ares; and
GEN-134's fifth, beside the fourth built and measured again in another build of
the same ares, which gave the fourth 26.97 fps on the runway (37.1 ms), and
over the airfield 43.1 ms, 1% low 48.0, its slowest second at 21.66 fps and its
worst frame 48.4 ms: the fifth's gains are against those; and its second part,
5b, and GEN-199's sixth, in that build of ares too. ares
counts the N64's own cycles, so the rates are the console's as ares models it,
however fast the PC running ares is; but it doesn't model how long the RDP
takes to draw (below). They haven't been checked on a real console. Two runs of
one ROM give the same figures, but builds that differ only in how they draw
differ by a few percent in every part, the simulation's too, as the code falls
differently in the processor's caches: in step 2, a one-line change to the
panel's bookkeeping took the landing from 75.4 ms a frame to 77.9.

| Where | Trial | Step 1 | Step 2 | Step 3 | Step 4 | Step 5 | Step 5b | Step 6 | Polygons |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| On the runway, in the cockpit, the airfield ahead | 2.05 fps, 487 ms | 4.57 fps, 219 ms | 16.31 fps, 61.3 ms | 22.07 fps, 45.3 ms | 27.11 fps, 36.9 ms | 27.50 fps, 36.4 ms | 27.70 fps, 36.1 ms | 36.77 fps, 27.2 ms | 304 |
| Over the airfield, on the scripted landing past the tower | 2.00 fps, 500 ms mean, 1% low 564 ms | 4.27 fps, 234 ms mean, 1% low 249 ms | 12.61 fps, 79.3 ms mean, 1% low 85.0 ms | 17.95 fps, 55.7 ms mean, 1% low 61.2 ms | 23.27 fps, 43.0 ms mean, 1% low 47.7 ms | 24.28 fps, 41.2 ms mean, 1% low 45.8 ms | 25.21 fps, 39.7 ms mean, 1% low 44.7 ms | 30.64 fps, 32.6 ms mean, 1% low 37.7 ms | 294 mean |
| The busiest view: the landing's slowest second and busiest frame | 1.78 fps, worst frame 569 ms | 4.12 fps, worst frame 249 ms | 12.06 fps, worst frame 85.1 ms | 17.15 fps, worst frame 61.8 ms | 21.67 fps, worst frame 48.2 ms | 22.90 fps, worst frame 47.1 ms | 23.46 fps, worst frame 44.9 ms | 28.29 fps, worst frame 38.2 ms | 304 |

With two players, new in GEN-199:

| Where | Mean | 1% low | Slowest second | Worst frame |
| --- | --- | --- | --- | --- |
| Both firing in bursts | 26.27 fps, 38.1 ms | 54.7 ms | 21.38 fps | 58.5 ms |
| Both firing all the time | 21.06 fps, 47.5 ms | 82.2 ms | 14.80 fps | 89.7 ms |

The aim was 20 frames a second in the slowest second of the first. Of a frame
of the first the simulation is 9.4 ms, the scenes 18.1 and drawing 8.4. One
player's flights, in the same ROM, are at 36.93 fps on the runway and 31.14
over the airfield, the landing's slowest second at 28.72.

White Sands has no town; its airfield, with the tower, hangars and fuel
dumps, is its only built-up place, so the landing over it stands for the
town.

Where a frame's time goes over the airfield, by the frame timer's parts, in
milliseconds:

| Part | Trial | Step 1 | Step 2 | Step 3 | Step 4 | Step 4 again | Step 5 | Step 5b | Step 6 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Simulation | 111 | 127 | 24 | 14.7 | 11.5 | 11.45 | 10.25 | 9.97 | 5.60 |
| Scene: placing, sorting and clipping the world's objects, and recording them | 132 | 69 | 26 | 22.7 | 18.2 | 18.10 | 16.73 | 16.24 | 14.46 |
| Drawing the world's polygons: on the CPU in the trial, handing them to the RSP since | 155 | 26 | 21 | 13.2 | 8.2 | 8.45 | 9.15 | 8.40 | 7.60 |
| Finishing the frame on the RDP: the panel around the views, and the gunsight | | 7 | 2 | 1.9 | 1.9 | 1.87 | 1.85 | 1.92 | 1.91 |
| Cockpit: the panel's instruments; in the trial, the panel, and the frame turned to colours | 77 | 3 | 3 | 2.2 | 2.2 | 2.24 | 2.22 | 2.09 | 2.01 |
| Shadows: the palette's shades for them, worked out though there are none until step 3 | 0 | 1 | 1 | 0.3 | 0.2 | 0.24 | 0.25 | 0.25 | 0.26 |
| Copy to the display, and the text over it | 25 | 1 | 1 | 0.6 | 0.5 | 0.51 | 0.50 | 0.53 | 0.51 |

On the runway the parts are, in steps 1 to 4: the simulation 120, 17, 11.1 and
10.7, the scene 63, 20, 18.2 and 13.8, drawing 24, 18, 12.2 and 8.6, finishing
7, 1.5, 1.4 and 1.4, and the cockpit 2, 1.4, 1.4 and 1.4; in step 4 measured
again, step 5 and step 5b: the simulation 10.66, 9.90 and 9.79, the scene
13.80, 13.64 and 13.55, drawing 8.84, 9.09 and 9.14, finishing 1.44, 1.42 and
1.47, and the cockpit 1.38, 1.36 and 1.15; and in step 6, 4.42, 11.63, 7.51,
1.45 and 1.19. The polygons are step 5b's: step 6 counts only those of models
in view, 224 on the runway and 233 on average over the airfield, though it
draws the same ones.
The busiest view is the landing's slowest second, so its parts are the
landing's.

A frame moves the game on by the time it took, but by at most 0.1 s, as on the
PC. In step 1 a frame took more than twice that, so the game ran at less than
half its real speed, in slow motion: the landing's 32 seconds took about 73.
Now every frame takes less than 0.1 s, the slowest 85 ms in step 2, 62 in step
3 and 48 in step 4, so the game runs at its real speed, and the landing takes
its 32 seconds. Because of that, the simulation's milliseconds a frame are its
steps' times the steps a frame holds: it takes about 5 ms for each of its steps
of 1/60 s, against 21 in step 1, and a frame holds four to six of them, the
last a part step: a 79 ms frame holds five. In step 3 a step takes about
4.4 ms, and a 56 ms frame holds three and a third. In step 4 a step takes
about 4.5 ms, and a 43 ms frame holds about two and a half: as the rest of the
frame shrinks, so does the simulation's share of it. In step 5 a step takes
about 4.2 ms, and a 41 ms frame holds about two and a half; in step 6, about
3 ms, and a 33 ms frame holds two.

The second step's changes, each giving the same results as before, on the PC
too:

- **Collisions**: each step tested every pair of the objects present, about
  1,300 pairs over the airfield, for overlap. Now it sorts them along one axis
  and tests only the pairs near enough on every axis that they could overlap,
  about 40, in the order the old loop met them, and finds them again after any
  collision that moved an object, added one or let one reach further. It
  finds them again at most eight times in one step: a collision that would
  need a ninth sends the rest of that step through every pair as before, so a
  step full of hits costs little more than it used to. With the next change, it took the simulation over the airfield from
  127 ms a frame to 33, both at six steps a frame, while frames still took
  more than 0.1 s.
- **The camera's position**: the simulation asked for the whole camera, with
  the pilot's body and the aircraft's propeller and vapour, for every object
  it updated, each step, to read its position. It now works out the position
  alone.
- **Allocations**: the collision search keeps its lists from step to step, and
  the scene a buffer for each polygon's corners from shape to shape, rather
  than allocating them anew. A polygon's corners are worked out once for both
  the view ahead and the rear view.
- **The neighbourhood test**, asked of every object for every object the
  simulation updates, is compiled into its callers.
- **The ground dots**: the scene skips the cells of the dots' grids that lie
  too far away for any dot in them to show, before working out their dots.
- **The panel**: each frame's panel used to start as a copy of the whole
  640x350 panel. Now the renderer notes which blocks of 32 columns of each row
  the panel's drawing (instruments, radar, buttons) drew in, and puts back only
  those blocks for the next frame. The N64's backend keeps its image of the
  panel's part of the 320x240 frame for each frame in flight, and remakes only
  the blocks drawn in that frame or in the last one it kept there, from 7 ms a
  frame to about 2.
- **The backend's views**: a polygon that lies wholly outside one of the
  planes it is clipped to, the view's four edges and the near plane, is
  dropped before its own plane is worked out, and the RDP's
  scissor changes only when something is drawn in another view.

The third step's changes, again each giving the same results as before. The
figures given for a change were measured at its own commit, against the commit
before it:

- **The game's own RSP commands** ([rsp_corncob.S](src/rsp_corncob.S)): rdpq
  takes a triangle as three commands for its corners and one for the triangle,
  each written to the RSP's queue in uncached memory at about 22 of the CPU's
  cycles a word. A polygon in one plane now goes to the RSP as one command for
  its fan, two words a corner (one of more than ten corners as more than one;
  one not in one plane, as one command for each triangle), and the RSP
  sets each triangle up with libdragon's own routine, as rdpq's TRIANGLE
  command does; the primitive colour goes
  through the same overlay, so the RSP needn't change overlay between a
  polygon's colour and its triangles, but for the first triangle after a change
  of mode, which goes through rdpq so that its automatic syncing knows the
  pipeline is in use. Drawing went from 15.6 ms to 13.8.
- **Writing without reading** ([claim_lines.h](include/claim_lines.h)): the
  VR4300 reads a line of its data cache from memory before writing into it.
  The recording is only ever appended to, so on the N64 each line wholly past
  its end that the next shape (a polygon, line, point, star, disc or ball)
  reaches is claimed with the CACHE instruction's Create Dirty Exclusive
  instead (the few changes of state a frame aren't), as are the panel's blocks
  put back each frame. The runway's frame went from 51.2 ms to 46.7, the
  landing's from 59.0 to 57.2.
- **The ground dots** keep each cell's dot, worked out from its hash, while the
  observer stays near it, by its row, column and grid exactly, and skip a dot
  beyond reach before working out its reach exactly: about 4.5 ms to 3.5.
- **Turning points into the view**: a model's corners are multiplied by the
  view's rotation in 32-bit integers, each product fitting, and summed in 64,
  rather than in doubles; the same doubles come out.
- **The simulation**: a launcher counts its neighbourhood only once its timer
  has run down, and an orb whose goal is its own only when it needs to; the
  collision search sorts the objects along x by one 64-bit key.
- **The palette's effects** are kept while they stay the same, and the scene's
  objects are sorted by their indices rather than moved about.
- **The panel's buttons** are recoloured through a pointer kept for the whole
  button, and each row's drawn blocks marked once.
- **The palette's shades for shadows** are left out for a backend that draws
  the cockpit itself, as only the N64's does, when there are no shadows.
- **The text over the frame**, such as the frame rate, is drawn again only when
  it changes, twice a second, rather than every frame. Four lines are kept so,
  enough for a flight and the pause menu; a screen with more, such as the
  benchmark's results, draws the rest every frame as before.
- **Code layout**: the hottest functions of each part of the frame go first,
  together, in the link ([hot-sections.txt](hot-sections.txt), made by
  [tools/hot_sections.py](tools/hot_sections.py) from a profile and the link's
  map), each that still fits within 16 KB with those before it, counted as
  the link places them, 32 bytes apart, so that a part's hottest code doesn't
  push itself out of the 16 KB instruction cache: about 4 ms. A function that
  doesn't fit with those before it, such as the scene's `draw_frame`, and the
  C library's `memmove`, `memcpy` and `memset`, which have no sections of
  their own, stay where the link puts them.

None of the third step's changes changed what the N64 draws (below), or
anything the PC computes or draws.

The fourth step's changes, each measured over the airfield as it was made, on
top of those before it. They move nothing the PC computes or draws: the shared
sources' changes are compiled for the N64 alone.

- **A model's polygons as the game keeps them**: the scene turned each corner
  of every model into the camera's space, in doubles, and recorded it. On the
  N64 it now records each model's turn and place once, and each polygon as
  where its corners are in the model, with how far the model's corners and
  anchors reach along each axis. The RSP reads the corners from memory after
  the frame is recorded, so a posed model, an aircraft with its controls moved,
  is kept until the next frame; and the next frame's scene, which moves
  animated models' corners and lets the posed models go, starts only once the
  RSP has read the last frame's, as does a new flight, which lets the old one's
  scene go. The RSP reads them while the CPU runs the next frame's simulation,
  and over the airfield the wait costs nothing that shows.
- **The whole model, before its polygons**: the backend puts a sphere round the
  model's corners and anchors, from its reach, in each view. Wholly outside one
  of the view's clipping planes, it drops the model's polygons: none of them
  could have had a corner inside it. 55.7 ms to 53.0.
- **Turned on the RSP** ([rsp_corncob.S](src/rsp_corncob.S)): a model wholly at
  least 96 units deep, and near enough the view's middle that its corners stay
  well within the RDP's reach, needs no clipping, and over the airfield more
  than 95% of the polygons drawn are in such models. The backend hands the RSP
  the model's turn once, in 32-bit fixed point with as many bits below the
  point as keep its farthest corner in range, and then each polygon as one
  command of three words (five with an anchor, where its depth is taken): its
  paint order's depth and reach, its count, and the address of its corners,
  which the RSP reads from memory itself. The RSP turns the corners, eight at
  once, a lane each, projects them through its reciprocal table and a step of
  Newton-Raphson, puts each on its quarter pixel and works out its depth as the
  processor does, drops a polygon wholly beyond one of the view's edges, and
  draws its fan through libdragon's triangle setup, as step 3's fans. Any
  other model's polygons go through the processor's path, as before. 53.0 ms
  to 45.9; drawing from 13.2 ms to 8.2.
- **Depth along the plane**: the processor gives a polygon's corners the depth
  of the polygon's plane where the RDP puts them, so that shapes in one plane,
  runway paint over the runway, agree (below). The RSP does the same: it takes
  the plane through the polygon's corners across its diagonals, in sixteenths
  of a quarter pixel for a polygon whose diagonals each span -1,024 to 1,023
  quarters across and down, and whole quarters beyond, and moves each corner's
  depth along it by as far as the corner was moved to its quarter pixel.
  Without it, a far runway marking 4 pixels across lost to the runway under it
  in one still.
- **The rest**: the hot sections worked out again for the new code, 45.9 ms to
  44.2; posed models kept, as above, rather than their corners copied into the
  recording, 43.5; with the depth along the plane, and the hot sections worked
  out once more, 43.4; with the wait for the RSP (above), 43.8, most of it
  where the code falls in the caches; and with the hot sections worked out
  again for that, 43.0. The tool counts `std::visit`'s instantiations for
  drawing as the simulation's, by their names; counted with drawing, with the
  simulation's functions they had kept out let in, they measured 44.6.

These are the N64's only precision changes, which the owner allowed so long as
they move edges or depth ties by about a pixel: the reciprocal the RSP projects
with is good to about 2^-16 (2^-15 at worst) where the processor divides in
doubles, the one its plane's move takes, from the RSP's table alone, to about
2^-9, and its depths are worked out in fixed point. Where it puts a corner on
the other side of a quarter pixel's boundary, an edge moves by a pixel; the
stills (below) count them. The RSP doesn't clip a polygon to the view's edges
as the processor does: the RDP's scissor cuts it there instead, as it does
every shape. It takes each polygon's plane from its diagonals, even for a face
that animation has bent, which the processor draws with a plane for each
triangle; but only to move each corner's own depth to its quarter pixel, at
most half a quarter across and down. Checked off the ROM, by a copy of the
RSP's arithmetic on 4,000 random flat polygons of three to eight corners, the
RSP's corner depths are within 2 of the processor's (out of 32,767) for nine in
ten, and within 37 for 99 in 100; those further off are steep, where half a
quarter pixel spans that much depth, or slivers of almost no area. Moved so, a
depth stops at the nearest the RDP takes, as the processor's does, rather than
wrapping round to the farthest. Nothing else was cut or simplified.

The fifth step's changes, each giving the same results as before, on the PC
too, where they are compiled as well. Over the benchmark's flights, as one
build differs from another by a few percent where its code falls in the
caches, each is given by its own functions' share of the profile ROM's
samples (below), from step 4 to step 5, and the frame's parts in the table
above by the build of all of them:

- **The ground dots**: each grid's cell kept near the observer is found by its
  key, and its dot's place read with it, in one 16-byte record, the place as a
  fraction of the cell in a float, which keeps step 3's 21 bits exactly. The
  edges of the cell's row and column are carried from cell to cell rather than
  worked out for each, a dot's size is read to see whether it is too small to
  show only in a grid whose cells are smaller than the smallest dot shown, as
  no dot is smaller than its cell, and bounds on the dot's reach, from its
  size's growth with a margin of a millionth either way, decide most dots; its
  reach is worked out exactly only where they can't. Choosing the dots went
  from 7.8% of the samples to 5.7%, and the landing, at this change's own
  commit before the others, from 43.1 ms a frame to 41.4. Checked off the ROM
  too: 25 combinations of the dots' settings, 14.9 million dots, give the same
  dots, bit for bit, as before.
- **The palette's colours for each object**: the game's colour rules, which
  give an object's colours from its type, flags and timers, are kept packed,
  16 bytes a rule, with a mask for each type of the rules that apply to it,
  rather than all of them read and tested for every object. 2.7% to 2.3%.
- **A model's lines, points and discs**: their corners are turned into the
  camera's space once for both the view ahead and the rear view, as step 2
  did for polygons, rather than once in each. Turning them, with the
  functions that record them, 6.2% to 5.0%.
- **The collision search** reads the number of objects once rather than at
  each object, as the compiler couldn't tell the objects weren't changed in
  between, 3.8% to 3.4%; and the scenery's update asks for the camera's
  position only for objects it updates, the update and the asking together
  2.6% to 1.7%.

The drawing's part, the backend's alone, went from 8.45 ms to 9.15 though
nothing in it changed: in step 5's builds, which differ only in the shared
sources' changes above and where the code falls, it took from 8.4 ms to 9.9.
The hot sections are
step 4's: worked out again for step 5's code, from its own profile, they were
no faster.

Step 5b's changes, GEN-134's second part, again each giving the same results as
before, on the PC too, and given by their functions' share of the samples:

- **A disc as one fan**: the backend drew a disc of up to 32 pixels across as a
  triangle for each of its 8 to 32 sides, from its centre, each worked out and
  handed to the RSP alone, with the sine and cosine of each side's end worked
  out anew. Those triangles are a fan from the centre over the sides' ends, so
  it now hands them as one, as it does a polygon's, each corner worked out
  once, and each side's sine and cosine are kept, for each number of sides, from
  the first disc that has that many: the same floats. A disc's drawing, with its
  triangles and their sines and cosines, went from 3.7% of the samples to 1.5%,
  and the landing, at this change's own commit, from 41.2 ms a frame to 39.5.
- **Rounding without the C library**: a dot's or a point's width, a pixel or
  more, is rounded from its whole part and its fraction, exactly as `lround`
  rounds it, and a ground dot's place, under 2^32, floored from its whole part:
  the calls they replace went from 1.4% to 0.4%.
- **The scene's objects**: the list of the objects in sight has room made for
  every object at once, rather than growing, and moving them, as they are found;
  and the radar reads the objects present from the list the frame's own scan of
  the objects makes, as the theatre doesn't change while the frame is drawn,
  rather than going through all 403 places again. The scene's own function went
  from 5.8% to 4.4%, and the cockpit's part over the airfield from 2.22 ms to
  2.09.
- **The backend's view**: the views take turns shape by shape, and each change
  copied the whole view; the backend now points to it.

Worked out again for step 5b's code, the hot sections were slower again, 40.1
ms over the airfield to 39.7, so they are still step 4's.

Step 6's changes, GEN-199's, made so that a second player fits, each giving the
same results and the same pixels as before:

- **The objects' empty places**: the world keeps 403 places for objects, most
  of them for bullets and effects, and over the airfield about 51 hold one. The
  simulation went through all 403 about eight times a step, and the scene once
  a frame, each place 136 bytes and a miss in the data cache, to find those
  present. The world now keeps a bit for each place known to be empty, and
  those passes leave these places out, in the same order as before. Combat,
  which fills and empties the places as a game runs, sets the bit when an
  object's flags come to 0 and clears it when it gives the place out; a place
  without a bit is looked at as before, so what doesn't know of the bits can't
  hide an object by emptying a place, only by filling one that is marked. A
  test flies six flights, checking as they go that no object is in a place
  marked empty. On the PC too.
- **Models out of view**: the scene puts a ball round each model, from how far
  it reaches from its origin, and leaves out a model whose ball lies outside
  both the view ahead and the rear view, before going through its shapes. For
  smoke and other clouds, whose discs are moved at random each frame, it is
  how far they can ever reach; models that pulse, the saucers and the wire
  forcefields, are never left out. On the N64 alone.
- **Lone discs**: a bullet, a puff of smoke or an explosion is one disc, the
  same however it is turned, so it is drawn without working out its turn. On
  the N64 alone.
- **The colours alike for a whole frame** are set once a frame rather than for
  each object, and a ground dot behind the view is dropped by its depth alone.
  On the PC too.

The RDP finishes each frame about 0.2 ms after the CPU hands it the last of
it, by libdragon's own report, in step 3 as in steps 1 and 2, but ares draws
the RDP's work as soon as it is handed over rather than taking the console's
time over it. The frame is about
500 small triangles at 320x240 and a copy of the panel; on a console that
should take a few milliseconds, while the CPU goes on to the next frame, and
it needs checking there.

What was turned off or simplified to get these:

- The original look: none of the modern looks, which the N64's backend
  doesn't draw (asked to, it gives up, and the CPU renderer draws instead),
  and the original's 80 ground dots, an eighth of the PC's default.
- 320x240 rather than the original's 640x350.
- A 16-bit display, so the frame's colours lose their low bits, and a 16-bit
  depth buffer (below).
- No sound or music.
- GCC's `-O2`. `-O3` and `-ffast-math` were no faster, and `-Os` was 8 to 15%
  slower, in the trial.

### Stills

`corncob-stills.z64` flies the benchmark, writing the whole frame to the
emulator's log at nine of its frames for one player: the runway at its 15th
frame, and the landing at its 40th, 80th, 120th, 160th, 200th, 240th, 280th and
300th; and, since GEN-199, at the 40th, 100th, 120th and 200th of each of the
two for two players, which the comparisons below leave out. Every
frame of the stills ROM moves the game on by exactly 0.1 s, however long it
took, but for the free flight's first, which only starts the game's clock, as
on the PC; so the same frame is the same moment in any build. (In step 1 the
stills ROM moved on by the time each frame took, at most 0.1 s, which came to
0.1 s while every frame took longer; step 2's frames don't.) Step 1's ROM,
built with the stills ROM's fixed tenth of a second, writes the same nine
frames as before.

Step 2's nine stills are the same as step 1's, pixel for pixel, below the
frame rate's text in the top 24 rows: the speed-ups changed nothing drawn.
Step 3's are the same as step 2's, pixel for pixel, the same way.
Step 5's are the same as step 4's, pixel for pixel, below the frame rate's text
in rows 4 to 11, compared from row 12, and step 5b's and step 6's the same
again.

Step 4's differ from step 3's in 13 of the nine stills' 622,080 pixels below
row 24, in five of the nine: single pixels along shapes' edges, and one depth
tie; nothing is missing or added. The frame rate's text takes only rows 4 to
11, and in the scene above row 24 one pixel more differs, in frame 240, so 14
in all:

| Still | Pixels | Where |
| --- | --- | --- |
| Runway, frame 15 | 1 | The rear view's horizon, a hill's edge against the sky |
| Landing, frame 40, 120, 160 and 280 | 0 | |
| Landing, frame 80 | 2 | The edge of a dark shape ahead, against the ground |
| Landing, frame 200 | 8 | Both edges of the runway ahead, four steps on each, a pixel to the side |
| Landing, frame 240 | 1 | The edge of a building against the sky, in row 24, the first compared; the pixel above it, in row 23, differs too |
| Landing, frame 300 | 1 | The top pixel of a three-pixel runway marking far ahead, which the runway under it now shows through |

The last is a depth tie, the rest edges. Without the depth along the plane
(above), frame 300 instead lost all four pixels of the 4 by 1 marking two rows
below it; with it, that marking is as in step 3.

Step 1's stills, compared with the trial's:

compared pixel by pixel, below the frame rate's text in the top 24 rows, the
two differ in 23 to 79 of the 45,120 pixels of the view ahead, and in 0 to 24
of the 24,000 below it, the panel's and the rear view's:
pixels along the edges of shapes and on thin lines, where the RDP places a
triangle's corners on a quarter pixel and the CPU renderer anywhere, and
where the CPU renderer's lines are walks of points and the RDP's thin
ribbons. Nothing is missing or added.

The landing's horizon is nearly level and none of its discs is large, so the
stills don't show a steeply banked horizon or a disc far bigger than the view.
Each is drawn inside the view, and the rule each uses to choose its pixels was
compared, off the ROM, with the CPU renderer's on random cases.

### Memory

The ROM needs the Expansion Pak's 8 MB. The program is 1.9 MB, the three
display buffers 450 KB, the depth buffer 150 KB, and the game's thread's stack
256 KB, of which it uses at most 106 KB. A flight uses 1,865 KB of the heap
once it has started, and 5,350 KB of its 6,191 KB as the benchmark's landing
ends. Step 3's ground cells take 56 KB of that since step 5 (80 KB in steps 3
and 4), and its kept lines of text up
to 80 KB more, taken as each is first used: the benchmark's results screen,
with more lines than the flight, takes the last 40 to 60 KB of them.

Without the Pak the heap is 2.2 MB, and the first frame runs out of it. The
renderer's frame state begins with buffers at the original's 640x350 before it
sizes them to the frame: 2.2 MB of them, among them two 896 KB full-colour
frames that a CPU frame without a rear-view mirror never draws into. Making
those at the frame's size would be a change to the game's sources, the same on
the PC, and might let a flight fit in 4 MB.

The cartridge is 4 MB: the program, and 2.4 MB of assets in DragonFS. A
White Sands flight reads four of them, 74 KB: the original's models, the
cockpit and the world's two files.

## What a full port would take

- **Speed**: 20 frames a second in ares; on a console, to be checked: [the next
  step](#what-the-next-step-needs).
- **Memory**: the Expansion Pak, or the renderer's buffers made at the frame's
  size (above).
- **Missions and campaigns**: the front end's pages are keyboard pages;
  they'd need a controller's way through them, and the campaign's saves would
  go to the cartridge's save memory or a Controller Pak.
- **COBWORKS and the snowy mall**: their files are already on the cartridge;
  they are busier than White Sands, so slower, and the mall's snow takes 1.3 MB
  of the heap once it falls.
- **Menus**: the front end drawn at 320x240, or at 640x480 interlaced.
- **Sound**: the music converted at build time to libdragon's formats (wav64
  or xm64), not decoded as Ogg Vorbis, and the effects through libdragon's
  mixer.
- **Real hardware**: a flash cartridge on a console, or on an Analogue 3D, to
  check the rates against ares.

## What the next step needs

20 frames a second is 50 ms a frame. In ares the landing's slowest second now
takes 35 ms a frame, and its worst frame 38.2. What is left to know is the
console's own speed:

- **On a console**: ares counts the CPU's and the RSP's cycles but draws the
  RDP's work at once (above): the rates need checking on a flash cartridge,
  or an Analogue 3D (above), where the benchmark's `BENCH` lines come over the
  SummerCart64's USB port.
  The RDP's frame of about 500 small triangles should take a few milliseconds,
  alongside the CPU's next frame; if it takes longer, the RSP waits on it, and
  the CPU on the RSP before its next frame's scene (above), and the backend
  would need to draw less, such as fewer far ground dots.
- **More speed, if wanted**: over the airfield, in the profile ROM's samples,
  choosing the ground dots now takes about 7% of the time, and the collision
  search, with the neighbourhood counts it leads to, about 4%. The simulation
  is about 3 ms a step, two steps a frame. What is left that would pay most:
  - **More on the RSP**: lines, about 5% of step 5's samples from the scene's
    turning them to the backend's recording them, and the ground dots, about 4%
    from the scene's turning and placing them to the backend's squares, still go
    through the processor's path. The RSP's code is 3,876 of the 4,096 bytes it
    has, so either would need a second overlay, which the RSP would change to
    and from within the frame. Lines would still be handed over one by one, at
    about what a model's polygon costs to hand over now, so they would gain
    about 1 ms a frame, and the ground dots about 1.5 ms; worked out in the
    RSP's fixed point, a dot could move a pixel or change between one and two
    pixels across, and a line's edge move, so neither would draw just what the
    processor does.
  - **Not worth it**: the panel's blocks put back each frame, about 1.4% in
    step 5, are a copy as fast as memory allows, and the clearing of each of
    the RSP's queue buffers is libdragon's own.

[corncob-profile.z64](#building) samples, every millisecond, where the ROM's
time goes over the airfield, and
[tools/profile.py](tools/profile.py) names the samples from the ELF's symbols:
that is where the figures above come from.

## Building

On Linux x86-64, with `make`, `curl` and `git`:

```sh
ports/n64/install-toolchain.sh ~/libdragon        # once: the toolchain and libdragon, pinned
make -C ports/n64 -j N64_INST=~/libdragon        # corncob.z64
make -C ports/n64 -j N64_INST=~/libdragon corncob-benchmark.z64
make -C ports/n64 -j N64_INST=~/libdragon corncob-stills.z64
make -C ports/n64 -j N64_INST=~/libdragon corncob-profile.z64
```

[install-toolchain.sh](install-toolchain.sh) puts libdragon's prebuilt MIPS
toolchain (GCC 16, which the game's C++26 needs) and libdragon itself, at a
pinned commit of its preview branch, into the one folder named, and nothing
anywhere else. The [Makefile](Makefile) compiles the game's sources as
`CMakeLists.txt` lists them for `corncob_core`, so a source added there is
built here too.

CI's `n64 / ROMs` job builds the first three ROMs on every pull request that
changes the code or the port, and keeps them for a week, as
`corncob-redux-n64`. The profile ROM, which flies the benchmark sampling where
its time goes, is built only when wanted: run it in ares, and give its log to
`N64_INST=~/libdragon ports/n64/tools/profile.py LOG ports/n64/build/corncob-profile.elf`.

## How it is made

- **Video**: libdragon's display, 320x240, 16 bits a pixel, three buffers, and
  a 16-bit depth buffer. The game's renderer records each frame's world as it
  does for the PC's GPU renderer, and hands the recording to the N64's own
  backend, [rdp_backend.cpp](src/rdp_backend.cpp), through the same
  `world_backend`. The backend draws it with libdragon's rdpq, as triangles
  the RSP sets up and the RDP fills (a polygon's fan through the game's own
  RSP commands, [rsp_corncob.S](src/rsp_corncob.S), which turn and project most
  of the models' polygons too), flat coloured and depth tested, as the
  CPU renderer draws each command: the sky and ground split at the horizon,
  polygons, lines as thin ribbons, ground dots as squares, discs as fans (or,
  over 16 pixels in radius, one span a row inside the view), and the stars
  without depth. A stippled colour lights half its pixels by chance,
  as the CPU renderer's does, through the RDP's comparison of a half alpha
  with noise. Then it draws the cockpit around the views and the gunsight over
  them, so that the CPU no longer turns the frame into colours or copies it to
  the display. The renderer works the panel's pixels out from the cockpit's
  mask once, and before each frame puts back only the blocks of 32 columns of
  each row that the panel's drawing (instruments, radar, buttons) drew in last
  time; the backend keeps its image of the panel's part of the 320x240 frame
  for each frame in flight, and remakes only the blocks drawn in that frame or
  in the last one it kept there.
  If the backend can't draw a frame, the CPU renderer draws it, and the rest,
  as before, and the reason goes to the emulator's log.
- **Depth**: the RDP keeps depth to 14 bits, and finer far away than near, so
  the backend maps each point's reciprocal depth onto it to be finest where
  the world's polygons meet. Later artwork in the same plane, runway paint
  over the runway, wins as on the PC, by a raise in depth for each shape in
  the order drawn, big enough for the RDP's precision at that depth; each
  polygon's corners take the depth of its plane where the RDP puts them, on a
  quarter pixel, so that shapes in one plane agree (on the processor, a face
  that animation has bent takes a plane for each of its triangles; on the RSP,
  each corner keeps its own depth, moved along the diagonals' plane to its
  quarter pixel). The RSP takes 15 bits of
  depth at each corner, so the mapping reaches only so near: within 64 units
  (1.3 m) of the eye, depth no longer tells shapes apart and the first drawn
  of two there shows, where the CPU renderer shows the nearer.
- **Controller**: libdragon's joypad, read each frame into the game's input, the
  stick through the PC's own joystick curve.
- **Timer**: the processor's tick counter, in microseconds, for the game's
  clock and the frame timer.
- **Assets**: the PC build embeds them in the program; here they stay on the
  cartridge, in its DragonFS, and each is read into memory the first time the
  game asks for it. The music isn't on the cartridge.
- **Threads**: the N64 has none to share drawing with, so the renderer draws
  on the one thread, as it does on the PC with `--render-threads 1`. The game
  runs on a thread of libdragon's kernel with a 256 KB stack, as the main
  thread's 64 KB is too small for it.
- **C++**: libdragon's newlib makes `int32_t` a `long`; the build makes it an
  `int`, as the PC's is, so that the game's sources compile unchanged.
