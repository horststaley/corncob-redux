#!/usr/bin/env python3
"""Writes COBWORKS, Home & Yard, GEN-94's giant home-improvement store to fly through, in assets/worlds/cobworks.

The store is original work made for Corncob Redux: an orange and white big-box store, its departments, shelving,
signs and cages, and the garden centre outside with its airstrip. Its buildings are drawn from flat polygons, as the
original's worlds are, so that both renderers draw them:

- cobworks.cct: the objects, the airstrip, the aircraft, the orb in tool rental, the UFOs over the garden, the aliens in
  the cages, the roaming vehicles, the six missions' orbs and targets, and the roof: the original's own forcefield
  slabs, the kind that roof its orbs' enclosures, floating over the walls with a gap between;
- cobworks.twr: the sky, atmosphere and briefing, with the six missions;
- cobworks.scenery: the store's floor, walls, shelving, signs, cages, tool rental and garden centre, as world scenery;
- alien.model and vacuum.model: the store's own models of the aliens and the roaming vehicles, which both renderers
  draw in their place in this world alone, in the replacement models' format (docs/replacement-models.md).

docs/cobworks describes the store and docs/world-scenery.md the scenery's format. Run from the repository root:

    python3 tools/make_cobworks.py              # writes the world's files and their provenance
    python3 tools/make_cobworks.py --check      # checks that the files hold what this script writes
    python3 tools/make_cobworks.py --pictures docs/cobworks   # also draws the floor plan and the sign, with Pillow

Positions are in the game's world units, which corncob_capture calls metres: the aircraft is about 52 of them long,
with a wingspan of about 58, and in the store, banked 80 degrees with the stick full back, makes a U-turn 390 to 450
across; docs/cobworks/README.md gives the figures.
"""
import argparse
import hashlib
import json
import math
import pathlib
import struct
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
FOLDER = ROOT / 'assets' / 'worlds' / 'cobworks'

# EGA palette indices. The scenery sets 6 to the store's orange and 5 to a pale wood; 2 and 11 are the tiles' own.
BLACK, BLUE, GREEN, CYAN, RED, WOOD, ORANGE, LIGHT_GREY = 0, 1, 2, 3, 4, 5, 6, 7
DARK_GREY, LIGHT_BLUE, LIGHT_GREEN, LIGHT_RED, PINK, YELLOW, WHITE = 8, 9, 10, 12, 13, 14, 15
PALETTE = {ORANGE: (63, 25, 0), WOOD: (54, 42, 26)}
SKY = (36, 50, 63)
GROUND = (17, 33, 13)

# The store's interior, from its south-west corner: east along x, north along y. Its walls stand outside it. The walls
# are 1000 high, so that over shelving about 300 high there is room to turn, and the roof floats 200 over them.
STORE_X, STORE_Y = 8000, 8000
WIDTH, DEPTH, HEIGHT = 5200, 3200, 1000
WALL = 20
BAND = 100                                # The orange band along the top of the walls, outside.
LIVERY_BAND = (340, 540)                  # Inside, a wide orange band along the walls over the shelving, ...
LIVERY_STRIPE = (300, 320)                # ... and a white stripe at the height of the tallest shelves.
ROOF_GAP = 200                            # Between the walls' tops and the roof's slabs.
SLAB = 655.32                             # A forcefield_z slab's width: 32766 of the original's model units.
ROOF_THICKNESS = 30                       # How far a slab's collision box reaches above and below it.
ROOF_PITCH = 655.30                       # Between slabs' centres. A slab is 655.32 wide, 32766 of the original's
                                          # 2-centimetre model units, and its contact box is open at its edges, so
                                          # they overlap by two hundredths, leaving no seam to fly up through.
MAIN_AISLE = (1300, 2100)                 # The wide aisle from the garden doors to the east wall, room to turn in.
GARDEN_DOORS = (1400, 2000, 600)          # In the west wall: south and north edges, and height.
ENTRANCE = (2400, 2800, 400)              # In the south wall: west and east edges, and height.
CENTRE_AISLE = (2400, 2800)               # North and south from the entrance, across the main aisle.
FRONT_AISLE = 400                         # Along the south wall, inside the entrance.
BACK_AISLE = 2800                         # Along the north wall.
GARDEN = (-3600, 0)                       # The garden centre, west of the store, as deep as the store.
PARKING = -1500                           # The car park, south of the store.
FLOOR_TILE = (1300, 800)                  # The floor's pieces, each within a model's reach.
RACK_DEPTH, AISLE_WIDTH = 60, 240
RACK_PITCH = RACK_DEPTH + AISLE_WIDTH        # Between the middles of neighbouring runs of shelving.
# How far away each kind of model gives way to its far model: plainer, with fewer polygons, as the original's objects'.
# Distances are from the nearest a model reaches; a sign's letters go once each cell of them is about two pixels high at
# 1920x1080, 500 cells away.
FAR_SHELVING, FAR_GARDEN, FAR_CAGE, FAR_SIGN_CELLS = 1500, 1500, 1000, 500
SIGN_NAME, SIGN_LINE = 'COBWORKS', 'HOME & YARD'
RENTAL = (200, 300)                       # Tool rental's counter and machines, from the department's south-west corner.
RENTAL_COUNTER = [((0, 0), (500, 40)), ((0, 40), (40, 400))]
RENTAL_MACHINES = [(120 + column * 100, 200 + row * 120, (row + column) % 2) for row in range(3) for column in range(4)]
TOILETS = [50 + i * 100 for i in range(5)]  # Along the toilet display, which stands east of bath's runs on the main aisle.

# Departments: name, west and east edges, south and north edges, shelf height and the colours of their goods.
DEPARTMENTS = [
    ('LUMBER', 0, 1100, MAIN_AISLE[1], BACK_AISLE, 320, [WOOD]),
    ('TOOLS', 1100, CENTRE_AISLE[0], MAIN_AISLE[1], BACK_AISLE, 280, [RED, YELLOW, BLACK, LIGHT_RED]),
    ('PAINT', CENTRE_AISLE[1], 3900, MAIN_AISLE[1], BACK_AISLE, 280, [WHITE, LIGHT_BLUE, PINK, YELLOW, LIGHT_GREEN, LIGHT_RED]),
    ('TOOL RENTAL', 3900, WIDTH, MAIN_AISLE[1], DEPTH, 0, []),
    ('LIGHTING', 0, 1400, FRONT_AISLE, MAIN_AISLE[0], 240, [WHITE, YELLOW]),
    ('BATH & TOILETS', 1400, CENTRE_AISLE[0], FRONT_AISLE, MAIN_AISLE[0], 160, [WHITE, LIGHT_BLUE]),
    ('PLUMBING', CENTRE_AISLE[1], 4000, FRONT_AISLE, MAIN_AISLE[0], 280, [LIGHT_GREY, CYAN, WHITE]),
    ('HARDWARE', 4000, WIDTH, FRONT_AISLE, MAIN_AISLE[0], 280, [LIGHT_GREY, DARK_GREY, YELLOW]),
]
CAGES_PER_DEPARTMENT = {'TOOLS': 4, 'LIGHTING': 2, 'PLUMBING': 1, 'HARDWARE': 1}

# A 5x7 block font for the signs, each glyph's rows from the top.
FONT = {
    'A': ['01110', '10001', '10001', '11111', '10001', '10001', '10001'],
    'B': ['11110', '10001', '10001', '11110', '10001', '10001', '11110'],
    'C': ['01111', '10000', '10000', '10000', '10000', '10000', '01111'],
    'D': ['11110', '10001', '10001', '10001', '10001', '10001', '11110'],
    'E': ['11111', '10000', '10000', '11110', '10000', '10000', '11111'],
    'F': ['11111', '10000', '10000', '11110', '10000', '10000', '10000'],
    'G': ['01111', '10000', '10000', '10011', '10001', '10001', '01111'],
    'H': ['10001', '10001', '10001', '11111', '10001', '10001', '10001'],
    'I': ['11111', '00100', '00100', '00100', '00100', '00100', '11111'],
    'J': ['00111', '00010', '00010', '00010', '00010', '10010', '01100'],
    'K': ['10001', '10010', '10100', '11000', '10100', '10010', '10001'],
    'L': ['10000', '10000', '10000', '10000', '10000', '10000', '11111'],
    'M': ['10001', '11011', '10101', '10101', '10001', '10001', '10001'],
    'N': ['10001', '11001', '10101', '10011', '10001', '10001', '10001'],
    'O': ['01110', '10001', '10001', '10001', '10001', '10001', '01110'],
    'P': ['11110', '10001', '10001', '11110', '10000', '10000', '10000'],
    'Q': ['01110', '10001', '10001', '10001', '10101', '10010', '01101'],
    'R': ['11110', '10001', '10001', '11110', '10100', '10010', '10001'],
    'S': ['01111', '10000', '10000', '01110', '00001', '00001', '11110'],
    'T': ['11111', '00100', '00100', '00100', '00100', '00100', '00100'],
    'U': ['10001', '10001', '10001', '10001', '10001', '10001', '01110'],
    'V': ['10001', '10001', '10001', '10001', '10001', '01010', '00100'],
    'W': ['10001', '10001', '10001', '10101', '10101', '11011', '10001'],
    'X': ['10001', '10001', '01010', '00100', '01010', '10001', '10001'],
    'Y': ['10001', '10001', '01010', '00100', '00100', '00100', '00100'],
    'Z': ['11111', '00001', '00010', '00100', '01000', '10000', '11111'],
    '0': ['01110', '10001', '10011', '10101', '11001', '10001', '01110'],
    '1': ['00100', '01100', '00100', '00100', '00100', '00100', '01110'],
    '2': ['01110', '10001', '00001', '00010', '00100', '01000', '11111'],
    '3': ['11110', '00001', '00001', '01110', '00001', '00001', '11110'],
    '4': ['00010', '00110', '01010', '10010', '11111', '00010', '00010'],
    '5': ['11111', '10000', '11110', '00001', '00001', '10001', '01110'],
    '6': ['00110', '01000', '10000', '11110', '10001', '10001', '01110'],
    '7': ['11111', '00001', '00010', '00100', '01000', '01000', '01000'],
    '8': ['01110', '10001', '10001', '01110', '10001', '10001', '01110'],
    '9': ['01110', '10001', '10001', '01111', '00001', '00010', '01100'],
    '&': ['01100', '10010', '10100', '01000', '10101', '10010', '01101'],
    ' ': ['00000'] * 7,
}


def glyph_rectangles(character):
    """A glyph as few rectangles: runs along each row, joined with the same runs in the rows below."""
    rows = FONT[character]
    runs = []
    for y, row in enumerate(rows):
        x = 0
        while x < 5:
            if row[x] == '1':
                end = x
                while end < 5 and row[end] == '1':
                    end += 1
                runs.append([x, end, y, y + 1])
                x = end
            else:
                x += 1
    joined = []
    for run in runs:
        below = next((r for r in joined if r[0] == run[0] and r[1] == run[1] and r[3] == run[2]), None)
        if below:
            below[3] = run[3]
        else:
            joined.append(run)
    return [tuple(r) for r in joined]


def text_rectangles(text, cell):
    """The text's rectangles, (left, right, top, bottom) in cells from its top left, and its width in cells."""
    rectangles = []
    for index, character in enumerate(text):
        for left, right, top, bottom in glyph_rectangles(character):
            rectangles.append((index * 6 + left, index * 6 + right, top, bottom))
    width = len(text) * 6 - 1
    return [tuple(v * cell for v in r) for r in rectangles], width * cell


