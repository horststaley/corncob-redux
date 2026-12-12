# Time-of-day skies

Time-of-day skies colour the sky by where the theatre's sun stands. In the
morning and dusk theatres a warm sunrise or sunset glows around the low sun and
along the horizon beneath it, and the sun's disc takes the same warm colour. By
night the stars are faint, most of them grey rather than white, and fade out
towards the horizon. Under a high sun nothing changes.

Only the GPU renderer draws them, and only over [haze](../haze)'s sky
gradient, which they build on: with haze off they change nothing. The CPU
renderer never draws them, and draws exactly as before with them on. Toggle them
in Options and controls, on the **Time-of-day skies (GPU)** row, where they are
saved, or with `--time-of-day-skies on|off`. Like the
[propeller discs and vapour](../prop-vapour), the replacement models, the
aircraft and building shadows and [dust and smoke](../dust-smoke), and unlike
the other modern looks, they start off with either renderer, the GPU's
included, until you turn them on, and Options shows them plainly "Off" rather
than "On (GPU default)": the owner keeps a new look off until it has been seen
on a real graphics card
(card 803). They change only what is drawn:
flight, collisions, enemies, the simulation's random numbers, recordings and
saved missions are the same with them on or off.

**Their own setting.** They could have been part of haze, which already shades
the sky towards the horizon. They have their own row instead, so that haze
keeps the sky it has had since GEN-42, the README's pictures and every
existing capture stay as they were, and a player who likes haze's plain
gradient can keep it.

**Each theatre's own sky.** Nothing is painted: the colours come from the
theatre's data. How low the sun stands decides how warm its sky is: fully warm
at 10 degrees up or lower, none at 30 degrees or higher. The warm colours are
mixed from the theatre's own sun colour, so Dusk's sunset is redder than the
Morning's sunrise. A night sky, one whose sky colour is dark as haze judges
it, is never warmed. The `time_of_day_tones` test prints every theatre's tones.

| Theatre | Sun | Sky |
| --- | ---: | --- |
| Atkinsville (morning) | 13° up, south | sunrise, 0.85 of full warmth |
| Dusk | 8° up, north | sunset, full warmth |
| White Sands, Wasteland | 45° up | unchanged |
| Midnight, Thin | night | fainter stars |
| New Atkinsville | night | faint stars, which its sky had none of |

Other Worlds' copies of the Morning and Dusk theatres warm as those do; its
other days have high suns and stay as they were.

## The stars

The game has one star field: the star bank, 80 points fixed in the world, drawn
one pixel each over the skies of the theatres whose sky has stars (Dusk,
Midnight and Thin), always in white. The GPU renderer draws the same points.
Time-of-day skies add no second field. They change how the bank is drawn:

- Each star keeps one of the three colours of the original space sequence's
  stars, by a hash of its place in the bank: 9 white, 28 light grey and
  43 dark grey. The same star always has the same colour.
- Every night sky shows the bank, so New Atkinsville, whose sky had no stars,
  gains them.
- A star shows only where it is brighter than the sky behind it, and fades out
  over the 10 degrees above the horizon and, in Dusk's sky, under the low sun's
  light. Stars never glow.

The owner's card 609 holds: the stars add no light to the scene and nothing to
see targets by. They are a pixel each, as before, and fainter than before; no
face, object or target is drawn differently.

## How it is drawn

The GPU renderer draws the sky behind each view from haze's 1-D table of sky
colours by the ray's elevation. With time-of-day skies on, the table is built
before the palette's fades and colour cycling, and the sky shader warms each
pixel by its ray's direction: a band along the horizon, strongest beneath the
sun and falling off over about 9 degrees of elevation, and a glow around the
sun, tight near its disc and broad beyond. The mix is made in linear light and
then given the palette's effects, so a fade or colour cycling treats the warm
sky as it does the rest, and a fade to black leaves it black. Below the
horizon, as when the sky shows past the ground's edge, the warmth falls off with
haze's weight at that distance.

The sun disc is the one thing the scene draws without haze; its shading is
scaled per channel towards a mix of the glow's colour and white. Under a high
sun the scale is exactly 1 and the sky is not warmed, so White Sands and the
Wasteland draw byte for byte as with the look off. The night theatres' sun discs
and skies stay as they were too; only their stars change, as above.

The CPU renderer fills the sky from the same 1-D table, interpolated along each
row of pixels. Warming it by the sun's direction would mean 2-D work for every
sky pixel and a second implementation to keep matched with the GPU's, so, like
the [clouds](../clouds), time-of-day skies are left to the GPU renderer.

## Captures

CI's `time-of-day-skies` job captures ten scenes under a low sun or by night
with time-of-day skies off and on at 3840×2160 on the GPU renderer, with the
replacement models, with haze, haze and sun lighting, and every other modern
look on together but the propeller discs and vapour and dust and smoke, which came after this job, as `SCENE-LOOK-off.png`, `SCENE-LOOK-on.png` and a half-size
`SCENE-LOOK-beside.png` with them off on the left; checks that each changes
with haze, and stays as it was without it; checks that four scenes under a high
sun stay as they were with every combination; flies GEN-49's White Sands
landing with them off and on, with haze and with every other look but the propeller discs and vapour and dust and
smoke, and checks
every frame byte-identical; checks that every camera of the other capture jobs,
90 cameras with six stills from the landing among them, draws byte for byte as
the base commit's with them off, with each look alone and all together at
3840×2160 and with none and all of them at 1920×1080, 1366×768 and 640×350, on
the CPU renderer and on the GPU renderer with the original and the replacement
models, or the original models alone while a change redraws the replacement
models; and times frames at 1920×1080 and 3840×2160 looking into Dusk's sunset.
While a change redraws a look on purpose, as GEN-73 redraws the aircraft and
building shadows, that comparison skips the combinations that turn the look on,
but for the monochrome display's unchanged shadows, and its summary counts what
it skipped. Its artifact, `time-of-day-skies`, holds them all.

