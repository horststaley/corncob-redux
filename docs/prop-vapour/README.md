# Propellers and vapour

Your aircraft's propeller shows as a translucent, blurred disc, ringed by its
blades' yellow tips, and in hard, high-g turns faint vapour streams from its
wingtips and fades within a second and a half. Only the GPU renderer draws
them; the CPU renderer never does, and draws exactly as before with them on.
Toggle them in Options and controls, on the **Propellers and vapour (GPU)** row,
where they are saved, or with `--prop-vapour on|off`. Like
[time-of-day skies](../time-of-day-skies), the replacement models, the
aircraft and building shadows and the [ground texture](../ground-texture), and
unlike
the other modern looks,
they start off with either renderer, the GPU's too, until you turn them on, and Options shows them as plain "Off" until then: they have not yet been
seen on a real graphics card. They change only what is
drawn: flight, collisions, enemies, the simulation's random numbers,
recordings and saved missions are the same with them on or off.

**Where they show.** They belong to the aircraft you fly, by remote control
from the ground too, and show wherever it is drawn: from the F7 chase camera,
or from outside it. From its own cockpit
nothing changes, as the original draws no aircraft around you there. Other
aircraft, parked or flying, keep their look.

**The propeller.** The disc spins up with the throttle as the cockpit's own
propeller does: none at throttle 10 or below, a faint blur at idle and low
throttle, its full blur flat out. It is thinner towards the spinner and soft at its rim. The experimental
aircraft, a jet, has none.

**Vapour.** It forms when the aircraft pulls more than about three and a half
times its world's gravity, and is full by six: a hard pull from a steep bank
draws it, level flight and gentle turns do not. Each wingtip leaves a pale
ribbon behind it that widens and fades away within a second and a half. In
the experimental aircraft, which feels four times the gravity, the same
multiple of its own gravity draws it.

**Night stays dark.** At night, as Midnight's sky decides it, the vapour is
dimmer and fainter, close to the night sky's own colour, and the disc darker,
so nothing lights up the dark; neither glows. With haze on they fade into the
haze with distance as faces do, and they are shown through the palette's fades
and colour cycling. They fade out between 3 and 5 kilometres from the eye.

**The same every time.** Both come from what the frames drawn show, not from
the simulation: the disc from the throttle, and the vapour from the path the
aircraft flew through the frames drawn, by the session's game clock: each frame
measures it from the latest earlier frame at least a tenth of a second before
it, and the latest at least a tenth of a second before that one, each less a
millisecond's slack for the clock's 0.86 ms ticks. The same frames of the same
flight draw the same vapour on any machine, and nothing drawn feeds back into
the flight. At frame rates whose frames fall on each tenth of a second, such as
30 and 60 a second, the vapour is the same. At others the frames used lie a
different time apart, up to nearly a whole frame more than a tenth of a second,
or with the slack up to a millisecond less, so when vapour forms and how strong
it is vary with the frame rate: at 12 frames a second the load is measured over
a sixth of a second, and at 2 over half a second, needing a second of frames
first. Frames more than half a second apart, beyond the same millisecond's
slack, start the path again each time, so below two frames a second no vapour
forms.

## How it is drawn

The scene keeps the flown aircraft's last 1.7 seconds of path, by the session's
game clock, as the frames give it: its position, its wingtip positions and the
load it pulled, from the second difference of its positions a tenth of a second
apart, along its own up axis at the middle one, against its world's gravity. A
frame of another aircraft, one earlier than the last, more than half a second
after it, the aircraft moving faster than 3 kilometres a second, or, at the
same moment, moving more than 3 metres or turning starts the path again, as
after loading a mission, a mission jump made with the clock stopped or a replay
jump;
a frame drawn again at the same moment and place adds nothing. Frames of the
map, or with the player out of the aircraft, leave the path as it is. With the
look off, or with the CPU renderer, it keeps nothing.

Each frame it hands the GPU renderer translucent triangles in camera space:
the disc as a square across the propeller's arc, in front of the cowling, which
the renderer rounds; and a ribbon facing the eye through each wingtip's path.
After each view is drawn, and after its clouds, they blend over it, hidden by
anything drawn nearer. They veil the glow behind them, and, as clouds do, keep
in each pixel's alpha how much of what lies behind them shows, so the aircraft
shadows cast afterwards darken them only that much. They are drawn after the
clouds, so inside a cloud at chase distance its few percent of fog over them is
not drawn.

## Captures

