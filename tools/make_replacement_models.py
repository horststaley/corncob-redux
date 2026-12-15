#!/usr/bin/env python3
"""Writes the replacement models in assets/models, made for Corncob Redux.

The models are original work, generated here from the shapes and colours of the
original White Sands objects. The buildings, markings and the rescue van keep the
original's look with small detail; the aircraft, radar and generator orbs gain more. docs/replacement-models.md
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

# The controls that turn a model's hinged parts on the aircraft the player flies.
AILERON, ELEVATOR, RUDDER, FLAPS = 'aileron', 'elevator', 'rudder', 'flaps'

# The original models these stand in for.
TOWER = 0x4256
AIRCRAFT = 0x4aa9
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

    def hinge(self, control, degrees, start, end):
        """Starts a part that a control turns: the shapes up to end(), by these degrees at the control's full travel,
        right-handed about the line from start to end."""
        self.lines.append(f'hinge {control} {degrees}  {vertex(start)}  {vertex(end)}')

    def end(self):
        self.lines.append('end')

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


def ring(x, radius, count=16):
    """A fuselage section at x: points round the x axis, starting at the top and going towards +y."""
    return [(x, radius * math.sin(2 * math.pi * i / count), radius * math.cos(2 * math.pi * i / count)) for i in range(count)]


def shade(points):
    """Light grey for faces turned upwards, dark grey for those turned down: the GPU's flat colours have no lighting."""
    centre_z = sum(p[2] for p in points) / len(points)
    centre_y = sum(p[1] for p in points) / len(points)
    return LIGHT_GREY if centre_z >= -abs(centre_y) * 0.4 else DARK_GREY


CREST = 0.3                           # How far back from its front edge a wing is thickest, as a fraction of its chord.


