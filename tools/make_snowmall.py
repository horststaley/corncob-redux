#!/usr/bin/env python3
"""Writes Stanfrost Shopping Center, GEN-245's open-air mall at Christmas, in assets/worlds/snowmall.

The world follows a real open-air mall's layout: its buildings' outlines, its walkways, car parks and roads are where the
real ones are, from OpenStreetMap's data, (c) OpenStreetMap contributors, under the Open Database Licence (ODbL) 1.0,
https://www.openstreetmap.org/copyright; the outlines below, simplified and turned from that data, are under that licence
too. Every name, sign, colour and model is original: no real mall's, shop's or city's name or logo is here.

- snowmall.cct: the objects, the airstrip in the north car park, its control tower, the aircraft and what the missions are about;
- snowmall.twr: the sky, atmosphere and briefing, with the missions;
- present.model, parked_saucer.model: the presents to find and the saucer that has landed, drawn in this world alone;
- snowmall.scenery: the shops, walkways, car parks, roads, trees and cars, under snow, and the snow that falls on them.

docs/snowmall describes the mall and docs/world-scenery.md the scenery's format. Run from the repository root:

    python3 tools/make_snowmall.py              # writes the world's files and their provenance
    python3 tools/make_snowmall.py --check      # checks that the files hold what this script writes
    python3 tools/make_snowmall.py --pictures docs/snowmall   # also draws the map, with Pillow

The layout is in the real mall's metres, east and north of its middle after turning it 43 degrees anticlockwise, which
sets its walkways along the world's axes, as solid boxes need. A metre is SCALE world units.
"""
import argparse
import hashlib
import json
import math
import pathlib
import sys
from functools import partial

import make_cobworks as kit
import snowmall_people as people
from make_cobworks import BLACK, BLUE, DARK_GREY, LIGHT_BLUE, LIGHT_GREEN, LIGHT_GREY, LIGHT_RED, RED, WHITE, YELLOW
from snowmall_shops import NEIGHBOURS, SHOPS, Front, neighbour

ROOT = pathlib.Path(__file__).resolve().parent.parent
FOLDER = ROOT / 'assets' / 'worlds' / 'snowmall'

MODEL_SOURCE = 'tools/make_snowmall.py; see docs/snowmall'
TITLE = 'Stanfrost Shopping Center'       # The mall's name in the menus, which src/world/theatre_catalog.h has too, and on its sign.
SCALE = 16                                # World units to the real mall's metre.
INSET = 4                                 # Metres each building stands back from its real outline, to widen the walkways.
ORIGIN = (9500, 12800)                    # The mall's middle in the world: the whole site is in one neighbourhood.
SNOW_TOP = 4000                           # How high the snow falls from, in this script's units, each a hundred of the file's.

# EGA palette indices the world gives its own colours: fir green, as green itself is the tiles' snow, warm stone and brick
# walls, and the blue shade of snow.
FIR, BRICK, STONE, SHADE = 3, 5, 6, 13
PALETTE = {FIR: (6, 29, 18), BRICK: (42, 23, 17), STONE: (54, 45, 33), SHADE: (46, 51, 59)}
SKY = (31, 39, 52)                        # A grey-blue snow sky, well under the snow's white.
GROUND = (57, 59, 63)                     # Snow, a little under the roofs' white.

# Heights in metres.
ONE_STOREY, TWO_STOREYS, STORE, GARAGE = 8.5, 12, 18, 11
ROOF_SNOW = 3                             # How thick the snow lies on a roof, in world units.
# The buildings: outline, height, the colours of the walls that face north and south and of those that face east and west,
# and whether shopfronts line them. The five big stores have a name on their fronts: see SIGNS.
BUILDINGS = {
    'zoomingdales': ([(26, 113), (25, 169), (94, 169), (93, 112)], STORE, (LIGHT_GREY, DARK_GREY), False),
    'spaceys': ([(8, -79), (100, -77), (100, -156), (8, -156)], STORE, (STONE, BRICK), False),
    'neiman_martians': ([(30, -242), (49, -223), (80, -223), (98, -242), (98, -273), (79, -292), (49, -292), (30, -273)],
                        STORE, (STONE, LIGHT_GREY), False),
    'snowstrom': ([(166, -555), (218, -529), (232, -503), (216, -474), (203, -481), (189, -452), (191, -444), (155, -429),
                   (125, -451), (109, -478), (123, -496), (139, -501)], STORE, (LIGHT_GREY, DARK_GREY), False),
    'restoration_spaceware': ([(-212, 61), (-211, 103), (-168, 103), (-168, 61)], TWO_STOREYS + 2, (LIGHT_GREY, DARK_GREY), False),
    'north_west': ([(-165, 156), (-165, 225), (-132, 225), (-132, 156)], TWO_STOREYS, (STONE, BRICK), True),
    'grill': ([(-57, 141), (-55, 172), (-46, 178), (-28, 178), (-28, 141)], ONE_STOREY, (BRICK, STONE), True),
    'corner': ([(146, 178), (152, 181), (191, 223), (145, 222)], ONE_STOREY, (BRICK, STONE), True),
    'block_a': ([(-150, 58), (-129, 58), (-131, 109), (-150, 108)], ONE_STOREY, (STONE, BRICK), True),
    'block_b': ([(-122, 50), (-82, 50), (-82, 64), (-21, 64), (-22, 110), (-122, 111)], ONE_STOREY, (STONE, LIGHT_GREY), True),
    'block_c': ([(-139, -14), (-130, -22), (-81, -20), (-81, 11), (-88, 11), (-88, 36), (-138, 40)], ONE_STOREY, (BRICK, STONE), True),
    'block_d': ([(-80, -68), (-22, -68), (-21, 59), (-67, 59), (-67, -49), (-80, -49)], ONE_STOREY, (STONE, BRICK), True),
    'block_e': ([(-8, 10), (51, 12), (52, 55), (-7, 55)], TWO_STOREYS, (LIGHT_GREY, STONE), True),
    'block_f': ([(-7, 63), (52, 62), (50, 101), (1, 110), (-9, 105), (-12, 97)], TWO_STOREYS, (STONE, BRICK), True),
    'block_g': ([(-6, -69), (55, -69), (56, -7), (37, -7), (37, 1), (-8, 0)], ONE_STOREY, (STONE, LIGHT_GREY), True),
    'block_h': ([(62, -69), (100, -69), (100, -1), (63, -1)], ONE_STOREY, (BRICK, STONE), True),
    'block_i': ([(63, 7), (98, 8), (98, 51), (64, 51)], TWO_STOREYS, (STONE, BRICK), True),
    'block_j': ([(64, 58), (101, 58), (98, 102), (65, 101)], ONE_STOREY, (LIGHT_GREY, STONE), True),
    'block_k': ([(-84, -148), (-75, -158), (-55, -137), (-7, -136), (-7, -93), (-21, -83), (-22, -78), (-80, -80)], ONE_STOREY,
                (STONE, BRICK), True),
    'plaza_west': ([(-52, -146), (-54, -178), (9, -242), (18, -243), (51, -208), (26, -183), (-4, -163), (-4, -145)], ONE_STOREY,
                   (LIGHT_GREY, STONE), True),
    'plaza_east': ([(41, -158), (100, -158), (100, -195), (90, -210), (69, -189), (58, -191), (41, -173)], ONE_STOREY,
                   (STONE, LIGHT_GREY), True),
    'garage_north': ([(114, -136), (117, 58), (193, 57), (189, -137)], GARAGE, (LIGHT_GREY, LIGHT_GREY), False),
    'garage_south': ([(119, -171), (118, -237), (143, -303), (193, -306), (258, -279), (211, -171)], GARAGE, (LIGHT_GREY, LIGHT_GREY), False),
    'electric_cars': ([(113, -344), (97, -303), (113, -293), (133, -337)], ONE_STOREY, (LIGHT_GREY, DARK_GREY), False),
    'kitchens': ([(244, -490), (287, -471), (254, -398), (236, -406), (207, -431)], TWO_STOREYS, (STONE, BRICK), False),
}
# Roofs over the walkways, on posts, that no snow falls under: the pavilion where Santa sits, and two canopies. Each
# is its outline and its height in metres.
PAVILIONS = {'pavilion': ([(-20, -85), (-20, -66), (7, -66), (7, -85)], 11), 'canopy_west': ([(-21, 0), (-8, 0), (-8, 26), (-21, 26)], 10),
             'canopy_east': ([(52, 47), (64, 47), (64, 66), (52, 66)], 13)}
# The paths swept down the walkways between the shops; car parks; and roads. The paths and roads are given by their middle lines and widths, all in metres.
PATHS = [([(-14.5, 118), (-14.5, -66)], 9), ([(0, -85), (0, -150), (18, -170), (34, -182), (50, -203), (64, -200), (84, -215)], 9), ([(57.5, 112), (57.5, -70)], 8),
         ([(104, 112), (104, -152)], 4.5), ([(-126, 114.5), (20, 114.5), (30, 110.5), (104, 110)], 5), ([(-72, 61), (62, 58.5), (68, 54.5), (104, 54.5)], 8),
         ([(-8, 5), (104, 3.5)], 7), ([(-85, -74), (104, -73)], 8), ([(-85, -74), (-85, -42), (-74, -32), (-74, 60)], 8), ([(-126, 45), (-74, 45)], 6), ([(-125.5, 45), (-125.5, 114)], 3.5),
         ([(64, -200), (52, -214), (24, -246)], 9)]
CAR_PARKS = {
    # Cut away along the runway, which the surface would hide, as it lies on the ground.
    'north': [(-114, 133), (-114, 226), (144, 226), (142, 177), (199, 178), (196, 88), (118, 89), (107, 181), (9, 181), (10, 128)],
    'north_edge': [(-114, 240), (-114, 256), (144, 256), (144, 240)],
    'north_west': [(-204, 135), (-204, 236), (-168, 236), (-168, 153), (-168, 135)],
    'west': [(-147, -75), (-101, -75), (-101, -37), (-155, -31), (-157, 26), (-166, 38), (-214, 38), (-207, -9), (-190, -72)],
    'plum': [(-170, -95), (-102, -210), (-63, -195), (-101, -154), (-101, -88), (-160, -88)],
    'boulevard': [(-47, -212), (50, -315), (8, -359), (2, -366), (-80, -245)],
    'south': [(20, -365), (109, -338), (92, -306), (65, -312)],
    'snowstrom_west': [(50, -512), (35, -499), (30, -424), (76, -400), (106, -461), (99, -488)],
    'snowstrom_east': [(285, -340), (175, -374), (193, -415), (260, -390), (296, -470), (316, -470), (330, -430)],
}
ROADS = [
    ([(-222, 270), (-224, 199), (-234, 54), (-229, 0), (-214, -45), (-197, -92), (-150, -165), (-102, -240), (-50, -325), (-2, -400),
      (20, -470), (22, -570)], 20),
    ([(-250, 270), (330, 270)], 20),
    ([(213, 260), (213, -110), (226, -154), (262, -235), (298, -310), (350, -430), (385, -520)], 20),
    ([(-2, -400), (110, -364), (205, -331), (298, -307), (375, -285)], 18),
    ([(110, 81), (109, -246), (133, -306), (152, -350), (160, -420)], 8),
    ([(-13, 122), (-123, 123), (-160, 122), (-160, 40)], 7),
    ([(-160, 40), (-151, -28), (-95, -33), (-95, -141), (-86, -163), (47, -302), (66, -305), (106, -281)], 7),
    ([(-51, -198), (-100, -238)], 8), ([(-196, -86), (-95, -82)], 8), ([(110, 74), (213, 74)], 8), ([(110, -164), (222, -152)], 9),
]
# The runway lies along the north edge of the north car park, clear of every building beyond its ends.
RUNWAY_WEST, RUNWAY_Y, RUNWAY_PIECES = -108, 233, 10
RUNWAY_WIDE = 5                           # The original's runway pieces' width, in metres.
CLEAR_OF_RUNWAY = 15                      # Metres either side of its middle that no car, tree or lamp stands in.
# Where the mission's saucers wait, each over a car park, in metres, and how high, in world units: over every roof.
SAUCERS = {'north': (10, 195), 'north_east': (160, 130), 'west': (-180, -20), 'boulevard': (-20, -300), 'snowstrom_west': (65, -450)}
SAUCER_HEIGHT = 450
# A saucer that is a goal and sleeps at its post: the flags and timer the original's worlds give one, at strength 1.
SAUCER_FLAGS, SAUCER_ASLEEP = 0x11f9, 32767
# The two missions on foot. Where they start, on the long walk; where the wind has left the presents, in the order that going to
# the nearest finds them; and where an empty saucer has landed, in the small car park at the south end, far from everybody.
ON_FOOT, EYES = (-11, -28), 7.2           # A walking pilot's eyes are this high, in world units.
LOST_PRESENTS = [(-18.5, 14), (61, 34), (61, -22), (34, -76), (-3, -100), (12, -160), (36, -192), (85, -206)]
PARKED_SAUCER = (81, -341)
# They only stand there until the game does something with them.
STANDING = 0x0001
# How far up the parked saucer's middle is, in world units, on legs under it: high enough to walk beneath.
ON_LEGS = 20
# Counts up when the world gains goals in the air, so that a career saved before then is given them.
EDITION = 1
FAR_FRONTS, FAR_SMALL = 1000, 700         # How far off shopfronts and small things give way to plainer models, ...
DISTANT_FRONTS, DISTANT_SMALL = 3200, 2400   # ... and those to the plainest.
MARKS = 400, 1000, 2200                   # How far off the marks on the snow give way to plainer ones, and those in their turn.
SHOP_GOODS, SHOP_SIGNS = 350, 900         # How far off a shop's goods, and the letters of its sign, can still be told.
FAR_FIGURE = 420                          # And how far off a person's legs, arms and shopping can.
# Santa's place in the pavilion, the line of children, and the tree in the plaza, in metres.
SANTA, LINE_X, IN_LINE, TREE = (-1, -80), -8, 16, (64, -200)
SHOPPERS, CHILDREN = 14, 6                # How many different ones there are.
CHATTING = [(-18.5, 70), (-10, 35), (-18, -12), (55, 85), (62, 20), (55, -40), (-40, 59), (20, 56), (20, 4), (75, 4), (-30, -73), (30, -70.5), (-8, -120), (0, -150),
            (25, -168), (101, -180), (2, -112)]
