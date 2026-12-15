# Replacement models

The GPU renderer (`--renderer gpu`) can draw a replacement model in place of
an original one. A replacement is drawn for one or more object types, and only
in place of the original models it names. Every other object, and every other
look of the same object, keeps its original model. Replacements change only
the picture. Collisions, hit boxes, flight, AI and saved missions use the
original models, and the CPU renderer never draws a replacement. The setting
"Replacement models (GPU)" in Options and controls, or
`--replacement-models on|off`, turns them on or off. They are on by default
while the GPU renderer draws.

## The models

Redux has ten replacement models, for White Sands' objects and aircraft,
made for it in
[tools/make_replacement_models.py](../tools/make_replacement_models.py) from the
shapes and colours of the originals. Each one is original work. The buildings,
markings and the rescue van keep the original's silhouette and palette, adding
only small detail, so that each stays recognisably the original's; the
aircraft, the radar and the generator orb gain more:

| File | Object types | Replaces | What it adds |
| --- | --- | --- | --- |
| [control_tower.model](../assets/models/control_tower.model) | 6 `control_tower` | `0x4256` | The original's plain light grey block, white roof and black corners, with a dark grey plinth, faint joints between its concrete courses, and a low hatch and a small red warning light on the roof. |
| [aircraft.model](../assets/models/aircraft.model) | 2 `aircraft`, 28 `internal_aircraft` | `0x4aa9` | A sixteen-sided fuselage, light above and dark below, a canopy, a spinner, exhaust stubs, a cowling panel line, thick wings and tailplane, a rounded fin, and control surfaces outlined in black that move with the controls: ailerons, flaps, elevators and a rudder. |
| [generator_orb.model](../assets/models/generator_orb.model) | 0 `generator_orb` | `0x55aa` | The orb's three-sided base in three tiers, each set in from the one below, with vents, a door, dark panel lines, and three arms holding the orb, in dark grey since the base is black at White Sands. |
| [radar_dish.model](../assets/models/radar_dish.model) | 3 `radar_dish` | `0x57dc` | The dish curved across and up and down, with a rim, ribs on its back, and a feed on three struts in front, in dark grey on the dish, which is black but while the radar sweeps. |
| [radar_base.model](../assets/models/radar_base.model) | 4 `radar_base` | `0x5884` | The magenta base in two tiers, with a door, vents, black edges, a rail round its top and a turntable for the dish. |
| [platform.model](../assets/models/platform.model) | 60 `filled_small_step_forcefield` | `0x6753` | Each square of the platform, the magenta block with a cyan top by the runway, in the original's colour, with a thin black line along its edges. |
| [survey_marker.model](../assets/models/survey_marker.model) | 31 `survey_marker` | `0x73cb` | The original's yellow square and thin black cross, with a thin black edge and a small black diamond at its centre. |
| [tower_doorway.model](../assets/models/tower_doorway.model) | 34 `tower_doorway` | `0x445c` | The original's black doorway as two doors, with a dark line between them, on a low step. |
| [experimental_aircraft.model](../assets/models/experimental_aircraft.model) | 2 `aircraft`, 28 `internal_aircraft` | `0x6838` | The swept wing with an underside and edges, winglets, elevon and panel lines, exhausts, and a canopy on its spine. |
| [rescue_van.model](../assets/models/rescue_van.model) | 48 `rescue_van` | `0x304e` | The original's red van, sloping front, grey windscreen and cab windows, black roof and thin white line, on four wheels with hubs. |

