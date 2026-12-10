#!/usr/bin/env python3
"""Writes the replacement models in assets/models, made for Corncob Redux.

The models are original work, generated here from the shapes and colours of the
original White Sands objects, with more detail. docs/replacement-models.md
describes the file format. Run from the repository root:

    python3 tools/make_replacement_models.py
"""
import math
import pathlib

# Colours: EGA palette indices, or the original's colour variables.
BLACK, CYAN, MAGENTA, LIGHT_GREY, DARK_GREY, LIGHT_RED, YELLOW, WHITE = 0, 3, 5, 7, 8, 12, 14, 15
WING_COLOUR = 0x44ce                  # The aircraft's wing colour, which the game sets per aircraft.
ORB_COLOUR = 0x31b6                   # The generator orb, a colour the game draws at random each frame.
ORB_BASE_COLOUR = 0x31b7              # The orb's base, by the orb's quality.
ORB_LAMP = 0x31b8                     # The lamp on the orb's base, which blinks.
RADAR_COLOUR = 0x2dc2                 # The radar dish, which flashes while the radar is on.
PLATFORM_COLOUR = 0x6386              # The platform's steps, by their quality.
EXPERIMENTAL_COLOUR = 0x67b0          # The experimental aircraft.

# The original models these stand in for.
TOWER = 0x4256
AIRCRAFT = 0x4aa9
RUNWAY_END = 0x5e52
RUNWAY_END_1 = 0x5efa
GENERATOR_ORB = 0x55aa
RADAR_DISH = 0x57dc
RADAR_BASE = 0x5884
PLATFORM = 0x6753
SURVEY_MARKER = 0x73cb
TOWER_DOORWAY = 0x445c
EXPERIMENTAL_AIRCRAFT = 0x6838
RESCUE_VAN = 0x304e


class Model:
    def __init__(self, title, types, replaces):
        self.title = title
        self.types = types
        self.replaces = replaces
        self.lines = []

    def polygon(self, colour, points):
        self.lines.append(f'polygon {colour_text(colour)}  ' + '  '.join(vertex(p) for p in points))

    def line(self, colour, points):
        self.lines.append(f'line {colour_text(colour)}  ' + '  '.join(vertex(p) for p in points))

    def disc(self, colour, diameter, centre):
        self.lines.append(f'disc {colour_text(colour)} {diameter}  {vertex(centre)}')

    def comment(self, text):
        self.lines.append(f'# {text}')

    def text(self):
        header = [f'# {self.title}', '# Made for Corncob Redux by tools/make_replacement_models.py; see docs/replacement-models.md.', 'model 1']
        header += [f'type {number}  # {name}' for number, name in self.types]
        header += [f'replaces {address:#06x}' for address in self.replaces]
        return '\n'.join(header + self.lines) + '\n'


def colour_text(colour):
    return f'{colour:#06x}' if colour > 255 else str(colour)


def vertex(point):
    values = [int(round(v)) for v in point]
    assert all(-32768 <= v <= 32767 for v in values), point
    return ' '.join(str(v) for v in values)


def quad_on_face(axis, sign, half, u0, u1, z0, z1):
    """A rectangle on a wall of a box centred on the z axis: axis 0 for an x face, 1 for a y face."""
    if axis == 0:
        return [(sign * half, u0, z0), (sign * half, u1, z0), (sign * half, u1, z1), (sign * half, u0, z1)]
    return [(u0, sign * half, z0), (u1, sign * half, z0), (u1, sign * half, z1), (u0, sign * half, z1)]


def tower():
    """The control tower: the original's light grey 40-metre block, white roof and black corners, with windows."""
    m = Model('White Sands control tower', [(6, 'control_tower')], [TOWER])
    half, bottom, top = 1000, -8000, 8000
    faces = [(0, 1), (1, 1), (0, -1), (1, -1)]
    m.comment('Walls and roof, as the original block.')
    for axis, sign in faces:
        m.polygon(LIGHT_GREY, quad_on_face(axis, sign, half, -half, half, bottom, top))
    m.polygon(WHITE, [(-half, -half, top), (-half, half, top), (half, half, top), (half, -half, top)])
    m.comment('Sixteen floors of offices, four windows a floor on each side, above the ground floor and its door.')
    for axis, sign in faces:
        for floor in range(16):
            z0 = -7200 + floor * 760
            for centre in (-660, -220, 220, 660):
                m.polygon(DARK_GREY, quad_on_face(axis, sign, half, centre - 150, centre + 150, z0, z0 + 380))
    m.comment('A white band below the control room, and its tall windows.')
    for axis, sign in faces:
        m.polygon(WHITE, quad_on_face(axis, sign, half, -half, half, 5200, 5440))
        for centre in (-690, -230, 230, 690):
            m.polygon(DARK_GREY, quad_on_face(axis, sign, half, centre - 200, centre + 200, 5640, 7500))
    m.comment('On the roof, a plant room and an aerial mast.')
    plant_half, plant_top = 260, top + 360
    for axis, sign in faces:
        m.polygon(LIGHT_GREY, quad_on_face(axis, sign, plant_half, -plant_half, plant_half, top, plant_top))
    m.polygon(WHITE, [(-plant_half, -plant_half, plant_top), (-plant_half, plant_half, plant_top), (plant_half, plant_half, plant_top), (plant_half, -plant_half, plant_top)])
    m.line(BLACK, [(0, 0, plant_top), (0, 0, top + 2400)])
    m.line(BLACK, [(0, -240, top + 1600), (0, 240, top + 1600)])
    m.line(BLACK, [(-240, 0, top + 2000), (240, 0, top + 2000)])
    m.comment('The black corner edges, as the original draws them.')
    for x, y in ((-half, -half), (-half, half), (half, -half), (half, half)):
        m.line(BLACK, [(x, y, bottom), (x, y, top)])
    return m