CAFES = ('pizza', 'sparkles', 'lava', 'flamingo', 'shuttle', 'fangs', 'hummus')     # Where there are tables outside.
# The ways people walk, each a round in metres, and how many are on it.
WALKS = [([(-13.6, -40), (-13.6, 112), (-15.2, 112), (-15.2, -40)], 8), ([(57.6, -60), (57.6, 105), (59.2, 105), (59.2, -60)], 4),
         ([(-5, 58), (48, 58), (48, 59.4), (-5, 59.4)], 3), ([(14, -73), (98, -73), (98, -74.4), (14, -74.4)], 3),
         ([(102.6, -150), (102.6, 110), (104.2, 110), (104.2, -150)], 4),
         ([(34, -180), (50.5, -203), (60, -215.5), (84, -215.5), (84, -217), (59, -217), (49, -204), (32.6, -181)], 5)]
ROW, BAY = 13, 3.4                        # Metres between the car parks' rows of bays, and between the bays in one.
TRACK, BANK = LIGHT_GREY, 4.5             # The colour of tyre tracks, and how high the ploughed snow is at most, in world units: under a walking pilot's eye.
CAR_COLOURS = [RED, BLUE, DARK_GREY, FIR, LIGHT_GREY, BRICK]
AWNINGS = [RED, FIR, BLUE, LIGHT_RED]
# The names on the big stores: the building, the side it is on, the letters' colour, the board's, and the letters' cell in world units.
SIGNS = [
    ('zoomingdales', 'ZOOMINGDALE\'S', 'south', WHITE, BLACK, 9), ('zoomingdales', 'ZOOMINGDALE\'S', 'north', WHITE, BLACK, 9),
    ('spaceys', 'SPACEY\'S', 'west', WHITE, RED, 13), ('spaceys', 'SPACEY\'S', 'north', WHITE, RED, 13),
    ('neiman_martians', 'NEIMAN\nMARTIANS', 'north', BLACK, WHITE, 7), ('neiman_martians', 'NEIMAN\nMARTIANS', 'south', BLACK, WHITE, 7),
    ('snowstrom', 'SNOWSTROM', 'north', WHITE, BLUE, 9),
    ('restoration_spaceware', 'RESTORATION\nSPACEWARE', 'south', WHITE, DARK_GREY, 7),
    ('restoration_spaceware', 'RESTORATION\nSPACEWARE', 'east', WHITE, DARK_GREY, 7),
]


def scatter(*numbers):
    """A share, 0 to 1, by the numbers alone, so that every run writes the same mall."""
    value = 0x811c9dc5
    for number in numbers:
        value = ((value ^ (int(number) & 0xffffffff)) * 0x01000193) & 0xffffffff
        value ^= value >> 15
    return ((value * 0x9e3779b9) & 0xffffffff) / 2 ** 32


def area(points):
    return sum(a[0] * b[1] - b[0] * a[1] for a, b in zip(points, points[1:] + points[:1])) / 2


def inset(points, distance):
    """An outline moved in by `distance`, its corners where its moved sides meet, anticlockwise. A side too short for
    that, which would turn round, goes, and those beside it meet."""
    if area(points) < 0:
        points = points[::-1]
    sides = []
    for a, b in zip(points, points[1:] + points[:1]):
        length = math.dist(a, b)
        dx, dy = (b[0] - a[0]) / length, (b[1] - a[1]) / length
        sides.append(((a[0] - dy * distance, a[1] + dx * distance), (dx, dy)))
    while True:
        result = []
        for (p, d), (q, e) in zip(sides[-1:] + sides[:-1], sides):
            cross = d[0] * e[1] - d[1] * e[0]
            if abs(cross) < 1e-6:
                result.append(q)
                continue
            t = ((q[0] - p[0]) * e[1] - (q[1] - p[1]) * e[0]) / cross
            result.append((p[0] + d[0] * t, p[1] + d[1] * t))
        kept = [side for side, a, b in zip(sides, result, result[1:] + result[:1])
                if (b[0] - a[0]) * side[1][0] + (b[1] - a[1]) * side[1][1] > 0]
        if len(kept) == len(sides):
            return result
        sides = kept


def spans(points, y):
    """Where a level line crosses an outline, in pairs, west to east."""
    crossings = []
    for (ax, ay), (bx, by) in zip(points, points[1:] + points[:1]):
        if (ay <= y) != (by <= y):
            crossings.append(ax + (y - ay) * (bx - ax) / (by - ay))
    crossings.sort()
    return list(zip(crossings[::2], crossings[1::2]))


def trapezoids(points, tallest, steepest=None):
    """An outline cut into convex pieces with level tops and bottoms, none taller than `tallest` nor leaning by more than `steepest`, half that if not given:
    (y0, west, east at y0, y1, west, east at y1)."""
    levels = sorted({round(y, 6) for _, y in points})
    result = []
    for low, high in zip(levels, levels[1:]):
        if high - low < 1e-3:
            continue
        hair = (high - low) * 1e-6
        lean = max((abs(a - b) for low_span, high_span in zip(spans(points, low + hair), spans(points, high - hair))
                    for a, b in zip(low_span, high_span)), default=0)
        parts = max(1, math.ceil((high - low) / tallest), math.ceil(lean / (steepest or tallest / 2)))
        for part in range(parts):
            y0, y1 = low + (high - low) * part / parts, low + (high - low) * (part + 1) / parts
            for (a, b), (c, d) in zip(spans(points, y0 + hair), spans(points, y1 - hair)):
                result.append((y0, a, b, y1, c, d))
    return result


def rectangles(points, least=0.08, most=4):
    """Level rectangles within an outline, (west, south, east, north), each the one that adds the most to those before it, while it adds `least` of the outline."""
    low, high = min(y for _, y in points), max(y for _, y in points)
    hair = (high - low) * 1e-6
    levels = sorted({low + (high - low) * part / 24 for part in range(25)} | {y for _, y in points})
    rows = [[spans(points, y0 + hair), spans(points, y1 - hair)] for y0, y1 in zip(levels, levels[1:])]
    candidates = []
    for first in range(len(rows)):
        for start in rows[first][0]:
            west, east = start
            for last in range(first, len(rows)):
                for row in rows[last]:
                    # the part of this row that the rectangle so far reaches the most of
                    west, east = max(((max(west, a), min(east, b)) for a, b in row), key=lambda part: part[1] - part[0], default=(0, 0))
                    if east <= west:
                        break
                if east <= west:
                    break
                candidates.append((west, levels[first], east, levels[last + 1]))
    grid = [(x, y) for y in (low + (high - low) * (part + 0.5) / 40 for part in range(40)) for a, b in spans(points, y)
            for x in (a + (b - a) * (part + 0.5) / 40 for part in range(40))]
    result = []
    while len(result) < most:
        def adds(box):
            return sum(box[0] < x < box[2] and box[1] < y < box[3] for x, y in left)
        left = [(x, y) for x, y in grid if not any(a < x < c and b < y < d for a, b, c, d in result)]
        best = max(candidates, key=adds)
        if adds(best) < least * len(grid):
            break
        result.append(best)
    return result


def level(points, piece, z):
    """A level surface over an outline, cut into convex pieces no more than `piece` across, but for their lean."""
    for y0, a, b, y1, c, d in trapezoids(points, piece):
        parts = max(1, math.ceil(max(b - a, d - c) / piece))
        for part in range(parts):
            s, t = part / parts, (part + 1) / parts
            corners = [(a + (b - a) * s, y0, z), (a + (b - a) * t, y0, z), (c + (d - c) * t, y1, z), (c + (d - c) * s, y1, z)]
            corners = [p for i, p in enumerate(corners) if math.dist(p, corners[i - 1]) > 0.05]
            if len(corners) >= 3:
                yield corners


def scaled(points):
    return [(x * SCALE, y * SCALE) for x, y in points]


class Site:
    """The mall's scenery, its larger pieces cut to a model's reach and gathered into models by where they stand."""
    CELL, PIECE = 600, 440                # World units: a piece stays within a cell's middle by a model's reach.

    def __init__(self):
        self.scenery = kit.Scenery(ORIGIN, PALETTE, 'tools/make_snowmall.py', 'docs/snowmall')
        self.cells = {}
        self.order = []
        self.marks = {}                       # the models of what is marked on the snow, by where, each plainer than the last
        self.standing = []                    # where people stand, in metres
        self.sat = []                         # and where their tables are

    def cell(self, group, x, y):
        """The group's models round here, near, far and distant, in the world's axes."""
        key = (group, math.floor(x / self.CELL), math.floor(y / self.CELL))
        if key not in self.cells:
            name = f'{group}_{key[1]}_{key[2]}'.replace('-', 'm')
            self.cells[key] = (kit.Model(name, group.replace('_', ' ')), kit.Model(f'{name}_far', f'{group.replace("_", " ")}, from afar'),
                               kit.Model(f'{name}_distant', f'{group.replace("_", " ")}, from far off'))
            self.order.append(key)
        return self.cells[key]

    def polygon(self, group, colour, points, near=True, far=True, distant=None, by=None, front=None):
        """A shape of the group's, in the models round it, or round `by`, the wall it is on; seen only from the side `front` points to, if given."""
        x, y = by or (sum(p[axis] for p in points) / len(points) for axis in (0, 1))
        models = self.cell(group, x, y)
        for model, wanted in zip(models, (near, far, far if distant is None else distant)):
            if wanted and front:
                model.face(colour, points, front)
            elif wanted:
                model.polygon(colour, points)

    def solid(self, group, low, high):
        self.cell(group, (low[0] + high[0]) / 2, (low[1] + high[1]) / 2)[0].solid(low, high)

    def flat(self, group, colour, points, z, far=True):
        """A level surface over an outline in world units, seen from above."""
        for corners in level(points, self.PIECE, z):
            self.polygon(group, colour, corners, far=far, front=(0, 0, 1))

    def mark(self, colour, points, first, last, by):
        """Something on the snow, in metres but for its heights, seen from above, or from both sides if it isn't level: in the models round `by` from the
        `first` to the `last` of those that MARKS parts. What stands for it from further off has the same `by`, and so takes its place as it goes."""
        points = [(x * SCALE, y * SCALE, z) for x, y, z in points]
        key = tuple(math.floor(axis * SCALE / self.CELL) for axis in by)
        if key not in self.marks:
            name = f'marks_{key[0]}_{key[1]}'.replace('-', 'm')
            self.marks[key] = [kit.Model(name + end, f'marks on the snow{how}') for end, how in
                               (('', ''), ('_near', ', from nearby'), ('_far', ', from afar'), ('_distant', ', from far off'))]
        for model in self.marks[key][first:last + 1]:
            if len({z for _, _, z in points}) == 1:
                model.face(colour, points, (0, 0, 1))
            else:
                model.polygon(colour, points)

    def finish(self):
        """The gathered models, written into the scenery and placed where they stand."""
        for key in self.order:
            near, far, distant = self.cells[key]
            if 0 < len(distant.shapes) < len(far.shapes):
                self.scenery.models[distant.name] = distant
                far.far(distant, DISTANT_FRONTS)
            if far.shapes and (len(far.shapes) < len(near.shapes) or far.distant):
                self.scenery.models[far.name] = far
                near.far(far, FAR_FRONTS)
            self.scenery.models[near.name] = near
            self.scenery.place(near.name, (0, 0, 0))
        for key, models in self.marks.items():
            assert all(model.shapes for model in models), key     # One with none would leave those before it drawn from any distance.
            for model, plainer, distance in reversed(list(zip(models, models[1:] + [None], (*MARKS, None)))):
                if plainer:
                    model.far(plainer, distance)
                self.scenery.models[model.name] = model
            self.scenery.place(models[0].name, (0, 0, 0))
        return self.scenery


