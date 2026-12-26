# Sharp instruments

Sharp instruments redraw the cockpit's gauges at the window's own resolution
instead of enlarging the panel's 640×350 pixels, so that they stay sharp in a
large window or at 4K. The dials of the engine temperature, oil pressure,
compass, pitch, altimeter, airspeed, climb and artificial horizon are drawn as
smooth shapes, with their marks, numerals and letters in a new lettering made
for Redux, in the same places and colours as the panel's; the needles, the
horizon and pitch lines and the stick and rudder marks are drawn as smooth lines
from the same readings, each within half a panel pixel of where the panel draws
it (the pitch needle, which the panel ends on a rounded pixel, within one), and
they light the colour under them just as the panel's needles do. The throttle's
knob is a smooth solid white disc, as the panel draws it, from the same reading
and within half a panel pixel of the panel's. Their edges blend over about a
window pixel. The rest of the panel,
its buttons, lights, radar and rear-view mirror, keeps its original pixels. They
draw on the processor over the finished panel, so they look the same with
either renderer and on the monochrome display. They change only what is drawn.
Toggle them in Options, under Graphics, where they are saved, or with
`--sharp-instruments on`. They start on while the GPU renderer draws, and off with the CPU renderer until you turn them on. The captures below show the panel with them off and on.

## Sharp instrument captures

CI's `sharp-instruments` job captured these at commit fc56068 (run 47934564259)
with `corncob_capture`, once with sharp instruments off and once with
`--sharp-instruments`, from exactly the same frame, with the original renderer.
The GPU renderer's captures of the same frames have the same panel pixel for
pixel: each `-gauges-pair.png` it made was identical to the one here. Each
`-gauges-pair.png` crops the panel's left gauges, off on the left and on on the
right, at the capture's own size; the `-off.png` and `-on.png` are the whole
window.

| Capture | Arguments |
| --- | --- |
| `approach` | `--scene=white-sands-landing --advance=12`: GEN-49's landing, 12 s in, descending with the stick, throttle and needles moving |
| `banked` | `--world=morning --flight --cockpit --pilot=-4150,-7120,250 --attitude=60,-10,-35 --speed=9000 --advance=1.5`: banked and climbing, for the horizon, pitch and climb needles |
| `final` | `--world=white_sands --flight --cockpit --hold --eye=-5100,-80,50 --at=-9400,-80,0 --seed=7`: GEN-21's short-final camera, also used for frame times |
| `monochrome` | `approach`'s arguments with `--monochrome` |
| `modern` | `approach`'s arguments with `--haze --sun-lighting --smooth-edges --glow` |

Every capture was made at `--size=1920x1080` or `--size=3840x2160` with
`--replacement-models=off`.

## How the panel is drawn and scaled

The panel is a 640×350 picture in sixteen colours: `scene_renderer::render`
(`src/graphics/scene.cpp`) fills it from the cockpit mask and the instrument
panel (`src/graphics/instruments.cpp`, a port of the original INST routine)
draws the needles and marks into it with whole-pixel lines. The panel is then
enlarged by a whole number, the largest that fits the window (3 at 1920×1080,
6 at 3840×2160; a fraction only below 640×350), centred at the window's bottom
edge, and copied nearest-pixel around the 3D views, on the processor, with
either renderer.

With sharp instruments on, the instrument panel works out the same readings but
leaves the needles out of the 640×350 picture; `sharp_instruments`
(`src/graphics/sharp_instruments.cpp`) then draws the dials once for each
window size and, each frame, the needles over the enlarged panel, as shapes
measured in the window's own pixels with their edges blended over about one.
It mixes the panel's sixteen colours rather than drawing new ones, so the
monochrome display and colour cycling apply to it as to the rest of the panel.

## Numbers from that run

Off and on differ only below the 3D view (11,273 pixels at 1920×1080 and
37,082 at 3840×2160 in `approach`), and 97–99% of the on gauge pixels are
exactly one of the panel's colours, the rest being blends along edges. Across
all 960 frames of GEN-49's landing, with either renderer, every needle and mark
was within 0.5 panel pixels of where the panel draws it off, and the pitch
needle within 0.99. Off, 420 CPU captures, 12 GPU captures and the 120-frame
landing matched the base commit pixel for pixel.

| Size | Renderer | Off mean | On mean | Difference |
| --- | --- | ---: | ---: | ---: |
| 1920×1080 | CPU | 1.63 ms | 2.22 ms | +0.59 ms |
| 1920×1080 | GPU (llvmpipe) | 5.88 ms | 6.48 ms | +0.60 ms |
| 3840×2160 | CPU | 5.12 ms | 7.43 ms | +2.30 ms |
| 3840×2160 | GPU (llvmpipe) | 22.54 ms | 24.96 ms | +2.42 ms |

These are the `final` camera's frame times on CI's 4-core runner, median of
five alternating rounds of 100 frames. CI has no graphics card: its GPU
renderer is Mesa's software OpenGL, so nothing here was seen on real graphics
hardware. Sharp instruments draw on the processor with either renderer, so
their cost does not depend on the card.