| Scene | Arguments |
| --- | --- |
| `dusk-sun` | `--world=dusk --flight --cockpit --hold --eye=-4600,-80,120 --at=-4600,4920,820 --seed=7` |
| `morning-sun` | `--world=morning --flight --cockpit --hold --eye=-4600,-80,120 --at=-4600,-5080,1270 --seed=7` |
| `dusk-view` | `--world=dusk --flight --cockpit --hold --eye=-4600,-80,120 --at=-9400,-80,0 --seed=7` |
| `morning-view` | `--world=morning --flight --cockpit --hold --eye=-4600,-80,120 --at=-9400,-80,0 --seed=7` |
| `dusk-away` | `--world=dusk --flight --cockpit --hold --eye=-4600,-80,120 --at=-4600,-5080,420 --seed=7` |
| `dusk-banked` | `--world=dusk --flight --cockpit --hold --eye=-4600,-80,600 --at=-9400,-2000,900 --bank=35 --seed=7` |
| `dusk-airfield` | `--world=dusk --flight --cockpit --hold --eye=-8790,-130,14 --at=-8600,-20,9 --seed=7` |
| `midnight` | `--world=other_worlds/midnight --flight --cockpit --hold --eye=-4600,-80,900 --at=-9400,-80,700 --seed=7` |
| `new-atkinsville` | `--world=other_worlds/newatkin --flight --cockpit --hold --eye=-4600,-80,900 --at=-9400,-80,700 --seed=7` |
| `thin` | `--world=other_worlds/thin --flight --cockpit --hold --eye=-4600,-80,900 --at=-9400,-80,700 --seed=7` |
| `white-sands` | `--world=white_sands --flight --cockpit --hold --eye=-5100,-80,50 --at=-9400,-80,0 --seed=7` |
| `white-sands-horizon` | `--world=white_sands --flight --cockpit --hold --seed=7 --eye=6000,-80,600 --at=-6400,-80,0` |
| `wasteland` | `--world=wasteland --flight --cockpit --hold --eye=-4600,-80,120 --at=-9400,-80,0 --seed=7` |
| `other-worlds` | `--world=other_worlds/exp --flight --cockpit --hold --eye=-4600,-80,120 --at=-9400,-80,0 --seed=7` |

`dusk-sun` is also captured with haze through a fade, through colour cycling and
faded to black.

## Pictures

From the `time-of-day-skies` job's artifact at commit b8490d6 (run
48451025194). Each day pair has time-of-day skies off on the left and on on the
right, each scaled from the 3840×2160 capture to 960×540, with haze and sun
lighting.

**`dusk-sun`**: into Dusk's sunset, the sun 8 degrees up in the north. The sky
turns from pink and violet to a red-orange glow, and the sun's red disc to
peach.

![Into Dusk's setting sun, time-of-day skies off and on](dusk-sun-pair.png)

**`morning-sun`**: into the Morning's sunrise, 13 degrees up in the south. A
golden glow spreads around the yellow disc, which turns pale gold, and warms
the horizon beneath it.

![Into the Morning's rising sun, time-of-day skies off and on](morning-sun-pair.png)

**`dusk-view`**: down the Dusk runway, the sun off to the right. The horizon
warms most on the side nearer the sun.

![Down the Dusk runway with the sun to the right, time-of-day skies off and on](dusk-view-pair.png)

**`morning-view`**: down the Morning runway, the sun off to the left. A faint
warm band along the horizon, strongest on the left.

![Down the Morning runway with the sun to the left, time-of-day skies off and on](morning-view-pair.png)

By night the stars are a pixel each at 3840×2160, so these two show a strip of
the rear-view mirror's sky from `midnight` and `new-atkinsville`, cropped at
full size and enlarged twice, off above and on below. Midnight's white stars
turn mostly dark grey; New Atkinsville's sky, which had none, gains the star
bank's faint stars.

![Midnight's stars in the rear-view mirror, time-of-day skies off above and on below](midnight-mirror-pair.png)

![New Atkinsville's sky in the rear-view mirror, time-of-day skies off above and on below](new-atkinsville-mirror-pair.png)

GEN-49's White Sands landing, five key frames with every other look on but the propeller discs and vapour
and dust and smoke, which came after these pictures. White Sands' sun is 45 degrees up, so every frame is the same with time-of-day skies
off and on; this is both. The tower in them is the replacement before GEN-74
rebuilt it on the original's look.

![Landing key frames with every other look but the propeller discs and vapour and dust and smoke, the same with time-of-day skies off and on](landing-key-frames-all-looks.png)

## Not seen on a graphics card

Like the rest of the GPU renderer, time-of-day skies have been drawn only by
Mesa's software OpenGL (llvmpipe), in CI and in development. Neither how they
look on a real graphics card, how its colour output shows the warm gradients,
nor what they cost there has been seen; the frame times CI records say nothing
about one.
