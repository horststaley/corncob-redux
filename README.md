# Corncob Redux

The **Lost Engines Project**'s enhanced native version of **Corncob 3D** and
**The Other Worlds Campaign**. Fly, land anywhere, explore on foot, plant bombs,
steal planes and remotely control your aircraft in this wonderfully strange
alien-invasion game.

Redux builds on our [faithful C++ reconstruction](https://github.com/Lost-Engines/corncob-cpp).
All artwork, worlds, music and sound effects are embedded; no DOS installation
or separate game files are required.

## What's improved

- The 3D view renders at your window's resolution, with adjustable field of view.
  Model proportions stay consistent on modern displays.
  Original cockpit artwork stays crisp with nearest-neighbour scaling. Live
  movement updates on each frame, with consistent game speed across frame rates.
  The gunsight scales with resolution and has an adjustable size.
- Unlimited draw distance by default, with full-detail models and depth testing
  that fixes the tower door showing through walls and other overlapping objects.
- WASD movement and mouse look outside the aircraft; Space jumps and Q opens the
  parachute. Stepping out places you just behind the wing. Keyboard and mouse
  bindings are configurable in the menu.
- F7 follows behind your aircraft or on-foot character; F6 returns to the cockpit
  or first-person view. Both keys can be rebound. The cockpit's rear display
  now acts as a mirror.
- Separate, saved music and sound-effects volumes. Alt+Enter switches fullscreen
  and restores the previous window size when returning.
- Adjustable ground detail and field range give a clearer sense of movement,
  with coverage close by and detail that stays visible at aircraft altitude.
  Nearby dots and lines scale with resolution, becoming fine single-pixel details
  in the distance.
- Hold T for tenfold fast-forward while flying or walking. Enemies, projectiles
  and production keep pace, and distant enemies remain active.
- Lingering bomb craters no longer damage the player or their aircraft. Explosions
  and debris still do.
- Mousewheel scrolling in menus, documentation and tower briefings.
- Reviewed manuals with corrected spelling, updated controls and more complete key
  descriptions. PDF export includes clickable contents and chapter bookmarks.

Press **Escape** or **P** during play for the pause menu and options, or **F4** for
current control bindings. Changes in the options menu save automatically.
Losing window focus releases the mouse and pauses play.

## Build and run

[Download the latest builds](https://github.com/Lost-Engines/corncob-redux/releases/latest)
for Linux x86-64, Windows x86-64 and macOS Apple Silicon. Extract the archive and
run `corncob` (`corncob.exe` on Windows).

Requires CMake 3.30+, a C++26 compiler (such as GCC 16), Boost 1.85+ with
Program_options, and OpenGL and window-system development headers.

```sh
cmake -B build-rel -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build-rel --parallel
./build-rel/corncob
```

`Release` is also supported. On Windows with a multi-configuration generator,
select the desired configuration when building and running. For other build
options and dependencies, see [Corncob C++](https://github.com/Lost-Engines/corncob-cpp#build-and-run).
Tests are off by default; enable `-DBUILD_TESTING=ON` when developing.

## Display and controls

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
| `--ground-detail 8` | Ground-point count relative to DOS; default 8, zero disables it. |
| `--ground-detail-range 8` | Ground-field spread relative to DOS; default 8, use 1 for the original range. |
| `--runway-detail on\|off` | Add pavement joints, side stripes and edge lines to runways; default off, or on while the GPU draws. |
| `--haze on\|off` | Draw the 3D view in full colour with distance haze and a sky gradient; default off, or on while the GPU draws. |
| `--sun-lighting on\|off` | Shade each polygon face by the sun; default off, or on while the GPU draws. |
| `--smooth-edges on\|off` | Smooth the edges of polygons, lines and discs in the 3D view; default off, or on while the GPU draws. |
| `--glow on\|off` | A soft glow around the sun, explosions, flames and lights in the 3D view; default off, or on while the GPU draws. |
| `--living-people on\|off` | Draw the ground crew and the pilot on foot as solid figures that walk, turn and wave; default off, or on while the GPU draws. |
| `--render-threads auto\|N` | Threads drawing each 3D frame, from 1 to 64; default auto, the machine's cores up to 8, fewer at small resolutions. |
| `--renderer cpu\|gpu` | Draw the 3D views on the processor or with OpenGL 3.3 on the graphics card, which turns every modern look on unless turned off; default cpu. |
| `--aircraft-shadows on\|off` | Cast aircraft, vehicle and walker shadows on the ground; default off, or on while the GPU draws. |
| `--sharp-instruments on\|off` | Draw the cockpit's gauges sharp at the window's resolution instead of enlarging their pixels; default off, or on while the GPU draws. |
| `--replacement-models on\|off` | Let the GPU renderer draw its more detailed White Sands objects and aircraft; default on. |
| `--mouse-sensitivity 24` | Walking mouse sensitivity, from 1 to 200; default 24. |
| `--joystick auto\|none\|N` | Automatically select a joystick, use keyboard only, or select a device index. |
| `--skip-intro` | Open the main menu immediately. |
| `--slalom` | Play the recovered experimental flying course. |
| `--save-dir PATH` | Choose the directory for careers, settings and exported manuals. |

Use `--help` for all options, including world selection and alternate colour
modes. Command-line options override saved display settings for that run.

A wider ground-detail range adds more distant coverage while retaining nearby
dots. Increase `--ground-detail` for a denser field. Both settings are
available in Options and controls and save automatically when changed there.

Runway detail draws pavement joints on nearby runway surfaces, a white side
stripe just inside each long edge and an edge line just outside it, in black or
white, whichever contrasts with the ground. Stripes and edge lines widen with
distance to stay at least a pixel wide, unless seen almost edge-on. It changes
only what is drawn: runway size, landing and collisions are unaffected. Toggle
it in Options and controls, where it is saved, or with `--runway-detail on`.

Haze and sky gradient draws the 3D view in full colour instead of sixteen
colours. Scenery stays clear nearby; further off, it and the ground fade into
the colour of the air at the horizon, and the sky shades from that colour up to
a deeper one overhead, following the aircraft's bank and pitch and the rear-view
mirror. Each world's air comes from its own sky, sun and atmosphere: pale by
day, warmed by a low sun at dusk and dark at night, and it thickens nearer in a
deeper atmosphere. Fades, colour cycling and the monochrome display still apply;
the cockpit panel, the map and the menus are unchanged. It changes only what is
drawn. Toggle it in Options and controls, where it is saved, or with `--haze
on`.

Sun lighting shades each face of the aircraft, buildings and other models by
how it turns towards the world's sun, so that models show their shape instead
of a flat silhouette. Each face is one shade, for a low-poly look. Level
surfaces such as runways and the ground keep their colour, faces turned to the
sun brighten and faces turned away darken without going black, and markings
painted on a surface are lit as that surface. A low sun warms the lit faces; at
night a weaker moonlight only darkens faces turned away, so night stays night.
Lines, dots, discs and billboards such as the sun, stars and the ground crew's
faces are not lit. It works with haze on or off: with haze off, the sky and
ground keep their flat colours and only the faces change, while the monochrome
display shows shades of grey, as it does with haze. It changes only what is
drawn. Toggle it in Options and controls, where it is saved, or with
`--sun-lighting on`.

Smooth edges anti-aliases the 3D view: polygon, line and disc edges blend into
what lies behind them over about a pixel, instead of showing stair-steps, and
thin distant geometry stays continuous rather than breaking up as the view
moves. It only adds that blend around each shape: the pixels the sixteen-colour
renderer gives a shape keep their colour, so small distant aircraft stay at
least as visible as before, and ground dots, model points, stars, the gunsight,
the cockpit panel, the map and the menus stay crisp. With sun lighting on, each
face's edge blends its lit colour. It works with haze on or off, as sun
lighting does. It changes only what is drawn. Toggle it in Options and
controls, where it is saved, or with `--smooth-edges on`.

Glow around lights adds a soft glow around the sun and moon, explosions and
their burning fragments, burning wrecks, missile exhaust and burning debris,
the radar dish's and the generator orbs' blinking lamps, and the countryside's
yellow ground lights at night. What glows is chosen by what it is, not by how
bright it looks, so white aircraft, runway markings and buildings never glow.
The glow is subtle by day, stronger as the sun sets and strongest at night;
anything in front of a light hides its glow at the source, with haze on
distant lights fade into it, and the glow only ever brightens, so aircraft and
enemies stay in view and night stays dark. The original airfields have no
lights of their own, so none glow there. It stays within each view, the
rear-view mirror included, and leaves the cockpit panel, instruments, gunsight,
map and menus unchanged. It works with haze on or off, as sun lighting and
smooth edges do, and with both of them. It changes only what is drawn. Toggle
it in Options and controls, where it is saved, or with `--glow on`.

Living people draws the ground crew and the pilot on foot as solid jointed
figures, built from the crew's own outline and colours, instead of flat cards.
In the chase view the pilot walks with a stride matched to how far they really
move, at either walking speed, and stands still when they stop; they tuck up
when they jump, spread out when they fall, and hold the risers under a
parachute canopy that swings as the parachute does. Ground crew turn smoothly to
face you as you come near, on foot or in an aircraft, raise a hand as they do
when you reach them on foot, and near a runway wave an approaching aircraft in;
each sways slightly on their own. With sun lighting on, their bodies take the
sun and their heads read as round. Crew who have been shot, the map and
everything else are drawn as before. It changes only how people look, never
what they do: where they are, what they touch, and missions and recordings are
unchanged. It works with every other look, in colour or monochrome. Toggle it
in Options and controls, where it is saved, or with `--living-people on`.

The 3D view is drawn on several of the computer's cores at once, which keeps
high resolutions such as 4K smooth. Each core draws its own strips of the
frame's rows. Every frame is exactly the same picture, pixel for pixel, however
many threads draw it, including the stippled colours' pattern, and the
simulation is untouched. `--render-threads auto` uses the machine's cores, up to
eight, and fewer at small resolutions, where one thread draws a frame faster
than several can share it; `--render-threads 1` draws on the main thread alone,
as before. The setting lasts for that run and is not saved.

The GPU renderer is the first step of an optional renderer that draws the 3D
views, ahead and in the rear-view mirror, with OpenGL 3.3 (4.1 on macOS) on the
graphics card, from the same world, models and camera as the original
renderer, with a real depth buffer and no far plane. It draws the original
sixteen colours, fades and colour cycling, and the runway detail, and, when
they are on, haze and the sky gradient, sun lighting, with haze or without
it, smooth edges, glow, aircraft shadows and living people, as the original
renderer draws them; the cockpit panel, instruments and gunsight are drawn
over it exactly as before. Smooth edges blend each edge's fringe, found by the
original renderer's own code, in linear light, and glow spreads on the
processor from the lights the graphics card marks, as it does from the
original renderer's. Aircraft shadows are cast on the processor, by the
original renderer's own code, onto the depth and colours the graphics card
hands back with the frame, so they cover the same pixels. It draws
in a hidden window of its own and hands each finished frame to the game's
window, which is unchanged. If no OpenGL 3.3 context can be made, or drawing
fails, the original renderer draws instead and the game says why: Options shows
"GPU unavailable, using CPU". The map and the monochrome display keep the
original renderer. It changes only what is drawn. It has been tested only with Mesa's software OpenGL
(llvmpipe), in CI and in development: none of its looks has been seen on a
real graphics card, whose rounding may move a few edge pixels, and its frame
times say nothing about one. Choose it in Options and controls,
where it is saved and takes effect at once, or with `--renderer gpu`. While
it draws, every modern look starts on: runway detail, haze and the sky
gradient, sun lighting, smooth edges, glow, living people, aircraft shadows,
sharp instruments and the replacement models. A look you turn off in Options and controls stays off,
and one you turn on stays on with either renderer, saved as your choice; a flag
such as `--glow off` chooses for that run. Options shows a look the GPU turns
on by itself as "On (GPU default)". Settings saved before this keep each look saved as on, while one
saved as off counts as never chosen, since they saved every look whether you
chose it or not; replacement models saved as off, which were on by default,
stay off. With the CPU renderer, looks you never chose stay off, as
before; so they do when the GPU renderer cannot draw, and on the monochrome
display, which it never draws, so that falling back is no slower than choosing
the CPU. The
White Sands landing flown with each renderer, side by side, is described in
[docs/capture.md](docs/capture.md#frame-sequences-and-the-white-sands-landing).
Aircraft shadows flatten aircraft, ground vehicles and people on foot, you
among them, onto the ground, runway or platform below, along the theatre's
sunlight. Scenery in front hides them, and they fade with height, to nothing
150 metres up, so they show how high you are and when you will touch down.
In sixteen colours they are dark grey, or black on dark ground, and on black
a sparse dark-grey stipple, so they show only faintly on black runways. In full
colour, with haze, sun lighting, smooth edges or glow on, they darken the
ground's own colour, translucently, and lift black only slightly; with haze
they fade into it far off, with sun lighting shadowed ground keeps only the
ambient light, as a face turned away from the sun does, and with smooth edges
their outlines blend into the ground over about a pixel. With living people on,
people cast the shadows of their moving figures. There are none at night or
with the sun on the horizon. Both renderers draw them, the GPU renderer on
its replacement models too. They change only what is drawn. Toggle them in Options and controls, where they are
saved, or with `--aircraft-shadows on`.

The GPU renderer also draws replacement models, made for Redux, in place of
the original ones of White Sands and its aircraft: the control tower, with
floors of windows, a control room and a mast on its roof, and its doorway,
with doors, a frame and a canopy; the aircraft, with a rounded fuselage, a
canopy, a spinner and exhausts, and the experimental aircraft; the runway
ends, whose yellow bars become piano keys behind a bar across the end; the
generator orbs' bases and the radar's base, in tiers with vents and a door;
the radar dish, curved, with a rim, ribs and a feed; the platform, the magenta
block by the runway; the survey markers and the rescue van. Each keeps the original's shape and colours,
and is drawn only in place of the original model it names: damaged aircraft,
burning wrecks and every other model stay the original. Collisions and the rest
of the game use the original models. Turn them off with "Replacement models (GPU)" in Options and controls,
or with `--replacement-models off`; the original renderer never draws them.
[docs/replacement-models.md](docs/replacement-models.md) describes their format.

Sharp instruments redraw the cockpit's gauges at the window's own resolution
instead of enlarging the panel's 640×350 pixels, so that they stay sharp in a
large window or at 4K. The dials of the engine temperature, oil pressure,
compass, pitch, altimeter, airspeed, climb and artificial horizon are drawn as
smooth shapes, with their marks, numerals and letters in a new lettering made
for Redux, in the same places and colours as the panel's; the needles, the
horizon and pitch lines, the throttle and the stick and rudder marks are drawn
as smooth lines from the same readings, each within half a panel pixel of where
the panel draws it (the pitch needle, which the panel ends on a rounded pixel,
within one), and they light the colour under them just as the panel's
needles do. Their edges blend over about a window pixel. The rest of the panel,
its buttons, lights, radar and rear-view mirror, keeps its original pixels. They
draw on the processor over the finished panel, so they look the same with
either renderer and on the monochrome display. They change only what is drawn.
Toggle them in Options and controls, where they are saved, or with
`--sharp-instruments on`. [docs/sharp-instruments](docs/sharp-instruments)
shows the panel with them off and on.

Create a named pilot to save your career; the default trainee is temporary.
Redux uses its own save directory, separate from Corncob C++. Display and binding
preferences live in `redux.cfg` there, independently of the active pilot.

## Manuals

[Earth campaign](assets/documentation/earth.pdf) ·
[Other Worlds](assets/documentation/other_worlds.pdf) ·
[Flying hints](assets/documentation/hints.pdf) ·
[Mission builder](assets/documentation/mission_builder.pdf)

The menu's **Save documentation as PDF** option writes all four to a
`documentation` subdirectory inside your save directory and shows its location.
Historical DOS hardware requirements and contact details are retained for
reference and clearly labelled.

Visit [Lost Engines](https://lostengines.com) for our other reconstructed games.
Original reconstruction details are in [the reference notes](docs/reconstruction.md);
Redux's changes above deliberately depart from some DOS behaviour.

For developer-only scene positioning and native-resolution PNG capture, see
[the screenshot tool](docs/capture.md). It is off by default and is not shipped.

## Development

CI builds and tests Debug and Release on Linux, Windows and macOS, and uploads
the packages as workflow artifacts. This fork publishes no releases.
Documentation-only changes skip CI.
Packages contain the game executable with its embedded assets; tests and the
screenshot tool are excluded.
