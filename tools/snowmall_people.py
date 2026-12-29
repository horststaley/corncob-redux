"""Santa, the alien children in line, the shoppers and the Christmas tree in Stanfrost Shopping Center, for tools/make_snowmall.py.

All of it is scenery: nothing can hurt it or aim at it. People are drawn to the mall's scale, 16 world units to the metre, not to
the pilot's, so that they go with its doors and windows. Each is drawn around the point it stands on and faces along x.
"""
import math

from make_cobworks import BLACK, BLUE, DARK_GREY, LIGHT_BLUE, LIGHT_GREEN, LIGHT_RED, RED, WHITE, YELLOW

FIR, BRICK, STONE = 3, 5, 6               # As make_snowmall.py's palette sets them.
SKINS = [STONE, BRICK, LIGHT_RED]
COATS = [RED, BLUE, FIR, DARK_GREY, LIGHT_BLUE, BRICK, YELLOW]
ALIENS = [LIGHT_GREEN, LIGHT_BLUE, LIGHT_GREEN, YELLOW, LIGHT_GREEN, LIGHT_RED]
HATS = [RED, FIR, BLUE]
LIGHTS = [RED, YELLOW, LIGHT_BLUE, LIGHT_GREEN, WHITE]


def block(model, low, high, colour, **others):
    """A box seen from outside alone, with an underside where it is off the ground."""
    model.box(low, high, colour, **others, closed=True)
    (x0, y0, z0), (x1, y1, _) = low, high
    if z0 > 0:
        model.face(colour, [(x0, y0, z0), (x0, y1, z0), (x1, y1, z0), (x1, y0, z0)], (0, 0, -1))