def ring(x, radius, count=16):
    """A fuselage section at x: points round the x axis, starting at the top and going towards +y."""
    return [(x, radius * math.sin(2 * math.pi * i / count), radius * math.cos(2 * math.pi * i / count)) for i in range(count)]


def shade(points):
    """Light grey for faces turned upwards, dark grey for those turned down: the GPU's flat colours have no lighting."""
    centre_z = sum(p[2] for p in points) / len(points)
    centre_y = sum(p[1] for p in points) / len(points)
    return LIGHT_GREY if centre_z >= -abs(centre_y) * 0.4 else DARK_GREY


def wing_panel(m, colour, sections):
    """A wing or tailplane with thickness between section outlines: (leading x, trailing x, y, z, thickness)."""
    outlines = []
    for leading, trailing, y, z, thickness in sections:
        chord = trailing - leading
        crest = leading + 0.3 * chord
        outlines.append([(leading, y, z), (crest, y, z + thickness), (trailing, y, z), (crest, y, z - thickness * 0.6)])
    for a, b in zip(outlines, outlines[1:]):
        for i in range(4):
            j = (i + 1) % 4
            m.polygon(colour, [a[i], a[j], b[j], b[i]])
    m.polygon(colour, outlines[0])
    m.polygon(colour, outlines[-1])


def aircraft():
    """The player's aircraft: the original's grey fuselage, gull wings in the wing colour, tail and black cowling ring."""
    m = Model("The player's aircraft", [(2, 'aircraft'), (28, 'internal_aircraft')], [AIRCRAFT])
    stations = [(720, 100), (700, 116), (660, 125), (400, 126), (0, 126), (-360, 124), (-760, 104), (-1150, 74), (-1500, 42), (-1800, 10)]
    rings = [ring(x, r) for x, r in stations]
    m.comment('Fuselage: sixteen-sided sections from the cowling to the tail, light above and dark below.')
    for a, b in zip(rings, rings[1:]):
        for i in range(16):
            j = (i + 1) % 16
            face = [a[i], a[j], b[j], b[i]]
            m.polygon(shade(face), face)
    m.polygon(DARK_GREY, list(reversed(rings[-1])))
    m.comment('The cowling front and its black ring, as the original draws them, and a spinner.')
    m.polygon(LIGHT_GREY, rings[0])
    m.line(BLACK, rings[0] + [rings[0][0]])
    spinner = ring(721, 46, count=8)
    for i in range(8):
        j = (i + 1) % 8
        m.polygon(DARK_GREY, [spinner[i], spinner[j], (800, 0, 0)])
    m.comment('A cowling panel line and exhaust stubs on each side.')
    seam = ring(560, 128)
    m.line(BLACK, seam + [seam[0]])
    for side in (1, -1):
        for x in (600, 520, 440):
            y = side * 127
            m.polygon(BLACK, [(x, y, 34), (x - 50, y, 34), (x - 50, y + side * 22, 14), (x, y + side * 22, 14)])
    m.comment('Canopy, raised above the fuselage behind the wings.')
    canopy = [(-40, 0, 0), (60, 70, 70), (200, 82, 92), (330, 70, 74), (420, 0, 0)]
    previous = None
    for x, width, height in canopy:
        section = [(x, -width * math.cos(t), 120 + height * math.sin(t)) for t in (math.pi * k / 6 for k in range(7))]
        if previous:
            for i in range(6):
                m.polygon(CYAN if i in (1, 2, 3, 4) else DARK_GREY, [previous[i], previous[i + 1], section[i + 1], section[i]])
        previous = section
    m.comment('Gull wings, as the original: from the root down to the bend, then up to the tip.')
    for side in (1, -1):
        wing_panel(m, WING_COLOUR, [
            (-360, 360, side * 110, 0, 34),
            (-180, 360, side * 360, -120, 30),
            (-120, 360, side * 900, -60, 22),
            (-60, 360, side * 1400, 0, 14),
            (40, 330, side * 1440, 0, 8),
        ])
    m.comment('Tailplane, in the wing colour.')
    for side in (1, -1):
        wing_panel(m, WING_COLOUR, [
            (-1789, -1598, side * 20, 0, 12),
            (-1778, -1700, side * 520, 0, 8),
            (-1765, -1722, side * 545, 0, 4),
        ])
    m.comment('Fin and rudder, with a rounded top and a black hinge line.')
    fin = [(-1478, 0), (-1538, 375), (-1575, 435), (-1598, 450), (-1620, 450), (-1650, 430), (-1680, 360), (-1680, 0)]
    for side in (12, -12):
        m.polygon(LIGHT_GREY, [(x, side, z) for x, z in fin])
    for (x0, z0), (x1, z1) in zip(fin, fin[1:]):
        m.polygon(LIGHT_GREY, [(x0, 12, z0), (x1, 12, z1), (x1, -12, z1), (x0, -12, z0)])
    for side in (13, -13):
        m.line(BLACK, [(-1622, side, 30), (-1622, side, 440)])
    return m