class Model:
    """A scenery model, drawn in world units around wherever is handy and written in model units, 50 to each, around
    its middle, which its pieces are placed at, so that it stays within the 655 units a model reaches."""

    def __init__(self, name, title):
        self.name = name
        self.title = title
        self.shapes = []
        self.boxes = []
        self.distant = None                   # (the far model, the distance it is drawn from)
        self.anchor = None                    # a far model's middle: its near model's, so that both stand alike

    def far(self, model, distance):
        """Draw `model`, written before this one, in this one's place from `distance` away."""
        self.distant = (model, distance)

    def solid(self, low, high):
        """A box that stops the aircraft, the walking pilot and the chase camera."""
        self.boxes.append(('solid', low, high))

    def camera_block(self, low, high):
        """A box that keeps the chase camera out, and nothing else."""
        self.boxes.append(('camera_block', low, high))

    def shelter(self, corners):
        """A flat roof by its four corners in order, sloping or level, that no snow falls under in a world that has snow."""
        self.boxes.append(('shelter', *corners))

    def screen(self, low, high):
        """A box within walls that nothing is seen through, so that what is wholly behind it isn't drawn."""
        self.boxes.append(('screen', low, high))

    def polygon(self, colour, points):
        self.shapes.append(('polygon', colour, None, points))

    def face(self, colour, points, front):
        """A polygon that only an eye in front of it sees: `front` points out of it, roughly."""
        normal = [sum((a[i] - b[i]) * (a[j] + b[j]) for a, b in zip(points, points[1:] + points[:1])) for i, j in ((1, 2), (2, 0), (0, 1))]
        self.shapes.append(('face', colour, None, points if sum(n * f for n, f in zip(normal, front)) > 0 else points[::-1]))

    def line(self, colour, points):
        self.shapes.append(('line', colour, None, points))

    def disc(self, colour, diameter, centre):
        self.shapes.append(('disc', colour, round(diameter * 50), [centre]))

    def box(self, low, high, colour, top=None, sides=None, closed=False):
        """A box from `low` to `high`: its four sides, by default in `colour`, and its top, but no bottom. A `closed` one is only ever seen from outside."""
        (x0, y0, z0), (x1, y1, z1) = low, high
        faces = {
            'south': [(x0, y0, z0), (x1, y0, z0), (x1, y0, z1), (x0, y0, z1)],
            'north': [(x0, y1, z0), (x1, y1, z0), (x1, y1, z1), (x0, y1, z1)],
            'west': [(x0, y0, z0), (x0, y1, z0), (x0, y1, z1), (x0, y0, z1)],
            'east': [(x1, y0, z0), (x1, y1, z0), (x1, y1, z1), (x1, y0, z1)],
        }
        fronts = {'south': (0, -1, 0), 'north': (0, 1, 0), 'west': (-1, 0, 0), 'east': (1, 0, 0), 'top': (0, 0, 1)}
        colours = {side: colour for side in faces} | (sides or {}) | {'top': colour if top is None else top}
        faces['top'] = [(x0, y0, z1), (x1, y0, z1), (x1, y1, z1), (x0, y1, z1)]
        for side, corners in faces.items():
            if closed:
                self.face(colours[side], corners, fronts[side])
            else:
                self.polygon(colours[side], corners)

    def text(self, text, colour, origin, across, cell, one_sided=False):
        """Block letters on a vertical plane: `origin` is the text's top left, `across` the unit vector along it."""
        rectangles, width = text_rectangles(text, cell)
        ox, oy, oz = origin
        ax, ay = across
        for left, right, top, bottom in rectangles:
            corners = [(ox + ax * left, oy + ay * left, oz - top), (ox + ax * right, oy + ay * right, oz - top),
                       (ox + ax * right, oy + ay * right, oz - bottom), (ox + ax * left, oy + ay * left, oz - bottom)]
            if one_sided:
                self.face(colour, corners, (ay, -ax, 0))
            else:
                self.polygon(colour, corners)
        return width

    def centre(self):
        """The middle of the model's shapes, or of its boxes if it has none, in whole units; a far model's is its near
        model's."""
        if self.anchor is not None:
            return self.anchor
        points = [p for shape in self.shapes for p in shape[3]] or [p for box in self.boxes for p in box[1:]]
        return tuple(round((min(p[axis] for p in points) + max(p[axis] for p in points)) / 2) for axis in (0, 1, 2))

    def written(self):
        assert self.shapes or self.boxes, self.name
        cx, cy, cz = self.centre()
        lines = [f'model {self.name}  # {self.title}']
        for kind, colour, diameter, points in self.shapes:
            corners = '  '.join(vertex((x - cx, y - cy, z - cz)) for x, y, z in points)
            lines.append(f'{kind} {colour} {diameter}  {corners}' if diameter else f'{kind} {colour}  {corners}')
        for kind, *points in self.boxes:
            # boxes and shelters are never drawn, so they may reach further than a shape
            corners = '  '.join(' '.join(str(round((c - o) * 50)) for c, o in zip(p, (cx, cy, cz))) for p in points)
            lines.append(f'{kind}  {corners}')
        if self.distant:
            model, distance = self.distant
            lines.append(f'far {model.name} {round(distance * 100)}')
        return lines


def vertex(point):
    values = [round(c * 50) for c in point]
    assert all(-32768 <= v <= 32767 for v in values), point
    return ' '.join(str(v) for v in values)


class Scenery:
    """A world's scenery: its models and the pieces that place them, from an origin in the world, with its own colours."""

    def __init__(self, origin=(STORE_X, STORE_Y), palette=None, made_by='tools/make_cobworks.py', described='docs/cobworks'):
        self.origin, self.palette, self.made_by, self.described = origin, PALETTE if palette is None else palette, made_by, described
        self.models = {}
        self.pieces = []
        self.strollers = []

    def model(self, name, title):
        if name not in self.models:
            self.models[name] = Model(name, title)
            return self.models[name], True
        return self.models[name], False

    def place(self, name, position, heading=0):
        """A piece of a model, the model's own origin at this position in store coordinates, turned by `heading` degrees anticlockwise."""
        self.pieces.append((name, position, heading))

    def stroll(self, names, points, heading=0, speed=0.0, start=0.0, time=1.0):
        """Something that shows these models in turn, `time` seconds each, and goes round these points at `speed` world units a second, from `start` seconds
        into its round. It stands and turns on its models' own origin."""
        assert all(self.models[name].centre() == (0, 0, 0) for name in names), names
        self.strollers.append((names, points, heading, speed, start, time))

    def written(self, title):
        lines = [f'# {title}',
                 f'# Made for Corncob Redux by {self.made_by}; see {self.described} and docs/world-scenery.md.',
                 'scenery 1']
        lines += [f'colour {index} {r} {g} {b}' for index, (r, g, b) in sorted(self.palette.items())]
        # from the last model back, so that a far model's own far model takes the middle it was given
        for model in reversed(self.models.values()):
            if model.distant:
                far = model.distant[0]
                assert list(self.models).index(far.name) < list(self.models).index(model.name), model.name
                assert far.anchor in (None, model.centre()), far.name
                far.anchor = model.centre()
        for model in self.models.values():
            lines += [''] + model.written()
        lines.append('')
        for name, (x, y, z), heading in self.pieces:
            cx, cy, cz = self.models[name].centre()
            if heading:
                turn = math.radians(heading)
                cx, cy = cx * math.cos(turn) - cy * math.sin(turn), cx * math.sin(turn) + cy * math.cos(turn)
            lines.append(f'place {name} {round((self.origin[0] + x + cx) * 100)} {round((self.origin[1] + y + cy) * 100)} {round((z + cz) * 100)} {heading:g}')
        for names, points, heading, speed, start, time in self.strollers:
            lines.append(f'stroll {heading:g} {round(speed * 100)} {round(start * 100)} {round(time * 100)}  {" ".join(names)}')
            lines += [f'through {round((self.origin[0] + x) * 100)} {round((self.origin[1] + y) * 100)} {round(z * 100)}' for x, y, z in points]
        return '\n'.join(lines) + '\n'


def floor(scenery):
    """The store's floor, the car park and its bays, in pieces no wider than a model can reach."""
    across, along = FLOOR_TILE
    for x in range(0, WIDTH, across):
        for y in range(0, DEPTH, along):
            model, new = scenery.model('floor', 'a stretch of the store\'s grey floor')
            if new:
                model.polygon(DARK_GREY, [(0, 0, 0), (across, 0, 0), (across, along, 0), (0, along, 0)])
            scenery.place('floor', (x, y, 0))
    strip = (-PARKING - WALL) / 2
    for x in range(0, WIDTH, across):
        for y in (-WALL - strip, -WALL - strip * 2):
            model, new = scenery.model('car_park', 'a strip of the car park, with white lines for a row of its bays')
            if new:
                model.polygon(BLACK, [(0, 0, 0), (across, 0, 0), (across, strip, 0), (0, strip, 0)])
                for bay in range(0, across, 100):
                    model.polygon(WHITE, [(bay, strip / 2 - 100, 0.3), (bay + 4, strip / 2 - 100, 0.3),
                                          (bay + 4, strip / 2 + 100, 0.3), (bay, strip / 2 + 100, 0.3)])
            scenery.place('car_park', (x, y, 0))


def walls(scenery):
    """The walls, grey with an orange band outside and the store's livery inside, with the garden doors to the west and
    the entrance to the south."""
    band = HEIGHT - BAND

    def wall(name, title, low, high, outside):
        model, new = scenery.model(name, title)
        if not new:
            return model
        (x0, y0, z0), (x1, y1, z1) = low, high
        model.box((x0, y0, z0), (x1, y1, z1), LIGHT_GREY)
        model.solid(low, high)
        if z1 > band:
            # The orange band, just outside the wall's outer face.
            if outside in ('south', 'north'):
                y = y0 - 0.5 if outside == 'south' else y1 + 0.5
                model.polygon(ORANGE, [(x0, y, band), (x1, y, band), (x1, y, z1), (x0, y, z1)])
            else:
                x = x0 - 0.5 if outside == 'west' else x1 + 0.5
                model.polygon(ORANGE, [(x, y0, band), (x, y1, band), (x, y1, z1), (x, y0, z1)])
        # The livery, just inside the wall's inner face, where the wall reaches it: not over the garden doors.
        for colour, (bottom, top) in ((ORANGE, LIVERY_BAND), (WHITE, LIVERY_STRIPE)):
            bottom = max(bottom, z0)
            if top <= bottom:
                continue
            if outside in ('south', 'north'):
                y = y1 + 0.5 if outside == 'south' else y0 - 0.5
                model.polygon(colour, [(x0, y, bottom), (x1, y, bottom), (x1, y, top), (x0, y, top)])
            else:
                x = x1 + 0.5 if outside == 'west' else x0 - 0.5
                model.polygon(colour, [(x, y0, bottom), (x, y1, bottom), (x, y1, top), (x, y0, top)])
        return model

    # Each wall is cut into pieces of at most 1200 along it, each placed at its own west or south end.
    def run(prefix, title, start, end, across, outside, gaps):
        cuts = sorted({start, end, *[g[0] for g in gaps], *[g[1] for g in gaps]})
        for a, b in zip(cuts, cuts[1:]):
            gap = next((g for g in gaps if g[0] == a and g[1] == b), None)
            position = a
            while position < b:
                length = min(1200, b - position)
                name = f'{prefix}_{length}' + (f'_lintel{gap[2]}' if gap else '')
                low_z = gap[2] if gap else 0
                if outside in ('south', 'north'):
                    y0 = across if outside == 'north' else across - WALL
                    wall(name, title, (0, y0, low_z), (length, y0 + WALL, HEIGHT), outside)
                    scenery.place(name, (position, 0, 0))
                else:
                    x0 = across if outside == 'east' else across - WALL
                    wall(name, title, (x0, 0, low_z), (x0 + WALL, length, HEIGHT), outside)
                    scenery.place(name, (0, position, 0))
                position += length

    run('wall_south', 'the south wall', -WALL, WIDTH + WALL, 0, 'south', [ENTRANCE])
    run('wall_north', 'the north wall', -WALL, WIDTH + WALL, DEPTH, 'north', [])
    run('wall_west', 'the west wall, on the garden', 0, DEPTH, 0, 'west', [GARDEN_DOORS])
    run('wall_east', 'the east wall', 0, DEPTH, WIDTH, 'east', [])


def slug(name):
    """A department's name as part of a model's name: "BATH & TOILETS" is bath_toilets."""
    return name.lower().replace(' & ', '_').replace(' ', '_')


