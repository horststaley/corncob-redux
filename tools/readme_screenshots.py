#!/usr/bin/env python3
"""Capture the README's screenshots with corncob_capture, from the fixed scenes that docs/readme/README.md lists."""

import argparse
import pathlib
import subprocess
import sys
import tempfile

from PIL import Image

# Every picture is captured at 4K and scaled down: the hero to 1920x1080, each half of a pair to 960x540.
SIZE = (3840, 2160)
# The original look: the CPU renderer in sixteen colours, every modern look off.
ORIGINAL = ['--renderer=cpu']
# GPU mode with every modern look on but building shadows, the clouds, time-of-day skies, the propeller discs and
# vapour, dust and smoke, and the ground texture, which the README's pictures leave off so that they stay as they were,
# and the replacement models.
MODERN = ['--renderer=gpu', '--replacement-models=on', '--runway-detail', '--haze', '--sun-lighting', '--smooth-edges', '--glow',
          '--living-people', '--aircraft-shadows', '--sharp-instruments']

# The hero, in GPU mode: an aircraft banking low over the White Sands runway past the control tower, its shadow on the runway.
HERO = ['--world=white_sands', '--seed=7', '--hold', '--flight', '--external', '--pilot=-7100,-80,40', '--attitude=180,0,-20',
        '--eye=-6950,-260,60', '--at=-7150,-60,40', '--fov=50']

# Each pair: the original look on the left and GPU mode on the right, from the same scene; crop names the part of the frame shown.
PAIRS = [
    # The Dusk airfield's parked aircraft and control tower, 14 m up.
    ('haze-sun-lighting', ['--world=dusk', '--seed=7', '--hold', '--flight', '--eye=-8790,-130,14', '--at=-8600,-20,9'], None),
    # Cannon and missiles hitting a Midnight runway at night, among the countryside's lights.
    ('glow', ['--world=other_worlds/midnight', '--seed=7', '--hold', '--flight', '--eye=-8000,-80,60', '--at=-8600,-80,0', '--fire=both',
              '--advance=1.5'], None),
    # GEN-49's White Sands landing from the chase camera, 26 s in, low over the runway.
    ('aircraft-shadows', ['--scene=white-sands-landing', '--chase', '--advance=26'], None),
    # The pilot running up to a White Sands crew member, who turns and gestures.
    ('living-people', ['--world=white_sands', '--seed=7', '--pilot=-5760,-75,7.2', '--attitude=0,0,0', '--walk', '--advance=0.25', '--chase'],
     None),
    # The White Sands control tower.
    ('replacement-models', ['--world=white_sands', '--seed=7', '--hold', '--flight', '--eye=-6900,-280,110', '--at=-7209,160,165', '--fov=70'],
     None),
    # The cockpit's left gauges, 12 s into the landing, with the needles moving.
    ('sharp-instruments', ['--scene=white-sands-landing', '--advance=12'], 'gauges'),
]


def crop_box(crop):
    """The part of a 4K frame a picture shows: all of it, or the cockpit panel's left gauges."""
    if crop is None:
        return (0, 0) + SIZE
    # The 640x350 panel is enlarged by the largest whole number that fits and centred on the frame's bottom edge.
    scale = min(SIZE[0] // 640, SIZE[1] // 350)
    left = (SIZE[0] - 640 * scale) // 2
    top = SIZE[1] - 350 * scale
    return (left + 5 * scale, top + 205 * scale, left + 205 * scale, top + 345 * scale)


def capture(tool, arguments, output):
    subprocess.run([tool, *arguments, f'--size={SIZE[0]}x{SIZE[1]}', f'--output={output}'], check=True, stdout=subprocess.DEVNULL)
    return Image.open(output).convert('RGB')


def shrink(image, crop):
    """A whole frame at a quarter of its width, beside its pair; the gauges at half, so their pixels still show."""
    image = image.crop(crop_box(crop))
    factor = 4 if crop is None else 2
    return image.resize((image.width // factor, image.height // factor), Image.Resampling.LANCZOS)


def save(image, path):
    # Full chroma keeps thin coloured lines and the sixteen-colour stipple clean.
    image.save(path, quality=88, subsampling=0, optimize=True, progressive=True)
    print(f'{path.name}: {image.width}x{image.height}, {path.stat().st_size} bytes')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('capture', help='the corncob_capture executable')
    parser.add_argument('output', type=pathlib.Path, help='the folder the JPEGs go in, such as docs/readme')
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as scratch:
        frame = pathlib.Path(scratch) / 'frame.png'
        hero = capture(args.capture, HERO + MODERN, frame)
        save(hero.resize((hero.width // 2, hero.height // 2), Image.Resampling.LANCZOS), args.output / 'hero.jpg')
        for name, scene, crop in PAIRS:
            original = shrink(capture(args.capture, scene + ORIGINAL, frame), crop)
            modern = shrink(capture(args.capture, scene + MODERN, frame), crop)
            gap = 8
            pair = Image.new('RGB', (original.width * 2 + gap, original.height), 'white')
            pair.paste(original, (0, 0))
            pair.paste(modern, (original.width + gap, 0))
            save(pair, args.output / f'{name}.jpg')
    total = sum(path.stat().st_size for path in args.output.glob('*.jpg'))
    print(f'total: {total} bytes')
    return 0


if __name__ == '__main__':
    sys.exit(main())