def runway(title, number, name, original, slab, dash, bars, threshold_end):
    """A runway end: the original's slab, white centreline dash and yellow threshold bars, with the bars as piano keys."""
    m = Model(title, [(number, name)], [original])
    x0, x1 = slab
    m.comment('The slab, first, as the original has it.')
    m.polygon(BLACK, [(x0, -2000, 0), (x1, -2000, 0), (x1, 2000, 0), (x0, 2000, 0)])
    if dash:
        m.comment('The white centreline dash, as the original has it.')
        a, b = dash
        m.polygon(WHITE, [(a, -200, 0), (b, -200, 0), (b, 200, 0), (a, 200, 0)])
    m.comment("Each of the original's three yellow bars as two piano keys, and a yellow bar across the runway's end.")
    a, b = bars
    for centre in (-1000, 0, 1000):
        for lower, upper in ((centre - 200, centre - 40), (centre + 40, centre + 200)):
            m.polygon(YELLOW, [(a, lower, 0), (b, lower, 0), (b, upper, 0), (a, upper, 0)])
    e0, e1 = threshold_end
    m.polygon(YELLOW, [(e0, -1600, 0), (e1, -1600, 0), (e1, 1600, 0), (e0, 1600, 0)])
    return m


def mix(a, b, t):
    """The point a fraction t of the way from a to b."""
    return tuple(p + (q - p) * t for p, q in zip(a, b))


def walls(m, colour, lower, upper):
    """The faces between two outlines with the same number of corners, such as a frustum's sides."""
    for i in range(len(lower)):
        j = (i + 1) % len(lower)
        m.polygon(colour, [lower[i], lower[j], upper[j], upper[i]])


def flat(x0, x1, y0, y1, z=0):
    """A level rectangle with its edges along the axes."""
    return [(x0, y0, z), (x1, y0, z), (x1, y1, z), (x0, y1, z)]


def box(m, colour, x0, x1, y0, y1, z0, z1, top=None):
    """A box with its edges along the axes, its top in another colour if given."""
    lower = flat(x0, x1, y0, y1, z0)
    upper = flat(x0, x1, y0, y1, z1)
    m.polygon(colour, lower)
    walls(m, colour, lower, upper)
    m.polygon(colour if top is None else top, upper)


def on_face(lower, upper, u, v):
    """A point on a face between edge lower[0]-lower[1] and edge upper[0]-upper[1]: u along them, v from lower to upper."""
    return mix(mix(lower[0], lower[1], u), mix(upper[0], upper[1], u), v)


def face_panel(m, colour, lower, upper, u0, u1, v0, v1):
    """A rectangle in a face's own terms, as on_face gives them: a window, a vent or a door."""
    m.polygon(colour, [on_face(lower, upper, u0, v0), on_face(lower, upper, u1, v0), on_face(lower, upper, u1, v1), on_face(lower, upper, u0, v1)])


def stepped_frustum(m, side, bottom, top, z0, z1, bands, ledge):
    """A frustum from the outline bottom at z0 to top at z1, its sides in bands, each set in from the one below by a ledge.

    Returns each band's lower and upper outline, as 3D points, so that detail can be put on its faces."""
    centre = tuple(sum(p[k] for p in bottom) / len(bottom) for k in range(2))
    result = []
    for band in range(bands):
        v0, v1 = band / bands, (band + 1) / bands
        inset = 1 if band == 0 else ledge
        lower = [(*mix(centre, mix(b, t, v0), inset), z0 + (z1 - z0) * v0) for b, t in zip(bottom, top)]
        upper = [(*mix(b, t, v1), z0 + (z1 - z0) * v1) for b, t in zip(bottom, top)]
        if band:
            # The band below's top, which shows as a ledge round the foot of this band.
            m.polygon(side, previous)
        walls(m, side, lower, upper)
        result.append((lower, upper))
        previous = upper
    return result


