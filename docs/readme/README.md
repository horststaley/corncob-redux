# README screenshots

The pictures at the top of [the README](../../README.md), captured with
[the screenshot tool](../capture.md) from fixed scenes, so that they can be
made again at any time. Each is captured at 3840×2160 and scaled down: the hero
to 1920×1080, and each half of a pair to 960×540, but for the gauges, which are
cropped from the 4K frame and halved so that their pixels still show. They are
JPEGs at quality 88 with full colour resolution, under 5 MB in all.

Every pair shows the original look on the left, the CPU renderer with every
modern look off (`--renderer=cpu`), and on the right GPU mode with the
replacement models and every look on but building shadows, the clouds,
time-of-day skies, the propeller discs and vapour, dust and smoke and the ground
texture, which came after these pictures:

```text
--renderer=gpu --replacement-models=on --runway-detail --haze --sun-lighting --smooth-edges --glow
--living-people --aircraft-shadows --sharp-instruments
```

| Picture | Scene |
| --- | --- |
| `hero.jpg`, GPU mode only | An aircraft banking low over the White Sands runway past the control tower, its shadow on the runway: `--world=white_sands --seed=7 --hold --flight --external --pilot=-7100,-80,40 --attitude=180,0,-20 --eye=-6950,-260,60 --at=-7150,-60,40 --fov=50` |
| `haze-sun-lighting.jpg` | The Dusk airfield's parked aircraft and control tower, 14 m up: `--world=dusk --seed=7 --hold --flight --eye=-8790,-130,14 --at=-8600,-20,9` |
| `glow.jpg` | Cannon and missiles hitting a Midnight runway at night, among the countryside's lights: `--world=other_worlds/midnight --seed=7 --hold --flight --eye=-8000,-80,60 --at=-8600,-80,0 --fire=both --advance=1.5` |
| `aircraft-shadows.jpg` | [The White Sands landing](../capture.md#frame-sequences-and-the-white-sands-landing) from the chase camera, 26 s in, low over the runway: `--scene=white-sands-landing --chase --advance=26` |
| `living-people.jpg` | The pilot running up to a White Sands crew member, who turns and gestures: `--world=white_sands --seed=7 --pilot=-5760,-75,7.2 --attitude=0,0,0 --walk --advance=0.25 --chase` |
| `replacement-models.jpg` | The White Sands control tower: `--world=white_sands --seed=7 --hold --flight --eye=-6900,-280,110 --at=-7209,160,165 --fov=70` |
| `sharp-instruments.jpg` | The cockpit panel's left gauges, 12 s into the White Sands landing with the needles moving: `--scene=white-sands-landing --advance=12` |

[tools/readme_screenshots.py](../../tools/readme_screenshots.py) holds these
scenes and makes the pictures. CI's `readme-screenshots` job, in
[the build workflow](../../.github/workflows/build.yml), runs it on every
change to the code, uploads the pictures as the `readme-screenshots` artifact
and says in its summary whether each matches the one here. To update them,
copy that artifact's pictures here, or run the script with a screenshot tool
built with the GPU renderer:

```sh
python3 tools/readme_screenshots.py build-rel/corncob_capture docs/readme
```

The script needs Pillow (`python3-pil`). CI draws the GPU renderer's half with
Mesa's software OpenGL (llvmpipe), with `LIBGL_ALWAYS_SOFTWARE=true`; another
OpenGL driver may round a few edge pixels differently.