def walls(name):
    """A building's walls: each one's length, its first end, and its directions along and out."""
    points = scaled(inset(BUILDINGS[name][0], INSET))
    result = []
    for a, b in zip(points, points[1:] + points[:1]):
        length = math.dist(a, b)
        along = ((b[0] - a[0]) / length, (b[1] - a[1]) / length)
        result.append((length, a, along, (along[1], -along[0])))
    return result


def longest_wall(name, side):
    """The longest wall of a building that faces that way."""
    way = {'north': (0, 1), 'south': (0, -1), 'east': (1, 0), 'west': (-1, 0)}[side]
    return max(wall for wall in walls(name) if wall[3][0] * way[0] + wall[3][1] * way[1] > 0.7)


def nearest_wall(at, shortest):
    """The wall of a building with shops nearest a place in metres, of those at least so long, and how far along it that is: its building, its number, how
    far along it, and how far off."""
    x, y = at[0] * SCALE, at[1] * SCALE
    found = []
    for name, (_, _, _, shops) in BUILDINGS.items():
        for index, (length, a, along, out) in enumerate(walls(name) if shops else ()):
            if length >= shortest:
                u = max(0, min(length, (x - a[0]) * along[0] + (y - a[1]) * along[1]))
                found.append((math.dist((x, y), (a[0] + along[0] * u, a[1] + along[1] * u)), name, index, u))
    away, name, index, u = min(found)
    return name, index, u, away


def shop_stretches():
    """Where the shops with a front of their own stand: for each wall, by its building and number, their first and last ends along it and their keys."""
    result = {}
    for key, shop in SHOPS.items():
        name, index, u, away = nearest_wall(shop['at'], shop['width'] * SCALE)
        half = shop['width'] * SCALE / 2
        assert away < SCALE * 2 and half <= u <= walls(name)[index][0] - half, (key, away, u, walls(name)[index][0])
        result.setdefault((name, index), []).append((u - half, u + half, key))
    for stretches in result.values():
        stretches.sort()
        assert all(a[1] <= b[0] for a, b in zip(stretches, stretches[1:])), stretches
    return result


def shopfronts():
    """The plain shopfronts on each wall, by its building and number: their first and last ends along it, and the number in NEIGHBOURS of the shop whose sign
    each has, or None."""
    own, wanted = shop_stretches(), {}
    for number, (_, _, at) in enumerate(NEIGHBOURS):
        name, index, u, away = nearest_wall(at, 110)
        assert away < SCALE * 20, NEIGHBOURS[number]
        wanted.setdefault((name, index), []).append((u, number))
    result = {}
    for name, (_, _, _, shops) in BUILDINGS.items():
        for index, (length, *_) in enumerate(walls(name) if shops else ()):
            ends = [0, *(end for u0, u1, _ in own.get((name, index), ()) for end in (u0, u1)), length]
            fronts = []
            for begin, end in zip(ends[::2], ends[1::2]):
                count = max(1, round((end - begin) / 170))
                fronts += [(begin + (end - begin) * bay / count + 12, begin + (end - begin) * (bay + 1) / count - 12) for bay in range(count)]
            fronts = [front for front in fronts if front[1] - front[0] >= 50]
            signs = [None] * len(fronts)
            for u, number in sorted(wanted.get((name, index), ())):
                free = [n for n, front in enumerate(fronts) if signs[n] is None and front[1] - front[0] >= 90]
                assert free, (NEIGHBOURS[number][0], name, index, len(fronts))
                signs[min(free, key=lambda n: abs(sum(fronts[n]) / 2 - u))] = number
            result[name, index] = [(*front, sign) for front, sign in zip(fronts, signs)]
    return result


def shop(site, key, title, stretch, wall, tall, looks):
    """A shop's front in the middle of its stretch of a wall: `looks` draw it near, from afar and from far off, each giving way to the next."""
    _, a, along, out = wall
    middle = tuple(a[axis] + along[axis] * sum(stretch) / 2 for axis in (0, 1))
    models = [site.scenery.model(f'shop_{key}{end}', f'the shop "{title}"{how}')[0]
              for end, how in (('_distant', ', from far off'), ('_far', ', from afar'), ('', ''))][::-1]
    for model, look in zip(models, looks):
        look(Front(model, middle, along, out, tall), (stretch[1] - stretch[0]) / 2)
    for model, plainer, distance in zip(models, models[1:], (SHOP_GOODS, SHOP_SIGNS)):
        plainer.boxes.clear()             # The near model's stand for it at any distance.
        model.far(plainer, distance)
    site.scenery.place(f'shop_{key}', (0, 0, 0))


def open_shops(site):
    """Every shop with a name: those with fronts of their own, then the signs and goods of those on plain shopfronts."""
    for (name, index), stretches in shop_stretches().items():
        for u0, u1, key in stretches:
            its = SHOPS[key]
            near, far = its['front'], its['far']
            shop(site, key, its['name'], (u0, u1), walls(name)[index], BUILDINGS[name][1] * SCALE,
                 [partial(near, shop=its), partial(near, shop=its, goods=False), partial(far, shop=its)])
    for (name, index), fronts in shopfronts().items():
        for u0, u1, number in fronts:
            if number is not None:
                shop(site, number, NEIGHBOURS[number][0], (u0, u1), walls(name)[index], BUILDINGS[name][1] * SCALE,
                     [partial(neighbour, number=number), partial(neighbour, number=number, goods=False),
                      partial(neighbour, number=number, goods=False, written=False)])