def tier_edges(m, colour, tiers):
    """Panel lines up each corner of stepped_frustum's bands, and round the foot of each band."""
    for lower, upper in tiers:
        for i in range(len(lower)):
            m.line(colour, [lower[i], upper[i]])
        m.line(colour, lower + [lower[0]])


def generator_orb():
    """The generator orb: the original's orb on a three-sided base with a lamp on top, the base in tiers with vents and a door.

    The base's colour goes by the orb's quality, and is black at White Sands, so its detail is dark grey."""
    m = Model('White Sands generator orb', [(0, 'generator_orb')], [GENERATOR_ORB])
    bottom = [(-5600, -4853), (5600, -4853), (0, 5600)]
    top = [(-4200, -3640), (4200, -3640), (0, 4200)]
    m.comment("The base, as the original's, in three tiers, each set in a little from the one below.")
    tiers = stepped_frustum(m, ORB_BASE_COLOUR, bottom, top, -5600, -2800, 3, 0.96)
    m.comment('On each face, a row of vents in the middle tier, and a door at the foot of the first face.')
    lower, upper = tiers[1]
    for i in range(3):
        j = (i + 1) % 3
        for u in (0.25, 0.42, 0.58, 0.75):
            face_panel(m, DARK_GREY, (lower[i], lower[j]), (upper[i], upper[j]), u - 0.05, u + 0.05, 0.3, 0.7)
    lower, upper = tiers[0]
    face_panel(m, DARK_GREY, (lower[0], lower[1]), (upper[0], upper[1]), 0.44, 0.56, 0, 0.75)
    m.comment('Dark edges at the corners and round each tier, as panel lines.')
    tier_edges(m, DARK_GREY, tiers)
    m.comment("The lamp on top, as the original's, and three arms that hold the orb.")
    deck = [(x, y, -2800) for x, y in top]
    m.polygon(ORB_LAMP, deck)
    centre = (0, sum(p[1] for p in top) / 3)
    for x, y in top:
        foot = (*mix(centre, (x, y), 0.7), -2800)
        knee = (*mix((0, 0), (x, y), 0.6), -2100)
        hand = (*mix((0, 0), (x, y), 0.52), -1400)
        m.line(DARK_GREY, [foot, knee, hand])
    m.comment("The orb, as the original's.")
    m.disc(ORB_COLOUR, 5600, (0, 0, 0))
    return m


def radar_base():
    """The radar's base: the original's magenta three-sided block with its black top, with a door, vents, rails and a turntable."""
    m = Model('White Sands radar base', [(4, 'radar_base')], [RADAR_BASE])
    bottom = [(-1800, -1560), (1800, -1560), (0, 1800)]
    top = [(-1350, -1170), (1350, -1170), (0, 1350)]
    m.comment("The base, as the original's, in two tiers.")
    tiers = stepped_frustum(m, MAGENTA, bottom, top, -1800, -900, 2, 0.97)
    m.comment('A door on the front, vents on the other faces, and black edges.')
    lower, upper = tiers[0]
    face_panel(m, BLACK, (lower[0], lower[1]), (upper[0], upper[1]), 0.42, 0.58, 0, 0.8)
    lower, upper = tiers[1]
    for i in (1, 2):
        j = (i + 1) % 3
        for u in (0.3, 0.5, 0.7):
            face_panel(m, BLACK, (lower[i], lower[j]), (upper[i], upper[j]), u - 0.06, u + 0.06, 0.3, 0.7)
    tier_edges(m, BLACK, tiers)
    m.comment('The black top, as the original has it, a rail round it and a turntable for the dish.')
    deck = [(x, y, -900) for x, y in top]
    m.polygon(BLACK, deck)
    centre = (0, sum(p[1] for p in top) / 3)
    rail = [(*mix(centre, (x, y), 0.94), -780) for x, y in top]
    for i in range(3):
        j = (i + 1) % 3
        for t in (0, 0.5):
            post = mix(rail[i], rail[j], t)
            m.line(BLACK, [(post[0], post[1], -900), post])
    m.line(BLACK, rail + [rail[0]])
    turntable = [(420 * math.cos(math.pi * k / 4), 225 + 420 * math.sin(math.pi * k / 4)) for k in range(8)]
    walls(m, DARK_GREY, [(x, y, -900) for x, y in turntable], [(x, y, -840) for x, y in turntable])
    m.polygon(DARK_GREY, [(x, y, -840) for x, y in turntable])
    return m


