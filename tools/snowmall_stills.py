#!/usr/bin/env python3
"""Capture the stills of Stanfrost Shopping Center, GEN-245's mall, with corncob_capture, the GPU renderer beside the CPU's.

As tools/cobworks_stills.py does, with the ground texture besides, which the mall's snow takes: GPU mode with the modern
looks on the left, the CPU renderer's original look on the right. docs/snowmall lists the views. Run from the repository root:

    python3 tools/snowmall_stills.py build/corncob_capture docs/snowmall [VIEW ...]
"""

import argparse
import concurrent.futures
import math
import pathlib
import tempfile

from PIL import Image

from cobworks_stills import COMMON, RENDERERS as LOOKS, SIZE, caption, capture
from make_snowmall import EYES, ORIGIN, PARKED_SAUCER, SCALE, objects, shop_stretches, walls
from readme_screenshots import save

WORLD = 'other_worlds/snowmall'
RENDERERS = LOOKS | {'GPU': [*LOOKS['GPU'], '--ground-texture']}


def camera(eye, at, fov=80, time=20):
    """A camera from `eye` to `at`, each in the mall's metres with its height in world units, `time` seconds in."""
    def place(point):
        return f'{ORIGIN[0] + point[0] * SCALE:g},{ORIGIN[1] + point[1] * SCALE:g},{point[2]:g}'
    return [f'--eye={place(eye)}', f'--at={place(at)}', f'--fov={fov}', f'--advance={time}']


def walker(eye, at, down=0):
    """The player on foot, looking from one place to another, `down` degrees under level."""
    heading = math.degrees(math.atan2(at[1] - eye[1], at[0] - eye[0])) % 360
    return [f'--pilot={ORIGIN[0] + eye[0] * SCALE:g},{ORIGIN[1] + eye[1] * SCALE:g},{EYES:g}', f'--attitude={heading:.2f},{down},0']


START = objects()[1]
# A free flight's start, as cobworks_stills takes the store's.
FREE_FLIGHT = ['--seed=7', f'--pilot={START[0]:g},{START[1] - 30:g},{START[2]:g}', '--advance=0.5', '--chase']
# A mission on foot, as its briefing's start begins it.
ON_FOOT = ['--seed=7', '--advance=0.5']
# Each view: its name, what it shows, its camera, and what it starts from if not STANDING.
STANDING = [argument for argument in COMMON if not argument.startswith('--advance')]
VIEWS = [
    ('start', 'a free flight\'s start on the runway, from the chase camera', ['--fov=80'], FREE_FLIGHT),
    ('first-steps', 'a walking pilot\'s first steps from the runway towards the shops', camera((-73, 222, 7.2), (-69, 172, 5))),
    ('overview', 'the whole mall from the south-west, 2,600 up', camera((-190, -330, 2600), (40, -40, 0), 75)),
    ('north', 'the mall from over the north road', camera((40, 330, 900), (10, 60, 0))),
    ('long-walk', 'the mall\'s sign over the north end of the long walk, 90 up', camera((-14.5, 140, 90), (-14.5, 0, 70))),
    ('swept-path', 'the path swept down the long walk, with snow either side up to the shops, 60 up', camera((-16.5, 100, 60), (-13, 72, 0))),
    ('east-walk', 'the east walkway from its north end, 90 up', camera((57.5, 108, 90), (57.5, 0, 70))),
    ('pavilion', 'Santa\'s pavilion and the line of children, from the walkway north of it, 40 up', camera((-13, -40, 40), (-6, -80, 60), 70)),
    ('santa', 'Santa waving', camera((-3, -70.5, 38), (-1, -80, 34), 70, 21.7)),
    ('children', 'alien children in line, and one hopping', camera((-10.6, -60, 24), (-7.6, -64, 12), 60, 21.2)),
    ('plaza', 'the plaza, its tree and Neiman Martians, 120 up', camera((20, -165, 120), (66, -215, 60))),
    ('tree', 'the tree with half its lights on, and children running round it', camera((44, -184, 60), (66, -201, 130), 80)),
    ('candies', 'C\'s Candies among its neighbours', camera((-22, -79, 60), (-56, -64, 66), 80, 20.6)),
    ('cafe', 'people at a table outside Pizza the Moon, under an umbrella', camera((-67.6, -75.2, 40), (-72.4, -69.4, 34), 75)),
    ('shoppers', 'shoppers on the long walk', camera((-11.6, 31, 26), (-14.6, 40, 13), 65, 21)),
    ('spaceys', 'Spacey\'s and its sign, from the walkway north of it', camera((30, -45, 330), (52, -90, 200))),
    ('zoomingdales', 'Zoomingdale\'s from its south', camera((62, 82, 230), (59, 113, 150))),
    ('spaceware', 'Restoration Spaceware and its roof garden, from the south-east', camera((-160, 25, 420), (-190, 80, 200))),
    ('snowstrom', 'Snowstrom across the south road', camera((130, -370, 380), (165, -470, 100))),
    ('on-foot', 'the plaza at a walking pilot\'s height', camera((33, -178, 9), (68, -215, 50))),
    ('saucers', 'the mission\'s saucers over the north and north-east car parks', camera((-125, 215, 150), (20, 200, 300))),
    ('saucer', 'a saucer dozing over the west car park', camera((-215, -75, 330), (-180, -20, 430), 70)),
    ('present', 'one of the presents to find, and the way to it', ['--fov=80'], [*ON_FOOT, '--mission=1', *walker((-15, 7.5), (-18.5, 14), 2)]),
    ('lost-presents', 'where Lost Presents starts', ['--fov=80'], [*ON_FOOT, '--mission=1']),
    ('parked-saucer', 'the parked saucer, from the lane beside it', ['--fov=80'], [*ON_FOOT, '--mission=2', *walker((68, -337.5), PARKED_SAUCER)]),
    ('charge', 'the charge planted by the saucer', camera((72, -336.5, 13), (77, -339, 7), time=0.6),
     ['--seed=7', '--mission=2', *walker((75.5, -338), PARKED_SAUCER), '--charge-at=0.1']),
    ('car-park', 'over the north car park and its runway, 150 up', camera((-125, 215, 150), (20, 225, 20))),
]


