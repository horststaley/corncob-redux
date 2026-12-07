#!/usr/bin/env python3
"""Writes the replacement models in assets/models, made for Corncob Redux.

The models are original work, generated here from the shapes and colours of the
original tower, aircraft and runway, with more detail. docs/replacement-models.md
describes the file format. Run from the repository root:

    python3 tools/make_replacement_models.py
"""
import math
import pathlib

# Colours: EGA palette indices, or the original's colour variables.
BLACK, CYAN, LIGHT_GREY, DARK_GREY, YELLOW, WHITE = 0, 3, 7, 8, 14, 15
WING_COLOUR = 0x44ce                  # The aircraft's wing colour, which the game sets per aircraft.

# The original models these stand in for.
TOWER = 0x4256
AIRCRAFT = 0x4aa9
RUNWAY_END = 0x5e52
RUNWAY_END_1 = 0x5efa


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


def models():
    return {
        'control_tower': tower(),
        'aircraft': aircraft(),
        'runway_end': runway('White Sands runway end', 35, 'runway_end', RUNWAY_END, (-8192, 8192), (-7168, -1024), (1024, 7168), (7424, 7808)),
        'runway_end_1': runway('White Sands runway end, short', 36, 'runway_end_1', RUNWAY_END_1, (0, 8192), None, (1024, 7168), (384, 768)),
    }


def main():
    folder = pathlib.Path(__file__).resolve().parent.parent / 'assets' / 'models'
    for name, model in models().items():
        (folder / f'{name}.model').write_text(model.text())


if __name__ == '__main__':
    main()