The aircraft model is the one the player flies, so it shows in the chase and
external views. White Sands' parked aircraft is the experimental one. Damaged
and burning aircraft (`0x47a1`, such as White Sands' crashed one), a damaged
or destroyed generator orb (`0x3227`), the radar's wreck (`0x406a`, `0x4132`),
the tower's wreck and the plain runway pieces keep their original models: the
burning ones' smoke and flames move with the original's animation, which a
replacement cannot draw. The runway ends keep theirs too, with the original's
three threshold bars. A destroyed rescue van is the same van tipped on its
side, so its replacement draws it. Shards, the small burning debris round the
crashed aircraft, keep theirs too.

## Control surfaces

The aircraft the player flies shows its controls on its model wherever it is
seen from outside: in the chase view, flown by remote control from the ground,
or parked with its flaps left down.

| Surface | Where | Moved by |
| --- | --- | --- |
| Ailerons | The outer part of each wing's rear edge | The stick to the left or right. The aileron on the side the stick is pushed to goes up, and the other one down. |
| Elevators | The rear of the tailplane | The stick pulled or pushed. A pull raises both. |
| Rudder | The rear of the fin | The rudder controls. Left rudder swings it to the left. |
| Flaps | Each wing's rear edge from the bend out to the aileron | The flaps control. They go down, and up again. |

The surfaces follow the controls at a steady rate, since a key holds a control
either at rest or at its full travel: the ailerons, elevators and rudder go
from rest to their full travel in a sixth of a second, and the flaps go down or
up in one second. They show the stick and pedals the aircraft takes: while the
keyboard looks around instead, the ailerons and elevators are at rest, and the
rudder still follows the pedals. They take no account of the autopilot, stall
protection or damage, which turn the aircraft without moving the stick. An aircraft the player has left keeps its flaps as they were.
Other aircraft, the experimental aircraft and the original models, which a
damaged aircraft keeps, have no moving surfaces.

The surfaces change only the picture: the flight model reads the controls as
it always has, and the aircraft's shadow is its model's at rest.

Replacements go by object type, so a type's replacement is drawn wherever an
object of that type uses the original model it replaces, in other theatres as
well as White Sands.

The models show their shape with colour as well, since the original look draws
flat colours. For example, the fuselage is light grey above and dark grey
below, as if lit from above. With sun lighting on, the GPU renderer lights each
of their faces by the sun as it lights the original models' faces; with haze
on, it hazes them by distance; with smooth edges on, it blends their edges into
what is behind them; with glow on, the radar's flashing dish and the orb's lamp
glow, as the originals' do, while the tower's small red light does not; and
with aircraft shadows on, the aircraft, the experimental aircraft and the
rescue van cast their replacements' shadows, as the original models do theirs;
with building shadows on, so do the tower, its doorway, the radar, the platform
and the generator orb. The survey marker lies flat on the ground, as the
original does, and casts none.

[replacement-models](replacement-models) holds stills from CI's
`replacement-models` job, drawn by the GPU renderer at 1920×1080 with the
original models on the left and the replacements on the right: the tower
(`tower.png`, `tower-top.png`), the player's aircraft from outside
(`aircraft.png`), from behind with the stick held to the right and back, left
rudder and the flaps down (`aircraft-controls.png`, in the job's artifact) and
from the chase camera (`aircraft-chase.png`), Atkinsville's
parked aircraft (`aircraft-parked.png`), a generator orb
(`generator-orb.png`), the radar dish on its base (`radar.png`), the platform
(`platform.png`), a survey marker (`survey-marker.png`), the tower's doorway
(`tower-doorway.png`), the experimental aircraft
(`experimental-aircraft.png`), and the rescue van whole and wrecked
(`rescue-van.png`, `rescue-van-wreck.png`). `landing-key-frames.png` shows
GEN-49's landing at its key frames (frame 0, 20 s, 28 s, touchdown and the last
frame), the same way. The job also renders the whole landing side by side as
a video, in its artifact, and times the GPU renderer with the replacements off
and on at 1920×1080 and 3840×2160.

## File format

A model is a plain text file, ASCII or UTF-8 without a byte-order mark, with
one statement on each line. `#`
starts a comment that runs to the end of the line. Blank lines are ignored, and
words are separated by spaces or tabs. Numbers are whole numbers, in decimal or
in hexadecimal after `0x`, and may be negative.

```
# A small example
model 1
type 6              # control_tower
replaces 0x4256     # its normal look
polygon 7   1000 -1000 -8000   1000 -1000 8000   1000 1000 8000   1000 1000 -8000
line 0      1000 -1000 -8000   1000 -1000 8000
point 14    0 0 9000
disc 12 120 0 0 9200
hinge rudder -30   -1610 0 24   -1610 0 450   # the shapes up to `end` turn about this line
polygon 7   -1610 12 24   -1610 12 450   -1680 12 360   -1680 12 24
end
```

| Statement | Meaning |
| --- | --- |
| `model 1` | The first statement: the format's version. |
| `type N` | An object type the model is drawn for, numbered as `world::object_type` and `resources::geometry_bank` number them, from 0 to 60. Give one or more. |
| `replaces ADDRESS` | An original model, by its address in the original data, that the model stands in for. Give one or more. An object drawn with any other model keeps it. |
| `polygon COLOUR x y z  x y z  x y z ...` | A filled face with three or more corners. |
| `line COLOUR x y z  x y z ...` | A line through two or more points, at least one pixel wide. |
| `point COLOUR x y z` | A single point. |
| `disc COLOUR DIAMETER x y z` | A disc that always faces the camera, `DIAMETER` model units across, from 1 to 65535. |
| `hinge CONTROL DEGREES x y z  x y z` | Starts a hinged part: the shapes that follow, up to `end`, turn together about the line through these two points as a control of the player's aircraft moves. `CONTROL` is `aileron`, `elevator`, `rudder` or `flaps`. `DEGREES`, from -90 to 90 and not 0, is how far the part turns at the control's full travel. |
| `end` | Ends the hinged part. |

Coordinates are the original's model units, two centimetres each, from -32768
to 32767, around the object's position. +x is the object's front, +y its left
and +z up. The object's attitude turns the model as it turns the original.

A colour is one of the sixteen palette colours, 0 to 15. Colour 2 is the
theatre's ground colour, and 11 its sky colour. The colours 16 to 255 are drawn
on half the pixels, in their low four bits, as the original's are. A colour from
0x100 up is the address of one of the original's colour variables, which the
game sets for each object as it draws it. For example, `0x44ce` is the
aircraft's wing colour.

Shapes are drawn in the order they are written, with a depth buffer, so that
nearer shapes hide farther ones whichever comes first. Where two shapes lie
in one plane, the later one shows. Write a marking after the face it lies on.
The GPU renderer fills a polygon as a fan of triangles from its first corner,
so each polygon should be flat and convex. A runway's model should start with
its slab, a flat rectangle at z = 0, so that runway detail draws its joints
between the slab and the markings and its stripes and edge lines on top.

A hinged part is written as it lies with its control at rest, and is drawn that
way on every object but the aircraft the player flies, in a replacement or in
[a world's own model](#a-worlds-own-models), which both renderers turn. There, it turns about
its hinge line by `DEGREES` times how far the control is moved: the stick to
the right is 1 for `aileron` and to the left -1, a full pull 1 for `elevator`
and a full push -1, full left rudder 1 for `rudder` and full right -1, and
`flaps` 0 with the flaps up and 1 with them down. A positive angle turns
right-handed about the line from its first point to its second: counter-clockwise
seen from the second point looking back at the first. So a part behind a hinge
line that runs out along the left wing, towards +y, rises by positive degrees,
and one on the right wing, whose line runs towards -y, falls. The two ailerons
therefore take the same degrees to move opposite ways, and the two elevators
opposite degrees to move together. A part's shapes keep their place in the
order the model is drawn in, and its points are turned to the nearest model
unit. Parts cannot be nested, each needs at least one shape, and the model's
size is its shapes' at rest.

Where a part meets the rest of the model, give both a face along the hinge, in
a darker colour, written before the skin around it: the skin hides them while
the control is at rest, and they show as the gap when the part turns out of
line. tools/make_replacement_models.py cuts the aircraft's surfaces from its
wings this way.

Each statement is checked as the model is read. A model that breaks a rule is
refused with the line and the reason, as in
`replacement model line 4: polygon needs at least 3 corners`. A hinge with no
`end` is refused with the line it starts on. A model must name
at least one type, one original model and one shape, and two models may not
both stand in for the same original model of the same type.

### Why a text format

The format is plain text rather than a subset of glTF for these reasons:

- Its colours are the game's palette indices and colour variables, which glTF's
  materials cannot express without an extension of our own.
- Its shapes are the original engine's: polygons, lines, points and
  camera-facing discs. glTF has triangles, lines and points, but no discs, and
  no polygon outline for runway detail to find a slab in.
- It needs no JSON or binary-buffer parser. The loader is about 150 lines with
  no new dependency, and every mistake can be reported with its line.
- The models are a few hundred lines each, so they diff and review like source.

## Adding a model

1. Write the model in `assets/models`, or add it to
   `tools/make_replacement_models.py` and run that from the repository root.
2. Embed it with `embed_resource` in `CMakeLists.txt`, declare its
   `..._asset()` function in `src/resources/assets.h`, and add it to the list in
   `embedded_replacements()` in `src/resources/replacement_models.cpp`.
3. Extend the checks in `tests/replacement_model_checks.cpp`, which hold each
   embedded model to its original's colours and size.

The models are embedded in the executable at build time, like the original
assets, so the game reads no model files at runtime.

## A world's own models

A fork world can bring models of its own in the same format, made for it and
drawn in that world alone. [COBWORKS](cobworks/README.md#the-aliens-and-the-vacuums)
draws its aliens and ground vehicles so. A world's own models differ from the
replacements above in two ways:

- **Both renderers draw them**, whatever the replacement models setting, and the
  map draws them too, so the world looks the same in CPU mode, in GPU mode and
  on the map. The format's shapes and
  colours are the original engine's, so the CPU renderer draws them as it does
  the original's.
- **They come first.** Where a world's own model and a replacement both stand
  in for the same original model, the world's own is drawn.

Like the replacements, they change only the picture; hits, flight and saved
missions use the original's models. The chase camera keeps clear of the model
drawn, as it does of a replacement. A world lists its models in
`src/world/theatre_catalog.cpp`, which parses them once, when the world is
first loaded, and the theatre carries them, as it does its
[scenery](world-scenery.md).