def radar_dish():
    """The radar dish: the original's dish, which turns, as a curved reflector with a rim, ribs, a feed and the original's mast.

    The dish is black but while the radar sweeps, so its rim, ribs and feed are dark grey."""
    m = Model('White Sands radar dish', [(3, 'radar_dish')], [RADAR_DISH])
    xs = [-2250 + 450 * k for k in range(11)]
    zs = [-450 + 540 * k for k in range(6)]

    def surface(x, z):
        return (x, -700 * (x / 2250) ** 2 - 200 * ((z - 900) / 1350) ** 2, z)
    m.comment("The mast, as the original's two black triangles, behind the dish.")
    m.polygon(BLACK, [(0, 450, -900), (0, 0, -900), (0, 225, 1800)])
    m.polygon(BLACK, [(225, 225, -900), (-225, 225, -900), (0, 225, 2250)])
    m.comment("The reflector, curved across and up and down, in the original's colour, which flashes as the radar sweeps.")
    for a, b in zip(xs, xs[1:]):
        for c, d in zip(zs, zs[1:]):
            m.polygon(RADAR_COLOUR, [surface(a, c), surface(b, c), surface(b, d)])
            m.polygon(RADAR_COLOUR, [surface(a, c), surface(b, d), surface(a, d)])
    m.comment('Its rim, and ribs across its back.')
    rim = [surface(x, zs[0]) for x in xs] + [surface(xs[-1], z) for z in zs[1:]] + [surface(x, zs[-1]) for x in reversed(xs[:-1])] + [surface(xs[0], z) for z in reversed(zs[:-1])]
    m.line(DARK_GREY, rim)
    for z in zs[1:-1]:
        m.line(DARK_GREY, [(x, y + 20, zz) for x, y, zz in (surface(x, z) for x in xs)])
    m.line(DARK_GREY, [(x, y + 20, zz) for x, y, zz in (surface(0, z) for z in zs)])
    m.comment('The feed in front of the dish, on three struts.')
    feed = (0, -1000, 900)
    for x, z in ((-1600, 600), (1600, 600), (0, 2000)):
        m.line(DARK_GREY, [surface(x, z), feed])
    box(m, DARK_GREY, -50, 50, -1050, -950, 850, 950)
    return m


def platform():
    """A piece of the platform, the block by the runway: the original's square, with a dark border and its tiles marked.

    Its pieces stand on edge as walls and lie flat as its top, meeting at their edges, so each stays flat."""
    m = Model('White Sands platform step', [(60, 'filled_small_step_forcefield')], [PLATFORM])
    half = 1023
    m.comment("The original's square, in the original's colour, which goes by the piece's quality.")
    m.polygon(PLATFORM_COLOUR, flat(-half, half, -half, half))
    m.comment('A dark border round it, and its tiles marked in black.')
    edge = 100
    for x0, x1, y0, y1 in ((-half, half, -half, -half + edge), (-half, half, half - edge, half), (-half, -half + edge, -half + edge, half - edge), (half - edge, half, -half + edge, half - edge)):
        m.polygon(DARK_GREY, flat(x0, x1, y0, y1))
    inner = half - edge
    for k in (-1, 0, 1):
        position = k * inner / 2
        m.line(BLACK, [(position, -inner, 0), (position, inner, 0)])
        m.line(BLACK, [(-inner, position, 0), (inner, position, 0)])
    m.line(BLACK, [(-half, -half, 0), (half, -half, 0), (half, half, 0), (-half, half, 0), (-half, -half, 0)])
    return m


def survey_marker():
    """A survey marker: the original's yellow square with its black cross, with a border, a centre mark and a striped post."""
    m = Model('White Sands survey marker', [(31, 'survey_marker')], [SURVEY_MARKER])
    half, edge, arm = 1000, 80, 30
    m.comment("The yellow square, as the original's.")
    m.polygon(YELLOW, flat(-half, half, -half, half))
    m.comment('A black border, the cross as broad black bars, and a diamond at its centre.')
    for x0, x1, y0, y1 in ((-half, half, -half, -half + edge), (-half, half, half - edge, half), (-half, -half + edge, -half, half), (half - edge, half, -half, half)):
        m.polygon(BLACK, flat(x0, x1, y0, y1))
    m.polygon(BLACK, flat(-half, half, -arm, arm))
    m.polygon(BLACK, flat(-arm, arm, -half, half))
    m.polygon(BLACK, [(-160, 0, 0), (0, -160, 0), (160, 0, 0), (0, 160, 0)])
    m.comment("The original's cross lines, so that it shows from afar.")
    m.line(BLACK, [(-half, 0, 0), (half, 0, 0)])
    m.line(BLACK, [(0, -half, 0), (0, half, 0)])
    m.comment('A post at the centre, striped red and white.')
    box(m, LIGHT_RED, -20, 20, -20, 20, 0, 60)
    box(m, WHITE, -20, 20, -20, 20, 60, 120)
    box(m, LIGHT_RED, -20, 20, -20, 20, 120, 180, top=WHITE)
    return m


