# World scenery

A world made for the fork can carry its own scenery: buildings, shelving, signs
and other fittings, drawn from flat polygons as the original's models are, so
that both the CPU renderer and the GPU renderer draw it. GEN-94's store,
[COBWORKS](cobworks), is the first world with scenery. The original worlds have
none, and draw exactly as before.

Scenery mostly changes only what is drawn. A model can also give boxes:

- **Solid boxes** stop the player's aircraft and the walking pilot, and keep
  the chase camera out.
- **Camera blocks** keep the chase camera out, and nothing else.

Enemies and weapons never see scenery, and the map view shows the world's
objects alone. A saved world's file never holds it: a career's saved world
takes its scenery, and the world's forcefield rule, again from its theatre when
it is loaded, and a trainee's world, kept in memory, keeps them, so the walls
stand and stop the aircraft as before. A piece that lies wholly outside every
view, by a sphere of its reach a few pixels wider than the view, is left out
before it is drawn. Each renderer draws a world's scenery before its objects, and the depth
buffer sorts the two. The modern looks treat it as they treat the original
models: haze fades it, sun lighting shades its faces and smooth edges blend
them. It casts no shadows, and none of it glows.

## File format

A world's scenery is a plain text file, ASCII or UTF-8 without a byte-order
mark, with one statement on each line, like a
[replacement model](replacement-models.md#file-format). `#` starts a comment
that runs to the end of the line. Blank lines are ignored, and words are
separated by spaces or tabs. Numbers are whole numbers, in decimal or in
hexadecimal after `0x`, and may be negative.

```
# A small example
scenery 1
colour 6 63 25 0                  # palette colour 6 is orange in this world
model shelf                       # the shapes below are the shelf's
polygon 6   -500 0 0   500 0 0   500 0 9000   -500 0 9000
line 0      0 0 0   0 0 9000
model lamp
disc 14 800   0 0 9200
place shelf 820000 950000 0 0     # world position x y z, heading 0
place shelf 830000 950000 0 90
place lamp 830000 950000 0 0
```

| Statement | Meaning |
| --- | --- |
| `scenery 1` | The first statement: the format's version. |
| `colour INDEX RED GREEN BLUE` | Sets palette colour `INDEX`, 0 to 15, to this red, green and blue, 0 to 63 each, as a theatre's own sky and ground colours are given, for this world. Colours 2 and 11 are each tile's ground and sky and cannot be set. Each colour is set at most once. |
| `model NAME` | Starts a model. The shape statements that follow it, up to the next `model` or `place`, are its shapes, drawn in that order. Each name is given once, and each model has at least one shape or box. |
| `polygon`, `line`, `point`, `disc` | A shape of the model, as in a [replacement model](replacement-models.md#file-format): coordinates in model units, two centimetres each, from -32768 to 32767, around the piece's position, +x and +y along the world's x and y and +z up before its heading turns it. A shape's colour is 0 to 255; scenery takes none of the original's colour variables, which are set as each object is drawn, after the scenery. |
| `solid X0 Y0 Z0 X1 Y1 Z1` | A solid box of the model, from its lowest corner to its highest, in model units around the piece's position, as a shape's coordinates are. Boxes are never drawn, so their coordinates may go beyond a shape's, up to ±2<sup>30</sup>, but a box is at most 2<sup>30</sup> model units, half the world, across. |
| `far NAME DISTANCE` | The model's far model: the model named `NAME`, which comes before it and has no boxes, is drawn in its place once the eye is `DISTANCE` world units beyond the furthest the model reaches. The far model can have a far model of its own. A model has one far model at most. |
| `camera_block X0 Y0 Z0 X1 Y1 Z1` | A box of the model that keeps the chase camera out and nothing else, given as a solid box is. |
| `place NAME X Y Z HEADING` | A piece of scenery: the model named `NAME`, which comes before it, at world position `X Y Z`, in the world's units as objects' positions are, turned by `HEADING` degrees, -360 to 360. |

A far model is drawn as if it were the model itself: at the same piece's position and heading. The original's
objects have far models the same way, simpler models for when they are seen from afar. A piece's boxes are always
its own model's, and the draw distance is measured from the furthest its own model reaches, whatever stands in its
place from afar. A piece just across the world's ends from the eye is drawn as near as it is.

A model has at least one shape or box. A model with boxes turns by whole
quarter turns alone, so that its boxes keep their sides along the world's
axes, as the original's collision boxes do. Where a piece is placed, each of its
boxes must lie within the world's coordinates, never reaching past the ends of
the world, where they wrap.

## Solid boxes and camera blocks

A solid box stops the player's aircraft as the original's buildings do, whether
the player flies it, flies it by remote control or has ejected from it:

- **The aircraft bounces back** off the face it came through, at half its
  speed across that face.
- **It takes the original's 75 hits** for flying into a building. It takes
  them at most once every 200 ticks, as a forcefield does its damage.
- **The box stays solid** however damaged the aircraft is. The original lets an
  aircraft already past 75 hits through a building; a solid box doesn't.

The test point is the aircraft's middle, kept 20 units off the box, about half
the aircraft's length. Its path over each step is tested, not just where it
ends, so a fast aircraft can't pass through a box in one step, even from
within those 20 units; one already within them flies on, untouched, unless it goes
for the box itself. It stops where its path first meets a box and
bounces off that box alone, so the rest of the step never reaches another. Boxes are solid together: one still in a box it began in, or that the box its step meets would set back into another, as where boxes overlap, is pushed out of them all, along the axis and the way that clears them soonest. A way out passes through no box it was not in: one in its path is cleared on its far side.
A step across the ends of the world, where coordinates wrap, is tested as the
short step it is, for the aircraft and the walking pilot alike. Where it is set back to is where an aircraft left to
fly on after an ejection stands in the world, to be drawn and boarded.

A walking pilot stops 3 units from a box's sides, its step's path tested as the
aircraft's is, so it can't cut across those 3 units at a corner. One already within those 3
units, as after walking out of a box and turning round, may walk on beside it
or away, but not into it or across a corner of it. That holds for a capture's
pull toward a vehicle too. One who has come down inside a box, as on shelving
after ejecting, may walk on, and so out of it.

The chase camera stops where the line from the aircraft first enters a solid
box or a camera block, 2 units short of it, so that no wall comes between the
camera and the aircraft. A box around the aircraft is left alone. In a world
with scenery, the line across the ends of the world is the short one there,
and the objects that keep the camera out are measured along it.

Pieces are drawn in the order they are placed. A colour set by the scenery
applies to everything the world draws, its objects included, and nowhere
else.

The game reads a world's scenery when it loads the world, and refuses
scenery with any mistake, naming the line and what is wrong with it, and
scenery with no statements at all, empty or only comments, as empty.
[tests/world_scenery_checks.cpp](../tests/world_scenery_checks.cpp) checks the
format, that the original worlds have no scenery, and that the CPU renderer
draws a world's scenery in its own colours. It also checks that solid boxes
are placed and turned as written, and that in COBWORKS the east wall stops the
aircraft and the walls and roof keep the chase camera in, and that a view away
from the store draws none of it.