def wing_panel(m, colour, sections, surfaces=()):
    """A wing or tailplane with thickness between section outlines, each (rear x, front x, y, z, thickness), from the root
    out. Each surface, (control, degrees, inner, outer, chord), is a control surface cut from the wing's rear edge:
    between those distances out from the centre line, which must lie within one pair of sections so that its hinge is
    straight, and that fraction of the wing's chord deep. It turns by those degrees at the control's full travel,
    right-handed about its hinge from its inner end to its outer one."""
    side = 1 if sections[-1][2] > 0 else -1
    sections = list(sections)
    # A section at each end of each surface, between the two it lies within.
    for _, _, inner, outer, _ in surfaces:
        for span in (inner, outer):
            if any(abs(section[2]) == span for section in sections):
                continue
            index = next(i for i, section in enumerate(sections) if abs(section[2]) > span)
            a, b = sections[index - 1], sections[index]
            between = list(mix(a, b, (span - abs(a[2])) / (abs(b[2]) - abs(a[2]))))
            between[2] = side * span
            sections.insert(index, tuple(between))
    outlines = []
    for rear, front, y, z, thickness in sections:
        crest = front - CREST * (front - rear)
        outlines.append([(rear, y, z), (crest, y, z + thickness), (front, y, z), (crest, y, z - thickness * 0.6)])

    def hinge(outline, chord):
        """The top and bottom of a surface's hinge at a section, on the wing's skin."""
        assert chord < 1 - CREST, chord
        return mix(outline[0], outline[1], chord / (1 - CREST)), mix(outline[0], outline[3], chord / (1 - CREST))

    def surface_between(a, b):
        return next((s for s in surfaces if s[2] <= abs(a[2]) and abs(b[2]) <= s[3]), None)

    cut = [surface_between(a, b) for a, b in zip(sections, sections[1:])]
    assert sorted(s for s in cut if s) == sorted(surfaces), 'each surface lies within one pair of sections'
    for index, (a, b) in enumerate(zip(outlines, outlines[1:])):
        surface = cut[index]
        if not surface:
            for i in range(4):
                j = (i + 1) % 4
                m.polygon(colour, [a[i], a[j], b[j], b[i]])
            continue
        # The wing ends at the hinge here. The well the surface sits in is dark, to show as a gap when the surface turns
        # out of it, and comes before the skin, which hides it while the surface is at rest.
        (top_a, bottom_a), (top_b, bottom_b) = hinge(a, surface[4]), hinge(b, surface[4])
        m.polygon(DARK_GREY, [top_a, top_b, bottom_b, bottom_a])
        if index == 0 or not cut[index - 1]:
            m.polygon(DARK_GREY, [a[0], top_a, bottom_a])
        if index + 1 == len(cut) or not cut[index + 1]:
            m.polygon(DARK_GREY, [b[0], top_b, bottom_b])
        m.polygon(colour, [top_a, a[1], b[1], top_b])
        m.polygon(colour, [a[1], a[2], b[2], b[1]])
        m.polygon(colour, [a[2], a[3], b[3], b[2]])
        m.polygon(colour, [a[3], bottom_a, bottom_b, b[3]])
    m.polygon(colour, outlines[0])
    m.polygon(colour, outlines[-1])
    # The surfaces: each a wedge from its hinge to the wing's rear edge, outlined in black above and below.
    for index, (a, b) in enumerate(zip(outlines, outlines[1:])):
        surface = cut[index]
        if not surface:
            continue
        control, degrees, _, _, chord = surface
        (top_a, bottom_a), (top_b, bottom_b) = hinge(a, chord), hinge(b, chord)
        m.hinge(control, degrees, mix(top_a, bottom_a, 0.5), mix(top_b, bottom_b, 0.5))
        m.polygon(DARK_GREY, [top_a, top_b, bottom_b, bottom_a])
        m.polygon(colour, [a[0], top_a, top_b, b[0]])
        m.polygon(colour, [bottom_a, a[0], b[0], bottom_b])
        m.polygon(colour, [a[0], top_a, bottom_a])
        m.polygon(colour, [b[0], top_b, bottom_b])
        for lift, edge_a, edge_b in ((1, top_a, top_b), (-1, bottom_a, bottom_b)):
            m.line(BLACK, [(x, y, z + lift) for x, y, z in (a[0], edge_a, edge_b, b[0])])
        m.end()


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
    m.comment('Gull wings, as the original: from the root down to the bend, then up to the tip. Each has a flap from the')
    m.comment('bend out and an aileron beyond it. A stick to the right raises the right aileron and lowers the left.')
    for side in (1, -1):
        wing_panel(m, WING_COLOUR, [
            (-360, 360, side * 110, 0, 34),
            (-180, 360, side * 360, -120, 30),
            (-120, 360, side * 900, -60, 22),
            (-60, 360, side * 1400, 0, 14),
            (40, 330, side * 1440, 0, 8),
        ], [
            (FLAPS, -side * 40, 375, 890, 0.27),
            (AILERON, -25, 910, 1390, 0.25),
        ])
    m.comment('Tailplane, in the wing colour, with elevators that a pull on the stick raises.')
    for side in (1, -1):
        wing_panel(m, WING_COLOUR, [
            (-1789, -1598, side * 20, 0, 12),
            (-1778, -1700, side * 520, 0, 8),
            (-1765, -1722, side * 545, 0, 4),
        ], [
            (ELEVATOR, side * 25, 55, 520, 0.45),
        ])
    m.comment('Fin, with a rounded top, and its dark face behind the rudder.')
    hinge, foot = -1610, 24               # The rudder's foot clears the fuselage, which is that high at the rudder's rear.
    fin = [(-1478, 0), (-1538, 375), (-1575, 435), (-1598, 450), (hinge, 450), (hinge, 0)]
    rudder = [(hinge, foot), (hinge, 450), (-1620, 450), (-1650, 430), (-1680, 360), (-1680, foot)]

    def slab(outline, edges):
        """Both sides of a flat piece of the fin, and its rim along these many of its outline's edges."""
        for side in (12, -12):
            m.polygon(LIGHT_GREY, [(x, side, z) for x, z in outline])
        for (x0, z0), (x1, z1) in list(zip(outline, outline[1:] + outline[:1]))[:edges]:
            m.polygon(LIGHT_GREY, [(x0, 12, z0), (x1, 12, z1), (x1, -12, z1), (x0, -12, z0)])

    hinge_face = [(hinge, 12, foot), (hinge, 12, 450), (hinge, -12, 450), (hinge, -12, foot)]
    m.polygon(DARK_GREY, hinge_face)
    slab(fin, 4)
    m.comment('Rudder, which left rudder turns to the left, with a black line along its hinge and its foot.')
    m.hinge(RUDDER, -30, (hinge, 0, foot), (hinge, 0, 450))
    m.polygon(DARK_GREY, hinge_face)
    slab(rudder[1:] + rudder[:1], 5)
    for side in (13, -13):
        m.line(BLACK, [(-1680, side, foot), (hinge, side, foot), (hinge, side, 450)])
    m.end()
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