def tower_doorway():
    """The tower's door: the original's black doorway, with two doors, a white frame, a step and a canopy over it."""
    m = Model('White Sands control tower doorway', [(34, 'tower_doorway')], [TOWER_DOORWAY])
    m.comment("The doorway, as the original's, a little out from the tower's wall so that it never fights it.")
    m.polygon(BLACK, [(200, -4, 0), (200, -4, 600), (-200, -4, 600), (-200, -4, 0)])
    m.comment('Two doors, each with a window.')
    m.line(DARK_GREY, [(0, -6, 0), (0, -6, 560)])
    for x0, x1 in ((-170, -30), (30, 170)):
        m.polygon(CYAN, [(x0, -6, 380), (x1, -6, 380), (x1, -6, 540), (x0, -6, 540)])
    m.comment('A white frame round it, standing out from the light grey wall.')
    for x0, x1 in ((-250, -200), (200, 250)):
        m.polygon(WHITE, [(x0, -20, 0), (x1, -20, 0), (x1, -20, 650), (x0, -20, 650)])
        inner = x1 if x0 < 0 else x0
        m.polygon(WHITE, [(inner, 0, 0), (inner, -20, 0), (inner, -20, 600), (inner, 0, 600)])
    m.polygon(WHITE, [(-250, -20, 600), (250, -20, 600), (250, -20, 650), (-250, -20, 650)])
    m.comment('A step in front, and a white canopy above.')
    box(m, LIGHT_GREY, -280, 280, -140, 0, 0, 30)
    box(m, WHITE, -300, 300, -170, 0, 700, 730)
    return m


def experimental_aircraft():
    """The experimental aircraft: the original's black swept wing, tail and keel, with thickness, a canopy, winglets and exhausts."""
    m = Model('The experimental aircraft', [(2, 'aircraft'), (28, 'internal_aircraft')], [EXPERIMENTAL_AIRCRAFT])

    def upper(x, y):
        """The original's wing surface, which falls from z 100 at the root to -100 at the tips."""
        return (x, y, 100 - abs(y) / 5)

    def lower(x, y):
        return (x, y, 100 - abs(y) / 5 - (8 + 40 * (1 - abs(y) / 1000)))
    for side in (1, -1):
        m.comment('Wing, as the original, with an underside and edges.' if side == 1 else 'The other wing.')
        outline = [(-500, 0), (-750, side * 1000), (0, side * 1000), (750, 0)]
        m.polygon(EXPERIMENTAL_COLOUR, [upper(x, y) for x, y in outline])
        m.polygon(EXPERIMENTAL_COLOUR, [lower(x, y) for x, y in outline])
        for (x0, y0), (x1, y1) in zip(outline, outline[1:]):
            m.polygon(EXPERIMENTAL_COLOUR, [upper(x0, y0), upper(x1, y1), lower(x1, y1), lower(x0, y0)])
        m.comment('Its elevon and a panel line, and a winglet at the tip.')
        m.line(DARK_GREY, [upper(-420, side * 100), upper(-660, side * 900)])
        m.line(DARK_GREY, [upper(300, side * 100), upper(-200, side * 800)])
        m.polygon(EXPERIMENTAL_COLOUR, [upper(-750, side * 1000), upper(-50, side * 1000), (-500, side * 1000, -20), (-700, side * 1000, -20)])
        m.comment('Tail, as the original.')
        m.polygon(EXPERIMENTAL_COLOUR, [(-500, 0, 100), (-532, side * 500, 0), (-1157, 0, -100)])
        m.comment('An exhaust in the trailing edge.')
        centre = (-552, side * 200, 60)
        m.polygon(DARK_GREY, [(centre[0], centre[1] + 40 * math.cos(math.pi * k / 3), centre[2] + 25 * math.sin(math.pi * k / 3)) for k in range(6)])
    m.comment('Keel, as the original.')
    m.polygon(EXPERIMENTAL_COLOUR, [(-500, 0, 100), (-1157, 0, -100), (750, 0, 100)])
    m.comment('Canopy on the spine.')
    sections = [(560, 0, 0), (460, 50, 45), (320, 60, 65), (170, 50, 50), (60, 0, 0)]
    previous = None
    for x, width, height in sections:
        section = [(x, -width * math.cos(t), 100 + height * math.sin(t)) for t in (math.pi * k / 4 for k in range(5))]
        if previous:
            for i in range(4):
                # As two triangles, since the sections' corners do not lie four to a plane.
                m.polygon(CYAN, [previous[i], previous[i + 1], section[i + 1]])
                m.polygon(CYAN, [previous[i], section[i + 1], section[i]])
        previous = section
    m.line(DARK_GREY, [(320, -60, 100), (320, 0, 165), (320, 60, 100)])
    return m


