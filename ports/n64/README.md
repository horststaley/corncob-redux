# Corncob Redux on the Nintendo 64 (a trial)

GEN-106 tries the game on the Nintendo 64, to see whether a full port would be
worth making. It builds a ROM of free flight in White Sands, from the runway
start through flying around, with the open-source
[libdragon](https://github.com/DragonMinded/libdragon) toolkit, and measures it
in the [ares](https://ares-emu.net) emulator. Missions, COBWORKS, the menus
and sound are left out: see [what a full port would take](#what-a-full-port-would-take).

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
   touchdown and rollout: 32 seconds of game time, which take about 160 at
   the speed the N64 runs it (below).

Each flight's first 2 seconds are left out. The results stay on the screen,
and go to the emulator's log, until Start: each flight's mean frame rate, its
slowest whole second, its mean and busiest frame's polygons, and the mean
milliseconds of the frame's parts.

## Results

Measured in ares v148 on Linux, with the Expansion Pak, by the benchmark ROM.
ares counts the N64's own cycles, so the rates are the console's as ares
models it, however fast the PC running ares is. They haven't been checked on a
real console. Runs differ by a few percent.

| Where | Frame rate | Frame time | Polygons |
| --- | --- | --- | --- |
| On the runway, in the cockpit, the airfield ahead | 2.1 fps | 486 ms | 304 |
| Over the airfield, on the scripted landing past the tower | 2.0 fps | 497 ms mean, 1% low 547 ms | 294 mean |
| The busiest view: the landing's slowest second and busiest frame | 1.8 fps | worst frame 549 ms | 304 |

White Sands has no town; its airfield, with the tower, hangars and fuel
dumps, is its only built-up place, so the landing over it stands for the
town.

Where a frame's 497 ms go over the airfield, by the frame timer's parts:

| Part | ms |
| --- | --- |
| Simulation | 111 |
| Scene: placing, sorting and clipping the world's objects | 131 |
| Drawing the world's polygons | 153 |
| Cockpit: the panel, and the indexed frame turned to colours | 77 |
| Copy to the display | 24 |

A profile (the program counter sampled every millisecond in ares) puts 15%
of the time in clearing memory, mostly the renderer's per-frame buffers: the
640x350 cockpit panel is made anew and redrawn from its mask every frame.
Collision tests take 11% over the airfield, 25% on the runway, and malloc,
free and the interrupt switching around newlib's locks about 9%.

A frame moves the game on by at most 0.1 s, as on the PC, so at two frames a
second the game runs at about a fifth of its real speed, in slow motion. Each
frame's 0.1 s is six of the simulation's steps of 1/60 s, at about 18.5 ms a
step: the simulation alone needs about 1.1 s of the N64's time for each second
of the game's, so even with nothing drawn it couldn't keep up with real time.
At 20 frames a second its three steps a frame would take about 55 ms, more
than the whole 50 ms a frame has, before anything is drawn.

What was turned off or simplified to get these:

- The CPU renderer, drawing at 320x240 rather than the original's 640x350,
  with one thread. The RDP isn't used.
- The original look: none of the modern looks, which the CPU renderer leaves
  off anyway, and the original's 80 ground dots, an eighth of the PC's default.
- A 16-bit display, so the frame's colours lose their low bits.
- No sound or music.
- GCC's `-O2`. `-O3` and `-ffast-math` were no faster, and `-Os` was 8 to 15%
  slower.

### Memory

The ROM needs the Expansion Pak's 8 MB. The program is 1.8 MB, the three
display buffers 450 KB, and the game's thread's stack 256 KB, of which it
uses at most 107 KB. A flight uses 1,136 KB of the heap once it has started,
and at most 4,151 KB of its 6,332 KB.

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

- **Speed, first.** Two frames a second, at a fifth of the game's speed, is
  far from what flying needs. The simulation would have to run at least
  twice as fast just to keep up with real time, and several times faster to
  leave room for drawing: its collision tests would need a faster search,
  keeping the PC's results the same, and its maths, in doubles, fixed point
  or floats. The world's drawing would have to move to the RDP, through the
  renderer's `world_backend`, which the PC's GPU renderer already draws
  through, and the scene's placing and clipping to the RSP or to fixed point.
  The cockpit panel and the frame's last pass would go to the RDP as well.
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

## Building

On Linux x86-64, with `make`, `curl` and `git`:

```sh
ports/n64/install-toolchain.sh ~/libdragon        # once: the toolchain and libdragon, pinned
make -C ports/n64 -j N64_INST=~/libdragon        # corncob.z64
make -C ports/n64 -j N64_INST=~/libdragon corncob-benchmark.z64
```

[install-toolchain.sh](install-toolchain.sh) puts libdragon's prebuilt MIPS
toolchain (GCC 16, which the game's C++26 needs) and libdragon itself, at a
pinned commit of its preview branch, into the one folder named, and nothing
anywhere else. The [Makefile](Makefile) compiles the game's sources as
`CMakeLists.txt` lists them for `corncob_core`, so a source added there is
built here too.

CI's `n64 / ROMs` job builds both ROMs on every pull request and keeps them
for a week, as `corncob-redux-n64`.

## How it is made

- **Video**: libdragon's display, 320x240, 16 bits a pixel, three buffers. The
  game's CPU renderer draws each frame at 320x240, as it draws any size on the
  PC, and the platform layer copies it into the display's buffer. The RDP, the
  N64's graphics hardware, isn't used.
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