def shopper(model, look, step=0):
    """Someone in a winter coat, about 28 tall: `look` picks the colours, the hat and the shopping, and `step` how far the legs are apart, -1 to 1."""
    coat, skin, hat = COATS[look % len(COATS)], SKINS[look % len(SKINS)], HATS[(look // 2) % len(HATS)]
    trousers = BLACK if look % 2 else BLUE if coat != BLUE else DARK_GREY
    for side in (-1, 1):
        reach = side * step * 4
        block(model, (reach - 1.6, side * 2 - 1.4, 0), (reach + 1.6, side * 2 + 1.4, 5), trousers)
        block(model, (reach * 0.4 - 1.6, side * 2 - 1.4, 5), (reach * 0.4 + 1.6, side * 2 + 1.4, 11), trousers)
        swing = -side * step * 3
        block(model, (swing - 1.3, side * 5.6 - 1.2, 10), (swing + 1.3, side * 5.6 + 1.2, 20), coat)
    block(model, (-2.8, -4.4, 9), (2.8, 4.4, 21), coat)
    block(model, (-3.1, -3, 20), (3.1, 3, 22.4), HATS[(look + 1) % len(HATS)])     # A scarf.
    model.disc(skin, 7, (0, 0, 25))
    if look % 4 == 3:
        model.disc(DARK_GREY if look % 3 else BRICK, 7.4, (-1.2, 0, 26))
    else:                                 # A bobble hat.
        block(model, (-3.4, -3.4, 26), (3.4, 3.4, 28.6), hat, top=hat)
        model.disc(WHITE, 3, (0, 0, 29.8))
    if look % 3 != 2:                     # The shopping, a bag for one hand or for each.
        for side in (-1, 1)[:1 + look % 2]:
            bag = (WHITE, YELLOW, LIGHT_RED, RED)[(look + side) % 4]
            swing = -side * step * 3
            block(model, (swing - 3, side * 5.6 - 1.5, 3), (swing + 3, side * 5.6 + 1.5, 10), bag)


def shopper_far(model, look, step=0):
    coat = COATS[look % len(COATS)]
    block(model, (-1.8, -3, 0), (1.8, 3, 9), BLACK if look % 2 else DARK_GREY)
    block(model, (-2.8, -5.4, 9), (2.8, 5.4, 21), coat)
    model.disc(SKINS[look % len(SKINS)], 7, (0, 0, 25))


def shopper_distant(model, look):
    model.disc(COATS[look % len(COATS)], 17, (0, 0, 8.5))
    model.disc(SKINS[look % len(SKINS)], 9, (0, 0, 21))


def diner(model, look, x, side):
    """Someone sitting on a stool at a table, facing the middle from `side` of it, a mug before them."""
    coat, skin, hat = COATS[look % len(COATS)], SKINS[look % len(SKINS)], HATS[(look // 2) % len(HATS)]
    def at(near, far):
        return min(side * near, side * far), max(side * near, side * far)
    def part(near, far, y0, y1, z0, z1, colour):
        (x0, x1) = at(near, far)
        block(model, (x + x0, y0, z0), (x + x1, y1, z1), colour)
    part(13, 19, -3, 3, 0, 7, BRICK)
    for leg in (-1, 1):
        part(8, 18, leg * 2 - 1.4, leg * 2 + 1.4, 7, 10, BLACK if look % 2 else DARK_GREY)
        part(8, 10.6, leg * 2 - 1.4, leg * 2 + 1.4, 0, 7, BLACK if look % 2 else DARK_GREY)
        part(9, 16, leg * 5 - 1.2, leg * 5 + 1.2, 13.6, 16, coat)
    part(13.4, 18.6, -4.4, 4.4, 8, 19, coat)
    part(13.1, 18.9, -3, 3, 18.4, 20.4, HATS[(look + 1) % len(HATS)])
    model.disc(skin, 7, (x + side * 16, 0, 23))
    part(12.8, 19.2, -3.3, 3.3, 24.2, 26.6, hat)
    model.disc(WHITE, 3, (x + side * 16, 0, 27.8))
    part(5, 7, -1, 1, 13, 15.4, WHITE)


def cafe_table(model, look, near=True):
    """Two people at a round table under a striped umbrella with snow on its top."""
    if near:
        for side in (-1, 1):
            diner(model, look * 3 + (3 + side) // 2, 0, side)
        block(model, (-8, -8, 11.8), (8, 8, 13), WHITE)
    else:
        for side in (-1, 1):
            model.box((side * 16 - 3, -4.4, 0), (side * 16 + 3, 4.4, 20), COATS[(look * 3 + (3 + side) // 2) % len(COATS)], closed=True)
            model.disc(SKINS[(look * 3 + (3 + side) // 2) % len(SKINS)], 7, (side * 16, 0, 23))
    block(model, (-0.8, -0.8, 0), (0.8, 0.8, 46), DARK_GREY)
    def corner(number, away, z):
        turn = (number + 0.5) * math.pi / 4
        return away * math.cos(turn), away * math.sin(turn), z
    for number in range(8):
        # Seen from under too.
        model.polygon((RED, FIR, BLUE)[look % 3] if number % 2 else WHITE, [corner(number, 24, 36), corner(number + 1, 24, 36), (0, 0, 46)])
        model.polygon(WHITE, [corner(number, 11, 42.2), corner(number + 1, 11, 42.2), (0, 0, 47.4)])


def umbrella_roofs():
    """The umbrella's eight sides as roofs that keep the snow out, each going on a little past the pole, so that they leave no gap round it."""
    result = []
    out = 24 * math.cos(math.pi / 8)
    for side in range(8):
        turn = (side + 1) * math.pi / 4
        def corner(away, across, turn=turn):
            return (away * math.cos(turn) - across * math.sin(turn), away * math.sin(turn) + across * math.cos(turn), 46 - 10 * away / out)
        half = 24 * math.sin(math.pi / 8)
        result.append([corner(out, -half), corner(out, half), corner(-1, 1), corner(-1, -1)])
    return result


def cafe_table_distant(model, look):
    model.disc((RED, FIR, BLUE)[look % 3], 30, (0, 0, 38))
    model.disc(COATS[look % len(COATS)], 24, (0, 0, 12))


def alien_child(model, look, hop=0):
    """An alien child in a bobble hat and scarf, about 19 tall with its feelers, big-eyed and `hop` off the ground."""
    skin, hat = ALIENS[look % len(ALIENS)], HATS[look % len(HATS)]
    for side in (-1, 1):
        block(model, (-1.3, side * 1.6 - 1, hop), (1.3, side * 1.6 + 1, hop + 3.4), skin)
        block(model, (-1, side * 3.6 - 0.9, hop + (6 if hop else 3.6)), (1, side * 3.6 + 0.9, hop + (11 if hop else 8.4)), COATS[look % 3])
    block(model, (-2, -2.8, hop + 3), (2, 2.8, hop + 9), COATS[look % 3])
    block(model, (-2.3, -2.3, hop + 8.4), (2.3, 2.3, hop + 10), HATS[(look + 1) % len(HATS)])
    model.disc(skin, 9.4, (0, 0, hop + 13.4))
    for side in (-1, 1):
        model.disc(BLACK, 3.2, (4.4, side * 2.1, hop + 13.6))
        model.disc(WHITE, 1.1, (6, side * 2.4, hop + 14.3))
        model.polygon(skin, [(0, side * 2, hop + 17), (0, side * 2.8, hop + 17), (0, side * 4, hop + 22), (0, side * 3.4, hop + 22)])
        model.disc(YELLOW if skin != YELLOW else RED, 2.2, (0, side * 3.8, hop + 22.4))
    block(model, (-3.3, -3.3, hop + 16.2), (3.3, 3.3, hop + 18), WHITE, top=WHITE)
    block(model, (-2.4, -2.4, hop + 18), (2.4, 2.4, hop + 20.4), hat)
    model.disc(WHITE, 2.8, (0, 0, hop + 21.4))


def alien_child_far(model, look, hop=0):
    skin = ALIENS[look % len(ALIENS)]
    block(model, (-2, -2.8, hop), (2, 2.8, hop + 9), COATS[look % 3])
    model.disc(skin, 9.4, (0, 0, hop + 13.4))
    block(model, (-2.8, -2.8, hop + 16.4), (2.8, 2.8, hop + 20), HATS[look % len(HATS)])


def alien_child_distant(model, look):
    model.disc(COATS[look % 3], 10, (0, 0, 5))
    model.disc(ALIENS[look % len(ALIENS)], 11, (0, 0, 13.5))


def present(model, x, y, z, wide, high, colour, ribbon):
    half = wide / 2
    block(model, (x - half, y - half, z), (x + half, y + half, z + high), colour)
    model.face(ribbon, [(x - half, y - half * 0.2, z + high + 0.3), (x + half, y - half * 0.2, z + high + 0.3),
                        (x + half, y + half * 0.2, z + high + 0.3), (x - half, y + half * 0.2, z + high + 0.3)], (0, 0, 1))
    model.face(ribbon, [(x + half + 0.3, y - half * 0.2, z), (x + half + 0.3, y + half * 0.2, z), (x + half + 0.3, y + half * 0.2, z + high),
                        (x + half + 0.3, y - half * 0.2, z + high)], (1, 0, 0))
    for side in (-1, 1):
        model.polygon(ribbon, [(x, y, z + high), (x, y + side * half * 0.8, z + high + wide * 0.12), (x, y + side * half * 0.8, z + high + wide * 0.42)])


def santa(model, wave=0):
    """Santa on a big red chair, facing along x, 48 tall to the top of the chair: `wave` moves the raised hand, -1 to 1."""
    block(model, (-13, -13, 0), (-7, 13, 44), FIR, top=YELLOW)                      # The chair: its back, seat and arms.
    block(model, (-13, -13, 0), (10, 13, 11), FIR)
    for side in (-1, 1):
        block(model, (-9, side * 12 - 2.5, 11), (10, side * 12 + 2.5, 18), YELLOW)
        model.disc(YELLOW, 6, (-10, side * 12, 46))
        block(model, (4, side * 4.5 - 3, 11), (15, side * 4.5 + 3, 17), RED)        # His legs, boots and arms.
        block(model, (12, side * 4.5 - 3, 3), (17, side * 4.5 + 3, 13), RED)
        block(model, (12, side * 4.5 - 3.4, 0), (20, side * 4.5 + 3.4, 4), BLACK)
    block(model, (-6, -9, 11), (6, 9, 30), RED)
    block(model, (-6.4, -9.4, 16), (6.8, 9.4, 19), BLACK)
    block(model, (6.9, -2.4, 15.4), (7.3, 2.4, 19.6), YELLOW)
    block(model, (6.1, -1.6, 19), (6.6, 1.6, 30), WHITE)
    block(model, (-2, -12, 18), (8, -8.5, 23), RED)                                 # One arm rests, the other waves.
    model.disc(WHITE, 5, (9.5, -10.2, 20.5))
    model.polygon(RED, [(1, 8, 25), (1, 9, 30), (2, 15 + wave * 5, 39), (2, 18 + wave * 5, 36)])
    model.disc(WHITE, 5.6, (2, 17.5 + wave * 6, 40))
    model.disc(STONE, 12, (0, 0, 35))
    for up, across, out in ((31, 9, 4), (29, 7.5, 6), (33, 5, 5)):                # The beard, in tufts, and the moustache.
        for side in (-1, 1):
            model.disc(WHITE, across * 0.8, (out, side * across * 0.32, up))
    model.disc(LIGHT_RED, 2.6, (8.4, 0, 35))
    for side in (-1, 1):
        model.disc(BLACK, 1.6, (8, side * 2.3, 37.3))
    block(model, (-6, -6, 39), (6, 6, 41.6), WHITE)
    model.polygon(RED, [(0, -5.6, 41.6), (0, 5.6, 41.6), (0, -7, 51)])
    model.polygon(RED, [(-5.6, 0, 41.6), (5.6, 0, 41.6), (0, -7, 51)])
    model.disc(WHITE, 5, (0, -7.5, 51))


def santa_far(model, wave=0):
    block(model, (-13, -13, 0), (-7, 13, 44), FIR)
    block(model, (-13, -13, 0), (14, 13, 14), FIR)
    block(model, (-6, -9, 11), (6, 9, 30), RED)
    model.disc(STONE, 12, (0, 0, 35))
    model.disc(WHITE, 11, (4, 0, 30))
    model.polygon(RED, [(1, 8, 25), (1, 9, 30), (2, 15, 39), (2, 18, 36)])
    model.disc(WHITE, 5.6, (2, 17.5, 40))
    block(model, (-5, -5, 39), (5, 5, 47), RED)


STAGE, DAIS, STEP = ((-44, -100, 0), (56, 100, 8)), ((-24, -36, 8), (30, 36, 14)), ((56, -20, 0), (72, 20, 4))


def grotto(model, near=True):
    """What stands round Santa's chair, which is 14 up on it: a stage, presents, giant candy canes and two little trees."""
    block(model, *STAGE, FIR, top=RED)
    block(model, *DAIS, WHITE, top=RED)
    if near:
        block(model, *STEP, WHITE, top=RED)
    for side in (-1, 1):
        if not near:
            block(model, (-20, side * 63 - 20, 8), (22, side * 63 + 20, 26), LIGHT_BLUE, top=WHITE)
            block(model, (40, side * 88 - 2.5, 8), (45, side * 88 + 2.5, 74), WHITE)
            block(model, (-28, side * 88 - 2, 8), (-24, side * 88 + 2, 16), BRICK)
            model.polygon(FIR, [(-26, side * 88 - 18, 14), (-26, side * 88 + 18, 14), (-26, side * 88, 72)])
            continue
        for number, (x, y, wide, high) in enumerate(((-14, 52, 22, 18), (8, 60, 15, 12), (-8, 74, 17, 24), (22, 48, 12, 9), (14, 80, 13, 14))):
            colours = (LIGHT_GREEN, BLUE, YELLOW, LIGHT_BLUE, WHITE, LIGHT_RED)
            present(model, x, y * side, 8, wide, high, colours[(number + (side > 0) * 3) % 6], RED if number % 2 else WHITE)
        for piece in range(9):            # Candy canes, their crooks towards the chair.
            colour = RED if piece % 2 else WHITE
            if piece < 6:
                block(model, (40, side * 88 - 2.5, 8 + piece * 9), (45, side * 88 + 2.5, 17 + piece * 9), colour)
            else:
                turn = math.radians((piece - 6) * 60)
                nxt = turn + math.radians(60)
                middle, up = side * 78, 62
                model.polygon(colour, [(42.5, middle + side * r * math.cos(a), up + r * math.sin(a)) for a, r in ((turn, 12.5), (nxt, 12.5), (nxt, 7.5), (turn, 7.5))])
        little_tree(model, -26, side * 88, 8, 62)


def candy_post(model):
    """A striped post beside the line to Santa."""
    for band in range(4):
        model.box((-1.2, -1.2, band * 5), (1.2, 1.2, band * 5 + 5), RED if band % 2 else WHITE)


def candy_post_far(model):
    model.polygon(RED, [(0, -1.2, 0), (0, 1.2, 0), (0, 1.2, 20), (0, -1.2, 20)])


def little_tree(model, x, y, z, tall):
    block(model, (x - 2.5, y - 2.5, z), (x + 2.5, y + 2.5, z + 8), BRICK)
    for tier in range(3):
        low, half = z + 6 + tier * tall * 0.25, tall * (0.3 - tier * 0.07)
        top = low + tall * 0.42
        ring = [(x + half * math.cos(turn * math.pi / 3), y + half * math.sin(turn * math.pi / 3), low) for turn in range(6)]
        model.face(FIR, ring, (0, 0, -1))
        for a, b in zip(ring, ring[1:] + ring[:1]):
            model.face(FIR, [a, b, (x, y, top)], (a[0] + b[0] - 2 * x, a[1] + b[1] - 2 * y, 0))
        for number, corner in enumerate(ring[::2]):
            model.disc(LIGHTS[(number + tier) % len(LIGHTS)], 5, corner)
    model.disc(YELLOW, 9, (x, y, z + 6 + tall * 0.94))


TREE_TIERS = 6
TREE_TRUNK, TREE_FOOT = ((-10, -10, 0), (10, 10, 34)), ((-60, -60, 0), (60, 60, 7))


def tree_tier(tier):
    """One of the big tree's tiers of branches: how high its foot and its top are, and how wide it is from the middle at each."""
    step = 300 / (TREE_TIERS + 0.6)
    low, half = 26 + tier * step, 92 * (1 - tier / (TREE_TIERS + 0.7))
    return low, low + step * 1.5, half, half * 0.12


def tree_presents():
    """The presents round the big tree: where each stands, and how wide and high it is."""
    for number in range(10):
        turn = number * math.pi / 5 + 0.2
        yield 74 * math.cos(turn), 74 * math.sin(turn), 16 + number * 7 % 9, 12 + number * 5 % 13


def tree_boxes():
    """What of the big tree is solid, as the low and high corners of boxes: its presents, foot and trunk, and its tiers, within their branches."""
    for x, y, wide, high in tree_presents():
        yield (x - wide / 2, y - wide / 2, 0), (x + wide / 2, y + wide / 2, high)
    yield TREE_FOOT
    yield TREE_TRUNK
    rounds = []
    for tier in range(TREE_TIERS):
        low, top, half, inner = tree_tier(tier)
        for third in range(2):            # The next tier begins two thirds of the way up this one.
            ends = [low + (top - low) * n / 3 for n in (third, third + 1)]
            rounds.append((*ends, (half + (inner - half) * (third + 1) / 3) * math.cos(math.pi / 12)))
    for low, high, away in rounds:
        for turn in (math.pi / 8, math.pi / 4, math.pi * 3 / 8):
            x, y = away * math.cos(turn), away * math.sin(turn)
            yield (-x, -y, low), (x, y, high)


def big_tree(model, lit=0, sides=12, near=True):
    """The plaza's tree: tiers of branches edged with snow, baubles, strings of lights, a star, and presents under it. `lit` picks which of the lights are
    on, 0 or 1."""
    block(model, *TREE_TRUNK, BRICK)
    block(model, *TREE_FOOT, RED, top=WHITE)
    for tier in range(TREE_TIERS):
        low, top, half, inner = tree_tier(tier)
        step = (top - low) / 1.5
        turned = tier * math.pi / sides
        def corner(number, r, z, turned=turned):
            turn = number * 2 * math.pi / sides + turned
            return r * math.cos(turn), r * math.sin(turn), z
        model.face(FIR, [corner(number, half, low) for number in range(sides)], (0, 0, -1))
        for number in range(sides):
            outward = corner(number + 0.5, 1, 0)
            model.face(FIR, [corner(number, half, low), corner(number + 1, half, low), corner(number + 1, inner, top), corner(number, inner, top)], outward)
            if near:                      # Snow on every other branch's end, and what hangs from it.
                if number % 2:
                    model.face(WHITE, [corner(number, half * 1.01, low), corner(number + 1, half * 1.01, low), corner(number + 0.5, half * 0.72, low + step * 0.48)], outward)
                on = (number + tier) % 2 == lit
                model.disc(LIGHTS[(number + tier * 2) % 4] if on else DARK_GREY, 9 if on else 5, corner(number, half * 1.06, low - 2))
                model.disc(LIGHTS[(number * 3 + tier) % 4], 12, corner(number + 0.5, half * 0.86, low + step * 0.36))
            elif number % 2 == lit:
                model.disc(LIGHTS[(number // 2 + tier) % 4], 13, corner(number, half * 0.95, low + step * 0.1))
    middle = top + 7                      # The star's, whose lower points stand round the treetop.
    star = [(r * math.cos(turn * math.pi / 5 + math.pi / 2), middle + r * math.sin(turn * math.pi / 5 + math.pi / 2)) for turn, r in
            ((turn, 8 if turn % 2 else 21) for turn in range(10))]
    for number in range(0, 10, 2):        # Each point of the star, and its middle, on two crossed planes.
        for flat in (lambda u, z: (u, 0, z), lambda u, z: (0, u, z)):
            model.polygon(YELLOW, [flat(*star[number - 1]), flat(*star[number]), flat(*star[number + 1]), flat(0, middle)])
    if near:
        for number, (x, y, wide, high) in enumerate(tree_presents()):
            present(model, x, y, 0, wide, high, (LIGHT_BLUE, LIGHT_RED, YELLOW, BLUE, LIGHT_GREEN)[number % 5], WHITE if number % 5 != 2 else RED)
