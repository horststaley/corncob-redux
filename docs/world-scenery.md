# World scenery

A world made for the fork can carry its own scenery: buildings, shelving, signs
and other fittings, drawn from flat polygons as the original's models are, so
that both the CPU renderer and the GPU renderer draw it. GEN-94's store,
[COBWORKS](cobworks), is the first world with scenery. The original worlds have
none, and draw exactly as before.

Scenery only changes what is drawn. Collisions, flight, enemies, saved
missions and careers never see it, and the map view shows the world's objects
alone. Each renderer draws a world's scenery before its objects, and the depth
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
| `model NAME` | Starts a model. The shape statements that follow it, up to the next `model` or `place`, are its shapes, drawn in that order. Each name is given once, and each model has at least one shape. |
| `polygon`, `line`, `point`, `disc` | A shape of the model, as in a [replacement model](replacement-models.md#file-format): coordinates in model units, two centimetres each, from -32768 to 32767, around the piece's position, +x and +y along the world's x and y and +z up before its heading turns it. A shape's colour is 0 to 255; scenery takes none of the original's colour variables, which are set as each object is drawn, after the scenery. |
| `place NAME X Y Z HEADING` | A piece of scenery: the model named `NAME`, which comes before it, at world position `X Y Z`, in the world's units as objects' positions are, turned by `HEADING` degrees, -360 to 360. |

Pieces are drawn in the order they are placed. A colour set by the scenery
applies to everything the world draws, its objects included, and nowhere
else.

The game reads a world's scenery when it loads the world, and refuses
scenery with any mistake, naming the line and what is wrong with it, and
scenery with no statements at all, empty or only comments, as empty.
[tests/world_scenery_checks.cpp](../tests/world_scenery_checks.cpp) checks the
format, that the original worlds have no scenery, and that the CPU renderer
draws a world's scenery in its own colours.
