# Clouds

Clouds are a sparse layer of soft cumulus, 1 to 1.5 kilometres up, with clear
sky between them, drifting slowly with the wind. Only the GPU renderer draws
them; the CPU renderer never does, and draws exactly as before with them on.
Toggle them in Options and controls, on the **Clouds (GPU)** row, where they are
saved, or with `--clouds on|off`. Like every modern look but
[time-of-day skies](../time-of-day-skies), the propeller discs and vapour, the replacement models, the two shadows and [dust and smoke](../dust-smoke), they start on while the GPU renderer draws, unless you turned them off, and stay off with the CPU
renderer unless you turned them on. They change only what is drawn: flight,
collisions, enemies, the simulation's random numbers and saved missions are the
same with them on or off.

Each cloud is a few rounded puffs on a flat grey base, whiter towards its top,
with soft, broken edges. You see them from below, beside and above them; from
above they cover the ground below. Flying into one fogs the whole view until
you come out of it. Distant clouds fade out about 32 to 45 kilometres away; with
a draw distance set in Options they fade out by it instead, over the same
share of it, beginning at about seven tenths of it.

**Keep targets clear.** A cloud thins to clear in front of any building,
vehicle or aircraft within about 5 kilometres, fading out between 4 and 5
kilometres, so that the airfield and nearby targets never disappear behind one.
The ground itself stays covered. Only flying inside a cloud fogs everything,
near objects too, and only briefly. The owner chose this on card 747.

**Each theatre's own sky.** The clouds come from the theatre's data, not from
art: its sky colours decide whether it is day or night, and its air how thick
the layer is. By day about a third of the sky holds clouds, fewer under a sky
with stars by day, such as Dusk's. At night only a few hang there, kept dark and
thin: Midnight, New Atkinsville and Thin. Thin air carries fewer. Each theatre
has its own layer height and wind, 4 to 8 metres a second. With haze on,
clouds fade into the haze with distance as faces do; with sun lighting on they
take the theatre's sunlight, or moonlight, lit on the side facing it.

**The same clouds every time.** Each 3-kilometre cell of a grid that drifts
with the wind holds a cloud or not by a hash of the cell and the theatre, so the
same mission at the same moment of its game clock always shows the same clouds,
on any machine, on any number of threads.

| Theatre | Sky | Cover | Base | Wind |
| --- | --- | ---: | ---: | ---: |
| Atkinsville (morning) | day | 0.34 | 1480 m | 4.4 m/s |
| Dusk | day, stars | 0.20 | 1433 m | 4.2 m/s |
| Wasteland | day | 0.34 | 1290 m | 7.1 m/s |
| White Sands | day | 0.34 | 1401 m | 6.5 m/s |
| Midnight | night | 0.04 | 1147 m | 5.9 m/s |
| New Atkinsville | night | 0.06 | 1003 m | 7.5 m/s |
| Thin | night, thin air | 0.01 | 1470 m | 7.3 m/s |

The `cloud_field` test prints the layer of every theatre, Other Worlds included.

## How it is drawn

The scene hands the GPU renderer the clouds whose centres lie within 46.6
kilometres of the eye, or 1.6 kilometres beyond a nearer draw distance, as puffs
that are ellipsoids upright in the world; a puff reaches at most 1.6 kilometres
from its cloud's centre, so a cloud crossing that edge has already faded out
whole. After each view is drawn, every puff that may
show is ray-traced over the pixels its box covers, farthest first (by the
distance to its centre squared less its radius squared, which orders spheres
that do not overlap correctly where the distance to the centre may not): the ray's
path through it, cut short by anything drawn nearer, sets how opaque it is,
with a little value noise breaking up its rims. A puff around the eye covers the
whole view, which is the fog inside a cloud. The clouds blend over the view in
its own colours, through haze and the palette's fades and colour cycling as a
face is, and veil the glow behind them. They are drawn in the rear-view mirror
too.

The puffs of one cloud overlap by design, and no one order of whole puffs is
right for every pixel of two that overlap: where the eye sees one's front surface
nearer in some pixels and the other's in others, one of them draws over the other
there although it lies a little behind. Both are the same cloud, soft-edged and lit alike, so at
most a patch of one puff's shading shows over its neighbour's; nothing it hides
or shows changes. Drawing every pixel in the right order would take compositing
each cloud's puffs together, sorted for each pixel, in one pass.

Aircraft and building shadows are cast by the CPU after the GPU has drawn the
view and its clouds. So that a shadow on the ground behind a cloud does not
darken the cloud, the GPU keeps, in each pixel's alpha, how much of what lies
behind the clouds shows through them, and hands it back with the view: a
shadow darkens a pixel only that much, in full colour and in the original
colours alike, and none beneath a thick cloud. The alpha is then
made whole again. Frames with no shadows landing, or no clouds, are drawn as
before.

## Captures