def rescue_van():
    """The rescue van: the original's red van with its sloping front, grey windows, black roof and white stripe, on wheels."""
    m = Model('The rescue van', [(48, 'rescue_van')], [RESCUE_VAN])
    floor, roof = 50, 500

    def front(z):
        """Where the original's sloping front is at height z."""
        return 750 - z / 2
    side_outline = [(-500, floor), (front(floor), floor), (front(250), 250), (front(roof), roof), (-500, roof)]
    m.comment('The body, as the original: red sides and back, a sloping front, a black roof, and black beneath.')
    m.polygon(BLACK, flat(-500, front(floor), -250, 250, floor))
    for y in (250, -250):
        m.polygon(LIGHT_RED, [(x, y, z) for x, z in side_outline])
    m.polygon(LIGHT_RED, [(-500, -250, floor), (-500, 250, floor), (-500, 250, roof), (-500, -250, roof)])
    m.polygon(LIGHT_RED, [(front(floor), -250, floor), (front(floor), 250, floor), (front(250), 250, 250), (front(250), -250, 250)])
    m.polygon(BLACK, flat(-500, front(roof), -250, 250, roof))
    m.comment('The windscreen, as the original, in two panes.')
    m.polygon(LIGHT_GREY, [(front(250), -250, 250), (front(250), 250, 250), (front(roof), 250, roof), (front(roof), -250, roof)])
    m.line(BLACK, [(front(250), 0, 250), (front(roof), 0, roof)])
    m.comment('Bumper, grille and headlights on the front.')
    for z0, z1, y0, y1, colour in ((floor, 100, -250, 250, BLACK), (120, 200, -110, 110, DARK_GREY), (130, 180, 140, 220, YELLOW), (130, 180, -220, -140, YELLOW)):
        m.polygon(colour, [(front(z0), y0, z0), (front(z0), y1, z0), (front(z1), y1, z1), (front(z1), y0, z1)])
    for y in (250, -250):
        m.comment('A side: the cab window and door, a window behind, and the white stripe.')
        m.polygon(LIGHT_GREY, [(500, y, 250), (front(250), y, 250), (500, y, roof)])
        m.polygon(LIGHT_GREY, [(240, y, 300), (440, y, 300), (440, y, 450), (240, y, 450)])
        m.polygon(WHITE, [(-500, y, 170), (front(170), y, 170), (front(230), y, 230), (-500, y, 230)])
        m.line(BLACK, [(480, y, floor), (480, y, roof)])
        m.line(BLACK, [(200, y, floor), (200, y, roof)])
    m.comment('The back doors, split as the original, each with a window.')
    m.line(BLACK, [(-500, 0, floor), (-500, 0, roof)])
    for y0, y1 in ((-220, -30), (30, 220)):
        m.polygon(LIGHT_GREY, [(-500, y0, 320), (-500, y1, 320), (-500, y1, 460), (-500, y0, 460)])
    m.comment("Four wheels where the original has them, as black tyres with grey hubs.")
    for x in (500, -400):
        for side in (1, -1):
            rim = [(x + 60 * math.cos(math.pi * k / 4), 60 + 60 * math.sin(math.pi * k / 4)) for k in range(8)]
            outer = [(rx, side * 258, rz) for rx, rz in rim]
            inner = [(rx, side * 200, rz) for rx, rz in rim]
            walls(m, BLACK, inner, outer)
            m.polygon(BLACK, outer)
            m.polygon(LIGHT_GREY, [(x + 25 * math.cos(math.pi * k / 4), side * 259, 60 + 25 * math.sin(math.pi * k / 4)) for k in range(8)])
    return m


# GEN-74 prototype: direction A rebuilds the models that drift furthest on the original's silhouette and palette, with
# only small detail. Written to assets/models/faithful_*.model; the owner chooses a direction before any of this is kept.
def faithful_tower():
    """The control tower as the original's light grey block, white roof and black corners, with small detail only."""
    m = Model('White Sands control tower, faithful (GEN-74 prototype)', [(6, 'control_tower')], [TOWER])
    half, bottom, top = 1000, -8000, 8000
    faces = [(0, 1), (1, 1), (0, -1), (1, -1)]
    m.comment('Walls and roof, as the original block.')
    for axis, sign in faces:
        m.polygon(LIGHT_GREY, quad_on_face(axis, sign, half, -half, half, bottom, top))
    m.polygon(WHITE, [(-half, -half, top), (-half, half, top), (half, half, top), (half, -half, top)])
    m.comment('A dark grey plinth at its foot, and faint joints between its concrete courses.')
    for axis, sign in faces:
        m.polygon(DARK_GREY, quad_on_face(axis, sign, half, -half, half, bottom, bottom + 160))
        for z in range(bottom + 2000, top, 2000):
            m.line(DARK_GREY, quad_on_face(axis, sign, half, -half, half, z, z)[:2])
    m.comment('A low roof hatch and a red warning light, below the height a mast would reach.')
    box(m, LIGHT_GREY, -500, -200, -500, -200, top, top + 120, top=WHITE)
    m.disc(LIGHT_RED, 90, (0, 0, top + 60))
    m.comment('The black corner edges, as the original draws them.')
    for x, y in ((-half, -half), (-half, half), (half, -half), (half, half)):
        m.line(BLACK, [(x, y, bottom), (x, y, top)])
    return m


