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

The ROM starts as a free flight starts on the PC: the pilot boards the
aircraft at the White Sands runway start and sits lined up on the runway, the
engine idling.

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
| D-pad | Look around | Look around |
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
   touchdown and rollout, 32 seconds.

Each flight's first 2 seconds are left out. The results stay on the screen,
and go to the emulator's log, until Start: each flight's mean frame rate, its
slowest whole second, the busiest frame's polygons, and the mean milliseconds
of the frame's parts.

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
  game asks for it. A White Sands flight reads three of them, 72 KB in all: the
  original's models, the cockpit and the world. The music isn't on the
  cartridge.
- **Threads**: the N64 has none to share drawing with, so the renderer draws
  on the one thread, as it does on the PC with `--render-threads 1`.
- **C++**: libdragon's newlib makes `int32_t` a `long`; the build makes it an
  `int`, as the PC's is, so that the game's sources compile unchanged.