CI's `prop-vapour` job captures ten scenes with the look off and on at
3840×2160 on the GPU renderer, with the replacement models, in the original
colours, with haze and sun lighting, and with every other modern look on
together but time-of-day skies and the ground texture, which came after this job, as `SCENE-LOOK-off.png`, `SCENE-LOOK-on.png` and a half-size
`SCENE-LOOK-beside.png` with the look off on the left. The `pull` scenes are
sequences of 45 frames, 1.5 seconds, of which the last is kept. It checks that
the CPU renderer draws each the same with the look on, that the same frames draw
the same vapour, and that the cockpit is the same with it on. It flies GEN-49's
White Sands landing with the look off and on from the cockpit, where every frame
is the same, and from the chase camera, side by side, as video and key frames,
in the original colours and with every other look but time-of-day skies and the
ground texture. It
checks that every camera of the capture jobs before time-of-day skies draws byte
for byte as the base commit's with the look off, with each of their looks alone
and all together at 3840×2160 and with none and
all of them at 1920×1080, 1366×768 and 640×350, on the CPU renderer and on the
GPU renderer with the original and the replacement models, or the original
models alone while a change redraws the replacement models. While a change
redraws a look on purpose, as GEN-73 redraws the aircraft and building shadows,
that comparison skips the combinations that turn the look on, but for the
monochrome display's unchanged shadows, and its summary counts what it skipped.
And it times frames
of the chase still and the pull at 1920×1080 and 3840×2160. Its artifact,
`prop-vapour`, holds them all.

| Scene | Arguments |
| --- | --- |
| `chase` | `--world=white_sands --flight --chase --advance=1 --seed=7` |
| `chase-morning` | `--world=morning --flight --chase --advance=1 --seed=7` |
| `chase-dusk` | `--world=dusk --flight --chase --advance=1 --seed=7` |
| `chase-night` | `--world=other_worlds/midnight --flight --chase --advance=1 --seed=7` |
| `outside` | `--world=white_sands --flight --hold --pilot=-7700,-80,40 --attitude=180,0,0 --external --eye=-7655,-125,52 --at=-7700,-80,40 --fov=60 --seed=7` |
| `low-pass` | `--world=white_sands --flight --hold --pilot=-6300,-80,15 --attitude=180,0,0 --external --eye=-6230,-150,22 --at=-6300,-60,0 --seed=7` |
| `pull` | `--world=white_sands --flight --chase --pilot=-3000,-80,600 --attitude=180,0,-80 --speed=9000 --stick=0,512 --seed=7 --frames=45` |
| `pull-dusk` | `pull`'s with `--world=dusk` |
| `pull-night` | `pull`'s with `--world=other_worlds/midnight` |
| `pull-experimental` | `pull`'s with `--experimental` |

The checks in `tests/prop_vapour_checks.cpp` print the loads a level flight
and a full pull from an 80 degree bank measure, at 30 and 60 frames a second,
and how many pixels the disc and a second's vapour change.

## Pictures

Each picture has the look off on the left and on on the right, at half the size
CI captured them, with haze and sun lighting and the replacement models, from
the `prop-vapour` job's artifact at commit 9bb9629 (run 48439533820). Their
replacement models are those before GEN-74 rebuilt them on the original's look.

**`chase`**: the F7 chase camera a second into a flight over White Sands, the
disc ringed by its blades' tips.

![The chase camera over White Sands, the look off and on](chase-pair.png)

**`outside`**: the aircraft from beside its nose.

![The aircraft from outside, the look off and on](outside-pair.png)

**`pull`**: the last of 45 frames of a full pull from an 80 degree bank, vapour
curving away behind both wingtips.

![A hard pull, the look off and on](pull-pair.png)

**`pull-night`**: the same pull over Midnight, the vapour and disc kept dark.

![A hard pull at night, the look off and on](pull-night-pair.png)

GEN-49's White Sands landing from the chase camera, five key frames, the look
off above and on below, with every other look on but time-of-day skies and the
ground texture. The scripted pilot flies the
approach at low throttle and closes it for the flare, so the disc shows faintly
in the first two frames and not after; no turn on the approach is hard enough
for vapour.

![Landing key frames from the chase camera, the look off above, on below](landing-key-frames-all-looks.png)

## Not seen on a graphics card

Like the rest of the GPU renderer, the propeller discs and vapour have been
drawn only by Mesa's software OpenGL (llvmpipe), in CI and in development.
Neither how they look on a real graphics card nor what they cost there has been
seen; the frame times CI records say nothing about one.
