# Ground texture

The ground texture gives the flat ground a subtle texture in place of a flat
colour: broad patches of warmer and cooler colour, mottling within them, a fine
grain, and soft undulation in its shade, fading with distance. Near the ground,
on a low pass or on final, the grain streams past and the patches grow as you
descend, so that height and speed read better. Only the GPU renderer draws it;
the CPU renderer never does, and draws exactly as before with it on. Toggle it
in Options and controls, on the **Ground texture (GPU)** row, where it is saved,
or with `--ground-texture on|off`. Unlike the other modern looks but
[time-of-day skies](../time-of-day-skies), the
[propeller discs and vapour](../prop-vapour), the replacement models and the two
shadows it starts off
while the GPU renderer draws as well as with the CPU renderer, and Options shows
it plain "Off" rather than "On (GPU default)": it has not yet been seen on a
graphics card, and its default will be chosen once it has. It changes only what is drawn: the ground
stays flat for flight and collisions, and flight, enemies, the simulation's
random numbers and saved missions are the same with it on or off.

**Each theatre's own ground.** The texture keeps the theatre's ground colour
and only varies it a little either way. Which texture a theatre takes comes from
that colour, not from art:

| Ground | Theatres | Texture |
| --- | --- | --- |
| Pale and warm: sand | White Sands | Faint warm and cool drifts, fine grain, ripples lying across the theatre's wind, about 3 metres apart, in patches, and low dunes in the shade. |
| As green as red and half again as green as blue: grass | Atkinsville, Dusk; Milk Runs, Flatland, Thin and the practice theatres | Lusher and drier patches, tufts and a gentle roll. |
| Any other: earth and rock | Wasteland; Quari, Iceworld, Tundra, New Atkinsville and Exp | Blotchy earth and stones and a gentle roll. |
| Too dark to show one | Midnight | None: night stays dark. |

The Other Worlds campaign's own copies of the four Earth theatres take the same
textures as those. The `ground_texture_kinds` test prints the texture of every
theatre's ground, the Other Worlds and practice theatres included.

**Kept as it was.** The ground dots, the original speed cue, are drawn over the
texture as before, and where they fall has nothing to do with it. Runways,
buildings, vehicles, aircraft and everything else drawn on the ground are
unchanged; so is the sky. Aircraft and building shadows darken the textured
ground as they darken the plain one.

**Sun lighting and haze.** With sun lighting on, the undulation takes the
theatre's sunlight, or moonlight by night, lit on the slopes facing it; without
it a soft white light from the same sun. Either way level ground keeps its
colour, so the texture only shades it lighter and darker; by night, as on New
Atkinsville, it only shades it darker, so that night stays dark. With haze on,
the texture fades into the haze with distance as the ground does, and with
[time-of-day skies](../time-of-day-skies) also on, a low sun's warmth in that
haze warms the texture as it warms the ground. A fade to
black or colour cycling shows it as it shows the ground: the texture varies the
ground's own colour before them, and they show the result, as they show every
lit face. So by night it darkens the ground's own colour, and colour cycling,
which can show a darker colour as a brighter one, shows the texture as it shows
a face in shade.

**The same ground every time.** The texture is fixed to the world: the same
place always looks the same, on any machine, and it slides past as you fly, with
no seams, not even where the world's positions wrap, 21,475 kilometres from its
origin.

## How it is drawn

The GPU renderer fills the ground below the horizon in one pass over each view,
the rear-view mirror's too. With the texture on, each ground pixel's ray is
followed down to the flat ground, and the point it meets, in metres from the
world's origin, picks the texture there: smooth value noise on square lattices
from 328 metres down to 32 centimetres, each a power of two of 1.28 metres,
whose points are hashed from their whole-number places in the world, wrapped as
the world's 2^32 centimetres wrap, and the eye is placed within its own block of
1.31 kilometres, so that far out in a theatre the texture is as steady as at its
middle. A whole number of ripples spans the world along each axis, so they wrap
with it too. Each lattice fades out as its cells shrink under the pixel, between
five pixels and two across, measured between the pixel's width on the ground
and its length along a slanting ray, so that fine detail shows close by and far
ground calms down rather than shimmering; all of it fades out between 12 and 20
kilometres. The undulation is the slope of a low noise field from 164 to 20
metres, lit as a face is. The colour each pixel takes is the ground's colour
before the palette's effects scaled by the texture, as much of it as shows
through haze, warmed as time-of-day skies warm the ground, and shown through
the effects, so that where the texture has faded out the ground is drawn
exactly as without it.

## Captures

CI's `ground-texture` job captures thirteen scenes with the texture off and on
at 3840×2160 on the GPU renderer, with the replacement models, in the original
colours, with haze, sun lighting, both, and every other modern look on together,
as `SCENE-LOOK-off.png`, `SCENE-LOOK-on.png` and a half-size
`SCENE-LOOK-beside.png` with the texture off on the left; flies GEN-49's White
Sands landing with it off and on, side by side, as video and key frames, in the
original colours and with every other look; checks that every camera of the
other capture jobs draws byte for byte as the base commit's with the texture
off, with each look alone and all together at 3840×2160 and with none and all of
them at 1920×1080, 1366×768 and 640×350, and the propeller and vapour job's
pulls, 45 frames each, with none and all of them at 1920×1080, on the CPU
renderer and on the GPU renderer with the original and the replacement models,
or the original models alone while a change redraws the replacement models (the
monochrome display on the CPU, which alone draws it); and times frames at 1920×1080 and 3840×2160.
While a change redraws a look on purpose, as GEN-73 redraws the aircraft and
building shadows, that comparison skips the combinations that turn the look on,
but for the monochrome display's unchanged shadows, and its summary counts what
it skipped. Its artifact, `ground-texture`, holds them all.

