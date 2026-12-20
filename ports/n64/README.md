# Corncob Redux on the Nintendo 64

GEN-106 tried the game on the Nintendo 64, to see whether a port would be
worth making, and GEN-109 is making it run at 20 frames a second. The ROM is
free flight in White Sands, from the runway start through flying around,
built with the open-source
[libdragon](https://github.com/DragonMinded/libdragon) toolkit and measured in
the [ares](https://ares-emu.net) emulator. Missions, COBWORKS, the menus and
sound are left out: see [what a full port would take](#what-a-full-port-would-take).

GEN-109's first step, here, draws the world, the cockpit panel and the frame's
last pass on the N64's graphics hardware, the RSP and RDP, rather than in the
game's CPU renderer. The next makes the simulation and the scene fast enough
for 20 frames a second: see [what the next step needs](#what-the-next-step-needs).

The ROM runs the game's own code, the same sources the PC and Mac builds
compile, with a platform layer of its own in [src/](src) in place of the PC's
window, keyboard and files. The PC and Mac builds don't use anything here, and
nothing here changes them.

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
   touchdown and rollout: 32 seconds of game time, which take about 75 at
   the speed the N64 runs it (below).

Each flight's first 2 seconds are left out. The results stay on the screen,
and go to the emulator's log, until Start: each flight's mean frame rate, its
slowest whole second, its mean and busiest frame's polygons, and the mean
milliseconds of the frame's parts.

## Results

Measured in ares v148 on Linux, with the Expansion Pak, by the benchmark ROM,
before (the GEN-106 trial's ROM, drawing on the CPU) and after (drawing on the
RDP), in the same build of ares. ares counts the N64's own cycles, so the
rates are the console's as ares models it, however fast the PC running ares
is; but it doesn't model how long the RDP takes to draw (below). They haven't
been checked on a real console. Two runs of one ROM give the same figures, but
builds that differ only in how they draw differ by a few percent in every part,
the simulation's too, as the code falls differently in the processor's caches.

| Where | Before | After | Polygons |
| --- | --- | --- | --- |
| On the runway, in the cockpit, the airfield ahead | 2.05 fps, 487 ms | 4.57 fps, 219 ms | 304 |
| Over the airfield, on the scripted landing past the tower | 2.00 fps, 500 ms mean, 1% low 564 ms | 4.27 fps, 234 ms mean, 1% low 249 ms | 294 mean |
| The busiest view: the landing's slowest second and busiest frame | 1.78 fps, worst frame 569 ms | 4.12 fps, worst frame 249 ms | 304 |

White Sands has no town; its airfield, with the tower, hangars and fuel
dumps, is its only built-up place, so the landing over it stands for the
town.

Where a frame's time goes over the airfield, by the frame timer's parts, in
milliseconds:

| Part | Before | After |
| --- | --- | --- |
| Simulation | 111 | 127 |
| Scene: placing, sorting and clipping the world's objects, and recording them | 132 | 69 |
| Drawing the world's polygons: on the CPU before, handing them to the RSP after | 155 | 26 |
| Finishing the frame on the RDP: the panel around the views, and the gunsight | | 7 |
| Cockpit: the panel's instruments; before, the panel, and the frame turned to colours | 77 | 3 |
| Shadows: after, the palette's shades for them, worked out though there are none | 0 | 1 |
| Copy to the display, and the text over it | 25 | 1 |

The simulation's code is the same before and after, but takes 127 ms a frame
over the airfield after, against 111 before, and between 125 and 131 in builds
of this step that changed only the drawing; on the runway it takes 120 before
and after.

A frame moves the game on by at most 0.1 s, as on the PC, so at four frames a
second the game still runs at less than half its real speed, in slow motion.
Each frame's 0.1 s is six of the simulation's steps of 1/60 s, at about 20 ms
a step: the simulation alone needs about 1.2 s of the N64's time for each
second of the game's, so even with nothing drawn it couldn't keep up with real
time. At 20 frames a second its three steps a frame would take about 60 ms,
more than the whole 50 ms a frame has, before anything is drawn.

The RDP finishes each frame about 0.2 ms after the CPU hands it the last of
it, by libdragon's own report, but ares draws the RDP's work as soon as it is
handed over rather than taking the console's time over it. The frame is about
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
landing at its 40th, 80th, 120th, 160th, 200th, 240th, 280th and 300th. The
trial's ROM, given the same, writes the same moments, since every frame moves
the game on by the same 0.1 s in both.

Compared pixel by pixel, below the frame rate's text in the top 24 rows, the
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
256 KB, of which it uses at most 107 KB. A flight uses 1,806 KB of the heap
once it has started, and at most 5,141 KB of its 6,242 KB.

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

20 frames a second is 50 ms a frame. Over the airfield a frame now takes
234 ms, of which:

- **The simulation, 127 ms**, is the most, and is over the whole frame by
  itself. At 20 frames a second a frame is three of its steps rather than six,
  about 60 ms as it is, so it must run at least a third faster before anything
  is drawn, and two or three times faster to leave room for it. In the trial's
  profile, collision tests were 11% of the time over the airfield and 25% on
  the runway: they need a faster search, keeping the PC's results the same.
  Its maths is in doubles, which the N64's processor does slowly.
- **The scene, 69 ms**: placing, sorting and clipping the world's objects in
  doubles, and recording each shape, with memory allocated for each. It must
  come to about 10 ms: fixed point or floats, and no allocation per shape.
- **Drawing, 26 ms**: clipping each polygon to the view and working out its
  plane on the CPU, about 4 ms, and libdragon's handing of each triangle to the
  RSP, about 7 ms; the ground dots and lines the rest. A microcode for the RSP
  that takes the scene's polygons as they are and projects, clips and sets
  them up itself would take most of it off the CPU.
- **Finishing, 7 ms, and the panel's instruments, 3 ms**: the panel's image is
  remade on the CPU for every frame, at 320x240 from the 640x350 original, to
  be copied in; made once, with only the instruments redrawn, it would cost
  next to nothing.

Together the last three need to come to about 15 ms, leaving the simulation
about 35.

## Building

On Linux x86-64, with `make`, `curl` and `git`:

```sh
ports/n64/install-toolchain.sh ~/libdragon        # once: the toolchain and libdragon, pinned
make -C ports/n64 -j N64_INST=~/libdragon        # corncob.z64
make -C ports/n64 -j N64_INST=~/libdragon corncob-benchmark.z64
make -C ports/n64 -j N64_INST=~/libdragon corncob-stills.z64
```

[install-toolchain.sh](install-toolchain.sh) puts libdragon's prebuilt MIPS
toolchain (GCC 16, which the game's C++26 needs) and libdragon itself, at a
pinned commit of its preview branch, into the one folder named, and nothing
anywhere else. The [Makefile](Makefile) compiles the game's sources as
`CMakeLists.txt` lists them for `corncob_core`, so a source added there is
built here too.

CI's `n64 / ROMs` job builds the three ROMs on every pull request and keeps
them for a week, as `corncob-redux-n64`.

## How it is made

- **Video**: libdragon's display, 320x240, 16 bits a pixel, three buffers, and
  a 16-bit depth buffer. The game's renderer records each frame's world as it
  does for the PC's GPU renderer, and hands the recording to the N64's own
  backend, [rdp_backend.cpp](src/rdp_backend.cpp), through the same
  `world_backend`. The backend draws it with libdragon's rdpq, as triangles
  the RSP sets up and the RDP fills, flat coloured and depth tested, as the
  CPU renderer draws each command: the sky and ground split at the horizon,
  polygons, lines as thin ribbons, ground dots as squares, discs as fans (or,
  over 16 pixels in radius, one span a row inside the view), and the stars
  without depth. A stippled colour lights half its pixels by chance,
  as the CPU renderer's does, through the RDP's comparison of a half alpha
  with noise. Then it draws the cockpit around the views and the gunsight over
  them, so that the CPU no longer turns the frame into colours or copies it to
  the display. The renderer now works the panel's pixels out from the cockpit's
  mask once rather than every frame, but still copies them for each frame's
  instruments, and the backend still remakes the panel's image at 320x240 on
  the CPU for each frame (see [what the next step needs](#what-the-next-step-needs)).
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