def tower():
    """The control tower: the original's plain light grey block, white roof and black corners, with only small detail."""
    m = Model('White Sands control tower', [(6, 'control_tower')], [TOWER])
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
    m.comment('A low hatch on the roof, and a small red warning light.')
    box(m, LIGHT_GREY, -500, -200, -500, -200, top, top + 120, top=WHITE)
    m.disc(LIGHT_RED, 90, (0, 0, top + 60))
    m.comment('The black corner edges, as the original draws them.')
    for x, y in ((-half, -half), (-half, half), (half, -half), (half, half)):
        m.line(BLACK, [(x, y, bottom), (x, y, top)])
    return m


def outline(m, colour, half):
    """A line along each edge of a level square centred on the model's origin."""
    corners = [(-half, -half, 0), (half, -half, 0), (half, half, 0), (-half, half, 0)]
    for i in range(4):
        m.line(colour, [corners[i], corners[(i + 1) % 4]])


def platform():
    """A piece of the platform, the block by the runway: the original's square in its colour, its edges marked in black.

    Its pieces stand on edge as walls and lie flat as its top, meeting at their edges, so each stays flat."""
    m = Model('White Sands platform step', [(60, 'filled_small_step_forcefield')], [PLATFORM])
    half = 1023
    m.comment("The original's square, in the original's colour, which goes by the piece's quality.")
    m.polygon(PLATFORM_COLOUR, flat(-half, half, -half, half))
    m.comment('A thin black line along its edges.')
    outline(m, BLACK, half)
    return m


def survey_marker():
    """A survey marker: the original's yellow square and thin black cross, with a black edge and a mark at its centre."""
    m = Model('White Sands survey marker', [(31, 'survey_marker')], [SURVEY_MARKER])
    half = 1000
    m.comment("The yellow square, as the original's.")
    m.polygon(YELLOW, flat(-half, half, -half, half))
    m.comment('A small black diamond at its centre.')
    m.polygon(BLACK, [(-90, 0, 0), (0, -90, 0), (90, 0, 0), (0, 90, 0)])
    m.comment("The original's cross lines, and a thin black line along its edges.")
    m.line(BLACK, [(-half, 0, 0), (half, 0, 0)])
    m.line(BLACK, [(0, -half, 0), (0, half, 0)])
    outline(m, BLACK, half)
    return m


def tower_doorway():
    """The tower's door: the original's black doorway, as two doors, on a low step."""
    m = Model('White Sands control tower doorway', [(34, 'tower_doorway')], [TOWER_DOORWAY])
    m.comment("The doorway, as the original's, a little out from the tower's wall so that it never fights it.")
    m.polygon(BLACK, [(200, -4, 0), (200, -4, 600), (-200, -4, 600), (-200, -4, 0)])
    m.comment('The line between its two doors, and a step in front.')
    m.line(DARK_GREY, [(0, -6, 0), (0, -6, 580)])
    box(m, LIGHT_GREY, -240, 240, -80, 0, 0, 24)
    return m


def rescue_van():
    """The rescue van: the original's red van with its sloping front, grey windows, black roof and thin white line, on wheels."""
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
    m.comment('The windscreen and the cab windows, in grey, and the thin white line along each side, as the original.')
    m.polygon(LIGHT_GREY, [(front(250), -250, 250), (front(250), 250, 250), (front(roof), 250, roof), (front(roof), -250, roof)])
    for y in (250, -250):
        m.polygon(LIGHT_GREY, [(500, y, 250), (front(250), y, 250), (500, y, roof)])
        m.line(WHITE, [(-480, y, 200), (front(200) - 20, y, 200)])
    m.comment('Four wheels where the original has them, as black tyres with dark grey hubs.')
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
        'generator_orb': generator_orb(),
        'radar_dish': radar_dish(),
        'radar_base': radar_base(),
        'platform': platform(),
        'survey_marker': survey_marker(),
        'tower_doorway': tower_doorway(),
        'experimental_aircraft': experimental_aircraft(),
        'rescue_van': rescue_van(),
    }


def main():
    folder = pathlib.Path(__file__).resolve().parent.parent / 'assets' / 'models'
    for name, model in models().items():
        (folder / f'{name}.model').write_text(model.text(), encoding='ascii', newline='\n')


if __name__ == '__main__':
    main()