| Scene | Arguments |
| --- | --- |
| `final` | `--world=white_sands --flight --cockpit --hold --eye=-5100,-80,50 --at=-9400,-80,0 --seed=7` |
| `low-pass` | `--world=white_sands --flight --hold --pilot=-6300,-80,15 --attitude=180,0,0 --external --eye=-6230,-150,22 --at=-6300,-60,0 --seed=7` |
| `flare` | `--world=white_sands --flight --cockpit --hold --seed=7 --eye=-6000,-80,8 --at=-9400,-80,4` |
| `rollout` | `--world=white_sands --flight --cockpit --hold --seed=7 --eye=-6600,-80,2.5 --at=-9400,-80,2` |
| `altitude` | `--world=white_sands --flight --cockpit --hold --seed=7 --eye=-1500,-80,800 --at=-6400,-80,0` |
| `horizon` | `--world=white_sands --flight --cockpit --hold --seed=7 --eye=6000,-80,600 --at=-6400,-80,0` |
| `high` | `--world=white_sands --flight --cockpit --hold --seed=7 --eye=-1500,-80,3000 --at=-6400,-80,0` |
| `banked` | `--world=white_sands --flight --cockpit --hold --seed=7 --eye=-2500,-400,300 --at=-6400,-80,0 --bank=20` |
| `day` | `--world=morning --flight --cockpit --hold --eye=-4600,-80,120 --at=-9400,-80,0 --seed=7` |
| `dusk` | `--world=dusk --flight --cockpit --hold --eye=-4600,-80,120 --at=-9400,-80,0 --seed=7` |
| `wasteland` | `--world=wasteland --flight --cockpit --hold --eye=-4600,-80,120 --at=-9400,-80,0 --seed=7` |
| `other-worlds` | `--world=other_worlds/exp --flight --cockpit --hold --eye=-4600,-80,120 --at=-9400,-80,0 --seed=7` |
| `night` | `--world=other_worlds/midnight --flight --cockpit --hold --eye=-4600,-80,120 --at=-9400,-80,0 --seed=7` |

`night` is checked to stay the same with the texture on: Midnight's ground is
too dark to take one.

In CI every capture compared with the base drew byte for byte as the base's
with the texture off; the job's `unchanged.md` counts them. On Mesa's software
OpenGL, with no graphics card, the texture added 24 to 26 ms a frame at
1920×1080 and 103 to 112 ms at 3840×2160 on short final, the time of the
software rasteriser filling every ground pixel; the job's `timing.md` has the
figures.

The pictures below are from that job, half size, the texture off on the left
and on on the right, but for the first, which is full size.

**`low-pass`**, original colours, full size: the sand just below a low pass,
its drifts and grain lying across the wind, the ground dots where they were.

![The sand below a low pass at full size, the ground texture off and on](low-pass-detail-pair.png)

**`final`**, original colours: short final into White Sands.

![Short final into White Sands, the ground texture off and on](final-pair.png)

**`low-pass`**, haze and sun lighting: the whole low pass, from outside.

![A low pass over White Sands, the ground texture off and on](low-pass-pair.png)

**`flare`**, original colours: 8 metres over the runway.

![The flare over the White Sands runway, the ground texture off and on](flare-pair.png)

**`altitude`**, haze and sun lighting: from 800 metres, where the broad patches
show and the fine grain has faded out.

![White Sands from 800 metres, the ground texture off and on](altitude-pair.png)

**`day`**, sun lighting: Atkinsville's grass.

![Atkinsville, the ground texture off and on](day-pair.png)

**`dusk`**, haze and sun lighting: Dusk's grass.

![Dusk, the ground texture off and on](dusk-pair.png)

**`wasteland`**, haze and sun lighting: Wasteland's earth.

![Wasteland, the ground texture off and on](wasteland-pair.png)

**`other-worlds`**, original colours: Exp's earth.

![Exp, the ground texture off and on](other-worlds-pair.png)

**`night`**, original colours: Midnight, unchanged.

![Midnight, the ground texture off and on](night-pair.png)

GEN-49's White Sands landing, five key frames, the texture off above and on
below, in the original colours and with every other look on:

![Landing key frames in the original colours, the ground texture off above, on below](landing-key-frames-plain.png)

![Landing key frames with every other look, the ground texture off above, on below](landing-key-frames-all-looks.png)

## Not seen on a graphics card

Like the rest of the GPU renderer, the ground texture has been drawn only by
Mesa's software OpenGL (llvmpipe), in CI and in development. Neither how it
looks on a real graphics card nor what it costs there has been seen; the frame
times CI records say nothing about one.
