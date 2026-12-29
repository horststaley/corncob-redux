"""The shops in Stanfrost Shopping Center's walkways that have a front of their own, for tools/make_snowmall.py, which writes the mall.

SHOPS is the one list of their names. Every name, sign and design is made up for the game.

A front is drawn flat on its wall in the wall's own measures, world units all: `u` along it from the front's middle, to the
right as one faces it, `z` up from the ground and `depth` out from the wall.
"""
import math

from make_cobworks import BLACK, BLUE, DARK_GREY, FONT, LIGHT_BLUE, LIGHT_GREEN, LIGHT_GREY, LIGHT_RED, RED, WHITE, YELLOW, text_rectangles

FIR, BRICK, STONE, SNOW = 3, 5, 6, 13     # As make_snowmall.py's palette sets them.
SWEETS = [RED, LIGHT_GREEN, LIGHT_BLUE, LIGHT_RED, FIR]   # None yellow or white, which their lit window and their jars are.


class Front:
    """One shop's front, drawn into a model: `middle` is where its wall's foot is, `along` and `out` the wall's
    directions and `tall` its height."""

    def __init__(self, model, middle, along, out, tall):
        self.model, self.middle, self.along, self.out, self.tall = model, middle, along, out, tall

    def at(self, u, z, depth):
        return (self.middle[0] + self.along[0] * u + self.out[0] * depth, self.middle[1] + self.along[1] * u + self.out[1] * depth, z)

    def shape(self, colour, points, depth):
        """A convex shape standing `depth` out, by its corners' (u, z): seen from the front alone, unless it
        stands up past the wall, or far enough out to be seen past the building's corner."""
        corners = [self.at(u, z, depth) for u, z in points]
        if depth >= 2 or max(z for _, z in points) > self.tall:
            self.model.polygon(colour, corners)
        else:
            self.model.face(colour, corners, (*self.out, 0))

    def panel(self, colour, u0, u1, z0, z1, depth):
        self.shape(colour, [(u0, z0), (u1, z0), (u1, z1), (u0, z1)], depth)

    def ledge(self, colour, u0, u1, z0, z1, deep, top=None):
        """A box out from the wall, as a shelf or a window's foot is: its front, its ends and its top, and its underside if it is off the ground."""
        self.panel(colour, u0, u1, z0, z1, deep)
        if z0 > 0:
            self.model.face(colour, [self.at(u0, z0, 0), self.at(u1, z0, 0), self.at(u1, z0, deep), self.at(u0, z0, deep)], (0, 0, -1))
        for u, side in ((u0, -1), (u1, 1)):
            self.model.face(colour, [self.at(u, z0, 0), self.at(u, z0, deep), self.at(u, z1, deep), self.at(u, z1, 0)], (self.along[0] * side, self.along[1] * side, 0))
        self.model.polygon(colour if top is None else top, [self.at(u0, z1, 0), self.at(u1, z1, 0), self.at(u1, z1, deep), self.at(u0, z1, deep)])

    def slope(self, colour, u0, u1, high, low, deep):
        """A strip from the wall at `high` down to `low`, `deep` out."""
        self.model.polygon(colour, [self.at(u0, high, 2), self.at(u1, high, 2), self.at(u1, low, deep), self.at(u0, low, deep)])

    def disc(self, colour, diameter, u, z, depth):
        self.model.disc(colour, diameter, self.at(u, z, depth))

    def round(self, colour, diameter, u, z, depth):
        """A flat round, which lies on the front where a disc would turn to the eye: for rounds in rounds, which must stay in each other's middle."""
        turns = [math.pi * (number * 2 + 1) / 12 for number in range(12)]
        self.shape(colour, [(u + math.cos(turn) * diameter / 2, z + math.sin(turn) * diameter / 2) for turn in turns], depth)

    def text(self, text, colour, middle, top, depth, cell):
        """Block letters around `middle`."""
        half = text_rectangles(text, cell)[1] / 2
        self.model.text(text, colour, self.at(middle - half, top, depth), self.along, cell, one_sided=top <= self.tall)

    def solid(self, u0, u1, z0, z1, depth0, depth1):
        """Makes a box on the wall solid. Solid boxes stand along the world's axes, so on a slanting wall it is in strips across the axis nearest the wall's.
        None reaches out of the box, and none leaves a corner of it further off than the 3 at which a walking pilot stops."""
        corners = [self.at(u, 0, depth) for u, depth in ((u0, depth0), (u1, depth0), (u1, depth1), (u0, depth1))]
        nearest = 0 if abs(self.along[0]) >= abs(self.along[1]) else 1
        other = 1 - nearest

        def across(place):
            """From where to where the box is on the other axis, at a place on the nearest one."""
            cuts = [a[other] + (b[other] - a[other]) * (place - a[nearest]) / (b[nearest] - a[nearest])
                    for a, b in zip(corners, corners[1:] + corners[:1]) if a[nearest] != b[nearest] and min(a[nearest], b[nearest]) <= place <= max(a[nearest], b[nearest])]
            return min(cuts), max(cuts)
        # The strips begin a little in from its first corner and end as far from its last, where it has some width.
        tip = min(2, (depth1 - depth0) * abs(self.along[other]))
        first, last = min(corner[nearest] for corner in corners) + tip, max(corner[nearest] for corner in corners) - tip
        strips = max(1, math.ceil((last - first) * abs(self.along[other] / self.along[nearest]) / 2.8))
        places = [first + (last - first) * number / strips for number in range(strips)] + [last]
        for a, b in zip(places, places[1:]):
            low, high = [a, max(across(a)[0], across(b)[0])], [b, min(across(a)[1], across(b)[1])]
            self.model.solid((low[nearest], low[other], z0), (high[nearest], high[other], z1))


def window_box(front, u0, u1):
    """Keeps the player and the snow out of a window."""
    front.solid(u0, u1, 0, 74, 0, 17)
    front.model.shelter([front.at(u, 74, depth) for u, depth in ((u0, 0), (u1, 0), (u1, 18), (u0, 18))])


