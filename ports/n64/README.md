# Corncob Redux on the Nintendo 64

GEN-106 tried the game on the Nintendo 64, to see whether a port would be
worth making, and GEN-109 is making it run at 20 frames a second. The ROM is
free flight in White Sands, from the runway start through flying around,
built with the open-source
[libdragon](https://github.com/DragonMinded/libdragon) toolkit and measured in
the [ares](https://ares-emu.net) emulator. Missions, COBWORKS, the menus and
sound are left out: see [what a full port would take](#what-a-full-port-would-take).

GEN-109's first step draws the world, the cockpit panel and the frame's last
pass on the N64's graphics hardware, the RSP and RDP, rather than in the
game's CPU renderer. Its second made the simulation, the scene and the frame's
finishing faster, to 12.6 frames a second over the airfield, from 4.3, and the
game at its real speed. Its third, here, makes all of it faster again: the ROM
now runs at 22.1 frames a second on the runway and 18.0 over the airfield. The
landing is still short of 20: see [what the next step needs](#what-the-next-step-needs).

The ROM runs the game's own code, the same sources the PC and Mac builds
compile, with a platform layer of its own in [src/](src) in place of the PC's
window, keyboard and files. The PC and Mac builds don't use anything here. The
second and third steps made some of the shared sources faster, for both, without
changing anything the PC computes or draws (below).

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

The pause menu has four items: resume, fly again from the runway, the frame
rate readout on or off, and the benchmark.

## The benchmark

The benchmark, in the pause menu, or flown as soon as it starts by
`corncob-benchmark.z64`, times every frame, part by part, with the PC's own
frame timer (`--frame-times` on the PC), over two flights:

1. **Runway start**: a new free flight, sitting on the runway for 12 seconds,
   from the cockpit.
2. **Over the airfield**: the PC's scripted `white-sands-landing` flight, from
   1.5 km out, low over the airfield's buildings, past the tower, to the
   touchdown and rollout: 32 seconds of game time, which the N64 now flies in
   32 seconds (in step 1 they took about 73).

Each flight's first 2 seconds are left out. The results stay on the screen,
and go to the emulator's log, until Start: each flight's mean frame rate, its
slowest whole second, its mean and busiest frame's polygons, and the mean
milliseconds of the frame's parts.

## Results

Measured in ares v148 on Linux, with the Expansion Pak, by the benchmark ROM:
the GEN-106 trial's ROM, drawing on the CPU; GEN-109's first step, drawing on
the RDP; its second; and its third, in the same build of ares. ares counts the N64's own cycles, so the
rates are the console's as ares models it, however fast the PC running ares
is; but it doesn't model how long the RDP takes to draw (below). They haven't
been checked on a real console. Two runs of one ROM give the same figures, but
builds that differ only in how they draw differ by a few percent in every part,
the simulation's too, as the code falls differently in the processor's caches:
in step 2, a one-line change to the panel's bookkeeping took the landing from
75.4 ms a frame to 77.9.

| Where | Trial | Step 1 | Step 2 | Step 3 | Polygons |
| --- | --- | --- | --- | --- | --- |
| On the runway, in the cockpit, the airfield ahead | 2.05 fps, 487 ms | 4.57 fps, 219 ms | 16.31 fps, 61.3 ms | 22.07 fps, 45.3 ms | 304 |
| Over the airfield, on the scripted landing past the tower | 2.00 fps, 500 ms mean, 1% low 564 ms | 4.27 fps, 234 ms mean, 1% low 249 ms | 12.61 fps, 79.3 ms mean, 1% low 85.0 ms | 17.95 fps, 55.7 ms mean, 1% low 61.2 ms | 294 mean |
| The busiest view: the landing's slowest second and busiest frame | 1.78 fps, worst frame 569 ms | 4.12 fps, worst frame 249 ms | 12.06 fps, worst frame 85.1 ms | 17.15 fps, worst frame 61.8 ms | 304 |

White Sands has no town; its airfield, with the tower, hangars and fuel
dumps, is its only built-up place, so the landing over it stands for the
town.

Where a frame's time goes over the airfield, by the frame timer's parts, in
milliseconds:

| Part | Trial | Step 1 | Step 2 | Step 3 |
| --- | --- | --- | --- | --- |
| Simulation | 111 | 127 | 24 | 14.7 |
| Scene: placing, sorting and clipping the world's objects, and recording them | 132 | 69 | 26 | 22.7 |
| Drawing the world's polygons: on the CPU in the trial, handing them to the RSP since | 155 | 26 | 21 | 13.2 |
| Finishing the frame on the RDP: the panel around the views, and the gunsight | | 7 | 2 | 1.9 |
| Cockpit: the panel's instruments; in the trial, the panel, and the frame turned to colours | 77 | 3 | 3 | 2.2 |
| Shadows: the palette's shades for them, worked out though there are none until step 3 | 0 | 1 | 1 | 0.3 |
| Copy to the display, and the text over it | 25 | 1 | 1 | 0.6 |

On the runway the parts are, in step 1, step 2 and step 3: the simulation 120,
17 and 11.1, the scene 63, 20 and 18.2, drawing 24, 18 and 12.2, finishing 7,
1.5 and 1.4, and the cockpit 2, 1.4 and 1.4. The busiest view is the landing's
slowest second, so its parts are the landing's.

A frame moves the game on by the time it took, but by at most 0.1 s, as on the
PC. In step 1 a frame took more than twice that, so the game ran at less than
half its real speed, in slow motion: the landing's 32 seconds took about 73.
Now every frame takes less than 0.1 s, the slowest 85 ms in step 2 and 62 in
step 3, so the game runs at
its real speed, and the landing takes its 32 seconds. Because of that, the
simulation's milliseconds a frame are its steps' times the steps a frame
holds: it takes about 5 ms for each of its steps of 1/60 s, against 21 in step
1, and a frame holds four to six of them, the last a part step: a 79 ms frame
holds five. In step 3 a step takes about 4.4 ms, and a 56 ms frame holds three
and a third. At 20 frames a second, three steps a frame would take about 13 ms.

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

There are no N64-only cuts: nothing the N64 draws changed (below), and nothing
the PC computes or draws.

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
emulator's log at nine of its frames: the runway at its 15th frame, and the
landing at its 40th, 80th, 120th, 160th, 200th, 240th, 280th and 300th. Every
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
256 KB, of which it uses at most 107 KB. A flight uses 1,888 KB of the heap
once it has started, and 5,384 KB of its 6,226 KB as the benchmark's landing
ends. Step 3's ground cells take 80 KB of that, and its kept lines of text up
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

- **Speed, first**: [the next step](#what-the-next-step-needs).
- **Memory**: the Expansion Pak, or the renderer's buffers made at the frame's
  size (above).
- **Missions and campaigns**: the front end's pages are keyboard pages;
  they'd need a controller's way through them, and the campaign's saves would
  go to the cartridge's save memory or a Controller Pak.
- **COBWORKS**: its files are already on the cartridge; it is busier than White
  Sands, so slower.
- **Menus**: the front end drawn at 320x240, or at 640x480 interlaced.
- **Sound**: the music converted at build time to libdragon's formats (wav64
  or xm64), not decoded as Ogg Vorbis, and the effects through libdragon's
  mixer.
- **Real hardware**: a flash cartridge on a console, to check the rates
  against ares.

## What the next step needs

20 frames a second is 50 ms a frame. On the runway a frame now takes 45 ms;
over the airfield 56, and its slowest second 58, at 17.2 frames a second. For
that second to make 20, the landing's mean must come to about 48 ms. The
simulation's steps grow with the frame, so each millisecond taken from the
rest takes about 1.35 from the frame: about 6 ms from the scene, drawing and
the rest. What is left is spread thin, in the profile ROM's samples:

- **Drawing, 13.2 ms**: reading each polygon's corners from the recording,
  which has left the data cache by then, about 1.6 ms; working out each
  corner's quarter pixel and depth about 1.3; clipping, the planes and
  projecting, in doubles, the rest. A microcode for the RSP that took the
  recording's corners in floats and projected, clipped and set them up itself
  would move most of the arithmetic off the CPU, though the CPU would still
  read the recording and write each corner to the RSP's queue; the owner has
  allowed it to move edges and depth ties by about a pixel on the N64.
- **The scene, 22.7 ms**: choosing the ground dots about 3.5 ms, mostly reading
  the cell cache; turning points into the view about 3.5; recording the shapes
  about 2.5, mostly writing back the recording's lines; placing, sorting and
  colouring the objects and putting back the panel's blocks the rest.
- **The simulation, 4.4 ms a step**: the collision search, the actors' census
  of their neighbourhood (each forcefield counts every object each step) and
  the scenery's update each go through every object, each in lines of memory of
  its own.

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

CI's `n64 / ROMs` job builds the first three ROMs on every pull request and
keeps them for a week, as `corncob-redux-n64`. The profile ROM, which flies the
benchmark sampling where its time goes, is built only when wanted: run it in
ares, and give its log to
`N64_INST=~/libdragon ports/n64/tools/profile.py LOG ports/n64/build/corncob-profile.elf`.

## How it is made

- **Video**: libdragon's display, 320x240, 16 bits a pixel, three buffers, and
  a 16-bit depth buffer. The game's renderer records each frame's world as it
  does for the PC's GPU renderer, and hands the recording to the N64's own
  backend, [rdp_backend.cpp](src/rdp_backend.cpp), through the same
  `world_backend`. The backend draws it with libdragon's rdpq, as triangles
  the RSP sets up and the RDP fills (a polygon's fan through the game's own
  RSP commands, [rsp_corncob.S](src/rsp_corncob.S)), flat coloured and depth tested, as the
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
  quarter pixel, so that shapes in one plane agree (a face that animation has
  bent takes a plane for each of its triangles). The RSP takes 15 bits of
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
