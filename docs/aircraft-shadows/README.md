# Aircraft shadow captures

CI's `aircraft-shadows` job captured these at 3840×2160, at commit a3c1661, with
`corncob_capture`, once with shadows off and once with `--aircraft-shadows`,
from exactly the same camera. Each `-pair.png` puts the two side by side, off on
the left, scaled down; the mirror pair is cropped to the rear-view mirror.

| Capture | Arguments |
| --- | --- |
| `runway` | `--world=white_sands --seed=7 --hold --flight --external --pilot=-5600,-80,7.2 --attitude=180,0,0 --eye=-5560,-120,12 --at=-5600,-70,0` |
| `low-pass` | `--world=white_sands --seed=7 --hold --flight --external --pilot=-6300,-80,15 --attitude=180,0,0 --eye=-6230,-150,22 --at=-6300,-60,0` |
| `landing` | `--world=white_sands --seed=7 --hold --flight --chase --pilot=-5800,-80,10 --attitude=180,-3,0` |
| `high` | `--world=white_sands --seed=7 --hold --flight --external --pilot=-2000,-80,300 --attitude=180,0,0 --eye=-2000,-250,330 --at=-2000,-80,250` |
| `mirror` | `--world=morning --seed=7 --hold --flight --cockpit --pilot=-8580,-50,9 --attitude=0,0,0` |
| `low-pass-haze` | `low-pass`'s arguments with `--haze`: the full-colour view, where shadows darken the ground's own colour |

The high aircraft, 300 metres up, casts no shadow: its two captures are identical.