def shop_cameras():
    """A camera square on to each shop that has a front of its own, a little to one side."""
    cameras = {}
    for (name, index), stretches in shop_stretches().items():
        _, corner, along, out = walls(name)[index]
        for left, right, shop in stretches:
            def place(depth, z, aside=0, middle=(left + right) / 2):
                return (*((corner[axis] + along[axis] * (middle + aside) + out[axis] * depth) / SCALE for axis in (0, 1)), z)
            # Hermits looks out on the tree, which is in the way from further back.
            cameras[shop] = camera(place(125 if shop == 'hermits' else 230, 60, 20), place(0, 100), 100 if shop == 'hermits' else 75)
    return cameras


def main():
    parser = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    parser.add_argument('capture', help='the corncob_capture executable')
    parser.add_argument('output', type=pathlib.Path, help='the folder the stills go in, such as docs/snowmall')
    parser.add_argument('views', nargs='*', help='the views to take; all of them by default')
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as scratch, concurrent.futures.ThreadPoolExecutor(4) as workers:
        def take(view, renderer, arguments):
            frame = capture(args.capture, [f'--world={WORLD}', *arguments, *RENDERERS[renderer]], pathlib.Path(scratch) / f'{view}-{renderer}.png')
            frame = frame.resize((SIZE[0] // 2, SIZE[1] // 2), Image.Resampling.LANCZOS)
            caption(frame, f'{view}, {renderer}')
            return frame
        wanted = [view for view in VIEWS if not args.views or view[0] in args.views]
        frames = {(view, renderer): workers.submit(take, view, renderer, [*(start[0] if start else STANDING), *arguments])
                  for view, _, arguments, *start in wanted for renderer in RENDERERS}
        if not args.views or 'shops' in args.views:
            across, shape = 3, (640, 360)
            shops = list(workers.map(lambda shop: capture(args.capture, [f'--world={WORLD}', *STANDING, *shop[1], *RENDERERS['GPU']],
                                                          pathlib.Path(scratch) / f'shop-{shop[0]}.png').resize(shape, Image.Resampling.LANCZOS),
                                     shop_cameras().items()))
            sheet = Image.new('RGB', (across * shape[0], math.ceil(len(shops) / across) * shape[1]), 'white')
            for index, picture in enumerate(shops):
                sheet.paste(picture, (index % across * shape[0], index // across * shape[1]))
            save(sheet, args.output / 'shops.jpg')
        for view, *_ in wanted:
            pair = Image.new('RGB', (SIZE[0], SIZE[1] // 2))
            for index, renderer in enumerate(RENDERERS):
                pair.paste(frames[view, renderer].result(), (index * SIZE[0] // 2, 0))
            save(pair, args.output / f'{view}.jpg')


if __name__ == '__main__':
    main()
