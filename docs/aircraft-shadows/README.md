# Aircraft shadows

Aircraft shadows flatten aircraft, ground vehicles and people on foot, you
among them, onto the ground, runway or platform below, along the theatre's
sunlight. Scenery in front hides them, and they fade with height, to nothing
150 metres up, so they show how high you are and when you will touch down.
They are flat and hard-edged, as everything in the original's world is: each
shows whatever it falls on in a darker shade of its own colour, keeping about
three fifths of its light, so the cream desert turns khaki, green grass olive
and a white runway marking grey, while black, with no darker shade, lifts
faintly towards dark grey, so they show only faintly on black runways. They
look the same in sixteen colours as in full colour, with either renderer, with
no dither or see-through grey; as an aircraft climbs its shadow turns a
lighter shade, solidly. With haze on they fade into it far off, and with
smooth edges their outlines blend into the ground over about a pixel, as every
other edge does. With living people on,
people cast the shadows of their moving figures. There are none at night or
with the sun on the horizon. Both renderers draw them, the GPU renderer on
its replacement models too. They change only what is drawn. They start off
with either renderer; toggle them in Options and controls, where they are
saved, or with `--aircraft-shadows on`. (The monochrome display, with no
shades, dithers them in black, as before.)

## Aircraft shadow captures

CI's `aircraft-shadows` job captured these at 3840×2160, at commit 20adcfc (run 48557451127), with
`corncob_capture`, once with shadows off and once with `--aircraft-shadows`,
from exactly the same camera. Each `-pair.png` puts the two side by side, off on
the left, scaled down; the mirror pair is cropped to the rear-view mirror, and
`low-pass-smooth-detail-pair.png` shows the smooth shadow's tail at twice its
4K size, pixel for pixel, so its outline's blending shows.

| Capture | Arguments |
| --- | --- |
| `runway` | `--world=white_sands --seed=7 --hold --flight --external --pilot=-5600,-80,7.2 --attitude=180,0,0 --eye=-5560,-120,12 --at=-5600,-70,0` |
| `low-pass` | `--world=white_sands --seed=7 --hold --flight --external --pilot=-6300,-80,15 --attitude=180,0,0 --eye=-6230,-150,22 --at=-6300,-60,0` |
| `landing` | `--world=white_sands --seed=7 --hold --flight --chase --pilot=-5800,-80,10 --attitude=180,-3,0` |
| `high` | `--world=white_sands --seed=7 --hold --flight --external --pilot=-2000,-80,300 --attitude=180,0,0 --eye=-2000,-250,330 --at=-2000,-80,250` |
| `mirror` | `--world=morning --seed=7 --hold --flight --cockpit --pilot=-8580,-50,9 --attitude=0,0,0` |
| `low-pass-haze` | `low-pass`'s arguments with `--haze`: the full-colour view, where shadows show the same shade as in sixteen colours |
| `low-pass-lit` | `low-pass`'s arguments with `--haze --sun-lighting`: the lit ground under a shadow takes the same shade of its colour |
| `low-pass-smooth` | `low-pass`'s arguments with `--haze --sun-lighting --smooth-edges`: the shadow's outline blends over a pixel |
| `low-pass-no-haze` | `low-pass`'s arguments with `--sun-lighting --smooth-edges`: full colour without haze, shaded alike |
| `walk-living` | `--world=white_sands --seed=7 --pilot=-5600,-60,7.2 --attitude=180,0,0 --walk --advance=0.5 --chase --living-people --haze --sun-lighting`: people cast their figures' shadows |

The high aircraft, 300 metres up, casts no shadow: its two captures are identical.

With aircraft shadows off, 192 captures in four theatres, in sixteen colours,
four full-colour looks and with living people, were byte-identical to the base
commit's; with them on, 600 came out the same on 1, 2, 3, 4, 8 and all of the
runner's threads.

## Frame times

The `landing` camera at 3840×2160, the original renderer with its default
threads on CI's 4-core runner, median of five alternating rounds of 100 frames:

| | Mean | p50 | p90 | p99 |
| --- | ---: | ---: | ---: | ---: |
| Off | 13.06 ms | 12.97 ms | 13.48 ms | 16.75 ms |
| On | 14.27 ms | 14.14 ms | 14.93 ms | 15.73 ms |
| Difference | +1.21 ms (+9.3%) | +1.18 ms (+9.1%) | +1.45 ms (+10.8%) | −1.02 ms (−6.1%) |

The p99, lower with shadows on, is within the runner's noise.