def faithful_platform():
    """A piece of the platform: the original's square in its colour, with only a black line along its edges."""
    m = Model('White Sands platform step, faithful (GEN-74 prototype)', [(60, 'filled_small_step_forcefield')], [PLATFORM])
    half = 1023
    m.polygon(PLATFORM_COLOUR, flat(-half, half, -half, half))
    m.line(BLACK, [(-half, -half, 0), (half, -half, 0), (half, half, 0), (-half, half, 0), (-half, -half, 0)])
    return m


def faithful_survey_marker():
    """A survey marker: the original's yellow square and thin black cross, with a small diamond at its centre."""
    m = Model('White Sands survey marker, faithful (GEN-74 prototype)', [(31, 'survey_marker')], [SURVEY_MARKER])
    half = 1000
    m.polygon(YELLOW, flat(-half, half, -half, half))
    m.polygon(BLACK, [(-90, 0, 0), (0, -90, 0), (90, 0, 0), (0, 90, 0)])
    m.line(BLACK, [(-half, 0, 0), (half, 0, 0)])
    m.line(BLACK, [(0, -half, 0), (0, half, 0)])
    return m


def faithful_tower_doorway():
    """The tower's door: the original's black doorway, split into two doors, on a low step."""
    m = Model('White Sands control tower doorway, faithful (GEN-74 prototype)', [(34, 'tower_doorway')], [TOWER_DOORWAY])
    m.polygon(BLACK, [(200, -4, 0), (200, -4, 600), (-200, -4, 600), (-200, -4, 0)])
    m.line(DARK_GREY, [(0, -6, 0), (0, -6, 580)])
    box(m, LIGHT_GREY, -240, 240, -80, 0, 0, 24)
    return m


def faithful_rescue_van():
    """The rescue van as the original: red, sloping front, grey windscreen, black roof and a thin white line, on wheels."""
    m = Model('The rescue van, faithful (GEN-74 prototype)', [(48, 'rescue_van')], [RESCUE_VAN])
    floor, roof = 50, 500

    def front(z):
        return 750 - z / 2
    side_outline = [(-500, floor), (front(floor), floor), (front(250), 250), (front(roof), roof), (-500, roof)]
    m.polygon(BLACK, flat(-500, front(floor), -250, 250, floor))
    for y in (250, -250):
        m.polygon(LIGHT_RED, [(x, y, z) for x, z in side_outline])
    m.polygon(LIGHT_RED, [(-500, -250, floor), (-500, 250, floor), (-500, 250, roof), (-500, -250, roof)])
    m.polygon(LIGHT_RED, [(front(floor), -250, floor), (front(floor), 250, floor), (front(250), 250, 250), (front(250), -250, 250)])
    m.polygon(BLACK, flat(-500, front(roof), -250, 250, roof))
    m.polygon(LIGHT_GREY, [(front(250), -250, 250), (front(250), 250, 250), (front(roof), 250, roof), (front(roof), -250, roof)])
    for y in (250, -250):
        m.polygon(LIGHT_GREY, [(500, y, 250), (front(250), y, 250), (500, y, roof)])
        m.line(WHITE, [(-480, y, 200), (front(200) - 20, y, 200)])
    for x in (500, -400):
        for side in (1, -1):
            rim = [(x + 60 * math.cos(math.pi * k / 4), 60 + 60 * math.sin(math.pi * k / 4)) for k in range(8)]
            outer = [(rx, side * 258, rz) for rx, rz in rim]
            inner = [(rx, side * 200, rz) for rx, rz in rim]
            walls(m, BLACK, inner, outer)
            m.polygon(BLACK, outer)
            m.polygon(DARK_GREY, [(x + 25 * math.cos(math.pi * k / 4), side * 259, 60 + 25 * math.sin(math.pi * k / 4)) for k in range(8)])
    return m


def models():
    return {
        'control_tower': tower(),
        'aircraft': aircraft(),
        'runway_end': runway('White Sands runway end', 35, 'runway_end', RUNWAY_END, (-8192, 8192), (-7168, -1024), (1024, 7168), (7424, 7808)),
        'runway_end_1': runway('White Sands runway end, short', 36, 'runway_end_1', RUNWAY_END_1, (0, 8192), None, (1024, 7168), (384, 768)),
        'generator_orb': generator_orb(),
        'radar_dish': radar_dish(),
        'radar_base': radar_base(),
        'platform': platform(),
        'survey_marker': survey_marker(),
        'tower_doorway': tower_doorway(),
        'experimental_aircraft': experimental_aircraft(),
        'rescue_van': rescue_van(),
        'faithful_control_tower': faithful_tower(),
        'faithful_platform': faithful_platform(),
        'faithful_survey_marker': faithful_survey_marker(),
        'faithful_tower_doorway': faithful_tower_doorway(),
        'faithful_rescue_van': faithful_rescue_van(),
    }


def main():
    folder = pathlib.Path(__file__).resolve().parent.parent / 'assets' / 'models'
    for name, model in models().items():
        (folder / f'{name}.model').write_text(model.text())


if __name__ == '__main__':
    main()
