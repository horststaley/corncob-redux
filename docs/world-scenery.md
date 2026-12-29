# World scenery

A world made for the fork can carry its own scenery: buildings, shelving, signs
and other fittings, drawn from flat polygons as the original's models are, so
that both the CPU renderer and the GPU renderer draw it. GEN-94's store,
[COBWORKS](cobworks), is the first world with scenery, and GEN-245's
mall, [Stanfrost Shopping Center](snowmall), the second, which also has falling snow. The original worlds
have none, and draw exactly as before.

Scenery mostly changes only what is drawn. A model can also give boxes and shelters:

- **Solid boxes** stop the player's aircraft and the walking pilot, and keep
  the chase camera out.
- **Camera blocks** keep the chase camera out, and nothing else.
- **Screens** hide what stands wholly behind them, so that it isn't drawn: see
  [what is left out](#what-is-left-out).
- **Shelters** are roofs that no snow falls under, and nothing else.

Enemies and weapons never see scenery, and the map view shows the world's
objects alone. A saved world's file never holds it: a career's saved world
takes its scenery, and the world's forcefield rule, again from its theatre when
it is loaded, and a trainee's world, kept in memory, keeps them, so the walls
stand and stop the aircraft as before. Each renderer draws a world's scenery before its objects, and the depth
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
| `snow TOP` | Snow falls over the whole world, from `TOP` above the ground down to it, in the world's units as a position's height is: `snow 400000` falls from 4,000 of the units that the text below gives distances in. Given at most once; see [falling snow](#falling-snow). |
| `model NAME` | Starts a model. The shape statements that follow it, up to the next `model`, `place` or `stroll`, are its shapes, drawn in that order. Each name is given once, and each model has at least one shape, or one box of any kind or shelter. |
| `polygon`, `line`, `point`, `disc` | A shape of the model, as in a [replacement model](replacement-models.md#file-format): coordinates in model units, two centimetres each, from -32768 to 32767, around the piece's position, +x and +y along the world's x and y and +z up before its heading turns it. A shape's colour is 0 to 255; scenery takes none of the original's colour variables, which are set as each object is drawn, after the scenery. |
| `face COLOUR X Y Z X Y Z X Y Z ...` | A polygon that is drawn only for an eye in front of it, the side from which its corners go round anticlockwise. Its corners must not all be on one line. A `polygon` is drawn from both sides. |
| `solid X0 Y0 Z0 X1 Y1 Z1` | A solid box of the model, from its lowest corner to its highest, in model units around the piece's position, as a shape's coordinates are. Boxes are never drawn, so their coordinates may go beyond a shape's, up to ±2<sup>30</sup>, but a box is at most 2<sup>30</sup> model units, half the world, across. |
| `far NAME DISTANCE` | The model's far model: the model named `NAME`, which comes before it and has no boxes or shelters, is drawn in its place once the eye is `DISTANCE` world units beyond the furthest the model reaches. The far model can have a far model of its own. A model has one far model at most. |
| `camera_block X0 Y0 Z0 X1 Y1 Z1` | A box of the model that keeps the chase camera out and nothing else, given as a solid box is. |
| `screen X0 Y0 Z0 X1 Y1 Z1` | A box of the model that nothing is seen through, given as a solid box is: a piece wholly behind it isn't drawn. |
| `shelter X Y Z X Y Z X Y Z X Y Z` | A flat roof of the model, sloping or level, that no snow falls under, right down to the ground, and nothing else. Its four corners go round a convex shape as seen from above, either way, and are given as a solid box's are, no further across. |
| `stroll HEADING SPEED START TIME NAME...` | Something that moves by itself: a stroller, which shows the models named, 1 to 16 of them, one after another for `TIME` hundredths of a second each, 1 to 100,000. It goes round the points that follow it at `SPEED` world units a second, 0 to 100,000, and is `START` hundredths of a second, 0 to 100,000,000, into its round when the session starts. `HEADING` is the way it faces while it stands, in degrees as a piece's is. Its models come before it and have no boxes or shelters. See [strollers](#strollers). |
| `through X Y Z` | The stroller's next point, a world position as a piece's is. A stroller has 1 to 64 points, each at most 1,000,000 world units from the next on each axis, as the last is from the first. |
| `place NAME X Y Z HEADING` | A piece of scenery: the model named `NAME`, which comes before it, at world position `X Y Z`, in the world's units as objects' positions are, turned by `HEADING` degrees, -360 to 360. |

A far model is drawn as if it were the model itself: at the same piece's position and heading. The original's
objects have far models the same way, simpler models for when they are seen from afar. A piece's boxes are always
its own model's, and the draw distance is measured from the furthest its own model reaches, whatever stands in its
place from afar. A piece just across the world's ends from the eye is drawn as near as it is.

A model has at least one shape, one shelter, or one box: solid, a camera block or a screen.
A model with a box of any kind or a shelter turns by whole quarter turns alone, so that its
boxes keep their sides along the world's axes, as the original's collision
boxes do. Where a piece is placed, each of its boxes and shelters must lie within the
world's coordinates, never reaching past the ends of the world, where they
wrap.

## What is left out

Every shape drawn costs time, and with smooth edges so does every pixel along
its edges, in sight or not. So three things are left out before a view is drawn:

- **A piece outside every view**, by a sphere of its reach a few pixels wider
  than the view.
- **A piece behind the world's screens.** A screen is a box within a building's
  walls, from below the ground to just under its roof. A piece is left out
  when all of a box round its shapes is behind one screen or several together,
  a few pixels in from their sides, so that no smooth edge or thin line of it is
  missed. A screen the eye is in, or within 4 model units of, hides nothing.
- **A face seen from behind**, such as the far walls of a building or its roof
  from below, unless the eye is in the box round its model's shapes, or within 4
  model units of it. So a thing that stops nothing, such as a parked car, looks
  the same from inside.

An eye in a solid box is inside a building, where a pilot can come down through
the roof by parachute. The walls are hollow, so for that eye every face is drawn
and no screen hides anything.

A screen changes no picture, on either renderer, as long as what the world draws
round it is closed. So that it is, in a world with screens the pieces of a wall
meet to the pixel: a piece that isn't turned takes the view's own rotation, not
one rounded again for the piece.
[src/graphics/screens.cpp](../src/graphics/screens.cpp) works out what is behind
the screens.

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

## Strollers

```
stroll 0 140 250 45  step_left step_right    # two models, 0.45 s each, at 1.4 m a second
through 820000 950000 0
through 823000 950000 0
stroll 270 0 0 60  wave_low wave_high        # stands where it is, and waves
through 821000 951000 0
```

A stroller goes from each of its points to the next in a straight line, and from
the last back to the first, facing the way it goes; on a side that only climbs
it keeps its own `HEADING`. With one point, a speed of 0 or every point in the
same place it stands still, facing its own `HEADING`, and only its models change.
Where it is depends on its statement and the session's clock alone, so that a
flight played again shows the same: nothing is saved for it, and it takes no
random number. It's scenery: nothing can hit it, aim at it or be stopped by it,
and it walks through walls if its points lead there.
`src/graphics/strollers.cpp` works it out for each frame, and
[Aristotle's spec](../src/graphics/aristotle-spec.md) lists what must always
hold of it.

## Falling snow

A world whose scenery has `snow` has it falling all the time, whatever the
settings, on either renderer and in every view of the world: the cockpit and
its mirror, the third-person view, on foot and split screen, but not on the
map. It is weather to look at alone. Nothing in the game's rules sees it.

[src/graphics/snowfall.cpp](../src/graphics/snowfall.cpp) works out the flakes
round the eye for each frame. Each flake has its place, fall, sway and size
from a hash of its number, and where it is depends on those and the session's
clock alone. So the snow keeps no state, takes nothing from the game's random
stream, and is the same at the same moment of a flight on every machine. A
flake stands in the world, falling and drifting with the wind, so one flown
past goes by at the aircraft's own speed.

Distances here are in units of a hundred of the world's own, as
[docs/capture.md](capture.md) gives them. The flakes are in three boxes centred
on the eye, 328, 1,311 and 5,243 units a side, with 9,000, 42,000 and 26,000,
larger the further out so that they still show. That makes the
snow densest near the eye. Each box repeats through the world, and its side
divides the world's, so the snow has no edge where coordinates wrap. Each flake
shows from its own distance in, so that the snow thins out rather than ending
at a wall.

No flake is drawn below the ground, over the snow's top, or under a shelter. None
is within 40 units of an eye that near the aircraft its player is in, so that
none falls inside the cockpit, or within 4 of any other eye. Solid boxes shelter
nothing, as a building's walls hide the snow drawn in it, but none at all is drawn
for an eye in one. Flakes are white discs,
each drawn as the original draws a disc, and the depth buffer hides those behind
anything. In a world with snow the ground's dots are grey by day, not black.

## Drawing and reading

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
[tests/snowmall_checks.cpp](../tests/snowmall_checks.cpp) checks the snow: what
its statements refuse, that it is densest near the eye, stands in the world and
falls, that none falls under a shelter and as much as ever over it, and that it takes nothing from the random
stream. It also draws 50 views of the mall with its screens and faces and without,
and compares them. [tests/screens_checks.cpp](../tests/screens_checks.cpp) checks
that every line of sight to whatever is hidden meets a screen.