def rack(scenery, department, height, colours, length):
    """A double-sided run of shelving, `length` long north to south: orange uprights and beams, a dark back, and goods."""
    name = f'rack_{slug(department)}_{length}'
    if name in scenery.models:
        return name
    half = RACK_DEPTH / 2
    # From afar, a band of the goods' colours along each shelf, without the bays, beams and uprights.
    far, _ = scenery.model(f'{name}_far', f'a run of {department.lower()} shelving, {length} long, from afar')
    far.polygon(BLACK, [(0, 0, 0), (0, length, 0), (0, length, height), (0, 0, height)])
    for side in (-1, 1):
        face = side * (half - 4)
        for index in range(4):
            level = height * index / 4
            far.polygon(colours[(index * 3 + (side > 0)) % len(colours)],
                        [(face, 0, level + 3), (face, length, level + 3), (face, length, level + height / 5), (face, 0, level + height / 5)])
    far.polygon(ORANGE, [(-half, 0, height), (half, 0, height), (half, length, height), (-half, length, height)])
    for end in (0, length):
        far.polygon(DARK_GREY, [(-half, end, 0), (half, end, 0), (half, end, height), (-half, end, height)])
    model, _ = scenery.model(name, f'a run of {department.lower()} shelving, {length} long')
    model.far(far, FAR_SHELVING)
    model.solid((-half, 0, 0), (half, length, height))
    model.polygon(BLACK, [(0, 0, 0), (0, length, 0), (0, length, height), (0, 0, height)])
    levels = [height * i / 4 for i in range(4)]
    bays = max(1, round(length / 120))
    bay = length / bays
    for side in (-1, 1):
        x = side * half
        face = side * (half - 4)
        for index, level in enumerate(levels):
            # The goods on each shelf, a block to a bay, in the department's colours.
            for b in range(bays):
                colour = colours[(index * 3 + b + (side > 0)) % len(colours)]
                top = level + (height / 4) * 0.8
                model.polygon(colour, [(face, b * bay + 6, level + 3), (face, (b + 1) * bay - 6, level + 3),
                                       (face, (b + 1) * bay - 6, top), (face, b * bay + 6, top)])
            # The shelf's orange beam along its front.
            model.polygon(ORANGE, [(x, 0, level), (x, length, level), (x, length, level + 4), (x, 0, level + 4)])
        for b in range(bays + 1):
            y = min(b * bay, length - 4)
            model.polygon(ORANGE, [(x, y, 0), (x, y + 4, 0), (x, y + 4, height), (x, y, height)])
    model.polygon(ORANGE, [(-half, 0, height), (half, 0, height), (half, length, height), (-half, length, height)])
    if department == 'LIGHTING':
        # Lamps on show along the top of the run, each on a short stand.
        for b in range(bays):
            y = (b + 0.5) * bay
            model.line(DARK_GREY, [(0, y, height), (0, y, height + 18)])
            model.disc(YELLOW if b % 2 else WHITE, 16, (0, y, height + 22))
    for end in (0, length):
        model.polygon(DARK_GREY, [(-half, end, 0), (half, end, 0), (half, end, height), (-half, end, height)])
    return name


def lumber_rack(scenery, height, length):
    """A cantilever rack of lumber: orange columns with arms, stacked with pale planks."""
    name = f'rack_lumber_{length}'
    if name in scenery.models:
        return name
    reach = RACK_DEPTH / 2
    # From afar, the planks' faces alone.
    far, _ = scenery.model(f'{name}_far', f'a cantilever rack of lumber, {length} long, from afar')
    for level in range(4):
        z = level * height / 4 + 4
        for side in (-1, 1):
            far.polygon(WOOD, [(side * reach, 0, z), (side * reach, length, z), (side * reach, length, z + height / 4 - 18), (side * reach, 0, z + height / 4 - 18)])
    for end in (0, length):
        far.polygon(ORANGE, [(-4, end, 0), (4, end, 0), (4, end, height), (-4, end, height)])
    model, _ = scenery.model(name, f'a cantilever rack of lumber, {length} long')
    model.far(far, FAR_SHELVING)
    model.solid((-RACK_DEPTH / 2, 0, 0), (RACK_DEPTH / 2, length, height))
    columns = max(2, round(length / 150) + 1)
    for c in range(columns):
        y = c * (length - 6) / (columns - 1)
        model.box((-4, y, 0), (4, y + 6, height), ORANGE)
    for level in range(4):
        z = level * height / 4 + 4
        for side in (-1, 1):
            model.box((4 if side > 0 else -reach, 0, z), (reach if side > 0 else -4, length, z + height / 4 - 18), WOOD,
                      sides={'west': WOOD, 'east': WOOD, 'north': LIGHT_GREY, 'south': LIGHT_GREY})
    return name


def cage(scenery):
    """A locked cage for an alien: black bars on an orange frame."""
    size, tall = 70, 80
    if 'cage' in scenery.models:
        return 'cage'
    # From afar, its frame and corner bars.
    far, _ = scenery.model('cage_far', 'a locked cage, from afar')
    for z in (0, tall):
        far.line(ORANGE, [(-size / 2, -size / 2, z), (size / 2, -size / 2, z), (size / 2, size / 2, z), (-size / 2, size / 2, z), (-size / 2, -size / 2, z)])
    for x, y in ((-1, -1), (1, -1), (1, 1), (-1, 1)):
        far.line(BLACK, [(x * size / 2, y * size / 2, 0), (x * size / 2, y * size / 2, tall)])
    model, _ = scenery.model('cage', 'a locked cage, an alien inside')
    model.far(far, FAR_CAGE)
    for z in (0, tall):
        model.line(ORANGE, [(-size / 2, -size / 2, z), (size / 2, -size / 2, z), (size / 2, size / 2, z),
                            (-size / 2, size / 2, z), (-size / 2, -size / 2, z)])
    for step in range(0, 8):
        t = -size / 2 + step * size / 7
        for a, b in (((t, -size / 2), (t, size / 2)), ((-size / 2, t), (size / 2, t))):
            model.line(BLACK, [(a[0], a[1], 0), (a[0], a[1], tall)])
            model.line(BLACK, [(b[0], b[1], 0), (b[0], b[1], tall)])
    model.line(YELLOW, [(-6, -size / 2 - 1, tall * 0.55), (6, -size / 2 - 1, tall * 0.55)])
    return 'cage'


def board(scenery, text, name, cell, base, posts=False, beam=0, pole=False):
    """A sign: an orange board with white letters on both faces, `base` up, on two posts from the floor, on one pole,
    or on an orange beam `beam` long."""
    if name in scenery.models:
        return name
    _, width = text_rectangles(text, cell)
    margin = cell * 2
    length = width + margin * 2
    tall = cell * 7 + margin * 2
    half = length / 2
    # From afar, the board without its letters.
    far, _ = scenery.model(f'{name}_far', f'the sign "{text}", from afar')
    model, _ = scenery.model(name, f'the sign "{text}"')
    model.far(far, cell * FAR_SIGN_CELLS)
    def mount(each):
        if pole:
            each.box((-5, -5, 0), (5, 5, base), LIGHT_GREY)
        if posts:
            for x in (-half * 0.7, half * 0.7):
                each.box((x - 3, -2, 0), (x + 3, 2, base), DARK_GREY)
        if beam:
            each.box((-beam / 2, -4, base - 6), (beam / 2, 4, base), ORANGE)

    far.box((-half, -3, base), (half, 3, base + tall), ORANGE, top=WHITE)
    mount(far)
    model.box((-half, -3, base), (half, 3, base + tall), ORANGE, top=WHITE)
    for side in (-1, 1):
        y = side * 3.5
        start = -half + margin if side < 0 else half - margin
        model.text(text, WHITE, (start, y, base + tall - margin), (1 if side < 0 else -1, 0), cell)
    mount(model)
    return name


def store_sign(scenery, name, facing):
    """The store's name on its facade: a long orange panel with the name in white and a line below it."""
    model, new = scenery.model(name, f'the store\'s sign, facing {facing}')
    if not new:
        return name
    cell, small = 18, 8
    _, width = text_rectangles(SIGN_NAME, cell)
    _, line_width = text_rectangles(SIGN_LINE, small)
    length = width + cell * 6
    tall = cell * 7 + small * 7 + cell * 5
    across, out = {'south': ((1, 0), (0, -1)), 'west': ((0, -1), (-1, 0))}[facing]
    # The panel, set out from the wall, in the panel's own axes: u along it, the wall behind it.
    def at(u, z, depth):
        return (across[0] * u + out[0] * depth, across[1] * u + out[1] * depth, z)
    model.polygon(ORANGE, [at(-length / 2, 0, 2), at(length / 2, 0, 2), at(length / 2, tall, 2), at(-length / 2, tall, 2)])
    model.polygon(WHITE, [at(-length / 2 - 3, -3, 1), at(length / 2 + 3, -3, 1),
                          at(length / 2 + 3, tall + 3, 1), at(-length / 2 - 3, tall + 3, 1)])
    top = tall - cell * 2
    start = at(-width / 2, top, 3)
    model.text(SIGN_NAME, WHITE, start, across, cell)
    start = at(-line_width / 2, top - cell * 7 - cell * 1.5, 3)
    model.text(SIGN_LINE, WHITE, start, across, small)
    return name


