#!/usr/bin/env python3
"""Capture the stills of GEN-94's two store prototypes with corncob_capture, roofless beside enclosed.

Each view is captured from both prototypes, in GPU mode with the modern looks and with the CPU renderer as the original
draws, and each pair is put side by side: the roofless store on the left, the enclosed one on the right. docs/bigbox
lists the views. Run from the repository root, with a corncob_capture built with the GPU renderer:

    python3 tools/bigbox_stills.py build/corncob_capture docs/bigbox
"""

import argparse
import pathlib
import subprocess
import tempfile

from PIL import Image, ImageDraw

SIZE = (1920, 1080)
PROTOTYPES = ['prototype/bigbox-roofless', 'prototype/bigbox-enclosed']
RENDERERS = {
    # GPU mode with the modern looks that the store's flat polygons take: haze, sun lighting, smooth edges and glow.
    'gpu': ['--renderer=gpu', '--replacement-models=on', '--haze', '--sun-lighting', '--smooth-edges', '--glow'],
    # The original look: the CPU renderer in sixteen colours.
    'cpu': ['--renderer=cpu'],
}
COMMON = ['--seed=7', '--advance=0', '--hold', '--flight']
# Each view: its name, what it shows, and its camera, positions in the world's units.
VIEWS = [
    ('main-aisle', 'down the main aisle from just inside the garden doors, 100 up',
     ['--eye=8150,9500,100', '--at=9500,9500,80', '--fov=80']),
    ('tools-aisle', 'down an aisle in tools, from over the main aisle, 120 up',
     ['--eye=9390,9350,120', '--at=9390,10800,80', '--fov=80']),
    ('tool-rental', 'the orb in tool rental, from over the main aisle',
     ['--eye=11500,9600,220', '--at=12500,10620,80', '--fov=80']),
    ('takeoff', 'the garden doors and the sign from the airstrip, 60 up, as after a takeoff',
     ['--eye=6200,9500,60', '--at=8000,9500,180', '--fov=80']),
    ('garden', 'the garden centre, its UFOs and the store, from the south-west, 150 up',
     ['--eye=4600,7600,150', '--at=7600,9200,200', '--fov=80']),
    ('entrance', 'the entrance and the sign from the car park, 40 up',
     ['--eye=10400,6800,40', '--at=10400,8000,220', '--fov=80']),
    ('overview', 'the whole store from 2,500 up, to the north-east',
     ['--eye=5600,5000,2500', '--at=9800,9500,0', '--fov=70']),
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
    parser.add_argument('output', type=pathlib.Path, help='the folder the stills go in, such as docs/bigbox')
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as scratch:
        for view, _, camera in VIEWS:
            for renderer, looks in RENDERERS.items():
                halves = []
                for prototype in PROTOTYPES:
                    frame = capture(args.capture, [f'--world={prototype}', *COMMON, *camera, *looks], pathlib.Path(scratch) / 'frame.png')
                    frame = frame.resize((SIZE[0] // 2, SIZE[1] // 2), Image.Resampling.LANCZOS)
                    caption(frame, f'{prototype.split("-")[-1]}, {renderer.upper()}')
                    halves.append(frame)
                pair = Image.new('RGB', (SIZE[0], SIZE[1] // 2))
                pair.paste(halves[0], (0, 0))
                pair.paste(halves[1], (SIZE[0] // 2, 0))
                path = args.output / f'{view}-{renderer}.jpg'
                pair.save(path, quality=88, subsampling=0, optimize=True, progressive=True)
                print(f'{path.name}: {pair.width}x{pair.height}, {path.stat().st_size} bytes')


if __name__ == '__main__':
    main()