def building(site, name, fronts):
    """A building: walls under a lip of snow, a snowy roof with its plant, solid boxes, and shopfronts if it has them."""
    outline, tall, (north_south, east_west), shops = BUILDINGS[name]
    points = scaled(inset(outline, INSET))
    top = tall * SCALE + ROOF_SNOW
    garage = name.startswith('garage')
    for index, (a, b) in enumerate(zip(points, points[1:] + points[:1])):
        length = math.dist(a, b)
        if length < 1:
            continue
        along = ((b[0] - a[0]) / length, (b[1] - a[1]) / length)
        out = (along[1], -along[0])
        colour = north_south if abs(out[1]) > abs(out[0]) else east_west

        def at(u, z, depth=0.0):
            return (a[0] + along[0] * u + out[0] * depth, a[1] + along[1] * u + out[1] * depth, z)

        parts = math.ceil(length / site.PIECE)

        def wall(u):
            """The middle of the piece of wall at `u`."""
            return at((min(parts - 1, math.floor(u * parts / length)) + 0.5) * length / parts, 0)[:2]

        def panel(colour, u0, u1, z0, z1, depth, far=True, near=True, distant=None):
            # One that stands off the wall is seen from behind too, past a corner or from under it.
            site.polygon(name, colour, [at(u0, z0, depth), at(u1, z0, depth), at(u1, z1, depth), at(u0, z1, depth)], near, far, distant,
                         by=wall((u0 + u1) / 2), front=None if depth else (*out, 0))

        def slope(colour, u0, u1, high, low, deep):
            """An awning or a canopy, from the wall at `high` down to `low`, `deep` out, and dry under it, right up to the wall."""
            middle, gap = wall((u0 + u1) / 2), 0.8
            outer = [at(u0, low, deep), at(u1, low, deep)]
            site.polygon(name, colour, [*outer, at(u1, high, gap), at(u0, high, gap)], distant=False, by=middle)
            foot = high + (high - low) * gap / (deep - gap)
            site.cell(name, *middle)[0].shelter([*outer, at(u1, foot, 0), at(u0, foot, 0)])

        for part in range(parts):
            u0, u1 = length * part / parts, length * (part + 1) / parts
            panel(colour, u0, u1, 0, top, 0)
            # The snow over the roof's edge leans out from the wall, so that no sky shows between them from below.
            site.polygon(name, WHITE, [at(u0, top - 6 - ROOF_SNOW, 0.1), at(u1, top - 6 - ROOF_SNOW, 0.1), at(u1, top, 1), at(u0, top, 1)], distant=False, by=wall((u0 + u1) / 2))
            if shops:                     # From far off, the lit shopfronts as one strip.
                panel(YELLOW, u0, u1, 8, 46, 0.6, near=False, far=False, distant=True)
            if garage:                    # Three open decks, dark between their parapets.
                for deck in range(3):
                    panel(BLACK, u0, u1, 14 + deck * 56, 38 + deck * 56, 0.6)
            else:                         # Snow drifted along the wall's foot, wider here and narrower there, its back seen past a corner.
                site.polygon(name, WHITE, [at(u0, 0.9, 20), at(u1, 0.9, 20), at(u1, 6, 0.5), at(u0, 6, 0.5)], near=False, distant=False,
                             by=wall((u0 + u1) / 2))
                drifts = max(1, round((u1 - u0) / 110))
                edges = [(u0 + (u1 - u0) * drift / drifts, 10 + 26 * scatter(index, part, drift % drifts, len(name), round(a[1])))
                         for drift in range(drifts + 1)]
                for (s, narrow), (t, broad) in zip(edges, edges[1:]):
                    site.polygon(name, WHITE, [at(s, 0.9, narrow), at(t, 0.9, broad), at(t, 6, 0.5), at(s, 6, 0.5)], far=False,
                                 by=wall((u0 + u1) / 2))
        if shops:
            for bay, (u0, u1, _) in enumerate(fronts[name, index]):
                awning = AWNINGS[int(scatter(index, bay, len(name), round(a[0])) * len(AWNINGS))]
                panel(YELLOW, u0, u1 - 34, 8, 46, 0.6, distant=False)
                panel(BLACK, u1 - 26, u1, 0, 46, 0.6, far=False)
                for post in (1, 2):
                    middle = u0 + (u1 - 34 - u0) * post / 3
                    panel(DARK_GREY, middle - 1.5, middle + 1.5, 8, 46, 1.0, far=False)
                slope(awning, u0 - 4, u1 + 4, 64, 50, 22)
                panel(awning, u0 - 4, u1 + 4, 44, 50, 22, far=False)
        elif not garage:                  # A big store: tall windows, lit, and doors under a snowy canopy in the middle.
            windows = int(length // 150)
            for window in range(windows):
                middle = length * (window + 0.5) / windows
                if abs(middle - length / 2) > 90:
                    panel(YELLOW, middle - 40, middle + 40, 10, 70, 0.6)
                    panel(DARK_GREY, middle - 2, middle + 2, 10, 70, 1.0, far=False)
            if length > 300:
                middle = length / 2
                panel(BLACK, middle - 50, middle + 50, 0, 62, 0.8)
                panel(YELLOW, middle - 44, middle - 3, 0, 56, 1.2, far=False)
                panel(YELLOW, middle + 3, middle + 44, 0, 56, 1.2, far=False)
                slope(WHITE, middle - 64, middle + 64, 76, 70, 40)
                panel(east_west, middle - 64, middle + 64, 62, 70, 40, far=False)
    site.flat(name, WHITE, scaled(inset(outline, INSET - 1 / SCALE)), top)   # As far as its snow's edge, a unit out from the walls.
    # The solid boxes, in slices as wide as their widest, so that nobody gets into a slanting wall, or is stopped more than 12 from it.
    for y0, a, b, y1, c, d in trapezoids(points, site.PIECE * 2, 12):
        west, east = min(a, c), max(b, d)
        if east - west > 1:
            site.solid(name, (west, y0, 0), (east, y1, top))
    # Nothing is seen through the building: what is wholly behind a screen within its walls isn't drawn.
    screens, new = site.scenery.model('screens', 'the buildings, which hide what is behind them')
    if new:
        site.scenery.place('screens', (0, 0, 0))
    for west, south, east, north in rectangles(points):
        screens.screen((west + 1, south + 1, -50), (east - 1, north - 1, top - 1))
    # On the roof, the plant every mall's roof carries, each box with its own snow.
    if not garage:
        for number in range(max(2, round(abs(area(points)) / 160000))):
            x0, x1 = min(p[0] for p in points), max(p[0] for p in points)
            y0, y1 = min(p[1] for p in points), max(p[1] for p in points)
            x, y = x0 + (x1 - x0) * (0.2 + 0.6 * scatter(number, 1, round(x0))), y0 + (y1 - y0) * (0.2 + 0.6 * scatter(number, 2, round(y0)))
            wide, deep, high = (30 + 40 * scatter(number, which, round(x0 + y0)) for which in (3, 4, 5))
            if all(any(west < x - wide and x + wide < east for west, east in spans(points, y + deep * row / 4)) for row in range(-4, 5)):
                for far in (True, False):
                    model = site.cell(name, x, y)[1 if far else 0]
                    model.box((x - wide, y - deep, top), (x + wide, y + deep, top + high * 0.6), SHADE, top=WHITE, closed=True)
                model.solid((x - wide, y - deep, top), (x + wide, y + deep, top + high * 0.6))


def solid_roof(model, eaves, ridge, low, high):
    """A sloping roof, solid in steps that cover it and reach 12 past it at most: from its eaves, (west, south, east, north), at `low` to its ridge at `high`."""
    steps = math.ceil(max(abs(a - b) for a, b in zip(eaves, ridge)) / 12)
    for step in range(steps):
        west, south, east, north = (a + (b - a) * step / steps for a, b in zip(eaves, ridge))
        model.solid((west, south, low + (high - low) * step / steps), (east, north, low + (high - low) * (step + 1) / steps))


def roof_garden(site):
    """The rooftop restaurant on Restoration Spaceware: a glass house with a snowy roof, trees in tubs and lit tables."""
    name = 'restoration_spaceware'
    points = scaled(inset(BUILDINGS[name][0], INSET))
    top = BUILDINGS[name][1] * SCALE + ROOF_SNOW
    x, y = sum(p[0] for p in points) / len(points), sum(p[1] for p in points) / len(points)
    for model in site.cell(name, x, y):
        model.box((x - 130, y - 90, top), (x + 130, y + 90, top + 60), LIGHT_BLUE, top=WHITE, closed=True)
        for side in (-1, 1):
            model.polygon(WHITE, [(x - 136, y + side * 96, top + 60), (x + 136, y + side * 96, top + 60), (x + 136, y, top + 92), (x - 136, y, top + 92)])
    for number in range(6):
        for side in (-1, 1):
            px, py = x - 200 + number * 80, y + side * 170
            site.cell(name, px, py)[0].box((px - 10, py - 10, top), (px + 10, py + 10, top + 12), YELLOW, top=WHITE, closed=True)
    model = site.cell(name, x, y)[0]
    model.solid((x - 130, y - 90, top), (x + 130, y + 90, top + 60))
    solid_roof(model, (x - 136, y - 96, x + 136, y + 96), (x - 136, y, x + 136, y), top + 60, top + 92)


def pavilion(site, name):
    """A roof on posts over a walkway: solid itself, open below for an aircraft, and dry under it."""
    outline, tall = PAVILIONS[name]
    points = scaled(outline)
    (x0, y0), (x1, y1) = (min(p[0] for p in points), min(p[1] for p in points)), (max(p[0] for p in points), max(p[1] for p in points))
    top = tall * SCALE
    model, new = site.scenery.model(name, 'a snowy roof over a walkway, on posts')
    far, _ = site.scenery.model(f'{name}_far', 'a snowy roof over a walkway, from afar')
    ridge = 40 if name == 'pavilion' else 14
    x, y = (x0 + x1) / 2, (y0 + y1) / 2
    corners = [(x0, y0, top), (x1, y0, top), (x1, y1, top), (x0, y1, top)]
    for each in (model, far):
        each.face(BRICK, corners, (0, 0, -1))
        for a, b in zip(corners, corners[1:] + corners[:1]):
            each.face(WHITE if a[1] == b[1] else SHADE, [a, b, (x, y, top + ridge)], (0, 0, 1))
        for px in (x0 + 8, x1 - 8):
            for py in (y0 + 8, y1 - 8):
                each.polygon(DARK_GREY, [(px - 5, py, 0), (px + 5, py, 0), (px + 5, py, top), (px - 5, py, top)])
                each.polygon(DARK_GREY, [(px, py - 5, 0), (px, py + 5, 0), (px, py + 5, top), (px, py - 5, top)])
    # Lights along the eaves.
    for a, b in zip(corners, corners[1:] + corners[:1]):
        count = round(math.dist(a, b) / 40)
        for light in range(count):
            t = (light + 0.5) / count
            model.disc((RED, YELLOW, LIGHT_BLUE)[light % 3], 6, (a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, top - 4))
    solid_roof(model, (x0, y0, x1, y1), (x, y, x, y), top, top + ridge)
    model.shelter(corners)
    models = site.scenery.models          # the far model is written before the one it stands in for
    models[name] = models.pop(name)
    model.far(far, FAR_SMALL)
    site.scenery.place(name, (0, 0, 0))


def entrance(site):
    """The mall's own sign, on an arch over the north end of the long walk, to be read coming in and going out."""
    west, east, y = (v * SCALE for v in (-26, 6, 111))
    low, high, lines = 168, 292, list(zip(TITLE.upper().split(' ', 1), (9, 5), (112, 38)))
    far, _ = site.scenery.model('entrance_far', f'the arch "{TITLE}", from afar')
    model, _ = site.scenery.model('entrance', f'the arch "{TITLE}"')
    for each in (far, model):
        for post in (west, east):
            each.box((post - 8, y - 8, 0), (post + 8, y + 8, high), BRICK, closed=True)
        each.box((west - 20, y - 6, low), (east + 20, y + 6, high), FIR, top=WHITE, closed=True)
        each.face(FIR, [(west - 20, y - 6, low), (east + 20, y - 6, low), (east + 20, y + 6, low), (west - 20, y + 6, low)], (0, 0, -1))
        for side in (-1, 1):
            each.polygon(WHITE, [(west - 20, y + side * 14, high), (east + 20, y + side * 14, high), (east + 20, y, high + 12), (west - 20, y, high + 12)])
    for line, cell, up in lines:
        across = kit.text_rectangles(line, cell)[1]
        model.text(line, WHITE, ((west + east + across) / 2, y + 7, low + up), (-1, 0), cell, one_sided=True)
        model.text(line, WHITE, ((west + east - across) / 2, y - 7, low + up), (1, 0), cell, one_sided=True)
    model.solid((west - 20, y - 6, low), (east + 20, y + 6, high))
    solid_roof(model, (west - 20, y - 14, east + 20, y + 14), (west - 20, y, east + 20, y), high, high + 12)
    model.far(far, lines[0][1] * kit.FAR_SIGN_CELLS)
    site.scenery.place('entrance', (0, 0, 0))


def store_signs(site):
    """The big stores' names, on boards over their doors."""
    for number, (name, text, side, colour, board, cell) in enumerate(SIGNS):
        length, a, along, facing = longest_wall(name, side)
        lines = text.split('\n')
        widths = [kit.text_rectangles(line, cell)[1] for line in lines]
        width = max(widths)
        assert width + cell * 4 < length, (text, side, width, length)
        high = cell * (9 * len(lines) + 2)
        base = min(BUILDINGS[name][1] * SCALE * 0.5, BUILDINGS[name][1] * SCALE - high - 10)   # Its snowy top stays below the roof's edge.
        title = ' '.join(lines)

        def at(u, z, depth):
            return (a[0] + along[0] * (length / 2 + u) + facing[0] * depth, a[1] + along[1] * (length / 2 + u) + facing[1] * depth, base + z)
        far, _ = site.scenery.model(f'sign_{number}_far', f'the sign "{title}", from afar')
        model, _ = site.scenery.model(f'sign_{number}', f'the sign "{title}"')
        for each in (far, model):
            half = width / 2 + cell * 2
            each.face(board, [at(-half, 0, 2), at(half, 0, 2), at(half, high, 2), at(-half, high, 2)], (*facing, 0))
            each.polygon(WHITE, [at(-half, high, 7), at(half, high, 7), at(half, high + 5, 2), at(-half, high + 5, 2)])
        for row, (line, across) in enumerate(zip(lines, widths)):
            model.text(line, colour, at(-across / 2, high - cell * (2 + 9 * row), 3), along, cell, one_sided=True)
        model.far(far, cell * kit.FAR_SIGN_CELLS)
        site.scenery.place(f'sign_{number}', (0, 0, 0))


def swept_paths(site):
    """The paths swept down the middles of the walkways, with ragged edges and patches of snow left on them, and the dry paving under the roofs. On either
    side of them is the bare ground, which is the snow."""
    roofs = [[corner(p[axis] for p in outline) for corner in (min, max) for axis in (0, 1)] for outline, _ in PAVILIONS.values()]
    for x0, y0, x1, y1 in roofs:
        site.mark(LIGHT_GREY, [(x0, y0, 0.3), (x1, y0, 0.3), (x1, y1, 0.3), (x0, y1, 0.3)], 0, 3, ((x0 + x1) / 2, (y0 + y1) / 2))
    walls = [inset(b[0], INSET) for b in BUILDINGS.values()]
    for number, (points, wide) in enumerate(PATHS):
        for leg, (a, b) in enumerate(zip(points, points[1:])):
            length = math.dist(a, b)
            along = ((b[0] - a[0]) / length, (b[1] - a[1]) / length)
            parts = 2 * max(1, round(length / 24))

            def at(u, v):
                return (a[0] + along[0] * u - along[1] * v, a[1] + along[1] * u + along[0] * v)

            def pair(part):
                """The middle of the two parts of the path, one drawn for both from afar, that a part of it is in."""
                return at(length * (part // 2 * 2 + 1) / parts, 0)

            def edges(part):
                """The path's two sides at the end of a part of it."""
                u = length * part / parts + (-wide * 0.2 if part == 0 else wide * 0.2 if part == parts else 0)
                return [(*at(u, side * wide / 2 * (0.75 + 0.5 * scatter(number, leg, part, side + 1))), 0.3) for side in (-1, 1)]
            for part in range(parts):
                (p, q), (r, s) = edges(part), edges(part + 1)
                for t in (0, 0.25, 0.5, 0.75, 1):
                    for m, n in ((p, r), (q, s)):
                        assert not inside_any(walls, m[0] + (n[0] - m[0]) * t, m[1] + (n[1] - m[1]) * t), (number, leg, part)
                site.mark(LIGHT_GREY, [p, r, s, q], 0, 1, pair(part))
                if part % 2 == 0:
                    r, s = edges(part + 2)
                    site.mark(LIGHT_GREY, [p, r, s, q], 2, 3, pair(part))
            for patch in range(int(length // 5)):
                def share(which, key=(number, leg, patch)):
                    return scatter(*key, which + 50)
                along_it = (patch + share(0)) / (length // 5)
                x, y = at(length * along_it, wide * (share(1) - 0.5))
                long, across, lean = 1.2 + 2.2 * share(3), 0.6 + 1.2 * share(4), math.pi * share(5)
                ring = []
                for corner in range(7):   # On an ellipse, each moved along it, so that the patch is ragged but convex.
                    angle = (corner + 0.75 * share(6 + corner)) * 2 * math.pi / 7
                    u, v = long * math.cos(angle), across * math.sin(angle)
                    ring.append((x + u * math.cos(lean) - v * math.sin(lean), y + u * math.sin(lean) + v * math.cos(lean), 0.4))
                west, south, east, north = (corner(p[axis] for p in ring) for corner in (min, max) for axis in (0, 1))
                if not any(west < x1 and east > x0 and south < y1 and north > y0 for x0, y0, x1, y1 in roofs) and not any(
                        inside_any(walls, px, py) for px, py, _ in ring):
                    site.mark(WHITE, ring, 0, 2 if long > 2.2 else 1, pair(int(along_it * parts)))


def car_park_marks(site):
    """What marks the car parks on the bare snow, all of it flat: a line at the head of each row of bays and between the bays, scraped down to the paler snow,
    and tyre tracks down the aisle before each row and into the bays that cars stand in or have left, each only as far as the car park is bare and goes on.
    They lie at one height for each colour, so that none flickers against another."""
    buildings = [b[0] for b in BUILDINGS.values()]
    for number, row, y, clear in bays():
        outline = list(CAR_PARKS.values())[number]

        def bare(corners):
            """Whether these are all in the car park, and not on the runway or a road, or in a building."""
            return all(inside_any([outline], *at) and not runway(*at) and not near_road(*at, 0) and not inside_any(buildings, *at) for at in corners)

        def aisle(bay):
            """Where the middle of the tracks down the aisle is as they pass a bay's west side."""
            return y - 5.7 + scatter(number, row, bay, 31) - 0.5

        def runs(its, wanted, most=len(clear)):
            """The bays that are wanted, in runs without a gap, of so many at most."""
            result = []
            for bay, x in its:
                if wanted(x):
                    if not result or bay != result[-1][-1][0] + 1 or len(result[-1]) == most:
                        result.append([])
                    result[-1].append((bay, x))
            return result
        for run in runs(clear, lambda x: True, 10):   # In lengths of ten bays, whose ends the next one shares.
            middle = ((run[0][1] + run[-1][1]) / 2, y)

            def flat(colour, corners, z, first, last):
                site.mark(colour, [(*corner, z) for corner in corners], first, last, middle)

            def around(low, high):
                return lambda x: bare([(x + side, y + v) for side in (-BAY / 2, BAY / 2) for v in (low, high)])
            tracks = runs(run, around(-7.6, -3.8))
            for its in tracks:
                x0, x1, a, b = its[0][1] - BAY / 2, its[-1][1] + BAY / 2, aisle(its[0][0]), aisle(its[-1][0] + 1)
                for side in (-0.95, 0.95):            # Pressed snow, worn through to the slush in the middle, which shows from as far as the car park does.
                    for colour, half, z, furthest in ((SHADE, 0.45, 0.4, 0), (TRACK, 0.22, 0.5, 3)):
                        flat(colour, [(x0, a + side - half), (x1, b + side - half), (x1, b + side + half), (x0, a + side + half)], z, 0, furthest)
            for its in runs(run, around(-2.6, 3.1)):
                x0, x1 = its[0][1] - BAY / 2, its[-1][1] + BAY / 2
                flat(SHADE, [(x0, y + 2.7), (x1, y + 2.7), (x1, y + 3.1), (x0, y + 3.1)], 0.4, 0, 2 if tracks else 3)
                for line in range(len(its) + 1):
                    x = x0 + line * BAY
                    flat(SHADE, [(x - 0.15, y - 2.6), (x + 0.15, y - 2.6), (x + 0.15, y + 2.7), (x - 0.15, y + 2.7)], 0.4, 0, 1)
            for bay, x in run:
                turn = 2.6 if scatter(number, row, bay, 34) < 0.5 else -2.6
                if (parked(number, row, bay) or scatter(number, row, bay, 33) < 0.15) and bare(
                        [(x - 1, y - 1), (x + 1, y - 1), (x + turn - 1.1, y - 5.9), (x + turn + 1.1, y - 5.9)]):
                    for side in (-0.75, 0.75):
                        flat(SHADE, [(x + side - 0.25, y - 4), (x + side + 0.25, y - 4), (x + side + 0.25, y - 1), (x + side - 0.25, y - 1)], 0.4, 0, 0)
                        flat(SHADE, [(x + side + turn - 0.35, y - 5.9), (x + side + turn + 0.35, y - 5.9), (x + side + 0.25, y - 4),
                                     (x + side - 0.25, y - 4)], 0.4, 0, 0)


def ploughed_edges(site):
    """Snow ploughed up along the car parks' edges, in ragged low banks that stop nothing, their sides to the car park in the shade: but where a road, the
    runway, a building or a table is, or another car park goes on."""
    buildings, tables = [b[0] for b in BUILDINGS.values()], cafe_tables()
    for number, points in enumerate(CAR_PARKS.values()):
        others = [other for other in CAR_PARKS.values() if other is not points]
        points = points if area(points) > 0 else points[::-1]            # Anticlockwise, so that the car park is on every edge's left.
        for edge, (a, b) in enumerate(zip(points, points[1:] + points[:1])):
            length = math.dist(a, b)
            along = ((b[0] - a[0]) / length, (b[1] - a[1]) / length)
            parts = max(1, round(length / 9))

            def at(u, v):
                return (a[0] + along[0] * u - along[1] * v, a[1] + along[1] * u + along[0] * v)

            def bank(part):
                """The bank at the end of a part of the edge: how far along it that is, where the bank's middle is off it, how wide it is to each side, and how high."""
                end = part in (0, parts)
                return (length * part / parts, 0 if end else 0.8 * (scatter(number, edge, part, 41) - 0.5), 0.5 + 0.6 * scatter(number, edge, part, 42),
                        BANK * (0.55 + 0.45 * scatter(number, edge, part, 43)))

            def clear(part):
                """Whether snow is ploughed up along a part of the edge: not where any of it, as wide as a bank gets, would be on something else."""
                return part < parts and scatter(number, edge, part, 44) >= 0.12 and not any(
                    runway(x, y) or near_road(x, y, 0.5) or inside_any(buildings, x, y, 0.5) or inside_any(others, x, y)
                    or any(math.dist((x, y), table) < 2.5 for table in tables)
                    for x, y in (at(length * (part + share / 4) / parts, side) for share in range(5) for side in (-1.5, 0, 1.5)))
            part = 0
            while part < parts:
                if not clear(part):
                    part += 1
                    continue
                # Up to three parts at a time are one bank from afar, and from far off its shade alone.
                end = next(end for end in range(part + 1, part + 4) if end == part + 3 or not clear(end))
                middle = at(length * (part + end) / 2 / parts, 0)
                for first, last, nearest, furthest in (*((each, each + 1, 0, 1) for each in range(part, end)), (part, end, 2, 2)):
                    (u0, m0, w0, h0), (u1, m1, w1, h1) = bank(first), bank(last)
                    for side, colour in ((-1, WHITE), (1, SHADE)):
                        site.mark(colour, [(*at(u0, m0 + side * w0), 0), (*at(u1, m1 + side * w1), 0), (*at(u1, m1), h1), (*at(u0, m0), h0)],
                                  nearest, furthest, middle)
                (u0, m0, w0, _), (u1, m1, w1, _) = bank(part), bank(end)
                site.mark(SHADE, [(*at(u0, m0 - w0), 0.4), (*at(u1, m1 - w1), 0.4), (*at(u1, m1 + w1), 0.4), (*at(u0, m0 + w0), 0.4)], 3, 3, middle)
                part = end


def grounds(site):
    """What lies on the bare snow: the swept paths, the car parks' marks and the snow ploughed up round them, and the roads, over the rest."""
    swept_paths(site)
    car_park_marks(site)
    ploughed_edges(site)
    for points, wide in ROADS:
        half = wide * SCALE / 2
        line = scaled(points)
        for a, b in zip(line, line[1:]):
            length = math.dist(a, b)
            dx, dy = (b[0] - a[0]) / length, (b[1] - a[1]) / length
            start, end = -half * 0.35, length + half * 0.35   # past each bend, so that none is left open
            parts = math.ceil((end - start) / site.PIECE)
            for part in range(parts):
                u0, u1 = start + (end - start) * part / parts, start + (end - start) * (part + 1) / parts

                def strip(v0, v1, z, colour, s0=u0, s1=u1, far=True, z1=None):
                    site.polygon('road', colour, [(a[0] + dx * u - dy * v, a[1] + dy * u + dx * v, h) for u, v, h in
                                                  ((s0, v0, z), (s1, v0, z), (s1, v1, z1 or z), (s0, v1, z1 or z))], far=far)
                strip(-half, half, 0.8, DARK_GREY)
                if wide > 10:
                    strip(-10, 10, 1.1, WHITE)          # The snowy strip between the two ways.


def small(site, name, title, near, far, distant=None):
    """A small thing's model and its plainer ones for afar and far off, once each: `near`, `far` and `distant` draw them."""
    if name not in site.scenery.models:
        if distant:
            plainest, _ = site.scenery.model(f'{name}_distant', f'{title}, from far off')
            distant(plainest)
        plain, _ = site.scenery.model(f'{name}_far', f'{title}, from afar')
        far(plain)
        if distant:
            plain.far(plainest, DISTANT_SMALL)
        model, _ = site.scenery.model(name, title)
        near(model)
        model.far(plain, FAR_SMALL)
    return name


def car(site, colour):
    def near(model):
        model.box((-15, -36, 4), (15, 36, 14), colour, closed=True)
        model.box((-13, -20, 14), (13, 18, 23), LIGHT_BLUE, top=WHITE, closed=True)
        model.face(WHITE, [(-13, 19, 14.6), (13, 19, 14.6), (13, 34, 14.6), (-13, 34, 14.6)], (0, 0, 1))

    def far(model):
        model.box((-15, -36, 4), (15, 36, 20), colour, top=WHITE, closed=True)

    def distant(model):
        model.polygon(colour, [(-15, -36, 12), (15, -36, 12), (15, 36, 12), (-15, 36, 12)])
    return small(site, f'car_{colour}', 'a parked car under snow', near, far, distant)


def conifer(site, tall):
    """A conifer: three skirts of green, each under its own snow."""
    def skirt(model, z0, z1, half, sides):
        ring = [(half * math.cos(i * 2 * math.pi / sides), half * math.sin(i * 2 * math.pi / sides), z0) for i in range(sides)]
        for i, (a, b) in enumerate(zip(ring, ring[1:] + ring[:1])):
            tip = (0, 0, z1)
            model.polygon(FIR, [a, b, tip])
            snow = [tuple(p[k] + (tip[k] - p[k]) * 0.6 for k in range(3)) for p in (a, b)]
            snow = [(p[0] * 1.06, p[1] * 1.06, p[2] + 0.8) for p in snow]
            model.polygon(WHITE if i % 2 else SHADE, [*snow, (0, 0, z1 + 1.5)])

    def near(model):
        model.box((-4, -4, 0), (4, 4, tall * 0.18), BRICK, closed=True)
        for z0, z1, half in ((0.15, 0.6, 0.3), (0.4, 0.82, 0.23), (0.62, 1, 0.16)):
            skirt(model, tall * z0, tall * z1, tall * half, 5)

    def far(model):
        skirt(model, tall * 0.12, tall, tall * 0.28, 3)

    def distant(model):
        half = tall * 0.24
        for x, y in ((half, 0), (0, half)):
            model.polygon(FIR, [(-x, -y, tall * 0.1), (x, y, tall * 0.1), (0, 0, tall)])
    return small(site, f'conifer_{tall}', 'a snowy conifer', near, far, distant)


def lamp(site):
    def near(model):
        model.box((-2, -2, 0), (2, 2, 92), DARK_GREY, closed=True)
        model.box((-7, -7, 92), (7, 7, 106), YELLOW, top=WHITE, closed=True)
        model.face(YELLOW, [(-7, -7, 92), (7, -7, 92), (7, 7, 92), (-7, 7, 92)], (0, 0, -1))

    def far(model):
        model.polygon(DARK_GREY, [(-2, 0, 0), (2, 0, 0), (2, 0, 92), (-2, 0, 92)])
        model.polygon(YELLOW, [(-7, 0, 92), (7, 0, 92), (7, 0, 106), (-7, 0, 106)])
    return small(site, 'lamp', 'a lantern on its post', near, far)


def inside_any(outlines, x, y, room=0):
    return any(west - room < x < east + room for points in outlines for west, east in spans(points, y))


def near_road(x, y, room):
    for points, wide in ROADS:
        for a, b in zip(points, points[1:]):
            length = math.dist(a, b)
            t = max(0, min(1, ((x - a[0]) * (b[0] - a[0]) + (y - a[1]) * (b[1] - a[1])) / length ** 2))
            if math.dist((x, y), (a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t)) < wide / 2 + room:
                return True
    return False


def before_shop(x, y):
    """Whether a lantern here, in metres, would stand before a shop's own front."""
    for (name, index), stretches in shop_stretches().items():
        _, a, along, out = walls(name)[index]
        dx, dy = x * SCALE - a[0], y * SCALE - a[1]
        u, depth = dx * along[0] + dy * along[1], dx * out[0] + dy * out[1]
        if 0 < depth < 10 * SCALE and any(u0 < u < u1 for u0, u1, _ in stretches):
            return True
    return False


def cafe_tables():
    """Where the tables outside the places to eat stand, two to each, in metres."""
    result = []
    for (name, index), stretches in shop_stretches().items():
        _, a, along, out = walls(name)[index]
        result += [tuple((a[axis] + along[axis] * (u0 + (u1 - u0) * share) + out[axis] * 104) / SCALE for axis in (0, 1))
                   for u0, u1, shop in stretches if shop in CAFES for share in (0.12, 0.88)]
    return result


def runway(x, y, room=0):
    return abs(y - RUNWAY_Y) < CLEAR_OF_RUNWAY + room and -150 < x < 160


def bays():
    """The car parks' bays, in their rows: for each row that isn't empty, its car park's number, its own, its y, and the number and x of each bay clear of
    the runway, the roads and the buildings."""
    buildings = [b[0] for b in BUILDINGS.values()]
    for number, points in enumerate(CAR_PARKS.values()):
        ys = [y for _, y in points]
        for row in range(int((max(ys) - min(ys)) // ROW)):
            y = min(ys) + 8 + row * ROW
            for west, east in spans(points, y):
                clear = [(bay, x) for bay, x in ((bay, west + 5 + bay * BAY) for bay in range(int((east - west - 6) // BAY)))
                         if not runway(x, y) and not near_road(x, y, 4) and not inside_any(buildings, x, y, 3)
                         and all(inside_any([points], x, y + side) for side in (-4, 4))]
                if clear:
                    yield number, row, y, clear


def parked(number, row, bay):
    return scatter(number, row, bay) <= 0.2


def furnish(site):
    """Cars in the car parks, conifers beside the roads and lanterns down the walkways."""
    buildings = [b[0] for b in BUILDINGS.values()]
    for number, row, y, clear in bays():
        for bay, x in clear:
            if parked(number, row, bay):
                colour = CAR_COLOURS[int(scatter(number, row, bay, 7) * len(CAR_COLOURS))]
                site.scenery.place(car(site, colour), (x * SCALE, y * SCALE, 0.5))
    for number, (points, wide) in enumerate(ROADS[:4]):
        for leg, (a, b) in enumerate(zip(points, points[1:])):
            length = math.dist(a, b)
            for step in range(int(length // 24)):
                for side in (-1, 1):
                    t = (step + 0.5) * 24 / length
                    away = side * (wide / 2 + 6 + 5 * scatter(number, leg, step, side + 1))
                    x = a[0] + (b[0] - a[0]) * t - (b[1] - a[1]) / length * away
                    y = a[1] + (b[1] - a[1]) * t + (b[0] - a[0]) / length * away
                    if near_road(x, y, 3) or runway(x, y, 12) or inside_any(buildings, x, y, 5):
                        continue
                    tall = (110, 150, 190)[int(scatter(number, leg, step, side + 5) * 3)]
                    site.scenery.place(conifer(site, tall), (x * SCALE, y * SCALE, 0))
    for x, ys in ((-14.5, range(-60, 118, 22)), (57.5, range(-60, 118, 22)), (106, range(-150, 118, 24))):
        for y in ys:
            if not inside_any([p[0] for p in PAVILIONS.values()], x, y, 2):
                site.scenery.place(lamp(site), ((x + 4.5) * SCALE, y * SCALE, 0.3))
    for y, xs in ((59.5, range(-74, 100, 24)), (4, range(-60, 100, 24)), (-73.5, range(-70, 100, 24))):
        for x in xs:
            if not inside_any([p[0] for p in PAVILIONS.values()], x, y, 2) and not inside_any(buildings, x, y, -3) and not before_shop(x, y + 2):
                site.scenery.place(lamp(site), (x * SCALE, (y + 2) * SCALE, 0.3))


def figure(site, name, title, near, far, distance, distant=None, pose=''):
    """A figure's model and its plainer ones for afar and far off, once each: `near`, `far` and `distant` draw them around where it stands, facing along x.
    Its poses share the plainer ones."""
    if name + pose not in site.scenery.models:
        if distant:
            plainest, new = site.scenery.model(f'{name}_distant', f'{title}, from far off')
            if new:
                distant(plainest)
        plain, new = site.scenery.model(f'{name}_far', f'{title}, from afar')
        if new:
            far(plain)
            if distant:
                plain.far(plainest, distance * 3)
        model, _ = site.scenery.model(name + pose, title)
        near(model)
        model.far(plain, distance)
        model.anchor = (0, 0, 0)
    return name + pose


def facing(at, to):
    """The heading, in whole degrees, from one place to another."""
    return round(math.degrees(math.atan2(to[1] - at[1], to[0] - at[0])))


def stand(site, name, at, heading, z=0.0):
    site.scenery.place(name, (at[0] * SCALE, at[1] * SCALE, z), heading)


def shopper_model(site, look, step=0):
    """A shopper's model, standing or a step either way."""
    look %= SHOPPERS
    return figure(site, f'shopper_{look}', 'a shopper in a winter coat', partial(people.shopper, look=look, step=step), partial(people.shopper_far, look=look),
                  FAR_FIGURE, partial(people.shopper_distant, look=look), {0: '', -1: '_left', 1: '_right'}[step])


def child_model(site, look, hop=0):
    """An alien child's model, on the ground or `hop` off it."""
    look %= CHILDREN
    return figure(site, f'child_{look}', 'an alien child in a bobble hat', partial(people.alien_child, look=look, hop=hop), partial(people.alien_child_far, look=look),
                  FAR_FIGURE, partial(people.alien_child_distant, look=look), f'_hop{hop}' if hop else '')


def shopper(site, look, at, to):
    """Someone standing about, looking at a place."""
    site.standing.append(at)
    stand(site, shopper_model(site, look), at, facing(at, to))


def child(site, look, at, to):
    """A child waiting; every other one can't keep still, and hops twice every few seconds, each in its own time."""
    site.standing.append(at)
    if len(site.standing) % 2:
        stand(site, child_model(site, look), at, facing(at, to))
        return
    down, up = child_model(site, look), child_model(site, look, 3)
    quiet = 7 + len(site.standing) % 5
    site.scenery.stroll([up, down, up] + [down] * quiet, [(at[0] * SCALE, at[1] * SCALE, 0)], facing(at, to), start=scatter(len(site.standing), 11) * 4, time=0.24)


def santas_pavilion(site):
    """Santa on a stage in the pavilion, facing the long walk, and the alien children in line down it, a candy cane post beside every second one."""
    figure(site, 'grotto', 'the stage round Santa\'s chair', people.grotto, partial(people.grotto, near=False), 700)
    for low, high in (people.STAGE, people.DAIS, people.STEP):
        site.scenery.models['grotto'].solid(low, high)
    stand(site, 'grotto', SANTA, 90)
    # He waves twice, then rests the hand.
    rest, up, down = (figure(site, 'santa', 'Santa on his chair', partial(people.santa, wave=wave), people.santa_far, FAR_FIGURE * 2, pose=pose)
                      for wave, pose in ((0, ''), (1, '_up'), (-1, '_down')))
    site.scenery.stroll([up, rest, down, rest] * 2 + [rest] * 6, [(SANTA[0] * SCALE, SANTA[1] * SCALE, 14)], 90, time=0.22)
    # The line, from beside the stage's step, out from under the roof and up the long walk along the shops.
    left = 0.0
    for number in range(IN_LINE):
        points = [(SANTA[0], SANTA[1] + 6), (LINE_X, SANTA[1] + 10.5), (LINE_X, 0)]
        at, ahead, along = points[0], SANTA, number * 2.3
        for a, b in zip(points, points[1:]):
            length = math.dist(a, b)
            if along <= length:
                at, ahead = tuple(a[axis] + (b[axis] - a[axis]) * along / length for axis in (0, 1)), a if number else SANTA
                break
            along -= length
        child(site, number * 5 + number // 6, at, ahead)
        if number % 2 and at[0] == LINE_X:
            stand(site, figure(site, 'candy_post', 'a striped post beside the line', people.candy_post, people.candy_post_far, 300), (LINE_X - 1.1, at[1]), 90)
    # Over the roof's north edge, so that it is read coming down the long walk.
    tall = PAVILIONS['pavilion'][1]
    text, cell = 'VISIT SANTA', 4
    sign, _ = site.scenery.model('santa_sign', f'the sign "{text}"')
    middle, y, top = -6.5 * SCALE, -65.8 * SCALE, tall * SCALE
    wide = kit.text_rectangles(text, cell)[1]
    sign.box((middle - wide / 2 - 10, y - 4, top - 4), (middle + wide / 2 + 10, y, top + 36), RED, top=WHITE)
    sign.text(text, WHITE, (middle + wide / 2, y + 1, top + 30), (-1, 0), cell)
    site.scenery.place('santa_sign', (0, 0, 0))


def christmas_tree(site):
    """The tree in the plaza in front of Hermits, half its lights on and then the other half, solid within its branches."""
    solid, _ = site.scenery.model('tree_tiers', 'what of the Christmas tree is solid')
    for low, high in people.tree_boxes():
        solid.solid(low, high)
    solid.anchor = (0, 0, 0)
    stand(site, 'tree_tiers', TREE, 0)
    lit = [figure(site, f'tree_{lit}', 'the Christmas tree', partial(people.big_tree, lit=lit), partial(people.big_tree, lit=lit, sides=8, near=False), 1100)
           for lit in (0, 1)]
    site.scenery.stroll(lit, [(TREE[0] * SCALE, TREE[1] * SCALE, 0)], time=0.8)


def crowd(site):
    """People standing about: looking in the windows of the shops with fronts of their own, round the tree, by the line to Santa, and in twos on the walkways."""
    number = 0
    for (name, index), stretches in shop_stretches().items():
        _, a, along, out = walls(name)[index]
        for u0, u1, _ in stretches:
            for person in range(1 + number % 2):
                u, depth = u0 + (u1 - u0) * (0.25 + 0.3 * person + 0.1 * scatter(number, 1)), 52 + 26 * scatter(number, person, 2)
                at = tuple((a[axis] + along[axis] * u + out[axis] * depth) / SCALE for axis in (0, 1))
                shopper(site, number * 5 + person * 3, at, (at[0] - out[0], at[1] - out[1]))
            number += 1
    for person in range(9):
        turn = person * 2 * math.pi / 9 + 0.5 * scatter(person, 3)
        away = 8.5 + 3 * scatter(person, 4)
        at = (TREE[0] + away * math.cos(turn), TREE[1] + away * math.sin(turn))
        (child if person % 3 == 2 else shopper)(site, person * 7 + 1, at, TREE)
    for person, y in enumerate((-70, -62, -52, -43)):
        shopper(site, person * 3 + 2, (LINE_X - 3.2 - person % 2, y), (LINE_X, y - 1))
    for pair, (x, y) in enumerate(CHATTING):
        turn = math.pi * scatter(pair, 5)
        ends = [(x + side * 1.1 * math.cos(turn), y + side * 1.1 * math.sin(turn)) for side in (-1, 1)]
        shopper(site, pair * 5 + 3, ends[0], ends[1])
        (child if pair % 4 == 3 else shopper)(site, pair * 7 + 6, ends[1], ends[0])


def cafes(site):
    """Tables outside the places to eat, two people at each, in out of the snow under an umbrella."""
    for number, at in enumerate(cafe_tables()):
        look = number % 3
        table = figure(site, f'cafe_table_{look}', 'two people at a table under an umbrella', partial(people.cafe_table, look=look),
                       partial(people.cafe_table, look=look, near=False), FAR_FIGURE, partial(people.cafe_table_distant, look=look))
        if number < 3:
            for roof in people.umbrella_roofs():
                site.scenery.models[table].shelter(roof)
        site.sat.append(at)
        stand(site, table, at, 90 * (number % 2))


def walls_on_the_ground(site):
    """Every solid box that someone on the ground could walk into, as its west, south, east and north sides in metres."""
    result = []
    for name, (x, y, z), heading in site.scenery.pieces:
        cos, sin = (round(turned(math.radians(heading))) for turned in (math.cos, math.sin))
        for kind, *corners in site.scenery.models[name].boxes:
            if kind == 'solid' and corners[0][2] + z < 28 and corners[1][2] + z > 0:
                xs = [(x + east * cos - north * sin) / SCALE for east, north, _ in corners]
                ys = [(y + east * sin + north * cos) / SCALE for east, north, _ in corners]
                result.append((min(xs), min(ys), max(xs), max(ys)))
    return result


def walkers(site):
    """Shoppers and children on the move: down the walkways and back, some with a child after them, and children running round the tree."""
    crowded = [(at, 0.8) for at in site.standing] + [(at, 2.2) for at in site.sat]
    assert all(math.dist(at, table) > 1.8 for at in site.standing for table in site.sat), 'someone stands in a table'
    for name, (x, y, _), _ in site.scenery.pieces:
        if name in ('lamp', 'candy_post'):
            crowded.append(((x / SCALE, y / SCALE), 0.7))
    for points, _ in PAVILIONS.values():
        crowded += [((x, y), 1.2) for x, y in points]
    walls = walls_on_the_ground(site)

    def walled(at, room):
        return any(west - room < at[0] < east + room and south - room < at[1] < north + room for west, south, east, north in walls)
    for at in site.standing:
        assert not walled(at, 0.5), f'someone at {at} stands in a wall'
    for at in site.sat:
        assert not walled(at, 1.6), f'a table at {at} stands in a wall'

    def check(points):
        for a, b in zip(points, points[1:] + points[:1]):
            for step in range(int(math.dist(a, b) * 2) + 1):
                t = step / (int(math.dist(a, b) * 2) + 1)
                at = tuple(a[axis] + (b[axis] - a[axis]) * t for axis in (0, 1))
                for other, room in crowded:
                    assert math.dist(at, other) >= room, f'a walker at {at} walks into what stands at {other}'
                assert not walled(at, 0.5), f'a walker at {at} walks into a wall'
    number = 0
    for points, how_many in WALKS:
        check(points)
        length = sum(math.dist(a, b) for a, b in zip(points, points[1:] + points[:1]))
        for walker in range(how_many):
            pace = 1.1
            start = (walker + 0.4 * scatter(number, 21)) * length / how_many / pace + 3
            way = [(x * SCALE, y * SCALE, 0) for x, y in points]
            look = number * 5 + 1
            site.scenery.stroll([shopper_model(site, look, step) for step in (-1, 0, 1, 0)], way, speed=pace * SCALE, start=start, time=0.23)
            if number % 3 == 1:           # A child skips along behind.
                site.scenery.stroll([child_model(site, number), child_model(site, number, 2)], way, speed=pace * SCALE, start=start - 1.3, time=0.2)
            number += 1
    ring = [(TREE[0] + 7.6 * math.cos(turn * math.pi / 6), TREE[1] + 7.6 * math.sin(turn * math.pi / 6)) for turn in range(12)]
    check(ring)
    for runner in range(3):
        site.scenery.stroll([child_model(site, runner * 2), child_model(site, runner * 2, 2)], [(x * SCALE, y * SCALE, 0) for x, y in ring],
                            speed=2.4 * SCALE, start=runner * 0.9, time=0.14)


def missions_on_foot(site):
    """Checks that what the missions on foot are about lies clear of walls, people and the ways they walk, and the saucer far from anybody."""
    walls = walls_on_the_ground(site)
    people_at = site.standing + site.sat
    for at in [ON_FOOT, *LOST_PRESENTS, PARKED_SAUCER]:
        for west, south, east, north in walls:
            assert math.hypot(max(west - at[0], 0, at[0] - east), max(south - at[1], 0, at[1] - north)) > 2, f'{at} is by a wall'
        assert min(math.dist(at, other) for other in people_at) > (100 if at == PARKED_SAUCER else 4), f'somebody stands by {at}'
    for name, (x, y, _), _ in site.scenery.pieces:
        if name.startswith('car_'):           # 15 by 36 either side of its middle, and the saucer is 78 to its rim
            east, north = (max(abs(PARKED_SAUCER[axis] * SCALE - at) - half, 0) for axis, at, half in ((0, x, 15), (1, y, 36)))
            assert math.hypot(east, north) > 78 + 10, 'the parked saucer touches a car'
    for at in LOST_PRESENTS:
        for points, _ in WALKS:
            for a, b in zip(points, points[1:] + points[:1]):
                along = ((at[0] - a[0]) * (b[0] - a[0]) + (at[1] - a[1]) * (b[1] - a[1])) / math.dist(a, b) ** 2
                along = min(max(along, 0), 1)
                assert math.dist(at, [a[axis] + along * (b[axis] - a[axis]) for axis in (0, 1)]) > 1.5, f'people walk through the present at {at}'


def mall():
    site = Site()
    fronts = shopfronts()
    grounds(site)
    for name in BUILDINGS:
        building(site, name, fronts)
    roof_garden(site)
    site.finish()
    for name in PAVILIONS:
        pavilion(site, name)
    store_signs(site)
    entrance(site)
    open_shops(site)
    santas_pavilion(site)
    christmas_tree(site)
    crowd(site)
    cafes(site)
    furnish(site)
    walkers(site)
    missions_on_foot(site)
    return site.scenery


def objects():
    """The runway, from its west end, the control tower that makes it home, the aircraft beside it, the saucers, and the presents."""
    result = []

    def add(kind, x, y, z, flags, timer=32000, attitude=(0, 0, 0)):
        result.append({'type': kit.OBJECT_TYPES[kind], 'position': (ORIGIN[0] + x, ORIGIN[1] + y, z), 'flags': flags, 'timer': timer,
                       'attitude': attitude})
    west, y = RUNWAY_WEST * SCALE, RUNWAY_Y * SCALE
    add('runway_end_1', west, y, 0, 0x111)
    for piece in range(1, RUNWAY_PIECES - 1):
        add('runway_piece', west + kit.RUNWAY_PIECE * piece, y, 0, 0x111)
    add('runway_end', west + kit.RUNWAY_PIECE * (RUNWAY_PIECES - 1), y, 0, 0x111)
    # As the store's airstrip is laid out: the start beside the runway, and the tower where that start is its own.
    start = (west + kit.RUNWAY_PIECE + 260, y + kit.BOARDING, 7.2)
    for spare in range(kit.SPARES + 1):
        add('aircraft', start[0] - kit.PARKING_SPACING * spare, start[1], start[2], 0x11, attitude=kit.PARKED)
    tower = (start[0] - kit.TOWER_TO_START[0], start[1] - kit.TOWER_TO_START[1])
    add('control_tower', *tower, 160, 0x1b9, timer=32002)
    add('tower_doorway', tower[0], tower[1] - 20, 0, 0x11)
    for x, y in SAUCERS.values():
        add('objective_saucer', x * SCALE, y * SCALE, SAUCER_HEIGHT, SAUCER_FLAGS, timer=SAUCER_ASLEEP)
    # What the missions on foot are about: a survey marker stands for each present, and a plain saucer for the one that has landed.
    for x, y in LOST_PRESENTS:
        add('survey_marker', x * SCALE, y * SCALE, 0, STANDING)
    add('saucer', *(SCALE * axis for axis in PARKED_SAUCER), ON_LEGS, STANDING)
    return result, (ORIGIN[0] + start[0], ORIGIN[1] + start[1], start[2])


def present_model():
    """One of the presents to find: bigger and brighter than any under the tree, with three balloons on strings from its bow, which
    show over people's heads and parked cars, against the snow and the shops alike."""
    model = kit.ObjectModel(f'{TITLE}: a present the wind has blown away, drawn in place of the original survey marker in this world alone',
                            [(31, 'survey_marker')], [0x73cb], MODEL_SOURCE)
    half, high, band = 11, 17, 2.6
    sides = [((half, -half), (half, half)), ((half, half), (-half, half)), ((-half, half), (-half, -half)), ((-half, -half), (half, -half))]
    for a, b in sides:
        model.polygon(LIGHT_RED, [(*a, 0), (*b, 0), (*b, high), (*a, high)])
        # the ribbon up the middle of each side, a little off it
        middle = [((a[axis] + b[axis]) / 2) * 1.02 for axis in (0, 1)]
        along = [(b[axis] - a[axis]) / (2 * half) * band for axis in (0, 1)]
        model.polygon(YELLOW, [(middle[0] - along[0], middle[1] - along[1], 0), (middle[0] + along[0], middle[1] + along[1], 0),
                               (middle[0] + along[0], middle[1] + along[1], high + 0.3), (middle[0] - along[0], middle[1] - along[1], high + 0.3)])
    model.polygon(LIGHT_RED, [(half, -half, high), (half, half, high), (-half, half, high), (-half, -half, high)])
    for x, y in ((half, band), (band, half)):
        model.polygon(YELLOW, [(x, -y, high + 0.3), (x, y, high + 0.3), (-x, y, high + 0.3), (-x, -y, high + 0.3)])
    for x, y in ((8, 3), (-8, -3)):
        model.polygon(YELLOW, [(0, 0, high), (x, y, high + 2), (x * 0.8, y * 0.8, high + 7)])
    for colour, (x, y, z) in ((YELLOW, (0, 9, 76)), (LIGHT_RED, (8, -7, 86)), (LIGHT_BLUE, (-8, -2, 98))):
        model.line(BLACK, [(0, 0, high), (x, y, z - 9)])
        model.disc(BLACK, 20, (x, y, z))
        model.disc(colour, 18, (x, y, z))
    return model


def parked_saucer_model():
    """The saucer that has landed, on three legs, with coloured lamps round its rim and its ladder down. Its middle is ON_LEGS up."""
    model = kit.ObjectModel(f'{TITLE}: an empty saucer, landed, drawn in place of the original saucer in this world alone',
                            [(50, 'saucer')], [0x6aa3], MODEL_SOURCE)
    sides = 10                                                                   # For few polygons.
    belly, rim, shoulder, dome, crown = (kit.ring(34, -4, sides=sides), kit.ring(78, 2, sides=sides), kit.ring(36, 11, sides=sides),
                                         kit.ring(26, 20, sides=sides), kit.ring(10, 28, sides=sides))
    for angle in (math.pi / 3, math.pi, 5 * math.pi / 3):
        out = math.cos(angle), math.sin(angle)
        across = -out[1] * 2.5, out[0] * 2.5
        top, foot = [at * 42 for at in out], [at * 56 for at in out]
        model.polygon(DARK_GREY, [(top[0] - across[0], top[1] - across[1], -2), (top[0] + across[0], top[1] + across[1], -2),
                                  (foot[0] + across[0], foot[1] + across[1], -ON_LEGS), (foot[0] - across[0], foot[1] - across[1], -ON_LEGS)])
        model.polygon(DARK_GREY, [(top[0] - out[0] * 3, top[1] - out[1] * 3, -2), (top[0] + out[0] * 3, top[1] + out[1] * 3, -2),
                                  (foot[0] + out[0] * 3, foot[1] + out[1] * 3, -ON_LEGS), (foot[0] - out[0] * 3, foot[1] - out[1] * 3, -ON_LEGS)])
        model.disc(DARK_GREY, 9, (*foot, 1.5 - ON_LEGS))
    model.polygon(DARK_GREY, belly)
    model.band(DARK_GREY, belly, rim)
    model.band(LIGHT_GREY, rim, shoulder)
    model.band(LIGHT_BLUE, shoulder, dome)
    model.band(LIGHT_BLUE, dome, crown)
    model.polygon(WHITE, crown)
    model.line(BLACK, rim + rim[:1])
    model.line(BLACK, shoulder + shoulder[:1])
    for number in range(sides):
        turn = 2 * math.pi * number / sides
        model.disc((YELLOW, LIGHT_RED, LIGHT_GREEN)[number % 3], 8, (70 * math.cos(turn), 70 * math.sin(turn), 6))
    # the ladder its crew left down, towards the way in from the mall
    for side in (-4, 4):
        model.line(BLACK, [(side, 36, -3), (side, 46, -ON_LEGS)])
    for rung in range(1, 5):
        at = rung / 5
        model.line(BLACK, [(-4, 36 + 10 * at, -3 - (ON_LEGS - 3) * at), (4, 36 + 10 * at, -3 - (ON_LEGS - 3) * at)])
    return model


# The flown mission, whose goals are the saucers themselves: it has no orb. Its direction and distance are to the middle of them.
MISSION = kit.Mission('Present Danger', None, tuple(SCALE * sum(place[axis] for place in SAUCERS.values()) / len(SAUCERS) for axis in (0, 1)),
                      (-1800, RUNWAY_Y * SCALE, SAUCER_HEIGHT, 0), 2, '''
  Five flying saucers are hovering over the car parks. They have heard
about the presents under the big tree, and they mean to have the lot.
Shoot down all five before they get round to it.
  They are dozing for now, and leave you alone until you hit one. A
single hit wakes all five, even a stray one: then they fly, and send
homing KLAs after you. Stay fast, and don't chase one between the shops.
  You start in the air, west of the runway, heading east. The first
saucer is ahead, to your right.
  Only here to look round? Leave the saucers be, and they'll do the same.''', [])
HEADING_NORTH = 90
# The missions on foot, each with the number the game knows it by.
ERRANDS = [
    (1, kit.Mission('Lost Presents', None, tuple(SCALE * axis for axis in TREE), (*(SCALE * axis for axis in ON_FOOT), EYES, HEADING_NORTH), 1, '''
  On foot. The wind has got in under the big tree, and blown eight
presents all over the mall: along the walkways, by the shop windows,
round the corners. Each has three balloons tied to it.
  Walk up to one to pick it up. The screen says how many are left, and
points the way to the nearest. Then take them all back to the tree.
  Nothing will bother you, and there's no hurry, but a quicker round
scores more.''', [])),
    (2, kit.Mission('Parked Saucer', None, tuple(SCALE * axis for axis in PARKED_SAUCER),
                    (*(SCALE * axis for axis in ON_FOOT), EYES, HEADING_NORTH), 1, '''
  On foot. A flying saucer has landed in the small car park at the south
end, right across the lane and without a ticket. It is empty, and nobody
is near it.
  The screen points the way. Walk up to it, plant the charge you carry,
get clear, and set it off. Should it go off in the wrong place, you're
given another.
  Nothing will bother you. The saucers over the car parks sleep through
it.''', [])),
]
# The first line, the sun, gravity, air, stars and atmosphere, is Morning's (the original's morning.twr) but for the sun,
# small and pale through the snow, so that the aircraft flies as it does there; the rest is the mall's own. As in the
# original's, a section for each of nine airfields follows, and the tower shows the fifth, the central one's.
BRIEFING = f'''X 14000 90 15 -48 6000 0 6000
{TITLE}
  An open-air mall at
Christmas, under snow and
with more falling. Fly down
its walkways, over its
roofs, or land and walk.
Saucers are eyeing the
presents. Or just explore.
''' + ''.join('\f\n' if airfield != kit.CENTRAL_AIRFIELD else '''\f
------------------------------------------------------------------------
------------------ Welcome to the Car Park Airstrip --------------------
------------------------------------------------------------------------

  The mall is south of the runway.
''' + ''.join(kit.mission_briefing(mission, (RUNWAY_WEST * SCALE + kit.RUNWAY_PIECE * RUNWAY_PIECES / 2, RUNWAY_Y * SCALE), ORIGIN, errand)
              for errand, mission in [(None, MISSION), *ERRANDS]) for airfield in range(kit.AIRFIELDS)) + '\f\n'


def files():
    scenery = mall().written(f'{TITLE}: an open-air shopping centre at Christmas. Layout (c) OpenStreetMap contributors, ODbL 1.0').split('\n')
    scenery.insert(scenery.index('scenery 1') + 1, f'snow {SNOW_TOP * 100}')
    return {
        'snowmall.cct': kit.theatre(*objects(), SKY, GROUND, EDITION),
        'snowmall.twr': BRIEFING.replace('\n', '\r\n').encode('ascii'),
        'snowmall.scenery': '\n'.join(scenery).encode('ascii'),
        'present.model': present_model().written().encode('ascii'),
        'parked_saucer.model': parked_saucer_model().written().encode('ascii'),
    }


SOURCES = {
    'snowmall.cct': 'the mall\'s objects: the runway in the north car park, its control tower, the aircraft, and its missions\' five saucers, eight presents and parked saucer',
    'snowmall.twr': 'the mall\'s sky, atmosphere and briefing, with its missions',
    'snowmall.scenery': 'the mall\'s shops, walkways, car parks, roads, trees, cars, people and Christmas tree, under falling snow; its layout is from OpenStreetMap\'s data',
    'present.model': 'a present to find, with balloons, drawn in place of the original survey marker in this world alone',
    'parked_saucer.model': 'the saucer that has landed, on legs, drawn in place of the original saucer in this world alone',
}


def provenance(contents):
    return json.dumps({
        'reference': f'{TITLE}: GEN-245\'s open-air shopping centre at Christmas, under falling snow',
        'origin': 'Made for the horststaley/corncob-redux fork by tools/make_snowmall.py, which writes every file. The layout, '
                  'where the buildings, walkways, car parks and roads are, follows a real open-air mall\'s, from OpenStreetMap\'s '
                  'data, simplified, turned and scaled. Everything else is original work: the names and signs are made up, and '
                  'no real mall\'s, shop\'s or city\'s name, logo or sign is used. The briefing\'s first line, its sun, gravity, air, '
                  'stars and atmosphere, is Morning\'s, from the original\'s morning.twr, but for a smaller, paler sun. The objects place the original game\'s '
                  'own object types, drawn with its own models, none of which is copied here, but for the presents and the parked saucer, which '
                  'have models made here.',
        'layout': {'source': 'https://www.openstreetmap.org', 'attribution': '\u00a9 OpenStreetMap contributors',
                   'licence': 'Open Database License (ODbL) 1.0', 'licence_url': 'https://opendatacommons.org/licenses/odbl/1-0/',
                   'retrieved': '2026-12-27',
                   'note': 'The outlines in tools/make_snowmall.py, and the layout in snowmall.scenery, are derived from that data and offered under the same licence.'},
        'generator': 'tools/make_snowmall.py',
        'files': [{'path': name, 'source': SOURCES[name], 'bytes': len(data), 'sha256': hashlib.sha256(data).hexdigest()}
                  for name, data in contents.items()],
    }, indent=2, ensure_ascii=False) + '\n'


def draw_map(path):
    """The mall from above, north up: buildings, car parks, swept paths, roads and the runway, with the big stores' names."""
    from PIL import Image, ImageDraw
    scale, (left, right, bottom, top) = 2, (-255, 395, -580, 290)
    image = Image.new('RGB', ((right - left) * scale, (top - bottom) * scale), (236, 240, 246))
    draw = ImageDraw.Draw(image)

    def at(points):
        return [((x - left) * scale, (top - y) * scale) for x, y in points]
    for points in CAR_PARKS.values():
        draw.polygon(at(points), fill=(205, 212, 224))
    for points, wide in PATHS:
        draw.line(at(points), fill=(180, 180, 180), width=round(wide * scale), joint='curve')
    for points, wide in ROADS:
        draw.line(at(points), fill=(95, 95, 100), width=wide * scale, joint='curve')
    for name, (points, *_) in BUILDINGS.items():
        big = any(name == sign[0] for sign in SIGNS)
        draw.polygon(at(inset(points, INSET)), fill=(196, 84, 70) if big else (150, 160, 150) if name.startswith('garage') else (222, 178, 140),
                     outline=(60, 50, 45))
    for points, _ in PAVILIONS.values():
        draw.polygon(at(points), fill=(120, 170, 120), outline=(40, 80, 40))
    # The west end's piece is half as long as the others, and starts where it is placed; they lie about their middles.
    east = RUNWAY_WEST + kit.RUNWAY_PIECE * (RUNWAY_PIECES - 0.5) / SCALE
    draw.rectangle([*at([(RUNWAY_WEST, RUNWAY_Y + RUNWAY_WIDE / 2)])[0], *at([(east, RUNWAY_Y - RUNWAY_WIDE / 2)])[0]], fill=(30, 30, 30))

    def label(text, x, y, colour=(255, 255, 255)):
        rectangles, width = kit.text_rectangles(text, 2)
        (px, py), = at([(x, y)])
        px, py = px - width // 2, py - 7
        draw.rectangle([px - 4, py - 4, px + width + 3, py + 17], fill=(40, 40, 60))
        kit.draw_text(draw, rectangles, px, py, colour)
    for name, text in dict((sign[0], sign[1]) for sign in SIGNS).items():
        points = BUILDINGS[name][0]
        label(text.replace('\n', ' '), sum(p[0] for p in points) / len(points), sum(p[1] for p in points) / len(points))
    for (x, y), in (at([place]) for place in SAUCERS.values()):
        draw.ellipse([x - 13, y - 7, x + 13, y + 7], fill=(60, 160, 60), outline=(20, 70, 20))
        draw.ellipse([x - 6, y - 10, x + 6, y], fill=(120, 210, 120), outline=(20, 70, 20))
    (x, y), = at([PARKED_SAUCER])
    draw.ellipse([x - 14, y - 7, x + 14, y + 7], fill=(140, 150, 170), outline=(20, 20, 60))
    draw.ellipse([x - 6, y - 10, x + 6, y], fill=(110, 170, 255), outline=(20, 20, 60))
    (x, y), = at([ON_FOOT])
    draw.ellipse([x - 5, y - 5, x + 5, y + 5], fill=(40, 70, 220), outline=(255, 255, 255))
    label('PARKED SAUCER', PARKED_SAUCER[0] + 52, PARKED_SAUCER[1], (190, 220, 255))
    label('RUNWAY', (RUNWAY_WEST + east) / 2, RUNWAY_Y)
    label('SANTA\'S PAVILION', -6, -80, (255, 230, 120))
    label('THE TREE', 64, -205, (255, 230, 120))
    # over the names, which would hide some
    for (x, y), in (at([place]) for place in LOST_PRESENTS):
        draw.rectangle([x - 5, y - 5, x + 5, y + 5], fill=(230, 40, 60), outline=(90, 0, 10))
        draw.line([x - 5, y, x + 5, y], fill=(255, 220, 60), width=2)
        draw.line([x, y - 5, x, y + 5], fill=(255, 220, 60), width=2)
    image.save(path, optimize=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    parser.add_argument('--check', action='store_true', help='check the files instead of writing them')
    parser.add_argument('--pictures', type=pathlib.Path, help='also draw the map into this folder, with Pillow')
    args = parser.parse_args()
    contents = files()
    written = dict(contents)
    written['provenance.json'] = provenance(contents).encode('utf-8')
    if args.check:
        stale = [name for name, data in written.items() if not (FOLDER / name).is_file() or (FOLDER / name).read_bytes() != data]
        if stale:
            print('Not as tools/make_snowmall.py writes them: ' + ', '.join(stale), file=sys.stderr)
            return 1
        print(f'All {len(written)} files in assets/worlds/snowmall are as tools/make_snowmall.py writes them.')
        return 0
    FOLDER.mkdir(parents=True, exist_ok=True)
    for name, data in written.items():
        (FOLDER / name).write_bytes(data)
    if args.pictures:
        args.pictures.mkdir(parents=True, exist_ok=True)
        draw_map(args.pictures / 'map.png')
    return 0


if __name__ == '__main__':
    sys.exit(main())