def striped_post(front, u0, u1, z0, z1, depth):
    """A post striped as a candy cane is."""
    front.panel(WHITE, u0, u1, z0, z1, depth)
    lean, pitch = u1 - u0, 20
    for stripe in range(int((z1 - z0 - lean) // pitch) + 1):
        z = z0 + stripe * pitch
        front.shape(RED, [(u0, z), (u1, z + lean * 0.7), (u1, min(z1, z + lean * 0.7 + 10)), (u0, z + 10)], depth + 0.6)


def striped_awning(front, half, colours, high, low, deep, stripe):
    """An awning in stripes, each ending in a point."""
    foot = high + (high - low) * 2 / (deep - 2)        # The slope starts 2 out, and the dry air under it at the wall.
    front.model.shelter([front.at(-half, foot, 0), front.at(half, foot, 0), front.at(half, low, deep), front.at(-half, low, deep)])
    count = round(half * 2 / stripe)
    for number in range(count):
        u0, u1 = -half + number * stripe, -half + (number + 1) * stripe
        colour = colours[number % len(colours)]
        front.slope(colour, u0, u1, high, low, deep)
        # Its hanging edge is seen from under it too.
        front.model.polygon(colour, [front.at(u, z, deep) for u, z in ((u0, low), (u1, low), (u1, low - 5), ((u0 + u1) / 2, low - 10), (u0, low - 5))])


def peppermint(front, z, radius, depth, sides=(-1, 1), blades=6):
    """A wrapped peppermint as tall as a person is, standing on edge: its swirl on each face, and its twisted ends."""
    def corner(degrees, r):
        return r * math.cos(math.radians(degrees)), z + r * math.sin(math.radians(degrees))
    for end in (-1, 1):                   # The wrapper's ends, fanned out in three folds.
        for fold, colour in ((-1, RED), (0, WHITE), (1, RED)):
            front.shape(colour, [(end * (radius - 3), z), (end * (radius + 30), z + fold * 13 - 7), (end * (radius + 30), z + fold * 13 + 7)], depth)
    front.shape(WHITE, [corner(number * 22.5, radius + 1.5) for number in range(16)], depth)
    for side in sides:
        for blade in range(blades):
            turn, wide = blade * 360 / blades, 180 / blades
            front.shape(RED, [(0, z), corner(turn, radius / 2), corner(turn + wide, radius / 2)], depth + side)
            front.shape(RED, [corner(turn, radius / 2), corner(turn + wide, radius / 2), corner(turn + wide * 2, radius), corner(turn + wide, radius)],
                        depth + side)


def gingerbread_house(front, u, z, depth):
    front.panel(BRICK, u - 19, u + 19, z, z + 22, depth)
    front.shape(BRICK, [(u - 19, z + 22), (u + 19, z + 22), (u, z + 39)], depth)
    for side in (-1, 1):                  # The icing on its roof.
        front.shape(WHITE, [(u + side * 24, z + 18), (u + side * 24, z + 23), (u, z + 45), (u, z + 38)], depth + 1)
    front.panel(WHITE, u - 6, u + 6, z, z + 15, depth + 0.6)
    front.panel(RED, u - 4, u + 4, z, z + 13, depth + 1)
    for side in (-1, 1):
        front.panel(WHITE, u + side * 12.5 - 4, u + side * 12.5 + 4, z + 7, z + 15, depth + 0.6)
        front.panel(YELLOW, u + side * 12.5 - 2.8, u + side * 12.5 + 2.8, z + 8.2, z + 13.8, depth + 1)
    for number, (across, up) in enumerate(((-18, 25), (-9, 33), (9, 33), (18, 25), (0, 26))):
        front.disc(SWEETS[number % len(SWEETS)], 4.5, u + across, z + up, depth + 3)


def lollipop(front, u, z, tall, colour, depth):
    front.panel(WHITE, u - 0.8, u + 0.8, z, z + tall, depth)
    for step, (shade, across) in enumerate(((colour, 13), (WHITE, 9), (colour, 5))):
        front.round(shade, across, u, z + tall, depth + 2 + step * 0.6)


def gummy_alien(front, u, z, colour, depth):
    """A jelly alien: a wide head on a small body, with big dark eyes and a smile."""
    front.shape(colour, [(u - 4, z), (u + 4, z), (u + 3, z + 7), (u - 3, z + 7)], depth)
    front.shape(colour, [(u - 2.5, z + 5), (u + 2.5, z + 5), (u + 7, z + 11), (u + 5, z + 15.5), (u - 5, z + 15.5), (u - 7, z + 11)], depth + 0.6)
    for side in (-1, 1):
        front.shape(BLACK, [(u + side * 1, z + 9.6), (u + side * 3, z + 9.4), (u + side * 5, z + 11.4), (u + side * 4.6, z + 13.4),
                            (u + side * 2.6, z + 13.2), (u + side * 1, z + 11.2)], depth + 1.2)
        front.shape(BLACK, [(u + side * 2.4, z + 8.3), (u, z + 7.6), (u, z + 6.4)], depth + 1.2)


def sweet_jar(front, u, z, number, depth):
    front.panel(WHITE, u - 7, u + 7, z, z + 12, depth)
    front.panel(RED, u - 5.5, u + 5.5, z + 12, z + 14.5, depth + 0.6)
    colour, other = SWEETS[number % len(SWEETS)], SWEETS[(number + 2) % len(SWEETS)]
    for sweet, (across, up) in enumerate(((-4.2, 2.6), (0, 2.6), (4.2, 2.6), (-2.1, 6), (2.1, 6), (0, 9.4))):
        front.disc(colour if sweet % 2 else other, 4.4, u + across, z + up, depth + 2)


def chocolate_box(front, u, z, colour, ribbon, depth):
    front.panel(colour, u - 7.5, u + 7.5, z, z + 9, depth)
    front.panel(ribbon, u - 1.2, u + 1.2, z, z + 9, depth + 0.6)
    front.panel(ribbon, u - 7.5, u + 7.5, z + 3.5, z + 5.5, depth + 0.6)
    for side in (-1, 1):
        front.shape(ribbon, [(u, z + 9), (u + side * 5, z + 9.5), (u + side * 5, z + 13.5)], depth + 0.6)


def gumball_machine(front, u, z, depth):
    front.shape(RED, [(u - 13, z), (u + 13, z), (u + 9, z + 17), (u - 9, z + 17)], depth)
    front.panel(LIGHT_GREY, u - 3.5, u + 3.5, z + 5, z + 12, depth + 0.6)
    front.disc(BLACK, 4, u, z + 8.5, depth + 2)
    front.shape(WHITE, [(u + 16 * math.cos(turn * math.pi / 6), z + 31 + 15 * math.sin(turn * math.pi / 6)) for turn in range(12)], depth)
    number = 0
    for row, count in enumerate((3, 4, 5, 4)):
        for ball in range(count):
            front.disc(SWEETS[(number * 2 + row) % len(SWEETS)], 5.6, u + (ball - (count - 1) / 2) * 6, z + 21.5 + row * 5.4, depth + 2)
            number += 1
    front.panel(RED, u - 7, u + 7, z + 45, z + 48, depth + 0.6)


def candies(front, half, shop, goods=True):
    """C's Candies: a pink front between candy canes, a striped awning, and sweets in two lit windows."""
    left, right, door = (-134, 24), (92, 138), (36, 82)
    front.panel(LIGHT_RED, -half, half, 0, 134, 2)
    for side in (-1, 1):
        striped_post(front, side * (half - 7) - 7, side * (half - 7) + 7, 0, 134, 5)
    front.panel(FIR, -140, 140, 89, 129, 4)
    front.model.polygon(WHITE, [front.at(-142, 129, 10), front.at(142, 129, 10), front.at(142, 134, 3), front.at(-142, 134, 3)])
    front.text(shop['name'], WHITE, 0, 123, 5, 4)
    striped_awning(front, half, (RED, WHITE), 86, 70, 32, 20)
    for light in range(16 if goods else 0):               # A string of lights along the awning's edge.
        front.disc(SWEETS[light % 4], 5, -half + 10 + light * 20, 58.5, 34)
    peppermint(front, 172, 32, -6)
    for u in (-14, 14):
        front.panel(DARK_GREY, u - 2, u + 2, 134, 146, -7)
    front.solid(-60, 60, 134, 204, -10, -2)
    # The door, lit, with a wreath and a sign.
    front.panel(RED, *door, 0, 66, 3)
    front.panel(YELLOW, door[0] + 5, door[1] - 5, 5, 61, 3.6)
    middle = sum(door) / 2
    for colour, across, depth in ((FIR, 19, 4.4), (YELLOW, 9, 5)):
        front.round(colour, across, middle, 46, depth)
    for number in range(6 if goods else 0):
        front.disc(RED, 3, middle + 7 * math.cos(number * math.pi / 3), 46 + 7 * math.sin(number * math.pi / 3), 6)
    front.panel(FIR, middle - 16, middle + 16, 18, 30, 4.2)
    if goods:
        front.text('OPEN', WHITE, middle, 28.2, 4.8, 1.2)
    # The windows: a foot, a lit back, shelves, a white frame, and the box round each that keeps the snow and the player out.
    for u0, u1 in (left, right):
        front.ledge(FIR, u0, u1, 0, 13, 17, top=WHITE)
        front.panel(YELLOW, u0, u1, 13, 74, 3)
        for u in (u0, u1):
            front.panel(WHITE, u - 1.5, u + 1.5, 13, 72, 17)
        window_box(front, u0, u1)
    front.panel(WHITE, -76, -74, 13, 72, 17)
    for z in (30, 49):
        front.ledge(BRICK, -73, left[1], z, z + 1.6, 11)
    if not goods:
        return
    gingerbread_house(front, -105, 13, 9)
    lollipop(front, -127, 13, 24, RED, 12)
    lollipop(front, -83, 13, 24, LIGHT_BLUE, 12)
    for number in range(5):
        u = -63 + number * 19
        gummy_alien(front, u, 13, (LIGHT_GREEN, RED, LIGHT_GREEN, BLUE, LIGHT_GREEN)[number], 12)
        sweet_jar(front, u, 31.6, number, 9)
        chocolate_box(front, u, 50.6, (RED, BRICK, BLUE)[number % 3], (WHITE, YELLOW, WHITE)[number % 3], 9)
    gumball_machine(front, sum(right) / 2, 13, 10)


def candies_far(front, half, shop):
    """C's Candies from afar: its colours, without the sweets and letters."""
    front.panel(LIGHT_RED, -half, half, 0, 134, 2)
    for side in (-1, 1):
        front.panel(WHITE, side * (half - 7) - 7, side * (half - 7) + 7, 0, 134, 5)
    front.panel(FIR, -140, 140, 89, 129, 4)
    front.panel(WHITE, -110, 110, 103, 115, 5)
    front.slope(RED, -half, half, 86, 70, 32)
    for stripe in range(4):
        front.slope(WHITE, -half + 40 + stripe * 80 - 20, -half + 40 + stripe * 80, 86.6, 70.6, 32)
    front.panel(YELLOW, -134, 138, 13, 66, 3)
    front.panel(RED, 36, 82, 0, 66, 3.6)
    front.panel(BRICK, -73, 24, 30, 36, 3.6)
    peppermint(front, 172, 32, -6, sides=(1,), blades=3)


def round_shape(front, colour, u, z, across, high, depth, corners=12):
    """An ellipse, as so many corners make it."""
    front.shape(colour, [(u + across / 2 * math.cos(2 * math.pi * n / corners), z + high / 2 * math.sin(2 * math.pi * n / corners)) for n in range(corners)], depth)


def ring(front, colour, u, z, outer, inner, depth, first=0, last=360, pieces=12, aside=0):
    """A ring, or the part of one from `first` to `last` degrees; `aside` moves its inside over, which makes a crescent."""
    def corner(n, r, over):
        turn = math.radians(first + (last - first) * n / pieces)
        return u + over + r * math.cos(turn), z + r * math.sin(turn)
    for n in range(pieces):
        front.shape(colour, [corner(n, outer, 0), corner(n + 1, outer, 0), corner(n + 1, inner, aside), corner(n, inner, aside)], depth)


def heart(front, colour, u, z, size, depth):
    for side in (-1, 1):
        front.shape(colour, [(u, z - size), (u + side * size, z + size * 0.15), (u + side * size * 0.9, z + size * 0.65),
                             (u + side * size * 0.5, z + size * 0.85), (u, z + size * 0.45)], depth)


def eyes(front, u, z, apart, size, depth):
    for side in (-1, 1):
        front.disc(WHITE, size, u + side * apart / 2, z, depth)
        front.disc(BLACK, size * 0.5, u + side * apart / 2, z, depth + 1.5)


def santa_hat(front, u, z, size, depth):
    front.shape(RED, [(u - size, z), (u + size, z), (u + size * 1.1, z + size * 1.5)], depth)
    front.panel(WHITE, u - size * 1.15, u + size * 1.15, z - size * 0.3, z + size * 0.25, depth + 0.6)
    front.disc(WHITE, size * 0.8, u + size * 1.15, z + size * 1.5, depth + 2)


# What stands over each of the owner's shops, about 70 wide and as tall, around (0, z).
def crab_apple(front, z, depth):
    for side in (-1, 1):                  # Claws, and legs under the apple.
        front.shape(RED, [(side * 18, z + 2), (side * 32, z + 12), (side * 29, z + 16), (side * 16, z + 9)], depth)
        ring(front, RED, side * 35, z + 21, 10, 3, depth, 120, 420, 7)
        for leg in range(3):
            front.shape(RED, [(side * (8 + leg * 6), z - 17), (side * (11 + leg * 6), z - 15), (side * (17 + leg * 8), z - 30)], depth)
    round_shape(front, LIGHT_RED, 0, z, 50, 44, depth + 1)
    front.panel(BRICK, -1.5, 1.5, z + 20, z + 32, depth + 1.6)
    front.shape(FIR, [(1, z + 26), (10, z + 25), (19, z + 34), (8, z + 34)], depth + 1.6)
    eyes(front, 0, z + 7, 17, 11, depth + 3)
    front.shape(BLACK, [(-9, z - 6), (9, z - 6), (4, z - 12), (-4, z - 12)], depth + 2)


def hermit(front, z, depth):
    for number, (colour, across) in enumerate(((BRICK, 54), (STONE, 42), (BRICK, 28), (STONE, 15))):
        round_shape(front, colour, 8 - number * 2, z + 4 - number * 2, across, across, depth + number * 0.6)
    front.shape(LIGHT_RED, [(-8, z - 22), (-34, z - 22), (-38, z - 8), (-26, z), (-12, z - 4)], depth + 3)
    for leg in range(4):
        front.shape(LIGHT_RED, [(-30 + leg * 10, z - 21), (-26 + leg * 10, z - 21), (-34 + leg * 11, z - 32)], depth + 3)
    for up, u in ((10, -34), (13, -25)):
        front.panel(LIGHT_RED, u - 1, u + 1, z - 4, z + up, depth + 3)
        front.disc(WHITE, 8, u, z + up, depth + 5)
        front.disc(BLACK, 4, u, z + up, depth + 6.5)


def rolling_clock(front, z, depth):
    for side in (-1, 1):
        round_shape(front, DARK_GREY, side * 15, z - 27, 14, 14, depth, 8)
        front.disc(WHITE, 5, side * 15, z - 27, depth + 2)
    round_shape(front, RED, 0, z + 4, 62, 62, depth + 0.6, 16)
    round_shape(front, WHITE, 0, z + 4, 52, 52, depth + 1.2, 16)
    for hour in range(12):
        turn = math.radians(hour * 30)
        across, up = math.cos(turn), math.sin(turn)
        front.shape(BLACK, [(across * r - up * w, z + 4 + up * r + across * w) for r, w in ((19, -1.2), (24, -1.2), (24, 1.2), (19, 1.2))], depth + 1.8)
    front.shape(BLACK, [(-1.8, z + 2), (1.8, z + 2), (0, z + 24)], depth + 2.4)
    front.shape(BLACK, [(0, z + 2.2), (0, z + 5.8), (15, z + 11)], depth + 2.4)


def cupcake(front, z, depth, scale=1.0, u=0.0):
    def at(points):
        return [(u + a * scale, z + b * scale) for a, b in points]
    front.shape(LIGHT_BLUE, at([(-17, -30), (17, -30), (23, -4), (-23, -4)]), depth)
    for stripe in (-13, 0, 13):
        front.shape(WHITE, at([(stripe * 0.8 - 2, -30), (stripe * 0.8 + 2, -30), (stripe + 2.6, -4), (stripe - 2.6, -4)]), depth + 0.6)
    for number, (up, wide) in enumerate(((0, 56), (11, 42), (21, 26))):
        round_shape(front, (LIGHT_RED, WHITE, LIGHT_RED)[number], u, z + up * scale, wide * scale, 18 * scale, depth + 1.2 + number * 0.6, 10)
    front.disc(RED, 9 * scale, u, z + 32 * scale, depth + 4)


def sparkling_cupcake(front, z, depth):
    cupcake(front, z, depth)
    for u, up, size in ((-33, 18, 8), (31, 24, 10), (-26, 38, 6), (35, -8, 6)):
        front.shape(YELLOW, [(u - size, z + up), (u, z + up + size * 0.25), (u + size, z + up), (u, z + up - size * 0.25)], depth + 1)
        front.shape(YELLOW, [(u, z + up - size), (u + size * 0.25, z + up), (u, z + up + size), (u - size * 0.25, z + up)], depth + 1)


def saucer_cycle(front, z, depth):
    for side in (-1, 1):
        ring(front, DARK_GREY, side * 21, z - 16, 15, 12, depth)
        for turn in (0, 60, 120):
            across, up = 12 * math.cos(math.radians(turn)), 12 * math.sin(math.radians(turn))
            front.shape(LIGHT_GREY, [(side * 21 - across, z - 16 - up), (side * 21 + across, z - 16 + up), (side * 21 + across * 0.9, z - 15 + up)], depth - 0.4)
        front.shape(RED, [(side * 21 - 1.5, z - 16), (side * 21 + 1.5, z - 16), (side * 12 + 1.5, z + 6), (side * 12 - 1.5, z + 6)], depth + 0.6)
    round_shape(front, LIGHT_GREEN, 0, z + 18, 14, 18, depth + 1)
    for side in (-1, 1):
        front.shape(BLACK, [(side * 1, z + 17), (side * 5, z + 19), (side * 4, z + 22), (side * 1, z + 20)], depth + 1.6)
    front.shape(LIGHT_GREY, [(-36, z + 7), (-16, z + 1), (16, z + 1), (36, z + 7), (16, z + 13), (-16, z + 13)], depth + 2.2)
    for light in range(5):
        front.disc(SWEETS[light % 4], 4.5, -22 + light * 11, z + 7, depth + 4)


def lava_cone(front, z, depth):
    front.shape(STONE, [(-17, z - 4), (17, z - 4), (0, z - 38)], depth)
    for number in range(3):
        front.shape(BRICK, [(-14 + number * 7, z - 4), (-12.5 + number * 7, z - 4), (2 + number * 3, z - 28), (1 + number * 3, z - 29)], depth + 0.4)
    front.shape(BRICK, [(-27, z - 6), (27, z - 6), (11, z + 24), (-11, z + 24)], depth + 0.8)
    front.shape(RED, [(-11, z + 24), (11, z + 24), (15.5, z + 14), (-15.5, z + 14)], depth + 1.4)
    for u, low in ((-11, 0), (3, -3), (12, 5)):
        front.shape(RED, [(u - 3, z + 14), (u + 3, z + 14), (u, z + low)], depth + 1.4)
    for u, up, colour in ((-9, 32, LIGHT_RED), (0, 38, RED), (10, 31, YELLOW), (4, 28, LIGHT_RED)):
        front.disc(colour, 8, u, z + up, depth + 2)


def flamingo(front, z, depth):
    for u, bend in ((-3, -3), (7, 14)):
        front.shape(BRICK, [(u - 1, z - 8), (u + 1, z - 8), (u + bend * 0.5 + 1, z - 24), (u + bend * 0.5 - 1, z - 24)], depth)
        front.shape(BRICK, [(u + bend * 0.5 - 1, z - 23), (u + bend * 0.5 + 1, z - 23), (u + 1, z - 38), (u - 1, z - 38)], depth)
    round_shape(front, LIGHT_RED, 4, z, 44, 26, depth + 0.6)
    front.shape(RED, [(8, z + 6), (34, z + 6), (22, z - 6), (6, z - 4)], depth + 1.2)
    neck = [(-14, z + 4), (-22, z + 14), (-18, z + 24), (-10, z + 31)]
    for (a, b), (c, d) in zip(neck, neck[1:]):
        front.shape(LIGHT_RED, [(a - 4, b), (a + 4, b), (c + 4, d), (c - 4, d)], depth + 0.6)
    round_shape(front, LIGHT_RED, -13, z + 32, 17, 13, depth + 0.8, 10)
    front.shape(BLACK, [(-20, z + 34), (-20, z + 28), (-30, z + 23)], depth + 0.6)
    front.disc(BLACK, 3, -15, z + 33, depth + 3)
    santa_hat(front, -10, z + 38, 7, depth + 1.4)


def shake_shuttle(front, z, depth):
    for side in (-1, 1):
        front.shape(RED, [(side * 13, z - 20), (side * 28, z - 32), (side * 28, z - 22), (side * 16, z + 2)], depth)
    front.shape(YELLOW, [(-9, z - 26), (9, z - 26), (0, z - 42)], depth)
    front.shape(WHITE, [(-12, z - 26), (12, z - 26), (17, z + 14), (-17, z + 14)], depth + 0.6)
    front.shape(LIGHT_RED, [(-14.2, z - 8), (14.2, z - 8), (15.6, z + 3), (-15.6, z + 3)], depth + 1.2)
    front.shape(RED, [(4, z + 20), (7, z + 20), (15, z + 42), (12, z + 42)], depth + 0.6)
    round_shape(front, SNOW, 0, z + 17, 38, 22, depth + 1.2)
    front.disc(RED, 9, -5, z + 30, depth + 3)
    front.disc(LIGHT_BLUE, 9, 0, z - 16, depth + 3)


def fangs(front, z, depth):
    round_shape(front, RED, 0, z, 72, 46, depth, 14)
    round_shape(front, BLACK, 0, z, 60, 30, depth + 0.6, 14)
    front.shape(WHITE, [(-24, z + 9), (24, z + 9), (18, z + 14), (-18, z + 14)], depth + 1.2)
    for side in (-1, 1):
        front.shape(WHITE, [(side * 21, z + 10), (side * 10, z + 10), (side * 15, z - 13)], depth + 1.2)
    santa_hat(front, 0, z + 24, 13, depth + 1.2)


def stacked_hearts(front, z, depth):
    for number, colour in enumerate((RED, LIGHT_RED, RED)):
        heart(front, colour, (-3, 4, -2)[number], z - 20 + number * 23, 19 - number * 3, depth + number * 0.6)


def peeping_hummus(front, z, depth):
    front.shape(YELLOW, [(16, z + 2), (34, z + 22), (24, z + 30)], depth)
    round_shape(front, STONE, 0, z + 2, 56, 34, depth + 0.6)
    round_shape(front, YELLOW, 8, z + 11, 18, 7, depth + 1.2)
    eyes(front, -6, z + 8, 15, 11, depth + 3)
    front.shape(BLUE, [(-34, z + 2), (34, z + 2), (20, z - 26), (-20, z - 26)], depth + 6)
    front.shape(WHITE, [(-31, z - 4), (31, z - 4), (28.5, z - 9), (-28.5, z - 9)], depth + 6.6)


def pizza_moon(front, z, depth):
    ring(front, BRICK, 0, z, 36, 30, depth, 55, 305, 10, 4)
    ring(front, YELLOW, 0, z, 31, 24, depth + 0.6, 58, 302, 10, 14)
    for degrees, r in ((95, 25), (135, 21), (178, 19), (222, 21), (264, 25)):
        front.disc(RED, 8, r * math.cos(math.radians(degrees)), z + r * math.sin(math.radians(degrees)), depth + 2.4)
    for u, up in ((22, 14), (30, -6), (14, -16)):
        front.shape(YELLOW, [(u - 5, z + up), (u, z + up + 5), (u + 5, z + up), (u, z + up - 5)], depth + 0.6)


# What the windows show: each about 15 wide and as tall, on its shelf at (u, z); `n` tells one from the next.
def coat(front, u, z, n, depth):
    colour = SWEETS[n % len(SWEETS)]
    front.shape(colour, [(u - 6, z), (u + 6, z), (u + 4, z + 13), (u - 4, z + 13)], depth)
    for side in (-1, 1):
        front.shape(colour, [(u + side * 4, z + 13), (u + side * 8.5, z + 5), (u + side * 6.5, z + 4), (u + side * 3, z + 9)], depth)
    front.panel(WHITE, u - 3.4, u + 3.4, z + 12, z + 14.5, depth + 0.6)


def gem(front, u, z, n, depth):
    colour = SWEETS[(n + 2) % len(SWEETS)]
    front.shape(WHITE, [(u - 5, z + 9), (u + 5, z + 9), (u + 3, z + 12.5), (u - 3, z + 12.5)], depth)
    front.shape(colour, [(u - 5, z + 9), (u + 5, z + 9), (u, z + 2)], depth)
    front.panel(DARK_GREY, u - 5, u + 5, z, z + 2, depth + 0.6)


def cup(front, u, z, n, depth):
    front.shape(WHITE, [(u - 3.5, z), (u + 3.5, z), (u + 5, z + 11), (u - 5, z + 11)], depth)
    front.panel(BRICK, u - 5.6, u + 5.6, z + 11, z + 13, depth + 0.6)
    front.shape(SWEETS[n % len(SWEETS)], [(u - 4, z + 4), (u + 4, z + 4), (u + 4.6, z + 8), (u - 4.6, z + 8)], depth + 0.6)


def plate(front, u, z, n, depth):
    front.shape(WHITE, [(u - 8, z + 3), (u + 8, z + 3), (u + 5, z), (u - 5, z)], depth)
    front.shape((BRICK, STONE, LIGHT_RED)[n % 3], [(u - 6, z + 3), (u + 6, z + 3), (u + 3.5, z + 9), (u - 3.5, z + 9)], depth)
    front.disc((LIGHT_GREEN, RED, FIR)[n % 3], 3.4, u + 1, z + 9.5, depth + 2)


def bottle(front, u, z, n, depth):
    front.panel(SWEETS[n % len(SWEETS)], u - 3.5, u + 3.5, z, z + 9, depth)
    front.panel(DARK_GREY, u - 1.5, u + 1.5, z + 9, z + 13, depth)
    front.panel(WHITE, u - 3.5, u + 3.5, z + 3, z + 6, depth + 0.6)


def bag(front, u, z, n, depth):
    front.shape(SWEETS[n % len(SWEETS)], [(u - 6.5, z), (u + 6.5, z), (u + 5, z + 9), (u - 5, z + 9)], depth)
    ring(front, DARK_GREY, u, z + 9, 4, 3, depth, 0, 180, 4)


def glasses(front, u, z, n, depth):
    for side in (-1, 1):
        round_shape(front, BLACK, u + side * 4, z + 6, 7, 6, depth, 8)
    front.panel(SWEETS[n % len(SWEETS)], u - 8, u + 8, z + 8, z + 9.4, depth + 0.6)


def loaf(front, u, z, n, depth):
    front.shape(STONE if n % 2 else BRICK, [(u - 7, z), (u + 7, z), (u + 7.5, z + 4), (u + 5, z + 8), (u - 5, z + 8), (u - 7.5, z + 4)], depth)
    for cut in (-3.5, 0, 3.5):
        front.shape(YELLOW, [(u + cut - 1, z + 3), (u + cut, z + 3), (u + cut + 1.4, z + 7), (u + cut + 0.4, z + 7)], depth + 0.6)


def cone(front, u, z, n, depth):
    front.shape(BRICK, [(u - 4, z + 8), (u + 4, z + 8), (u, z)], depth)
    front.disc(SWEETS[n % len(SWEETS)], 8.5, u, z + 10.5, depth + 2)


def car(front, u, z, n, depth):
    colour = SWEETS[n % len(SWEETS)]
    front.panel(colour, u - 9, u + 9, z + 2, z + 6, depth)
    front.shape(colour, [(u - 6, z + 6), (u + 6, z + 6), (u + 3, z + 10), (u - 3, z + 10)], depth)
    for side in (-1, 1):
        front.disc(BLACK, 4.4, u + side * 5.5, z + 2.4, depth + 2)


def screen(front, u, z, n, depth):
    front.panel(DARK_GREY, u - 7.5, u + 7.5, z + 3, z + 13, depth)
    front.panel(SWEETS[n % len(SWEETS)], u - 6.3, u + 6.3, z + 4.2, z + 11.8, depth + 0.6)
    front.shape(LIGHT_GREY, [(u - 5, z), (u + 5, z), (u + 2, z + 3), (u - 2, z + 3)], depth)


def cushion(front, u, z, n, depth):
    front.shape(BLUE if n % 2 else FIR, [(u - 8, z), (u + 8, z), (u + 8, z + 5), (u - 8, z + 5)], depth)
    heart(front, RED if n % 2 else LIGHT_RED, u, z + 8.5, 5, depth + 0.6)


def small_plant(front, u, z, n, depth):
    front.shape(BRICK, [(u - 3, z), (u + 3, z), (u + 4, z + 5), (u - 4, z + 5)], depth)
    front.shape(FIR, [(u - 6, z + 5), (u + 6, z + 5), (u, z + 15)], depth)
    front.disc(SWEETS[n % 4], 3, u, z + 8, depth + 2)


def weight(front, u, z, n, depth):
    front.panel(DARK_GREY, u - 7, u + 7, z + 4, z + 5.6, depth)
    for side in (-1, 1):
        front.panel(SWEETS[n % len(SWEETS)], u + side * 6 - 1.8, u + side * 6 + 1.8, z, z + 9.6, depth + 0.6)


def clock(front, u, z, n, depth):
    front.round(SWEETS[n % len(SWEETS)], 12, u, z + 6.5, depth + 2)
    front.round(WHITE, 9, u, z + 6.5, depth + 2.6)
    front.panel(BLACK, u - 0.6, u + 0.6, z + 6, z + 10, depth + 3.2)


def small_cupcake(front, u, z, n, depth):
    cupcake(front, z + 7.2, depth, 0.24, u)


def slice_of_moon(front, u, z, n, depth):
    front.shape(YELLOW, [(u - 6, z + 11), (u + 6, z + 11), (u, z)], depth)
    front.shape(BRICK, [(u - 7, z + 11), (u + 7, z + 11), (u + 6, z + 13.5), (u - 6, z + 13.5)], depth)
    front.disc(RED, 3.2, u - 1.8, z + 8.4, depth + 2)
    front.disc(RED, 3.2, u + 1.4, z + 5, depth + 2)


for mark, rows in (('.', ['00000'] * 5 + ['01100'] * 2), (',', ['00000'] * 4 + ['01100', '00100', '01000']), ('-', ['00000'] * 3 + ['01110'] + ['00000'] * 3),
                   ('!', ['00100'] * 5 + ['00000', '00100']), ('\'', ['00100', '00100', '01000'] + ['00000'] * 4)):
    FONT.setdefault(mark, rows)


def sign_lines(name, wide, high, largest):
    """A name in one line or two, and the largest whole or half cell that fits it on a board."""
    words = name.split(' ')
    ways = [[name]] + [[' '.join(words[:cut]), ' '.join(words[cut:])] for cut in range(1, len(words))]
    sizes = [(min(largest, math.floor(min(wide / (max(map(len, lines)) * 6 + 2), high / (len(lines) * 9 + 1)) * 4) / 4), lines) for lines in ways]
    return max(sizes, key=lambda size: size[0])


def board(front, name, colour, letters, half, low, high, depth, largest=4, written=True):
    """A name's board, with snow on it, and the name if it is near enough to read."""
    cell, lines = sign_lines(name, half * 2, high - low, largest)
    front.panel(colour, -half, half, low, high, depth)
    front.model.polygon(WHITE, [front.at(-half - 2, high, depth + 6), front.at(half + 2, high, depth + 6), front.at(half + 2, high + 4, depth - 1),
                                front.at(-half - 2, high + 4, depth - 1)])
    if not written:
        front.panel(letters, -half * 0.8, half * 0.8, (low + high) / 2 - high * 0.03, (low + high) / 2 + high * 0.03, depth + 1)
    else:
        top = (low + high) / 2 + (len(lines) * 9 - 2) * cell / 2
        for number, line in enumerate(lines):
            front.text(line, letters, 0, top - number * 9 * cell, depth + 1, cell)


def show(front, goods, u0, u1, shelves, depth):
    """A window's goods, in rows on its foot and shelves."""
    count = max(1, int((u1 - u0) // 19))
    for row, z in enumerate(shelves):
        for number in range(count):
            goods(front, u0 + (u1 - u0) * (number + 0.5) / count, z, number + row * 2, depth)


def named_front(front, half, shop, goods=True):
    """One of the owner's shops: a painted front and awning, a lit window full of what it sells, and something big over its sign."""
    wall, stripes, colour, letters = shop['colours']
    window, door = (-half + 14, half - 66), (half - 56, half - 14)
    front.panel(wall, -half, half, 0, 134, 2)
    striped_awning(front, half, stripes, 86, 70, 32, half / 8)
    board(front, shop['name'], colour, letters, half - 6, 88, 130, 4)
    depth = -6 if front.tall < 140 else 7
    shop['over'](front, 178 if depth < 0 else 166, depth)
    if depth < 0:
        for u in (-12, 12):
            front.panel(DARK_GREY, u - 2, u + 2, 134, shop['posts'], -7)
        front.solid(-36, 36, 134, 214, -10, -2)
    for light in range(int(half // 10) if goods else 0):
        front.disc(SWEETS[light % 4], 5, -half + 10 + light * 20, 58.5, 34)
    front.panel(shop['door'], *door, 0, 66, 3)
    front.panel(YELLOW, door[0] + 5, door[1] - 5, 5, 61, 3.6)
    middle = sum(door) / 2
    for wreath, across, out in ((FIR, 19, 4.4), (YELLOW, 9, 5)):
        front.round(wreath, across, middle, 44, out)
    front.disc(RED, 5, middle, 36, 7)
    front.ledge(shop['door'], *window, 0, 13, 17, top=WHITE)
    front.panel(shop['back'], *window, 13, 74, 3)
    for u in window:
        front.panel(WHITE, u - 1.5, u + 1.5, 13, 72, 17)
    for z in (30, 49):
        front.ledge(BRICK, window[0] + 2, window[1] - 2, z, z + 1.6, 11)
    if goods:
        show(front, shop['goods'], window[0] + 3, window[1] - 3, (13, 31.6, 50.6), 9)
    window_box(front, *window)


def named_front_far(front, half, shop):
    """One of the owner's shops from afar: its colours alone."""
    wall, stripes, colour, letters = shop['colours']
    front.panel(wall, -half, half, 0, 134, 2)
    front.slope(stripes[0], -half, half, 86, 70, 32)
    front.panel(colour, -half + 6, half - 6, 88, 130, 4)
    front.panel(letters, -half * 0.75, half * 0.75, 104, 114, 5)
    front.panel(YELLOW, -half + 14, half - 66, 13, 66, 3)
    front.panel(shop['door'], half - 56, half - 14, 0, 66, 3)
    front.shape(shop['blob'], [(-24, 150), (24, 150), (24, 192), (-24, 192)], -6 if front.tall < 140 else 7)


# The shops with a front of their own: the name on the sign; where it is, in the mall's metres, on the nearest wall; how wide
# it is, in metres; what draws it, near, with its goods or without, and from afar; and for a named_front, its
# wall's, awning's, sign's and letters' colours, its door's, what stands over it, that thing's main colour, what its window
# shows, the colour behind it, and the height of the posts that hold up what stands over it, which don't show through it.
def named(name, at, width, colours, door, over, blob, goods, back=YELLOW, posts=174):
    return {'name': name, 'at': at, 'width': width, 'front': named_front, 'far': named_front_far, 'back': back, 'colours': colours, 'door': door,
            'over': over, 'posts': posts, 'blob': blob, 'goods': goods}


SHOPS = {
    'candies': {'name': 'C\'S CANDIES', 'at': (-51.5, -64), 'width': 20, 'front': candies, 'far': candies_far},
    'pizza': named('PIZZA THE MOON', (-68.7, -64), 13.5, (BLUE, (YELLOW, RED), RED, WHITE), FIR, pizza_moon, YELLOW, slice_of_moon, WHITE, posts=148),
    'crabapple': named('CRABAPPLE', (34.5, -197.5), 16, (FIR, (RED, WHITE), WHITE, RED), RED, crab_apple, LIGHT_RED, screen),
    'hermits': named('HERMITS', (75, -190), 12.5, (LIGHT_BLUE, (WHITE, LIGHT_BLUE), BLUE, WHITE), BLUE, hermit, BRICK, bag),
    'rolling': named('ROLL-X', (84.3, -199.3), 12.5, (DARK_GREY, (RED, LIGHT_GREY), RED, WHITE), RED, rolling_clock, WHITE, clock),
    'sparkles': named('SPARKLES CUPCAKES', (-41, -185), 14, (LIGHT_BLUE, (LIGHT_RED, WHITE), WHITE, RED), RED, sparkling_cupcake, LIGHT_RED, small_cupcake),
    'saucer_cycle': named('SAUCER CYCLE', (-52.8, 106), 13, (BLUE, (LIGHT_GREEN, BLUE), BLACK, LIGHT_GREEN), DARK_GREY, saucer_cycle, LIGHT_GREY, weight, posts=152),
    'lava': named('BACIO DI LAVA', (-39.7, 106), 13, (BRICK, (RED, YELLOW), RED, YELLOW), RED, lava_cone, BRICK, cone),
    'flamingo': named('FLAMINGO\'S', (-32, 159), 16, (FIR, (LIGHT_RED, WHITE), WHITE, RED), BRICK, flamingo, LIGHT_RED, plate),
    'shuttle': named('SHAKE SHUTTLE', (150, 196), 14, (DARK_GREY, (RED, WHITE), BLACK, WHITE), RED, shake_shuttle, WHITE, cup),
    'fangs': named('P.F. FANG\'S', (166, 219), 18, (RED, (YELLOW, RED), YELLOW, RED), BRICK, fangs, RED, plate),
    'hummus': named('HUMMUS AMONG US', (-63, -140), 14, (STONE, (BLUE, WHITE), BLUE, YELLOW), BLUE, peeping_hummus, BLUE, plate),
    # Where the real one is isn't known, so this has a free stretch of the long walk.
    'love_stack': named('LOVE STACK', (-25.5, -30), 14, (LIGHT_RED, (WHITE, RED), RED, WHITE), RED, stacked_hearts, RED, cushion, posts=164),
}

# The other shops with a name: each has a sign over the nearest free shopfront to where it is, in the mall's metres, and its
# goods in the window.
NEIGHBOURS = [
    ('CYGNUS FARMERS MARKET', loaf, (-49, -151)), ('L\'OXYGENE', bottle, (-27, 106)), ('BRRR-BERRY', coat, (63, -183)),
    ('J.SPACECREW', coat, (-3, 33)), ('SPOOKS BROTHERS', coat, (14, -239)), ('SNOWBAR', bottle, (-18, -207)), ('FRET NOT', cushion, (-14, -130)),
    ('CARTS HERE', gem, (48, -166)), ('LOUIE MOONTON', bag, (-16, -154)), ('SLAB\'S MEAT & FISH', plate, (-48, -172)),
    ('SAUCEPHORA', bottle, (-8, -169)), ('TIN FUNNY & CO.', gem, (-19, -91)), ('WILLIAMS-SONIC BOOM', plate, (-50, -82)),
    ('AUNTIE MATTER\'S', loaf, (62, -24)), ('BANANA PLANET', coat, (-3, -51)), ('WORLDS WRAPPED', plate, (95, -22)), ('BRIGHTEN UP', bag, (-63, -23)),
    ('BEARY\'S BOOT CAMP', weight, (67, -58)), ('THE GULP', coat, (45, -61)), ('GOURMET FRANKENSTEINS', plate, (51, -43)), ('ZANY & ZACK', coat, (66, -18)),
    ('LA BAGUETTESHIP', loaf, (-1, -64)), ('ZERO-G YOGA', weight, (95, -32)), ('MACCOMET\'S', cup, (94, -7)), ('PRESSED MOON JUICERY', cup, (88, -60)),
    ('TESSLATERAL CARS', car, (-26, -201)), ('SUNSPOT HUT', glasses, (29, -3)), ('CHIP-ORBIT-LE', plate, (-56, 109)), ('THE MELTDOWN', plate, (-77, -113)),
    ('ROCKETRY BARN', cushion, (-131, -14)), ('ALIENPOLOGIE', coat, (81, 76)), ('VICTOR\'S SECRET BASE', coat, (81, 18)),
    ('TRUE FUEL KITCHEN', plate, (14, 104)), ('\'ALLO', coat, (-4, 103)), ('PINKBEARY', cone, (-51, 109)), ('PULL UP! PLANTS', small_plant, (95, 99)),
    ('THE SHADY STORE', glasses, (-28, -133)), ('JO & THE MOOSE', cup, (66, -4)), ('A BLITZIA', coat, (-4, 13)), ('ARCTIC-REX', coat, (-3, 42)),
    ('TOMMY PAJAMA', coat, (40, 17)), ('SLUSH', bottle, (46, 92)), ('BRILLIANT MARS', gem, (-63, -42)), ('ROCKET ROCKET CREAM', cone, (-62, -16)),
    ('NO HASTE BEDS', cushion, (-64, -31)), ('TENDER LITTLE GREENS', small_plant, (46, 49)), ('EVERPLANE', coat, (-27, -34)), ('VELVETEEN', coat, (-27, -15)),
    ('TARO SATURN', plate, (-56, -132)),
]
SIGN_COLOURS = [(FIR, WHITE), (RED, WHITE), (BLUE, WHITE), (WHITE, RED), (BLACK, YELLOW), (WHITE, BLUE), (DARK_GREY, WHITE), (YELLOW, BLACK)]


def neighbour(front, half, number, goods=True, written=True):
    """A shop with a sign and goods on a plain shopfront, whose awning is under 64 and whose window ends 34 short of its right."""
    name, sold, _ = NEIGHBOURS[number]
    colour, letters = SIGN_COLOURS[number * 3 % len(SIGN_COLOURS)]
    board(front, name, colour, letters, half, 72, 126, 3, 3.5, written)
    if goods:
        front.ledge(BRICK, -half + 2, half - 36, 26, 27.2, 7)
        show(front, sold, -half + 2, half - 36, (9, 27.2), 6)
