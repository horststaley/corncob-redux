# Frame times

Two developer tools measure how long the game takes to show each frame in
flight, and where that time goes. Both are off unless asked for, and neither
changes the picture, the flight or anything saved.

- **Alt+F** in flight (Option+F on a Mac) shows the times over the top left of
  the window: the last second's mean frame time and frame rate, its 1% low,
  slowest frame and frames over 33 ms, each part's mean, and a graph of the last
  240 frames with lines at 1/60 and 1/30 of a second. Alt+F again hides them.
- **`--frame-times FILE`** writes every flight frame to `FILE`, part by part,
  and a summary when the game closes, which it also prints. Menus' frames are
  not timed.

`--scene white-sands-landing` flies a fixed flight by itself: the White Sands
landing that `corncob_capture --scene` draws (see
[the screenshot tool's page](capture.md#frame-sequences-and-the-white-sands-landing)),
from 1.5 km out, past the tower, to the touchdown and rollout, then closes the
game after 32 seconds of flight. It flies in whole 1/60 s updates of game time,
so every run flies exactly the same path whatever the frame rate, and it leaves
the pilot's career, theatres and settings as they were. While it flies, only
two keys reach the game: Alt+F, for the readout, and Escape, which ends the
flight early and closes the game, keeping the log so far. No other key, the
mouse or switching to another window opens a menu or changes anything.

`--scene cobworks-aisle` flies the same way down the main aisle of COBWORKS,
the GEN-94 store, for 31 seconds (see
[docs/cobworks](cobworks/README.md#the-scripted-flight)), and
`--scene snowmall-walk` down the long walk of Stanfrost Shopping Center, in falling snow,
for 19 seconds (see [docs/snowmall](snowmall/README.md#the-scripted-flight)).

## The parts of a frame

Each frame is split into these parts, in this order; they add up to the frame.

| Part | What it times |
| --- | --- |
| input | Window events, the menus' bookkeeping, choosing the renderer and reading the controls. |
| simulation | The game's updates for the time since the last frame. |
| other | Sound, messages and the rest, up to drawing. |
| scene | Preparing the 3D views and recording what they draw, and the clouds, dust and smoke. |
| geometry | GPU renderer only: turning that recording, and the clouds, dust and smoke, into the graphics card's vertices. |
| draw | Drawing the views: on the processor's threads, or the GPU renderer's commands to the graphics card. |
| readback | GPU renderer only. Presenting directly, as by default, nothing is read back: it is handing the card the frame's finishing, the shadows' pixels and the cockpit's changed rows, which it does without waiting. With `--direct-present off`, it is waiting for the graphics card to finish the views and reading them back, with depth, colours and glow where the looks need them; read back a frame late, with `--deferred-readback on` as well, it is the last frame's views, read back just before this frame's are drawn over them, by when the card has had longer to finish them. |
| shadows | Aircraft and building shadows, cast on the processor; presenting directly, the card darkens them. |
| glow | Glow, spread on the processor; presenting directly, the card spreads it, and this is only its curve worked out. |
| cockpit | The gunsight, the cockpit panel and instruments, and the frame's last colours. |
| copy | Copying the finished frame on its way to the window; nothing, when it is shown from the card. |
| overlay | Drawing the Alt+F readout, while it shows. |
| upload | Handing the frame to the window's OpenGL as a texture and drawing it, or drawing it from the card. |
| swap | Swapping the window's buffers, which may wait for the display, and, presenting directly, for the card to catch up. |
| wait | Waiting for input events until the frame's time on a schedule of 60 frames a second is up. |

The schedule makes up a wait that overslept by up to 2 ms with a shorter wait
before the next frame. A frame later than that starts the schedule afresh from
its end instead: making it up would start the frames after it one after the
other, and the second of two frames swapped within one refresh of the display
waits in the swap for the next refresh.

## The log

A log, shortened, with made-up numbers to show the format:

```
# corncob-frame-times 1
# renderer gpu (Apple M3, OpenGL 4.1 Metal - 91.7), scene white-sands-landing, render threads auto, direct present on, deferred readback off, looks: runway-detail on haze on ...
frame,start_s,width,height,renderer,total_ms,input_ms,simulation_ms,other_ms,scene_ms,geometry_ms,draw_ms,readback_ms,shadows_ms,glow_ms,cockpit_ms,copy_ms,overlay_ms,upload_ms,swap_ms,wait_ms
0,0.000000,2560,1440,gpu,48.213,31.007,0.000,...
...
# summary: 2093 frames after the first 1 s
# mean: 15.20 ms (65.8 fps)
# 1% low: 24.31 ms (41.1 fps)
# 0.1% low: 33.02 ms (30.3 fps)
# worst: 35.84 ms
# over 33 ms: 2 (0.10%)
# mean parts (ms): input 0.120 simulation 0.410 ...
```

Lines starting with `#` are comments: the format's version, the renderer, its
graphics card, the scene, the render threads, whether the GPU renderer
presents each frame from the card, and else whether it reads each frame back a
frame late, and each modern look as the first
frame drew them, and at the end the summary. Then one comma-separated line a
frame: its number, when it began in seconds after the first, the 3D view's size
in pixels, the renderer that drew it (`gpu`, or `cpu` when the CPU drew it,
falling back), its total and each part in milliseconds.

The summary leaves out the first second, while the renderer starts up. Its
mean is the frames' mean time; the 1% and 0.1% lows are the mean time of the
slowest 1% and 0.1% of frames (at least one frame each), with the frame rates
those times make; then the slowest frame, and the frames over 33 ms, which
show at under 30 frames a second, as stutters.
`tools/check_frame_times.py` checks a log against this format and its summary
against its frames.

## Measuring on your computer

This is for comparing the renderers on the computer you play on: the same
flight drawn by the CPU, and by the GPU with every look off and with every
look on, presented from the card, as by default, and read back for the
processor to finish, at once and a frame late. Use the package from the newest successful run of this change's pull
request, or of `master` once it is there (see
[Getting it](../README.md#getting-it)), unpacked as the README says. On a Mac, in
Terminal, in the folder holding the `corncob` folder (or, with `Corncob.app` moved
to Applications, with `/Applications/Corncob.app` in place of `./corncob/Corncob.app`
below):

```sh
off=(--runway-detail off --haze off --sun-lighting off --smooth-edges off --glow off --living-people off --aircraft-shadows off --building-shadows off --sharp-instruments off --clouds off --time-of-day-skies off --prop-vapour off --dust-smoke off --ground-texture off --replacement-models off)
on=(--runway-detail on --haze on --sun-lighting on --smooth-edges on --glow on --living-people on --aircraft-shadows on --building-shadows on --sharp-instruments on --clouds on --time-of-day-skies on --prop-vapour on --dust-smoke on --ground-texture on --replacement-models on)
mkdir -p frame-times
./corncob/Corncob.app/Contents/MacOS/Corncob --scene white-sands-landing --frame-times frame-times/cpu-looks-off.csv --renderer cpu "${off[@]}"
./corncob/Corncob.app/Contents/MacOS/Corncob --scene white-sands-landing --frame-times frame-times/cpu-looks-on.csv --renderer cpu "${on[@]}"
./corncob/Corncob.app/Contents/MacOS/Corncob --scene white-sands-landing --frame-times frame-times/gpu-looks-off.csv --renderer gpu "${off[@]}"
./corncob/Corncob.app/Contents/MacOS/Corncob --scene white-sands-landing --frame-times frame-times/gpu-looks-on.csv --renderer gpu "${on[@]}"
./corncob/Corncob.app/Contents/MacOS/Corncob --scene white-sands-landing --frame-times frame-times/gpu-looks-on-readback.csv --renderer gpu "${on[@]}" --direct-present off
./corncob/Corncob.app/Contents/MacOS/Corncob --scene white-sands-landing --frame-times frame-times/gpu-looks-on-late.csv --renderer gpu "${on[@]}" --direct-present off --deferred-readback on
system_profiler SPDisplaysDataType | grep -E 'Chipset|Resolution|Refresh' > frame-times/display.txt
zip -r frame-times.zip frame-times
```

Each line opens the game, flies the landing for about 35 seconds and closes
it. The game opens as you last left it, fullscreen or in a window: leave it at
the size you play at, and add `--fullscreen` to each line if you play
fullscreen but last left it in a window. To compare two builds, or two
computers, at one size instead, add `--windowed --resolution 1920x1080 --scale 1`
to each line: each frame is drawn at 1920x1080, in a window of that size
(in points, on a Mac). While it flies, keep the game's
window in front and uncovered, as when you play, and close other busy
programs first. The `system_profiler` line, for Macs alone, notes the
display's resolution and refresh rate, and nothing else about it.

Send `frame-times.zip` back by attaching it to the Linear issue or to a
comment on the pull request. On Linux the same lines work, but for
`system_profiler`; on Windows, run
`corncob\corncob.exe` with the same options in PowerShell, with the flags
written out in place of `"${off[@]}"` and `"${on[@]}"`. The flags are kept
as lists, which both of the Mac's shells, zsh and bash, pass on one by one.
