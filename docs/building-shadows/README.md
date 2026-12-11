# Building shadows

Building shadows let the control tower, the radar's magenta base and dish, the
generator orbs, the mindbender, the platform, the AAA, mortar and saucer sites,
fuel dumps, the tower's doorway and runways raised off the ground cast shadows
from the sun onto the ground and the runways on it, as [aircraft shadows](../aircraft-shadows) do for
aircraft. They look the same: in sixteen colours they are dark grey, or black
on dark ground, and on black a sparse dark-grey stipple, so they show only
faintly on black runways; in full colour they darken the ground's own colour
translucently, with sun lighting shadowed ground keeps only the ambient light,
with haze they fade into it far off, and with smooth edges their outlines blend
into the ground over about a pixel. A tall building's shadow is long: the White
Sands tower, 320 metres tall, lays one as long as itself, 320 metres, under its
45 degree sun, and much longer under Morning's and Dusk's low suns. They fade
out between 8 and 12 kilometres away. There are none at night or with the sun
on the horizon.

They fall only on the ground and the runways lying on it. Flat things, such as
runways, markings and the parts of a building at its foot, cast none. They do
not fall across other buildings, raised platforms or rooftops, aircraft, or
people: each renderer casts shadows by flattening shapes onto the surface they
land on, which suits the flat ground, while darkening an aircraft standing in a
tower's shadow would need the shapes in between tested pixel by pixel, which
neither renderer does. Aircraft, vehicles and people keep their own shadows,
with the aircraft shadows setting; where both fall on the same ground it
darkens once.

Both renderers draw them, the GPU renderer on its replacement models too, so a
replacement such as the radar's curved dish casts its own shape. (The
replacement tower keeps the original block's outline: its roof hatch lies
within the roof's shadow, and its joints, drawn as lines, cast none.) Lines cast
nothing, as for aircraft, so the KLA and vehicle sites, the fences, the
outlined squares of the small-step forcefield and the slalom course's tall Tet
markers, which are drawn only in lines, have no shadow, and the survey markers'
flat squares cast none either, nor their posts, which the original markers draw
as lines. Nor do the portals, rings floating in the air to fly through, or
the forcefield walls, barriers of energy rather than buildings. A generator
orb's wreck, which drops to rest when its objective is won, casts as it falls,
as the orb did, and the burning wreck that a destroyed fuel dump, aircraft,
radar dish or tower leaves where it fell casts too, since it no longer moves.
In the slalom course the barn and the trees cast, while its flying traffic,
saucer sites drawn as aircraft, does not. They change only what is drawn.
Toggle them in Options and controls, where they are saved, or with
`--building-shadows on`. With the CPU renderer they start off; while the GPU
renderer draws, they start on, as every modern look does but
[time-of-day skies](../time-of-day-skies) and the replacement models, unless you
turn them off.

They have been seen only with Mesa's software OpenGL (llvmpipe) in CI: not on
a real graphics card, whose rounding may move a few edge pixels, and whose
frame times would differ.

## Building shadow captures

CI's `building-shadows` job captured these at 1920×1080, at commit 2000a55
(run 48009863234), with `corncob_capture`, once with building shadows off and
once with `--building-shadows`, from exactly the same camera. Each `-pair.png`
puts the two side by side, off on the left, at half size. `-cpu-` is the
original renderer in sixteen colours; `-lit-` the original renderer with
`--haze --sun-lighting --smooth-edges`; `-gpu-` GPU mode with the replacement
models and every other look on but sharp instruments, which draws only the
cockpit panel, and the clouds and time-of-day skies, which came after these
pictures:
`--renderer=gpu --replacement-models=on --runway-detail --haze --sun-lighting --smooth-edges --glow --living-people --aircraft-shadows`.
The replacement models were rebuilt after these pictures on the original's look
(GEN-74), so the `-gpu-` tower is the earlier replacement, with windows, a plant
room and a mast; its shadow keeps the same outline. Every White Sands camera
below starts with
`--world=white_sands --seed=7 --hold --flight`.

| Capture | Camera |
| --- | --- |
| `tower-cpu-pair.png`, `tower-gpu-pair.png` | The tower from 400 m east and 260 m up, its shadow lying 320 m north: `--eye=-6800,320,260 --at=-7209,320,0 --fov=70` |
| `overview-cpu-pair.png`, `overview-lit-pair.png`, `overview-gpu-pair.png` | The airfield from 600 m up, east of it: `--eye=-4600,-80,600 --at=-7200,100,0` |
| `platform-gpu-pair.png` | The platform by the runway: `--eye=-6700,-291,70 --at=-6770,-221,25 --fov=60` |
| `radar-lit-pair.png` | The radar's dish and magenta base, close: `--eye=-5780,100,90 --at=-5898,220,0 --fov=60` |
| `orb-gpu-pair.png` | A generator orb, the shadow of its base beside it: `--eye=860,-70,120 --at=526.6,264.1,70 --fov=60` |
| `final-lit-pair.png` | GEN-21's short final from the cockpit, the tower's shadow on the far desert: `--cockpit --eye=-5100,-80,50 --at=-9400,-80,0` |
| `landing-chase-gpu-pair.png` | [GEN-49's White Sands landing](../capture.md#frame-sequences-and-the-white-sands-landing) from the chase camera, 26 s in, the tower's shadow beyond it: `--scene=white-sands-landing --chase --advance=26` |
| `landing-key-frames-cpu.png`, `landing-key-frames-gpu.png` | The landing from the cockpit at 0, 12, 20 and 28 s, off above on, in sixteen colours and in GPU mode: `--scene=white-sands-landing --advance=T` |

The job also captured the radar, platform, orb, final and overview cameras, the
Morning and Dusk airfields (`--cockpit --eye=-8790,-130,14 --at=-8600,-20,9`),
and each landing frame in all three ways, all of which the look changed, and
the overview at night on Midnight, which it left unchanged in all three.

With building shadows off, 180 CPU and 54 GPU captures, 18 cameras including
the landing's, with 10 combinations of looks on the original renderer and 3 on
the GPU renderer, were byte-identical to the base commit's. With them on, 60
captures came out the same on 1, 2, 3, 4, 8 and all of the runner's threads.

## Frame times

Median of three alternating rounds of 60 frames each on CI's 4-core runner. The
original renderer draws in sixteen colours with its default threads; the GPU
renderer draws in GPU mode as above, with llvmpipe on the same processor, so
its times say nothing about a real graphics card.

| Camera | Size | Renderer | Off | On | Difference |
| --- | --- | --- | ---: | ---: | ---: |
| Short final | 1920×1080 | CPU | 1.64 ms | 1.69 ms | +0.05 ms (+3.0%) |
| Short final | 1920×1080 | GPU | 208.87 ms | 213.03 ms | +4.17 ms (+2.0%) |
| Short final | 3840×2160 | CPU | 5.17 ms | 5.43 ms | +0.27 ms (+5.1%) |
| Short final | 3840×2160 | GPU | 918.17 ms | 932.29 ms | +14.12 ms (+1.5%) |
| Overview | 1920×1080 | CPU | 1.12 ms | 1.18 ms | +0.06 ms (+5.5%) |
| Overview | 1920×1080 | GPU | 212.01 ms | 204.59 ms | −7.42 ms (−3.5%) |
| Overview | 3840×2160 | CPU | 3.96 ms | 4.11 ms | +0.15 ms (+3.9%) |
| Overview | 3840×2160 | GPU | 1048.38 ms | 1142.63 ms | +94.24 ms (+9.0%) |

The GPU's overview at 1920×1080 is within the runner's noise.
