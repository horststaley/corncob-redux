#!/usr/bin/env python3
"""Capture the stills of COBWORKS, GEN-94's store, with corncob_capture, the GPU renderer beside the CPU renderer.

Each view is captured twice, in GPU mode with the modern looks and with the CPU renderer as the original draws, and the
two are put side by side: GPU on the left, CPU on the right. docs/cobworks lists the views. Run from the repository
root, with a corncob_capture built with the GPU renderer:

    python3 tools/cobworks_stills.py build/corncob_capture docs/cobworks
"""

import argparse
import pathlib
import subprocess
import tempfile

from PIL import Image, ImageDraw

from readme_screenshots import save

SIZE = (1920, 1080)
WORLD = 'other_worlds/cobworks'
RENDERERS = {
    # GPU mode with the modern looks that the store's flat polygons take: haze, sun lighting, smooth edges and glow.
    'GPU': ['--renderer=gpu', '--replacement-models=on', '--haze', '--sun-lighting', '--smooth-edges', '--glow'],
    # The original look: the CPU renderer in sixteen colours.
    'CPU': ['--renderer=cpu'],
}
COMMON = ['--seed=7', '--advance=0', '--hold', '--flight']
# A free flight's start: the pilot on foot 30 south of the world's start, as the game puts them, boards the aircraft
# parked there, which is moved onto the runway, and the view is the chase camera's half a second later.
FREE_FLIGHT = ['--seed=7', '--pilot=5476.24,9750,7.2', '--advance=0.5', '--chase']
# Each view: its name, what it shows, its camera, positions in the world's units, and what it starts from if not COMMON.
VIEWS = [
    ('start', 'a free flight\'s start: the aircraft on the runway, lined up for the garden doors, from the chase camera',
     ['--fov=80'], FREE_FLIGHT),
    ('spares', 'the free flight\'s aircraft and its three spares, parked beside the runway, from across it',
     ['--eye=5620,9620,30', '--at=5330,9790,4', '--fov=70']),
    ('main-aisle', 'down the main aisle from just inside the garden doors, 150 up',
     ['--eye=8150,9700,150', '--at=9800,9700,250', '--fov=80']),
    ('roof-from-inside', 'the roof and the gap over the walls, from inside, 450 up',
     ['--eye=8600,9300,450', '--at=11500,10600,1050', '--fov=80']),
    ('garden-doors', 'the garden doors, the sign, the walls and the roof floating over them, from the garden',
     ['--eye=6500,9100,300', '--at=8000,9700,550', '--fov=80']),
    ('overview', 'the whole store and what is round it from 3,000 up, to the north-east',
     ['--eye=4000,2500,3000', '--at=10600,9000,300', '--fov=70']),
    ('tools-aisle', 'down an aisle in tools, from over the main aisle, 140 up',
     ['--eye=9600,9600,140', '--at=9600,10900,100', '--fov=80']),
    ('tool-rental', 'the orb in tool rental, from over the main aisle',
     ['--eye=11400,9700,300', '--at=12850,10650,112', '--fov=80']),
    ('takeoff', 'the garden doors and the sign from the airstrip, 60 up, as after a takeoff',
     ['--eye=6200,9700,60', '--at=8000,9700,250', '--fov=80']),
    ('entrance', 'the entrance and the sign from the car park, 60 up',
     ['--eye=10600,6700,60', '--at=10600,8000,500', '--fov=80']),
    ('road', 'the approach from the road: the roundabout, the road sign and the store beyond the car park, 60 up',
     ['--eye=10600,5100,60', '--at=10600,8000,250', '--fov=80']),
    ('car-park', 'a pass over the car park, 120 up, east along its rows',
     ['--eye=8100,7350,120', '--at=11000,7450,0', '--fov=80']),
    ('loading-dock', 'the loading dock and its lorries on the north wall, and the lumber yard, from the north-east',
     ['--eye=13500,12000,200', '--at=11900,11300,40', '--fov=80']),
    ('gap-run', 'Gap Run\'s targets: the gap under the roof at the store\'s south-east corner and the site on that corner, '
                'from outside, just above the roof',
     ['--eye=14100,7000,1300', '--at=13210,7990,1036', '--fov=80']),
    ('caged-alien', 'an alien in a cage in tools, the store\'s own model of it, from the main aisle, 20 up',
     ['--eye=9480,10070,20', '--at=9450,10150,8', '--fov=40']),
    ('inside-walls', 'the store\'s livery on the inside walls, the south-east corner over hardware, 250 up',
     ['--eye=11800,9300,250', '--at=13200,8300,350', '--fov=80']),
    ('vacuum', 'a vacuum roaming the main aisle, the store\'s own model of the ground vehicle, from in front of it, 28 up',
     ['--eye=9580,9660,28', '--at=9500,9700,10', '--fov=50']),
]


def capture(tool, arguments, output):
    subprocess.run([tool, *arguments, f'--size={SIZE[0]}x{SIZE[1]}', f'--output={output}'], check=True, stdout=subprocess.DEVNULL)
    return Image.open(output).convert('RGB')


def caption(image, text):
    draw = ImageDraw.Draw(image)
    draw.rectangle([0, 0, 12 + len(text) * 6, 22], fill=(0, 0, 0))
    draw.text((6, 5), text, fill=(255, 255, 255))


def main():
    parser = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    parser.add_argument('capture', help='the corncob_capture executable')
    parser.add_argument('output', type=pathlib.Path, help='the folder the stills go in, such as docs/cobworks')
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as scratch:
        for view, _, camera, *start in VIEWS:
            pair = Image.new('RGB', (SIZE[0], SIZE[1] // 2))
            for index, (renderer, looks) in enumerate(RENDERERS.items()):
                arguments = [f'--world={WORLD}', *(start[0] if start else COMMON), *camera, *looks]
                frame = capture(args.capture, arguments, pathlib.Path(scratch) / 'frame.png')
                frame = frame.resize((SIZE[0] // 2, SIZE[1] // 2), Image.Resampling.LANCZOS)
                caption(frame, f'{view}, {renderer}')
                pair.paste(frame, (index * SIZE[0] // 2, 0))
            save(pair, args.output / f'{view}.jpg')


if __name__ == '__main__':
    main()