def layout():
    """Where the shelving, aisles and cages go: for each department with shelving, its name, shelf height and colours,
    the runs' middles west to east, their south and north ends, and whether they stand north of the main aisle; and the
    cages, each at the end of a run on the main aisle."""
    departments, cages = [], []
    for name, west, east, south, north, height, colours in DEPARTMENTS:
        if height == 0:
            continue
        north_side = south == MAIN_AISLE[1]
        start, end = (south + 100, north) if north_side else (south, north - 100)
        count = int((east - west - AISLE_WIDTH) // RACK_PITCH)
        first = west + (east - west - (count * RACK_PITCH - AISLE_WIDTH)) / 2 + RACK_DEPTH / 2
        racks = [first + i * RACK_PITCH for i in range(count)]
        departments.append((name, height, colours, racks, start, end, north_side))
        for i in range(CAGES_PER_DEPARTMENT.get(name, 0)):
            cages.append((racks[i % count] + (AISLE_WIDTH / 2 if i >= count else 0), start - 50 if north_side else end + 50))
    return departments, cages


# The outside, around the store, in the store's coordinates. The access road runs south from the entrance across the
# car park's edge to a roundabout on a road from west to east; a strip of small units faces that road; the loading dock
# is on the north wall and the lumber yard east of the store. The car park keeps rows of bays free near the entrance,
# and the dock, yard and units their forecourts, for what the missions place.
ROAD_WIDTH = 120
ROAD_Y = -2300                            # The road from west to east, south of the car park.
ROAD_ENDS = (-4800, 9600)
ACCESS_X = (ENTRANCE[0] + ENTRANCE[1]) / 2  # The access road, from the roundabout to the car park, on the entrance's line.
ROUNDABOUT = 300                          # Its ring's radius; the island's is half of it.
UNITS = (3400, -2800, 6, 300, 200)        # The strip of units: west end, south side, how many, each one's width and depth.
DOCK = (3000, 5000, 600)                  # The loading dock's apron on the north wall: west and east ends, depth.
YARD = (5260, 6460, 200, 3000)            # The lumber yard, east of the store: west and east, south and north.
CAR_COLOURS = [RED, BLUE, WHITE, LIGHT_GREY, YELLOW, CYAN, BLACK, LIGHT_RED]
UNIT_COLOURS = [RED, BLUE, YELLOW, CYAN, LIGHT_GREEN, PINK]
FREE_BAYS = range(36, 44)                 # Bays in the car park's far row kept free, for targets.
FAR_OUTSIDE = 1500


def octagon(radius, z):
    return [(radius * math.cos(math.pi / 8 + i * math.pi / 4), radius * math.sin(math.pi / 8 + i * math.pi / 4), z) for i in range(8)]


def far_pair(scenery, name, title):
    """A model and, written before it, its far model, both new; the far model is drawn from FAR_OUTSIDE off."""
    far, _ = scenery.model(f'{name}_far', f'{title}, from afar')
    model, _ = scenery.model(name, title)
    model.far(far, FAR_OUTSIDE)
    return model, far


def car(scenery, colour):
    """A parked car, nose north: a body and a cabin with blue windows. From afar a block, and further off its roof alone."""
    name = f'car_{colour}'
    if name not in scenery.models:
        roof, _ = scenery.model(f'{name}_roof', 'a parked car, from far off')
        roof.polygon(colour, [(-20, -45, 22), (20, -45, 22), (20, 45, 22), (-20, 45, 22)])
        model, far = far_pair(scenery, name, 'a parked car')
        far.box((-20, -45, 3), (20, 45, 22), colour)
        far.far(roof, FAR_OUTSIDE * 2)
        model.box((-20, -45, 3), (20, 45, 16), colour)
        model.box((-17, -22, 16), (17, 18, 28), LIGHT_BLUE, top=colour)
    return name


def light_pole(scenery):
    """A car park's light: a grey pole and a lamp head."""
    if 'light_pole' not in scenery.models:
        model, far = far_pair(scenery, 'light_pole', 'a car park\'s light on its pole')
        far.polygon(DARK_GREY, [(-2, 0, 0), (2, 0, 0), (2, 0, 150), (-2, 0, 150)])
        far.polygon(WHITE, [(-12, -4, 153), (12, -4, 153), (12, 4, 153), (-12, 4, 153)])
        model.box((-2, -2, 0), (2, 2, 150), DARK_GREY)
        model.box((-12, -4, 150), (12, 4, 156), LIGHT_GREY, top=WHITE)
    return 'light_pole'


def trolley_bay(scenery):
    """A shelter for the shopping trolleys: an orange back and a grey roof on two posts."""
    model, new = scenery.model('trolley_bay', 'a trolley bay')
    if new:
        model.polygon(ORANGE, [(-50, 10, 0), (50, 10, 0), (50, 10, 40), (-50, 10, 40)])
        model.polygon(LIGHT_GREY, [(-52, -12, 42), (52, -12, 42), (52, 12, 42), (-52, 12, 42)])
        for x in (-50, 50):
            model.polygon(DARK_GREY, [(x, -10, 0), (x, 10, 0), (x, 10, 42), (x, -10, 42)])
    return 'trolley_bay'


def car_park(scenery):
    """Cars in most of the bays, lights between and along the rows, trolley bays near the entrance."""
    strip = (-PARKING - WALL) / 2
    rows = [-WALL - strip / 2, -WALL - strip * 1.5]
    for row, y in enumerate(rows):
        for bay in range(WIDTH // 100):
            if row == 1 and bay in FREE_BAYS:
                continue
            # About two bays in three are taken, the same ones every time.
            if (bay * 37 + row * 11) % 10 >= 7:
                continue
            scenery.place(car(scenery, CAR_COLOURS[(bay * 5 + row * 3) % len(CAR_COLOURS)]), (bay * 100 + 52, y, 0))
    for x in range(325, WIDTH, 650):
        scenery.place(light_pole(scenery), (x, -WALL - strip, 0))
        scenery.place(light_pole(scenery), (x, PARKING + 10, 0))
    for x in (ACCESS_X - 400, ACCESS_X + 400):
        for y in rows:
            scenery.place(trolley_bay(scenery), (x, y + 140, 0))


def road(scenery, length, along_x):
    """A stretch of road `length` long, with white dashes down its middle; from afar the asphalt alone."""
    name = f'road_{"ew" if along_x else "ns"}_{round(length)}'
    if name not in scenery.models:
        model, far = far_pair(scenery, name, f'a stretch of road, {round(length)} long')
        half = ROAD_WIDTH / 2

        def flat(each, a0, a1, b0, b1, z, colour):
            corners = [(a0, b0), (a1, b0), (a1, b1), (a0, b1)]
            each.polygon(colour, [((a, b, z) if along_x else (b, a, z)) for a, b in corners])
        for each in (far, model):
            flat(each, 0, length, -half, half, 0.2, BLACK)
        for start in range(40, int(length) - 60, 200):
            flat(model, start, start + 60, -1.5, 1.5, 0.4, WHITE)
    return name


def roads(scenery):
    """The road from west to east through the roundabout, and the access road north from it to the car park."""
    def run(start, end, along_x, fixed):
        position = start
        while position < end:
            length = min(1200, end - position)
            scenery.place(road(scenery, length, along_x), ((position, fixed, 0) if along_x else (fixed, position, 0)))
            position += length
    run(ROAD_ENDS[0], ACCESS_X - ROUNDABOUT + 20, True, ROAD_Y)
    run(ACCESS_X + ROUNDABOUT - 20, ROAD_ENDS[1], True, ROAD_Y)
    run(ROAD_Y + ROUNDABOUT - 20, PARKING, False, ACCESS_X)
    model, new = scenery.model('roundabout', 'the roundabout, with a planter on its island')
    if new:
        model.polygon(BLACK, octagon(ROUNDABOUT, 0.2))
        model.polygon(WHITE, octagon(ROUNDABOUT / 2 + 10, 0.4))
        model.polygon(LIGHT_GREEN, octagon(ROUNDABOUT / 2, 0.6))
        model.box((-30, -30, 0.6), (30, 30, 20), ORANGE, top=LIGHT_GREEN)
    scenery.place('roundabout', (ACCESS_X, ROAD_Y, 0))
    # The store's name on a tall sign by the access road, facing the road both ways.
    scenery.place(board(scenery, SIGN_NAME, 'sign_road', 14, 300, pole=True), (ACCESS_X + 260, ROAD_Y + 520, 0))


def units(scenery):
    """A strip of small units across the road from the car park, each with a coloured fascia, a window and a door, and
    a forecourt before them; no names."""
    west, south, count, width, depth = UNITS
    for index in range(count):
        colour = UNIT_COLOURS[index % len(UNIT_COLOURS)]
        name = f'unit_{colour}'
        if name not in scenery.models:
            model, far = far_pair(scenery, name, 'a small unit')
            for each in (far, model):
                each.box((0, 0, 0), (width, depth, 120), LIGHT_GREY, top=DARK_GREY)
                each.polygon(colour, [(0, depth + 0.5, 95), (width, depth + 0.5, 95), (width, depth + 0.5, 115), (0, depth + 0.5, 115)])
            model.polygon(LIGHT_BLUE, [(20, depth + 0.5, 10), (200, depth + 0.5, 10), (200, depth + 0.5, 80), (20, depth + 0.5, 80)])
            model.polygon(DARK_GREY, [(220, depth + 0.5, 0), (270, depth + 0.5, 0), (270, depth + 0.5, 80), (220, depth + 0.5, 80)])
            model.solid((0, 0, 0), (width, depth, 120))
        scenery.place(name, (west + index * width, south, 0))
    model, new = scenery.model('forecourt', 'a stretch of the units\' forecourt')
    if new:
        model.polygon(LIGHT_GREY, [(0, 0, 0.1), (width * count / 2, 0, 0.1), (width * count / 2, 180, 0.1), (0, 180, 0.1)])
    for half in range(2):
        scenery.place('forecourt', (west + half * width * count / 2, south + depth, 0))


def lorry(scenery, colour):
    """A lorry backed up to the dock, cab to the north: a white trailer and a coloured cab."""
    name = f'lorry_{colour}'
    if name not in scenery.models:
        model, far = far_pair(scenery, name, 'a lorry at the loading dock')
        far.box((-25, -100, 6), (25, 150, 75), WHITE, top=LIGHT_GREY)
        model.box((-25, -100, 12), (25, 100, 75), WHITE, top=LIGHT_GREY)
        model.box((-25, 105, 6), (25, 150, 60), colour)
        model.polygon(LIGHT_BLUE, [(-20, 150.5, 35), (20, 150.5, 35), (20, 150.5, 55), (-20, 150.5, 55)])
        model.solid((-25, -100, 0), (25, 150, 75))
    return name


def loading_dock(scenery):
    """On the north wall, toward tool rental: a grey apron, four roller doors, lorries at two and stacks of pallets."""
    west, east, depth = DOCK
    apron, new = scenery.model('dock_apron', 'a stretch of the loading dock\'s apron')
    if new:
        apron.polygon(DARK_GREY, [(0, 0, 0.1), ((east - west) / 2, 0, 0.1), ((east - west) / 2, depth, 0.1), (0, depth, 0.1)])
    for half in range(2):
        scenery.place('dock_apron', (west + half * (east - west) / 2, DEPTH + WALL, 0))
    door, new = scenery.model('dock_door', 'a roller door at the loading dock, with an orange lintel')
    if new:
        y = DEPTH + WALL + 0.5
        door.polygon(DARK_GREY, [(-60, y, 0), (60, y, 0), (60, y, 140), (-60, y, 140)])
        door.polygon(ORANGE, [(-70, y + 0.2, 140), (70, y + 0.2, 140), (70, y + 0.2, 155), (-70, y + 0.2, 155)])
    doors = [west + (east - west) * (i + 0.5) / 4 for i in range(4)]
    for x in doors:
        scenery.place('dock_door', (x, 0, 0))
    for x, colour in ((doors[0], RED), (doors[2], BLUE)):
        scenery.place(lorry(scenery, colour), (x, DEPTH + WALL + 110, 0))
    stacks, new = scenery.model('pallets', 'pallets stacked in threes')
    if new:
        for i in range(3):
            stacks.box((i * 50, 0, 0), (i * 50 + 40, 40, 30 + 10 * i), WOOD)
    for x in (doors[1] - 70, doors[3] - 70):
        scenery.place('pallets', (x, DEPTH + WALL + depth - 100, 0))


def lumber_yard(scenery):
    """East of the store: stacks of lumber and of blocks on a grey yard, room left for what the missions place."""
    west, east, south, north = YARD
    yard, new = scenery.model('yard', 'a stretch of the lumber yard')
    if new:
        yard.polygon(LIGHT_GREY, [(0, 0, 0.1), (east - west, 0, 0.1), (east - west, (north - south) / 4, 0.1), (0, (north - south) / 4, 0.1)])
    for quarter in range(4):
        scenery.place('yard', (west, south + quarter * (north - south) / 4, 0))
    lumber, new = scenery.model('lumber_stack', 'a stack of lumber')
    if new:
        lumber.box((0, 0, 0), (60, 160, 50), WOOD, sides={'south': LIGHT_GREY, 'north': LIGHT_GREY})
        lumber.solid((0, 0, 0), (60, 160, 50))
    blocks, new = scenery.model('block_stack', 'a stack of blocks on a pallet')
    if new:
        blocks.box((0, 0, 0), (80, 80, 40), LIGHT_GREY, top=WHITE)
    for column in range(3):
        for row in range(4):
            scenery.place('lumber_stack', (west + 100 + column * 160, south + 200 + row * 260, 0))
    for row in range(6):
        scenery.place('block_stack', (east - 260, south + 1500 + row * 180, 0))


def garden_stock(scenery):
    """In the garden centre: sheds for sale along its north fence, planters and stacks of pavers along its south."""
    west, _ = GARDEN
    shed, new = scenery.model('shed', 'a garden shed for sale')
    if new:
        shed.box((0, 0, 0), (100, 80, 60), WOOD)
        shed.polygon(DARK_GREY, [(0, -5, 55), (100, -5, 55), (100, 40, 85), (0, 40, 85)])
        shed.polygon(DARK_GREY, [(0, 85, 55), (100, 85, 55), (100, 40, 85), (0, 40, 85)])
        shed.polygon(DARK_GREY, [(40, -0.5, 0), (60, -0.5, 0), (60, -0.5, 45), (40, -0.5, 45)])
        shed.solid((0, 0, 0), (100, 80, 85))
    for x in range(west + 200, -300, 400):
        scenery.place('shed', (x, DEPTH + 80, 0))
    planter, new = scenery.model('planter', 'a planter for sale, planted')
    if new:
        planter.box((0, 0, 0), (60, 30, 20), ORANGE, top=LIGHT_GREEN)
    pavers, new = scenery.model('pavers', 'a stack of pavers')
    if new:
        pavers.box((0, 0, 0), (50, 50, 30), LIGHT_GREY)
    for index, x in enumerate(range(west + 150, -200, 300)):
        scenery.place('pavers' if index % 3 == 2 else 'planter', (x, 40, 0))


def tree(scenery):
    """A tree: a trunk as two crossed slats and a round crown. From afar, its crown alone."""
    if 'tree' not in scenery.models:
        model, far = far_pair(scenery, 'tree', 'a tree')
        for each in (far, model):
            each.disc(LIGHT_GREEN, 90, (0, 0, 95))
        model.polygon(WOOD, [(-4, 0, 0), (4, 0, 0), (4, 0, 70), (-4, 0, 70)])
        model.polygon(WOOD, [(0, -4, 0), (0, 4, 0), (0, 4, 70), (0, -4, 70)])
        model.disc(GREEN, 60, (10, 8, 120))
    return 'tree'


def trees(scenery):
    """Trees along both sides of the road, along the car park's south edge and behind the units."""
    for x in range(ROAD_ENDS[0] + 200, ROAD_ENDS[1], 500):
        if abs(x - ACCESS_X) < ROUNDABOUT + 200:
            continue
        scenery.place(tree(scenery), (x, ROAD_Y + 170, 0))
        if not UNITS[0] - 100 < x < UNITS[0] + UNITS[2] * UNITS[3] + 100:
            scenery.place(tree(scenery), (x, ROAD_Y - 170, 0))
    for x in range(200, WIDTH, 400):
        if abs(x - ACCESS_X) > ROAD_WIDTH:
            scenery.place(tree(scenery), (x, PARKING - 60, 0))
    for index in range(UNITS[2] + 1):
        scenery.place(tree(scenery), (UNITS[0] + index * UNITS[3], UNITS[1] - 80, 0))


def outside(scenery):
    car_park(scenery)
    roads(scenery)
    units(scenery)
    loading_dock(scenery)
    lumber_yard(scenery)
    garden_stock(scenery)
    trees(scenery)


def roof_space(scenery):
    """The roof's slabs, as a box the chase camera keeps out of, so that it stays under the roof inside the store and
    above it outside: the slabs themselves are the original's forcefields, which it passes through."""
    model, _ = scenery.model('roof_space', 'the roof, which the chase camera keeps out of')
    half_x, half_y = roof_extent()
    roof = HEIGHT + ROOF_GAP
    model.camera_block((WIDTH / 2 - half_x, DEPTH / 2 - half_y, roof - ROOF_THICKNESS), (WIDTH / 2 + half_x, DEPTH / 2 + half_y, roof + ROOF_THICKNESS))
    scenery.place('roof_space', (0, 0, 0))


def store(scenery):
    floor(scenery)
    walls(scenery)
    roof_space(scenery)
    # The store's name over the entrance, and over the garden doors for the airstrip.
    scenery.place(store_sign(scenery, 'sign_south', 'south'), ((ENTRANCE[0] + ENTRANCE[1]) / 2, -WALL, ENTRANCE[2] + 25))
    scenery.place(store_sign(scenery, 'sign_west', 'west'), (-WALL, (GARDEN_DOORS[0] + GARDEN_DOORS[1]) / 2, GARDEN_DOORS[2] + 6))
    departments, cages = layout()
    aisle_number = 1
    for name, height, colours, racks, start, end, north_side in departments:
        # Runs of shelving north to south, with an aisle wide enough to fly down between each two.
        for x in racks:
            model = lumber_rack(scenery, height, end - start) if name == 'LUMBER' else rack(scenery, name, height, colours, end - start)
            scenery.place(model, (x, start, 0))
        # Each aisle's number, on a beam across its end on the main aisle, from the top of one run to the next.
        edge = start + 2 if north_side else end - 2
        for x in racks[:-1]:
            scenery.place(board(scenery, f'{aisle_number}', f'aisle_{aisle_number}', 6, height + 6, beam=RACK_PITCH),
                          (x + RACK_PITCH / 2, edge, 0))
            aisle_number += 1
        # The department's sign, on posts before its middle run, facing the main aisle.
        middle = racks[len(racks) // 2] - (RACK_PITCH / 2 if len(racks) % 2 == 0 else 0)
        sign = board(scenery, name, f'department_{slug(name)}', 10, height + 60, posts=True)
        scenery.place(sign, (middle, start - 80 if north_side else end + 80, 0))
    for position in cages:
        scenery.place(cage(scenery), position + (0,))
    scenery.place(toilets(scenery), toilets_position(departments) + (0,))
    tool_rental(scenery, *next(d[1:4] for d in DEPARTMENTS if d[0] == 'TOOL RENTAL'))
    garden(scenery)
    outside(scenery)


def toilets_position(departments):
    """Where the toilet display stands: east of bath's runs, along the main aisle."""
    bath = next(d for d in departments if d[0] == 'BATH & TOILETS')
    return (bath[3][0] + RACK_DEPTH, bath[5] + 30)


def toilets(scenery):
    """Toilets on show: a low orange platform along the main aisle, with five white toilets on it."""
    model, new = scenery.model('toilet_display', 'a platform of toilets on show')
    if new:
        model.box((0, 0, 0), (500, 60, 10), ORANGE, top=LIGHT_GREY)
        for x in TOILETS:
            model.box((x - 10, 18, 10), (x + 10, 34, 26), WHITE)
            model.box((x - 14, 10, 26), (x + 14, 36, 34), WHITE, top=LIGHT_BLUE)
            model.box((x - 16, 36, 10), (x + 16, 46, 56), WHITE)
    return 'toilet_display'


def tool_rental(scenery, west, east, south):
    """Tool rental: an orange counter, rental machines in rows and room for the orb."""
    model, new = scenery.model('tool_rental', 'tool rental\'s counter and machines')
    if new:
        for (x0, y0), (x1, y1) in RENTAL_COUNTER:
            model.box((x0, y0, 0), (x1, y1, 50), ORANGE, top=WHITE)
        for x, y, yellow in RENTAL_MACHINES:
            model.box((x, y, 0), (x + 60, y + 50, 30), YELLOW if yellow else ORANGE, top=DARK_GREY)
            model.box((x + 10, y + 10, 30), (x + 30, y + 40, 55), DARK_GREY)
    scenery.place('tool_rental', (west + RENTAL[0], south + RENTAL[1], 0))
    scenery.place(board(scenery, 'TOOL RENTAL', 'department_tool_rental', 10, 300, posts=True), ((west + east) / 2, south + 160, 0))


def garden(scenery):
    """The garden centre, outside to the west: a fence, beds of plants either side of the airstrip, and benches."""
    west, east = GARDEN
    span = (DEPTH + 2 * (WALL + 40)) / 4
    # From afar, the fences' posts as flat slats and the beds as plain blocks of green, without their plants.
    far, _ = scenery.model('garden_fence_far', 'a stretch of the garden centre\'s fence, from afar')
    for x in range(0, 1201, 100):
        far.polygon(ORANGE, [(x - 3, 0, 0), (x + 3, 0, 0), (x + 3, 0, 60), (x - 3, 0, 60)])
    for z in (20, 40, 60):
        far.line(BLACK, [(0, 0, z), (1200, 0, z)])
    far_side, _ = scenery.model('garden_fence_side_far', 'a stretch of the garden centre\'s fence, north to south, from afar')
    for post in range(11):
        y = post * span / 10
        far_side.polygon(ORANGE, [(0, y - 3, 0), (0, y + 3, 0), (0, y + 3, 60), (0, y - 3, 60)])
    for z in (20, 40, 60):
        far_side.line(BLACK, [(0, 0, z), (0, span, z)])
    far_beds, _ = scenery.model('garden_beds_far', 'beds of plants and a bench of pots, from afar')
    for row in range(4):
        y = row * 220
        far_beds.box((0, y, 0), (900, y + 120, 30), DARK_GREY, top=LIGHT_GREEN)
    far_beds.box((0, 900, 0), (900, 960, 30), ORANGE, top=RED)
    model, new = scenery.model('garden_fence', 'a stretch of the garden centre\'s fence')
    model.far(far, FAR_GARDEN)
    if new:
        for x in range(0, 1201, 100):
            model.box((x - 3, -3, 0), (x + 3, 3, 60), ORANGE)
        for z in (20, 40, 60):
            model.line(BLACK, [(0, 0, z), (1200, 0, z)])
    side, new = scenery.model('garden_fence_side', 'a stretch of the garden centre\'s fence, north to south')
    side.far(far_side, FAR_GARDEN)
    if new:
        for post in range(11):
            y = post * span / 10
            side.box((-3, y - 3, 0), (3, y + 3, 60), ORANGE)
        for z in (20, 40, 60):
            side.line(BLACK, [(0, 0, z), (0, span, z)])
    for x in range(west, east, 1200):
        scenery.place('garden_fence', (x, -WALL - 40, 0))
        scenery.place('garden_fence', (x, DEPTH + WALL + 40, 0))
    for stretch in range(4):
        scenery.place('garden_fence_side', (west, -WALL - 40 + stretch * span, 0))
    beds, new = scenery.model('garden_beds', 'beds of plants and a bench of pots')
    beds.far(far_beds, FAR_GARDEN)
    if new:
        for row in range(4):
            y = row * 220
            beds.box((0, y, 0), (900, y + 120, 12), DARK_GREY, top=LIGHT_GREEN)
            for plant in range(10, 900, 60):
                beds.disc(GREEN if (plant // 60 + row) % 2 else LIGHT_GREEN, 40, (plant + 20, y + 60, 30))
        beds.box((0, 900, 0), (900, 960, 30), ORANGE, top=RED)
    for x in (west + 300, west + 1400, west + 2500):
        scenery.place('garden_beds', (x, 150, 0))
        scenery.place('garden_beds', (x, DEPTH - 1110, 0))


# The objects: the airstrip down the garden centre's middle, toward the garden doors, and the aliens.
RUNWAY_Y = (GARDEN_DOORS[0] + GARDEN_DOORS[1]) / 2
RUNWAY_EAST = -350
RUNWAY_PIECE = 327.68
TOWER_TO_START = (-1280.71, -160)           # Where a control tower sets the world's start, from itself, as the original's does.
BOARDING = 80                             # How far south of the start the original moves the aircraft its pilot boards first,
                                          # turning it east: the start is that far north of the runway's centre line.
SPARES = 3                                # Aircraft parked by the airstrip besides the one a free flight boards.
PARKING_SPACING = 72                      # Between parked aircraft, as the original lines them up west from the start.
PARKED = (224, 250, 0)                    # A parked aircraft's attitude, as the original's worlds store it: nose to the
                                          # south-east, toward the runway, and its tail on the ground.
ROOF_ORANGE, ROOF_WHITE = 0x2139, 0x7139    # A forcefield's flags, as the original's give them, at qualities 2 and 7.
OBJECT_TYPES = {name: index for index, name in enumerate('''generator_orb mindbender aircraft radar_dish radar_base runway_piece
    control_tower ground_crew shard_2 shard incendiary_fragment kla_site ground_vehicle vehicle_site forcefield_z1 forcefield_x
    forcefield_y forcefield_z puff explosion bomb missile aa_shell aaa_site kla flotsam_1 flotsam_2 fuel_dump internal_aircraft
    propeller bullets survey_marker crater destroyed_fuel_dump tower_doorway runway_end runway_end_1 fence_1 fence_1a fence_1b
    barrage_balloon bee_swarm mortar destroyed_generator_orb wire_forcefield_z1 wire_forcefield_x wire_forcefield_y
    wire_forcefield_z rescue_van shell saucer saucer_site tet objective_saucer small_wire_forcefield_x small_wire_forcefield_y
    small_wire_forcefield_z alien portal small_step_forcefield filled_small_step_forcefield'''.split())}


def roof_slabs():
    """How many slabs the roof has across the store and along it."""
    return round((WIDTH + 2 * WALL) / ROOF_PITCH + 0.5), round((DEPTH + 2 * WALL) / ROOF_PITCH + 0.5)


def roof_extent():
    """How far the roof's slabs reach from the store's middle, across it and along it."""
    across, along = roof_slabs()
    return (across - 1) * ROOF_PITCH / 2 + SLAB / 2, (along - 1) * ROOF_PITCH / 2 + SLAB / 2


# The store's own models of two of the original's objects, drawn in their place in this world alone, by both renderers.
# They are in the replacement models' format (docs/replacement-models.md), in world units here and written in model
# units, 50 to each, around the object's position: +x its front, +y its left, +z up. The colours from 0x100 up are the
# original's colour variables, which the game sets for each object as it draws it.
ALIEN_COLOUR = 0x2e31                     # The alien, by its quality.
VEHICLE_BODY, VEHICLE_WHEELS = 0x601a, 0x601c  # The ground vehicle's body and wheels, by its quality.
VEHICLE_LAMP = 0x601e                     # The lamp on the ground vehicle's aerial, which blinks.


class ObjectModel:
    """A model drawn for an original object type in place of the original models it names."""

    def __init__(self, title, types, replaces, source='tools/make_cobworks.py; see docs/cobworks'):
        self.title, self.source = title, source
        self.types = types                # (number, name) of each object type
        self.replaces = replaces          # the original models' addresses
        self.lines = []

    def polygon(self, colour, points):
        self.lines.append(f'polygon {colour_text(colour)}  ' + '  '.join(vertex(p) for p in points))

    def line(self, colour, points):
        self.lines.append(f'line {colour_text(colour)}  ' + '  '.join(vertex(p) for p in points))

    def disc(self, colour, diameter, centre):
        self.lines.append(f'disc {colour_text(colour)} {round(diameter * 50)}  {vertex(centre)}')

    def band(self, colour, below, above):
        """The sides between two rings of as many corners, one above the other."""
        for i in range(len(below)):
            j = (i + 1) % len(below)
            self.polygon(colour, [below[i], below[j], above[j], above[i]])

    def written(self):
        lines = [f'# {self.title}', f'# Made for Corncob Redux by {self.source} and docs/replacement-models.md.', 'model 1']
        lines += [f'type {number}  # {name}' for number, name in self.types]
        lines += [f'replaces {address:#06x}' for address in self.replaces]
        return '\n'.join(lines + self.lines) + '\n'


def colour_text(colour):
    return f'{colour:#06x}' if colour >= 0x100 else str(colour)


def ring(radius, z, x=0, sides=6):
    """A ring's corners, from the front round to the left."""
    return [(x + radius * math.cos(math.pi / sides + i * 2 * math.pi / sides),
             radius * math.sin(math.pi / sides + i * 2 * math.pi / sides), z) for i in range(sides)]


def alien_model():
    """A caged alien: every locked item in the store is one. A squat, domed creature in its quality's colour, as the
    original alien takes it, on three stubby legs, with two eyes on stalks, small arms and an orange price tag. It stands
    within about the original's size, eight across and sixteen up, which its hits keep."""
    model = ObjectModel('COBWORKS: a caged alien, drawn in place of the original alien in this world alone',
                        [(57, 'alien')], [0x2ecc])
    for angle in (0, 2 * math.pi / 3, 4 * math.pi / 3):
        x, y = 2.2 * math.cos(angle), 2.2 * math.sin(angle)
        # each leg two crossed slabs, so that it shows from every side, black on the store's dark grey floor
        model.polygon(BLACK, [(x - 0.5, y, 0), (x + 0.5, y, 0), (x + 0.4, y, 3.2), (x - 0.4, y, 3.2)])
        model.polygon(BLACK, [(x, y - 0.5, 0), (x, y + 0.5, 0), (x, y + 0.4, 3.2), (x, y - 0.4, 3.2)])
    # six-sided, for few polygons: eight of them stand along the main aisle
    bottom, waist, shoulders, top = ring(3.2, 3), ring(4, 6), ring(3, 9.5), ring(1.2, 12.5)
    model.polygon(ALIEN_COLOUR, bottom)
    model.band(ALIEN_COLOUR, bottom, waist)
    model.band(ALIEN_COLOUR, waist, shoulders)
    model.band(ALIEN_COLOUR, shoulders, top)
    model.polygon(ALIEN_COLOUR, top)
    model.line(BLACK, waist + waist[:1])
    # a dark belt, and a mouth across its front
    model.line(BLACK, [(2.5, -0.9, 10.2), (2.6, 0, 9.8), (2.5, 0.9, 10.2)])
    for side in (1, -1):
        # an eye on a stalk from the crown, white with a black pupil to the front
        model.line(BLACK, [(0.4, side * 0.8, 12.3), (0.6, side * 1.9, 14.6)])
        model.disc(WHITE, 1.5, (0.6, side * 1.9, 14.9))
        model.disc(BLACK, 0.6, (1.3, side * 1.9, 14.9))
        # an arm from the shoulder, down and forward, with a hand: black, as the legs are, since in the body's colour
        # it would vanish against the body on the CPU renderer, which draws them in the one palette colour
        model.line(BLACK, [(0, side * 3.5, 7.5), (1.2, side * 4.4, 6.2), (1.8, side * 4.5, 5)])
        model.disc(BLACK, 1.2, (1.8, side * 4.5, 4.6))
    # the price tag on a string from its right hand, orange with a white edge
    model.line(BLACK, [(1.8, -4.5, 4.4), (2.0, -4.5, 3.6)])
    tag = [(1.5, -4.6, 3.6), (2.5, -4.6, 3.6), (2.5, -4.6, 2.0), (1.5, -4.6, 2.0)]
    model.polygon(ORANGE, tag)
    model.line(WHITE, tag + tag[:1])
    return model


def vacuum_model():
    """A roaming vacuum: the store's ground vehicles. A canister vacuum in its quality's colours, as the original
    vehicle takes them, on four wheels, with a black bumper, a floor head in front on its hose, one big white eye on a
    stalk over the hose, and the original's blinking lamp on a stalk. Black, not the floor's dark grey, shows on the store's floor. It
    stands within about the original's size, 36 long and 42 up."""
    model = ObjectModel('COBWORKS: a roaming vacuum, drawn in place of the original ground vehicle in this world alone',
                        [(12, 'ground_vehicle')], [0x6088])
    for x, y in ((5, 8), (5, -8), (-9, 8), (-9, -8)):
        model.disc(VEHICLE_WHEELS, 4, (x, y, 2))
    # the canister, a bumper round its foot, and a lid
    foot, bumper, body, shoulder, lid = (ring(10.6, 2, -2), ring(10.6, 4.5, -2), ring(10, 4.5, -2), ring(10, 11, -2),
                                         ring(7, 13.5, -2))
    model.polygon(BLACK, foot)
    model.band(BLACK, foot, bumper)
    model.band(VEHICLE_BODY, body, shoulder)
    model.band(VEHICLE_BODY, shoulder, lid)
    model.polygon(VEHICLE_BODY, lid)
    model.line(BLACK, shoulder + shoulder[:1])
    model.line(BLACK, lid + lid[:1])
    # the floor head in front, low and wide
    model.polygon(BLACK, [(10, -7, 2.5), (16, -7, 2.5), (16, 7, 2.5), (10, 7, 2.5)])
    for low, high in (((16, -7), (16, 7)), ((10, -7), (16, -7)), ((10, 7), (16, 7))):
        model.polygon(ORANGE, [(*low, 0.5), (*high, 0.5), (*high, 2.5), (*low, 2.5)])
    # its hose, from the back of the lid up over the top and down to the head, as two crossed ribbons
    hose = [(-7, 0, 12.5), (-3, 0, 20), (10, 0, 15), (13, 0, 2.5)]
    for a, b in zip(hose, hose[1:]):
        model.polygon(BLACK, [(a[0], -0.8, a[2]), (b[0], -0.8, b[2]), (b[0], 0.8, b[2]), (a[0], 0.8, a[2])])
        model.polygon(BLACK, [(a[0], 0, a[2] - 0.8), (b[0], 0, b[2] - 0.8), (b[0], 0, b[2] + 0.8), (a[0], 0, a[2] + 0.8)])
    # one big eye on a short stalk over the hose, clear of it from the front and the sides, and the lamp on its stalk
    model.line(BLACK, [(-1, 0, 19.5), (-1, 0, 21.5)])
    model.disc(WHITE, 5, (-1, 0, 23.5))
    model.disc(BLACK, 2, (1, 0, 23.5))
    model.line(BLACK, [(-4, 0, 13.5), (-5, 0, 30)])
    model.disc(VEHICLE_LAMP, 3, (-5, 0, 31))
    return model


def objects():
    """The objects, with the flags, timers and heights the expansion's own worlds give each kind."""
    result = []

    def add(kind, x, y, z, flags, timer=32000, attitude=(0, 0, 0)):
        result.append({'type': OBJECT_TYPES[kind], 'position': (STORE_X + x, STORE_Y + y, z), 'flags': flags, 'timer': timer,
                       'attitude': attitude})

    add('runway_end', RUNWAY_EAST, RUNWAY_Y, 0, 0x111)
    pieces = 7
    for i in range(1, pieces + 1):
        add('runway_piece', RUNWAY_EAST - RUNWAY_PIECE * i, RUNWAY_Y, 0, 0x111)
    add('runway_end_1', RUNWAY_EAST - RUNWAY_PIECE * (pieces + 1), RUNWAY_Y, 0, 0x111)
    # A free flight's start, beside the runway as the original's are: its pilot boards the aircraft parked there, which
    # the original then moves onto the centre line, heading east for the garden doors.
    start = (STORE_X + RUNWAY_EAST - RUNWAY_PIECE * pieces + 120, STORE_Y + RUNWAY_Y + BOARDING, 7.2)
    # The aircraft, parked west from the start along its line, as the original's worlds park theirs and as the
    # original lines them up each turn near the tower: the first is the one a free flight's pilot boards, the others
    # spares, for a pilot who bails out or crashes to walk to and board.
    for spare in range(SPARES + 1):
        add('aircraft', start[0] - STORE_X - PARKING_SPACING * spare, start[1] - STORE_Y, 7.2, 0x11, attitude=PARKED)
    # The control tower and its doorway, north of the airstrip, with White Sands' tower's flags and timer. A tower is
    # what makes an airstrip home, and each turn it sets the world's start TOWER_TO_START from itself, so it stands
    # where that start is the airstrip's own: 240 north of the runway's centre line, as the original's towers stand.
    tower = (start[0] - STORE_X - TOWER_TO_START[0], start[1] - STORE_Y - TOWER_TO_START[1])
    add('control_tower', *tower, 160, 0x1b9, timer=32002)
    add('tower_doorway', tower[0], tower[1] - 20, 0, 0x11)
    # Two UFOs over the garden centre.
    add('saucer', -2400, 800, 400, 0x11f9)
    add('saucer', -1200, 2500, 520, 0x11f9)
    # The orb in tool rental, at quality 0: destroying it is its goal, and the only orb the roof stands for (the world's
    # forcefield rule, target_orbs, counts no other).
    add('generator_orb', 4850, 2650, 112, ORB_FLAGS)
    # The roof: the slabs of forcefield the original's worlds roof their orbs' enclosures with, edge to edge over the
    # store, in orange and white, ROOF_GAP over the walls. Quality 2 colours a slab 6, the store's orange; quality 7
    # white. They stand while tool rental's orb does.
    across, along = roof_slabs()
    for column in range(across):
        for row in range(along):
            x = WIDTH / 2 + (column - (across - 1) / 2) * ROOF_PITCH
            y = DEPTH / 2 + (row - (along - 1) / 2) * ROOF_PITCH
            add('forcefield_z', x, y, HEIGHT + ROOF_GAP, ROOF_ORANGE if (column + row) % 2 == 0 else ROOF_WHITE)
    # An alien in every cage, and vehicles roaming the aisles.
    _, cages = layout()
    for x, y in cages:
        add('alien', x, y, 0, 0x135)
    add('ground_vehicle', 1500, 1700, 0, 0x1819, timer=1)
    add('ground_vehicle', 3200, 1600, 0, 0x1819, timer=1, attitude=(128, 0, 0))
    add('ground_vehicle', 2600, 900, 0, 0x1819, timer=1, attitude=(64, 0, 0))
    # The missions' own orbs, and what each sends the player after.
    for mission in MISSIONS:
        x, y = mission.orb
        add('generator_orb', x, y, 112, ORB_FLAGS | mission.quality << 12)
        for kind, x, y, z in mission.targets:
            add(kind, x, y, z, *TARGETS[kind])
    return result, start


def theatre(placed, start, sky=SKY, ground=GROUND, edition=0):
    """The objects as the original's 64-tile CCT stream, with XOR type words as the base game's files have them. The
    edition, in the first tile's storage byte, which nothing else reads here, tells a world's saved copies apart from later ones."""
    origin, tile = -128 * 65536, 32 * 65536
    sky_ground = (sky[0] << 32) | (sky[1] << 26) | (sky[2] << 20) | (ground[0] << 14) | (ground[1] << 8) | (ground[2] << 2)
    colours = sky_ground.to_bytes(5, 'big')
    stored = []
    for item in placed:
        position = tuple(round(v * 100) for v in item['position'])
        stored.append((position, item))
    output = bytearray()
    for row in range(8):
        for column in range(8):
            here = [(p, item) for p, item in stored if (p[0] - origin) // tile == column and (p[1] - origin) // tile == row]
            output += struct.pack('<IHHHB', 0x00656950, column, row, len(here), 0 if row or column else edition) + colours
            for (x, y, z), item in here:
                low_x, low_y = x & 0xffff, y & 0xffff
                packed = ((x >> 16) & 31) | (((y >> 16) & 31) << 5) | (((z >> 16) & 31) << 10)
                output += struct.pack('<HHHH', packed, low_x, low_y, z & 0xffff)
                output += bytes(item['attitude'])
                output += struct.pack('<HhhhHH', item['flags'], 0, 0, 0, item['timer'], item['type'] ^ low_x ^ low_y)
    output += struct.pack('<iii', *(round(v * 100) for v in start))
    return bytes(output)


# The six missions, as the owner chose them, each with its own orb at its spot. An orb's quality is its goal, as in the
# original: 1 the fuel dumps and tets near it, 2 the KLA and AAA sites, 3 the ground vehicles and their sites, 5 the
# saucers and their sites, 6 the mindbenders, 7 the aliens. The whole site is one neighbourhood to those goals, so each
# kind of goal is one mission's alone. Tool rental's orb, at quality 0, is the one the roof stands for. A mission starts
# in the air, as the original's do: x, y and height, and its heading, 0 east and 90 north.
class Mission:
    def __init__(self, name, quality, orb, start, difficulty, text, targets):
        self.name, self.quality, self.orb, self.start, self.difficulty, self.text = name, quality, orb, start, difficulty, text
        self.targets = targets


ORB_FLAGS = 0x00b9                        # An orb's flags, as the original's give them, but for its quality.
# Each target's flags and timer, as the original's worlds give that kind, at a low quality: KLA and AAA sites at 1, as
# are the vehicle sites, whose vehicles roam the aisles at 1 already.
TARGETS = {'vehicle_site': (0x1019, 1), 'saucer_site': (0x10b9, 1), 'kla_site': (0x1019, 1), 'aaa_site': (0x10f9, 32000),
           'tet': (0x00b9, 32000), 'fuel_dump': (0x00b9, 32000), 'mindbender': (0x00b9, 32000)}
# The far row's free bays, their middles; and where the wall tops' corners are, at the walls' middle line.
FREE_ROW_Y = -WALL - (-PARKING - WALL) * 0.75
WALL_TOP = HEIGHT + 36
CORNERS = [(-WALL / 2, -WALL / 2), (WIDTH + WALL / 2, -WALL / 2), (-WALL / 2, DEPTH + WALL / 2), (WIDTH + WALL / 2, DEPTH + WALL / 2)]
MISSIONS = [
    Mission('Aisle Patrol', 3, (2000, 200), (-600, (GARDEN_DOORS[0] + GARDEN_DOORS[1]) / 2, 300, 0), 2, '''
  Vacuums are loose in the aisles. Three are roaming the store, and two
charging docks in the front aisle, by the entrance, send out more as
they go. Get every one of them, and the docks.
  You come in through the garden doors, at 300, along the main aisle.
The front aisle runs along the south wall, inside the entrance, past
the orb. Mind the shelving: it is solid, and it hurts.''',
            [('vehicle_site', 1000, 200, 0), ('vehicle_site', 4200, 200, 0)]),
    Mission('Garden Party', 5, (-3450, 700), (-3000, RUNWAY_Y, 400, 0), 2, '''
  Two UFOs hang over the garden centre, and a third would land on the
pad at its north-west corner, by the fence. Bring down both and blast
the pad.
  You start over the airstrip, heading for the garden doors. The orb
waits in the south-west corner of the garden centre.''',
            [('saucer_site', -3450, 2600, 5)]),
    Mission('Gap Run', 2, (4000, 3500), (ACCESS_X, -1300, 1085, 90), 4, '''
  KLA and AAA sites stand on the tops of the walls, at all four corners
and over the loading dock, in the gap under the roof. Take them all.
  You start south of the store at 1085, level with the gap between the
walls at 1000 and the roof at 1200, heading north for it. The roof
hurts to touch, and the walls more. The orb stands on the loading
dock, between the lorries.
  The roof itself stands for tool rental's orb, in the north-east
corner of the store. Destroy that and the roof goes.''',
            [('kla_site', *CORNERS[0], HEIGHT), ('aaa_site', *CORNERS[1], WALL_TOP),
             ('aaa_site', *CORNERS[2], WALL_TOP), ('kla_site', *CORNERS[3], HEIGHT),
             ('kla_site', 3500, DEPTH + WALL / 2, HEIGHT), ('aaa_site', 4500, DEPTH + WALL / 2, WALL_TOP)]),
    Mission('Parking Enforcement', 1, (4000, FREE_ROW_Y), (ACCESS_X, -3300, 600, 90), 1, '''
  Tets are parked in the far row of the car park, and fuel tankers wait
at the loading dock and in the lumber yard. Blow them all up.
  You start south of the road at 600, heading north up the access road,
over the roundabout and the store's sign, for the entrance. The orb is
in the car park's far row, among the tets.''',
            [('tet', 3652, FREE_ROW_Y, 17), ('tet', 3752, FREE_ROW_Y, 17), ('tet', 4252, FREE_ROW_Y, 17),
             ('tet', 4352, FREE_ROW_Y, 17), ('fuel_dump', 3750, 3400, 31), ('fuel_dump', 4750, 3400, 31),
             ('fuel_dump', 5900, 2000, 31), ('fuel_dump', 5900, 2500, 31)]),
    Mission('Pest Control', 7, (1750, 1420), (4800, sum(MAIN_AISLE) / 2, 300, 180), 3, '''
  Aliens are in the cages along the main aisle. They only stir for a
pilot on foot, and only bullets stop them: the cannon's, low down
the aisle, or your pistol's, on foot.
  You start at the east end of the main aisle, heading west. The orb
is on the main aisle, opposite the cages in tools.''',
            []),
    Mission('Next Door', 6, (3200, -2530), (-2000, ROAD_Y, 300, 0), 3, '''
  Mindbenders have moved into the units across the road. Close in and
the world starts to swim. Destroy all three.
  You start over the road from the west, heading east. The orb stands
on the grass just west of the units' forecourt.''',
            [('mindbender', 3700, -2520, 17), ('mindbender', 4300, -2520, 17), ('mindbender', 4900, -2520, 17)]),
]


def compass(dx, dy):
    """A direction as the original's briefings give one, such as North North East."""
    points = ['East', 'East North East', 'North East', 'North North East', 'North', 'North North West', 'North West',
              'West North West', 'West', 'West South West', 'South West', 'South South West', 'South', 'South South East',
              'South East', 'East South East']
    return points[round(math.degrees(math.atan2(dy, dx)) / 22.5) % 16]


def mission_briefing(mission, home, origin=(STORE_X, STORE_Y), errand=None):
    """A mission as the original's tower briefings give one: its name, direction, distance and difficulty from the
    airstrip, its start, and its story. Its places are from `origin`. One on foot gives the number of its `errand` too."""
    dx, dy = mission.orb[0] - home[0], mission.orb[1] - home[1]
    miles = max(1, round(math.hypot(dx, dy) / 1609))
    x, y, z, heading = mission.start
    start = (round((origin[0] + x) * 100), round((origin[1] + y) * 100), round(z * 100), round(heading * 65536 / 360) % 65536)
    return f'''
 Mission Code Name : {mission.name}
 Direction         : {compass(dx, dy)}
 Distance          : {miles} mile{"s" if miles != 1 else ""}
 Difficulty        : {mission.difficulty}
Sxyth {start[0]} {start[1]} {start[2]} {start[3]}{'' if errand is None else f' {errand}'}
------------------------------------------------------------------------{mission.text}
------------------------------------------------------------------------

'''


# The first line, the sun, gravity, air, stars and atmosphere, is Morning's (the original's morning.twr), so that the
# aircraft flies, turns and reaches space as it does there; the rest is the store's own. As in the original's, the
# world's description is followed by a section for each of the nine airfields, each ending at a form feed; the tower
# shows a world with one airfield the fifth, the central one's, so the missions are there and the others are empty.
AIRFIELDS, CENTRAL_AIRFIELD = 9, 4
BRIEFING = '''X 14000 150 14 -48 6000 0 6000
COBWORKS, Home & Yard
  A giant home-improvement
store to fly through, with
its airstrip in the garden
centre, six jobs round it,
and a roof that stands for
the orb in tool rental.
''' + ''.join('\f\n' if airfield != CENTRAL_AIRFIELD else '''\f
------------------------------------------------------------------------
---------------- Welcome to the Garden Centre Airstrip -----------------
------------------------------------------------------------------------

''' + ''.join(mission_briefing(mission, (RUNWAY_EAST - RUNWAY_PIECE * 7, RUNWAY_Y)) for mission in MISSIONS)
                  for airfield in range(AIRFIELDS)) + '\f\n'


def files():
    scenery = Scenery()
    store(scenery)
    return {
        'cobworks.cct': theatre(*objects()),
        'cobworks.twr': BRIEFING.replace('\n', '\r\n').encode('ascii'),
        'cobworks.scenery': scenery.written('COBWORKS, Home & Yard: the store\'s buildings, under its roof of forcefields').encode('ascii'),
        'alien.model': alien_model().written().encode('ascii'),
        'vacuum.model': vacuum_model().written().encode('ascii'),
    }


SOURCES = {
    'cobworks.cct': 'the store\'s objects: the airstrip in the garden centre and its control tower, the aircraft, two UFOs, '
                    'tool rental\'s orb, caged aliens, roaming vehicles, the six missions\' orbs and targets, and the roof\'s forcefield slabs',
    'cobworks.twr': 'the store\'s sky, atmosphere and briefing, with its six missions',
    'cobworks.scenery': 'the store\'s floor, walls, shelving, signs, cages, tool rental and garden centre, and round it the '
                        'car park and its cars, the roads, the road sign, the units, the loading dock, the lumber yard, '
                        'garden stock and trees',
    'alien.model': 'the store\'s own model of the original\'s alien, a caged alien, drawn in its place in this world alone',
    'vacuum.model': 'the store\'s own model of the original\'s ground vehicle, a roaming vacuum, drawn in its place in this '
                    'world alone',
}


def provenance(contents):
    return json.dumps({
        'reference': 'COBWORKS, Home & Yard: GEN-94\'s store, a giant home-improvement store to fly through',
        'origin': 'Original work made for the horststaley/corncob-redux fork by tools/make_cobworks.py, which writes every '
                  'file: the store\'s scenery, its layout and its briefing\'s text take nothing from the original game\'s '
                  'assets or from any real store\'s name, logo or sign. The briefing\'s first line, its sun, gravity, '
                  'air, stars and atmosphere, is Morning\'s, from the original\'s morning.twr, so that the aircraft flies '
                  'as it does there. The objects place the original game\'s own object types, as the original\'s worlds '
                  'place them: the runway pieces and ends, the control tower and its doorway, the aircraft, the UFOs, the '
                  'orbs, the aliens, the ground vehicles, the missions\' targets and the roof\'s forcefield slabs. The '
                  'aliens and the ground vehicles are drawn with the store\'s own models, alien.model and vacuum.model, '
                  'original work made here, in this world alone; the rest with the original\'s own models, which stay the '
                  'original\'s and none of which is copied here. With replacement models on, as in the GPU stills, the '
                  'fork\'s own replacement models in assets/models stand in where it has one, such as the orb.',
        'generator': 'tools/make_cobworks.py',
        'files': [{'path': name, 'source': SOURCES[name], 'bytes': len(data), 'sha256': hashlib.sha256(data).hexdigest()}
                  for name, data in contents.items()],
    }, indent=2) + '\n'


ORANGE_RGB = tuple(round(v * 255 / 63) for v in PALETTE[ORANGE])


def draw_text(draw, rectangles, ox, oy, fill):
    """Letters from text_rectangles, their top left at (ox, oy) in pixels."""
    for l, r, t, b in rectangles:
        draw.rectangle([ox + l, oy + t, ox + r - 1, oy + b - 1], fill=fill)


def floor_plan(path):
    """The store from above: departments, shelving, aisles, cages, tool rental and the garden centre's airstrip; round
    it the car park, the roads, the units, the loading dock and the lumber yard; and the missions, each orb numbered."""
    from PIL import Image, ImageDraw
    scale = 0.25
    left, right, bottom, top = GARDEN[0] - 100, YARD[1] + 100, UNITS[1] - 150, DEPTH + WALL + DOCK[2] + 100
    size = (round((right - left) * scale), round((top - bottom) * scale))
    image = Image.new('RGB', size, (245, 245, 240))
    draw = ImageDraw.Draw(image)

    def at(x, y):
        return (round((x - left) * scale), round((top - y) * scale))

    def rect(x0, y0, x1, y1, fill, outline=None, width=1):
        a, b = at(x0, y1), at(x1, y0)
        draw.rectangle([a, b], fill=fill, outline=outline, width=width)

    def label(text, x, y, cell=3, colour=(20, 20, 20), back=(255, 255, 255)):
        rectangles, width = text_rectangles(text, cell)
        ox, oy = at(x, y)
        ox -= width // 2
        oy -= cell * 7 // 2
        if back:
            draw.rectangle([ox - cell * 2, oy - cell * 2, ox + width + cell * 2, oy + cell * 9], fill=back, outline=orange, width=2)
        draw_text(draw, rectangles, ox, oy, colour)

    orange = ORANGE_RGB
    grey, dark = (190, 190, 185), (60, 60, 60)
    rect(left, bottom, right, top, (205, 225, 190))
    rect(GARDEN[0], 0, GARDEN[1], DEPTH, (150, 200, 130), outline=orange, width=3)
    rect(0, PARKING, WIDTH, 0, (90, 90, 90))
    rect(ROAD_ENDS[0], ROAD_Y - ROAD_WIDTH / 2, right, ROAD_Y + ROAD_WIDTH / 2, dark)
    rect(ACCESS_X - ROAD_WIDTH / 2, ROAD_Y, ACCESS_X + ROAD_WIDTH / 2, PARKING, dark)
    draw.ellipse([at(ACCESS_X - ROUNDABOUT, ROAD_Y + ROUNDABOUT), at(ACCESS_X + ROUNDABOUT, ROAD_Y - ROUNDABOUT)], fill=dark)
    draw.ellipse([at(ACCESS_X - ROUNDABOUT / 2, ROAD_Y + ROUNDABOUT / 2), at(ACCESS_X + ROUNDABOUT / 2, ROAD_Y - ROUNDABOUT / 2)], fill=(150, 200, 130))
    west, south, count, width, depth = UNITS
    rect(west, south + depth, west + count * width, south + depth + 180, grey)
    for index in range(count):
        rect(west + index * width, south, west + (index + 1) * width, south + depth, (150, 150, 150), outline=(90, 90, 90), width=2)
    rect(DOCK[0], DEPTH + WALL, DOCK[1], DEPTH + WALL + DOCK[2], (120, 120, 120))
    rect(YARD[0], YARD[2], YARD[1], YARD[3], grey)
    for column in range(3):
        for row in range(4):
            x, y = YARD[0] + 100 + column * 160, YARD[2] + 200 + row * 260
            rect(x, y, x + 60, y + 160, (180, 140, 90))
    rect(0, 0, WIDTH, DEPTH, (215, 215, 210), outline=(120, 120, 120), width=5)
    rect(-8, GARDEN_DOORS[0], 8, GARDEN_DOORS[1], (245, 245, 240))
    rect(ENTRANCE[0], -8, ENTRANCE[1], 8, (245, 245, 240))
    rect(0, MAIN_AISLE[0], WIDTH, MAIN_AISLE[1], (235, 235, 230))
    west, _, south = next(d[1:4] for d in DEPARTMENTS if d[0] == 'TOOL RENTAL')
    rx, ry = west + RENTAL[0], south + RENTAL[1]
    for (x0, y0), (x1, y1) in RENTAL_COUNTER:
        rect(rx + x0, ry + y0, rx + x1, ry + y1, orange)
    for x, y, _ in RENTAL_MACHINES:
        rect(rx + x, ry + y, rx + x + 60, ry + y + 50, (230, 190, 60))
    departments, cages = layout()
    for name, height, colours, racks, start, end, north_side in departments:
        for x in racks:
            rect(x - RACK_DEPTH / 2, start, x + RACK_DEPTH / 2, end, orange)
    for x, y in cages:
        rect(x - 35, y - 35, x + 35, y + 35, None, outline=(0, 0, 0), width=2)
    tx, ty = toilets_position(departments)
    rect(tx, ty, tx + 500, ty + 60, orange)
    for x in TOILETS:
        draw.ellipse([at(tx + x - 16, ty + 52), at(tx + x + 16, ty + 8)], fill=(255, 255, 255), outline=(0, 0, 0))
    for item in objects()[0]:
        kind = next(k for k, v in OBJECT_TYPES.items() if v == item['type'])
        x, y = item['position'][0] - STORE_X, item['position'][1] - STORE_Y
        if kind.startswith('runway'):
            rect(x - RUNWAY_PIECE / 2, y - 60, x + RUNWAY_PIECE / 2, y + 60, (60, 60, 60))
        elif kind == 'generator_orb':
            draw.ellipse([at(x - 110, y + 110), at(x + 110, y - 110)], fill=(170, 60, 200))
        elif kind == 'saucer':
            draw.ellipse([at(x - 90, y + 40), at(x + 90, y - 40)], fill=(60, 160, 60), outline=(0, 0, 0))
        elif kind == 'ground_vehicle':
            rect(x - 30, y - 20, x + 30, y + 20, (200, 40, 40))
        elif kind == 'alien':
            draw.ellipse([at(x - 18, y + 18), at(x + 18, y - 18)], fill=(40, 170, 40))
        elif kind in MARKS:
            colour, shape = MARKS[kind]
            if shape == 'triangle':
                draw.polygon([at(x, y + 45), at(x + 45, y - 35), at(x - 45, y - 35)], fill=colour, outline=(0, 0, 0))
            elif shape == 'square':
                rect(x - 35, y - 35, x + 35, y + 35, colour, outline=(0, 0, 0), width=2)
            else:
                draw.ellipse([at(x - 35, y + 35), at(x + 35, y - 35)], fill=colour, outline=(0, 0, 0))
    for number, mission in enumerate(MISSIONS, 1):
        label(str(number), *mission.orb, cell=4, colour=(255, 255, 255), back=None)
    for name, west, east, south, north, height, colours in DEPARTMENTS:
        y = (north + MAIN_AISLE[1]) / 2 + 150 if south == MAIN_AISLE[1] else (south + MAIN_AISLE[0]) / 2 - 150
        label(name, (west + east) / 2, y if height else north - 120)
    label('MAIN AISLE', WIDTH / 2 + 1500, sum(MAIN_AISLE) / 2, back=None)
    label('GARDEN CENTRE', GARDEN[0] / 2, DEPTH - 250, back=None)
    label('AIRSTRIP', GARDEN[0] / 2, RUNWAY_Y + 130, back=None)
    label('GARDEN DOORS', -400, GARDEN_DOORS[1] + 90, cell=2, back=None)
    label('ENTRANCE', sum(ENTRANCE) / 2, -120, cell=2, colour=(255, 255, 255), back=None)
    label('CAR PARK', WIDTH / 2 + 1300, PARKING / 2, colour=(255, 255, 255), back=None)
    label('UNITS', UNITS[0] + UNITS[2] * UNITS[3] / 2, UNITS[1] + UNITS[4] / 2, cell=2, back=None)
    label('LOADING DOCK', sum(DOCK[:2]) / 2, DEPTH + WALL + DOCK[2] - 70, cell=2, colour=(255, 255, 255), back=None)
    label('LUMBER YARD', sum(YARD[:2]) / 2, YARD[3] - 100, cell=2, back=None)
    # The key: shelving, cages, the orbs, UFOs, vacuums, aliens and the missions' targets; then the missions, by their
    # orbs' numbers, the tool rental orb that the roof stands for being unnumbered.
    key = [('SHELVING', orange, 'rect'), ('CAGE', (0, 0, 0), 'cage'), ('ORB', (170, 60, 200), 'ellipse'),
           ('UFO', (60, 160, 60), 'ellipse'), ('VACUUM', (200, 40, 40), 'rect'), ('ALIEN', (40, 170, 40), 'ellipse')]
    key += [(text, *MARKS[kind]) for kind, text in (('vehicle_site', 'VACUUM DOCK'), ('saucer_site', 'UFO PAD'), ('kla_site', 'KLA'),
                                                    ('aaa_site', 'AAA'), ('tet', 'TET'), ('fuel_dump', 'FUEL'), ('mindbender', 'MINDBENDER'))]
    missions = [f'{number} {mission.name.upper()}' for number, mission in enumerate(MISSIONS, 1)]
    for row, entries in enumerate((key[:7], key[7:], [(text, None, None) for text in missions])):
        kx, ky = 20, size[1] - 30 * (3 - row)
        for text, colour, shape in entries:
            if shape in ('rect', 'square'):
                draw.rectangle([kx, ky, kx + 18, ky + 18], fill=colour)
            elif shape == 'cage':
                draw.rectangle([kx, ky, kx + 18, ky + 18], outline=colour, width=2)
            elif shape == 'triangle':
                draw.polygon([(kx + 9, ky), (kx + 18, ky + 18), (kx, ky + 18)], fill=colour)
            elif shape:
                draw.ellipse([kx, ky, kx + 18, ky + 18], fill=colour)
            rectangles, width = text_rectangles(text, 2)
            draw_text(draw, rectangles, kx + (26 if shape else 0), ky + 2, (20, 20, 20))
            kx += (26 if shape else 0) + width + 30
    image.save(path, optimize=True)


# How the floor plan marks each mission's targets.
MARKS = {'vehicle_site': ((200, 40, 40), 'square'), 'saucer_site': ((60, 160, 60), 'square'), 'kla_site': ((230, 60, 30), 'triangle'),
         'aaa_site': ((40, 90, 220), 'triangle'), 'tet': ((120, 60, 160), 'square'), 'fuel_dump': ((20, 20, 20), 'ellipse'),
         'mindbender': ((240, 110, 200), 'ellipse')}


def sign_mockup(path, name, line):
    """The store's sign as it wears it: white letters on an orange panel, on the grey wall under its band."""
    from PIL import Image, ImageDraw
    orange = ORANGE_RGB
    width, height = 1600, 640
    image = Image.new('RGB', (width, height), (170, 170, 170))
    draw = ImageDraw.Draw(image)
    draw.rectangle([0, 0, width, 70], fill=orange)
    draw.rectangle([0, height - 40, width, height], fill=(85, 85, 85))
    cell, small = 22, 9
    rectangles, text_width = text_rectangles(name, cell)
    line_rectangles, line_width = text_rectangles(line, small)
    panel = (text_width + cell * 6, cell * 7 + small * 7 + cell * 5)
    left, top = (width - panel[0]) // 2, 150
    draw.rectangle([left - 8, top - 8, left + panel[0] + 8, top + panel[1] + 8], fill=(255, 255, 255))
    draw.rectangle([left, top, left + panel[0], top + panel[1]], fill=orange)
    draw_text(draw, rectangles, left + (panel[0] - text_width) // 2, top + cell * 2, (255, 255, 255))
    draw_text(draw, line_rectangles, left + (panel[0] - line_width) // 2, top + cell * 7 + cell * 3, (255, 255, 255))
    # The entrance below it.
    door = (width // 2 - 160, top + panel[1] + 60)
    draw.rectangle([door[0], door[1], door[0] + 320, height - 40], fill=(40, 40, 40))
    image.save(path, optimize=True)


def pictures(folder):
    """The floor plan, and a mock-up of the store's sign."""
    folder.mkdir(parents=True, exist_ok=True)
    floor_plan(folder / 'floor-plan.png')
    sign_mockup(folder / 'sign-cobworks.png', SIGN_NAME, SIGN_LINE)


def main():
    parser = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    parser.add_argument('--check', action='store_true', help='check the files instead of writing them')
    parser.add_argument('--pictures', type=pathlib.Path, help='also draw the floor plan and the sign into this folder, with Pillow')
    args = parser.parse_args()
    contents = files()
    written = dict(contents)
    written['provenance.json'] = provenance(contents).encode('utf-8')
    if args.check:
        stale = [name for name, data in written.items() if not (FOLDER / name).is_file() or (FOLDER / name).read_bytes() != data]
        if stale:
            print('Not as tools/make_cobworks.py writes them: ' + ', '.join(stale), file=sys.stderr)
            return 1
        print(f'All {len(written)} files in assets/worlds/cobworks are as tools/make_cobworks.py writes them.')
        return 0
    FOLDER.mkdir(parents=True, exist_ok=True)
    for name, data in written.items():
        (FOLDER / name).write_bytes(data)
    if args.pictures:
        pictures(args.pictures)
    return 0


if __name__ == '__main__':
    sys.exit(main())