CI's `clouds` job captures eleven scenes with clouds off and on at 3840×2160 on
the GPU renderer, with the replacement models, in the original colours, with haze,
sun lighting, both, and every other modern look on together but time-of-day skies, the propeller discs and vapour and dust and smoke, which came
after this job, as `SCENE-LOOK-off.png`, `SCENE-LOOK-on.png` and a half-size
`SCENE-LOOK-beside.png` with clouds off on the left; flies GEN-49's White Sands
landing with clouds off and on, side by side, as video and key frames, in the
original colours and with every other look but those three; checks that every camera of the
other capture jobs, 84 cameras with six stills from the landing among them, draws byte for
byte as the base commit's with clouds off, with each look alone and all together
at 3840×2160 and with none and all of them at 1920×1080, 1366×768 and 640×350,
on the CPU renderer and on the GPU renderer with the original and the replacement
models, or the original models alone while a change redraws the replacement
models (the monochrome display on the CPU, which alone draws it); and times
frames at 1920×1080 and 3840×2160. While a change redraws a look on purpose,
as GEN-73 redraws the aircraft and building shadows, that comparison skips the
combinations that turn the look on, but for the monochrome display's unchanged
shadows, and its summary counts what it skipped. Its artifact, `clouds`, holds them all.
Time-of-day skies, the propeller discs and vapour and dust and smoke, which came after, are off in all of them.

| Scene | Arguments |
| --- | --- |
| `final` | `--world=white_sands --flight --cockpit --hold --eye=-5100,-80,50 --at=-9400,-80,0 --seed=7` |
| `horizon` | `--world=white_sands --flight --cockpit --hold --seed=7 --eye=6000,-80,600 --at=-6400,-80,0` |
| `altitude` | `--world=white_sands --flight --cockpit --hold --seed=7 --eye=-1500,-80,800 --at=-6400,-80,0` |
| `beside` | `--world=white_sands --flight --cockpit --hold --seed=7 --eye=-8222,700,1874 --at=-8222,1949,1874` |
| `above` | `--world=white_sands --flight --cockpit --hold --seed=7 --eye=-11222,1949,3500 --at=-8222,1949,1874` |
| `inside` | `--world=white_sands --flight --cockpit --hold --seed=7 --eye=-8222,1949,1874 --attitude=180,0,0` |
| `airfield-through-cloud` | `--world=white_sands --flight --cockpit --hold --seed=7 --eye=-8222,2800,2300 --at=-8222,-80,0` |
| `drifted` | `final`'s arguments with `--advance=30` |
| `dusk` | `--world=dusk --flight --cockpit --hold --eye=-4600,-80,120 --at=-9400,-80,0 --seed=7` |
| `night` | `--world=other_worlds/midnight --flight --cockpit --hold --eye=-4600,-80,900 --at=-9400,-80,700 --seed=7` |
| `other-worlds` | `--world=other_worlds/exp --flight --cockpit --hold --eye=-4600,-80,120 --at=-9400,-80,0 --seed=7` |

`beside`, `above`, `inside` and `airfield-through-cloud` look at a White Sands
cumulus 1.9 kilometres north of the runway; the last looks through it onto the
airfield 3.7 kilometres away, whose runway, tower and buildings stay clear while
the desert around them stays covered.

## Pictures

Each picture has clouds off on the left and on on the right, at half the size
CI captured them, from the `clouds` job's artifact at commit 6dfe936 (run
48019927904). The commits after it changed only the order puffs overlapping on
screen are drawn in, which sky sun lighting lights them from (for the shipped
theatres, whose tiles share one sky, the same one), for a cloud whose core
rises above its top puffs, the height its shading runs up to, and how far out
clouds are gathered, which adds faint puffs on the far horizon, and how much
shadows beneath clouds darken them. Building shadows, which came after these
pictures, now join every other look. The replacement models were rebuilt after
them on the original's look (GEN-74): where these pictures show White Sands'
tower, it is the earlier replacement, with windows, a plant room and a mast.

**`final`**, original colours: short final into White Sands.

![Short final into White Sands, clouds off and on](final-pair.png)

**`horizon`**, haze and sun lighting: the layer to the horizon from 600 metres.

![The cloud layer to the horizon, clouds off and on](horizon-pair.png)

**`beside`**, haze and sun lighting: a cumulus level with the eye.

![Beside a cumulus, clouds off and on](beside-pair.png)

**`above`**, haze and sun lighting: looking down on it, the desert below covered.

![Above a cumulus, clouds off and on](above-pair.png)

**`inside`**, original colours: inside it, the whole view fogged.

![Inside a cumulus, clouds off and on](inside-pair.png)

**`airfield-through-cloud`**, haze and sun lighting: through the same cloud onto
the airfield, kept clear.

![The airfield through a cumulus, clouds off and on](airfield-through-cloud-pair.png)

**`dusk`**, sun lighting: Dusk's thinner layer.

![Dusk, clouds off and on](dusk-pair.png)

**`night`**, haze and sun lighting: Midnight's few dark clouds.

![Midnight, clouds off and on](night-pair.png)

GEN-49's White Sands landing, five key frames, clouds off above and on below,
in the original colours and with every other look on but time-of-day skies,
the propeller discs and vapour and dust and smoke, which came after these pictures:

![Landing key frames in the original colours, clouds off above, on below](landing-key-frames-plain.png)

![Landing key frames with every other look but time-of-day skies, the propeller discs and vapour and dust and smoke, clouds off above, on below](landing-key-frames-all-looks.png)

## Not seen on a graphics card

Like the rest of the GPU renderer, the clouds have been drawn only by Mesa's
software OpenGL (llvmpipe), in CI and in development. Neither how they look on
a real graphics card nor what they cost there has been seen; the frame times
CI records say nothing about one.
