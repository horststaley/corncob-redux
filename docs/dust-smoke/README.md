# Dust and smoke

Dust and smoke are soft puffs that drift with the wind and fade as they spread.
Dust rises from the wheels at touchdown and along the roll-out, and behind
vehicles driving on sand. Smoke trails from a damaged aircraft and rises in
plumes over burning wrecks, bomb craters and explosions. Only the GPU renderer
draws them. The CPU renderer never does, and draws exactly as before with them
on.

Toggle them in Options and controls, on the **Dust and smoke (GPU)** row,
which sits after **Propellers and vapour (GPU)** and is saved, or with
`--dust-smoke on|off`. Like every modern look, they start on while the GPU
renderer draws, unless you turned them off, and Options shows them as "On (GPU
default)" until you choose; with the CPU renderer, which never draws them, they
stay off unless you turned them on. Once chosen, on or off, the choice is saved.
They change only what is drawn. Flight, collisions, enemies, the simulation's
random numbers, recordings and saved missions are the same with them on or off.

## What raises them

| Source | What it shows | How long |
| --- | --- | --- |
| Touchdown | A burst of dust under each main wheel, billowing up and out along the first moments on the ground. It is bigger the harder and faster the landing. On a runway it is paler and thinner, more like tyre smoke. | Fades over 5 s |
| Roll-out and take-off run | Two dust trails from the main wheels while rolling faster than 4 m/s, thicker with speed. They are thickest on sand, thinner on other ground and thinnest on a runway. | Each puff 2.5 s |
| Vehicles on sand | Ground vehicles and the rescue van raise a dust trail while driving on sand: White Sands, Quari and the Wasteland. They raise none on grass, ice, dark ground or a runway's paving, and none while standing still. A runway raised overhead, as on Quari, is not paving under their wheels: they raise dust on the sand beneath it. Dust already raised stays where it rose when the vehicle turns, stops or is destroyed, and fades there. | Each puff up to 2.2 s, about 200 m of trail at most |
| A damaged aircraft | A smoke trail from the aircraft you fly, starting with the second hit. It is light grey at first, then thicker and darker up to black smoke at 25 hits. When you eject, board another aircraft or lose this one, it puts out no more, and its trail and wheels' dust fade where they were. | Each puff 3 s |
| Burning wrecks | A black plume rising from every wreck whose fires burn, greying as it rises and leaning with the wind. It lasts as long as the fires, which in the original burn on. A wreck still moving, such as a generator orb collapsing, has none until it comes to rest. A new wreck's plume rises from then, its column growing as it burns. | Each puff 18 s |
| Bomb craters | Thinner, paler smoke from a fresh bomb crater, which fades as the crater does. A crater placed with the scenery, such as the Slalom's pond, does not smoke, nor does a planted charge's, which never fades; its explosion's smoke is its own. A new crater's smoke rises from when it is made. | Each puff 12 s |
| Explosions | A dark cloud left where an explosion was, drifting and spreading as it fades. | 22 s |
| Burning fragments | A short wisp behind each incendiary fragment, which stays and fades where it was when the fragment lands. | Each puff 1 s |

Dust takes the colour of the ground it rises from, a little darker and greyer
so that it shows against that ground. Sand is told from other ground by the
colour of the theatre's ground tile: pale ground, or ground that is not dark
with a hue from red-pink through red to yellow (340° to 62°). Magenta, purple,
green and blue ground is not sand unless it is pale. White Sands, the Wasteland and Quari are sand. Atkinsville, Dusk,
Flatland, Iceworld, Tundra and Midnight are not.

**Keep targets clear.** Dust and smoke never hide a building, vehicle or
aircraft within 4 kilometres, measured along the line of sight: over one they
veil at most 60 percent of it. Between 4 and 5 kilometres that limit eases to
full cover, over the same band the clouds' clearing eases out over. This
follows the owner's card 609, which keeps buildings and aircraft within about
5 kilometres clear. Unlike the clouds, which clear fully there (card 747),
smoke keeps some cover, so that a wreck's plume and an aircraft's
trail still show over what they come from: the owner chose 60 percent on card
786. The ground itself, which has no depth to test, is covered as fully as the
puff is thick.

**Night stays dark.** Theatres with a night sky, such as Midnight, show their
dust and smoke at a third of their daytime brightness. They lie in the dark
rather than lighting it up.

**Glow.** Dust and smoke never glow. They veil the glow of lights behind them
as they veil the lights, so glow still comes only from the lights that already
glow (card 637).

**Haze and sun lighting.** With haze on, dust and smoke fade into the haze with
distance as faces do. With sun lighting on, they take the theatre's sunlight,
or moonlight, more softly than the clouds, lit on the side facing it. Without
sun lighting, a soft light from above shades them. They are shown through the
palette's fades and colour cycling, so a fade to black hides them.

**The same every time.** Each source puts out puffs on a fixed grid of the
game's clock, and each puff takes its size, offset and billows from a hash of
its source and its step on that grid. The wind is each theatre's cloud wind at
half strength. The same frames of a mission, a scene or a capture sequence
therefore always show the same dust and smoke, on any machine.

Touchdowns and explosions are seen only as they happen, so the renderer
remembers them for 30 seconds, at most 48 at a time. It also remembers where
your aircraft was over the last 3.2 seconds, so that its trails follow the path
it actually flew, and keeps that path once you eject, board another aircraft or
the aircraft is lost, so that what it put out fades where it was. Between two frames it takes that path as a straight line,
sampled on a 0.05-second grid of the game's clock. Along a straight path the
trail is the same at any frame rate. Through a turn it follows the chord
between the frames, so at another frame rate it can lie a little differently.
In the same way it remembers each puff a vehicle or burning fragment puts out,
where its source was at that moment, until the puff fades. A move further than
twice what the speed allows, plus 20 metres, is a jump, through a portal or to
another mission's start, not a path: the memory starts that aircraft's or
vehicle's path again where it landed, and what was put out before fades where
it was. It notes when it first sees each wreck
burning at rest and each bomb crater, so that their plumes rise from then. It notes only the frames that draw dust
and smoke: after frames that do not, with the look off or on the map, it joins
no path across what it did not see. The trail over what it did not see lies
along the course of the aircraft in the frame after, as that frame drew it, and
stays there, even if you then board another. This memory changes nothing but
what is drawn.

A frame drawn with no memory, such as a single capture or the first frame
after loading, places the trail and the wheels' dust along the aircraft's
present course instead, and a vehicle's or fragment's puffs along its present
course. The trail and dust stay where that frame put them, so they fade there
if you then eject or board another aircraft. It shows no touchdown burst or explosion smoke, since
it never saw them happen, and every wreck's and crater's plume whole, as if it
had burned all along; so does a frame after frames that did not draw the look
for a wreck or crater it first sees then. An explosion lasts about a sixth of a second, so at
fewer than about six frames a second one can come and go between two frames
and leave no smoke, or take the place of one the last frame showed at the same
moment of its own and be taken for it.

## How it is drawn

The scene gathers the puffs within 15 kilometres of the eye, or within a
nearer draw distance, and hands them to the GPU renderer as balls flattened
upright: dust is lower and wider, smoke round. After each view and its clouds
are drawn, every puff is ray-traced over the pixels its box covers, farthest
first, as a cloud's puff is. Each ray is cut short by anything drawn nearer
and by the ground plane, which draws no depth. How deep a ray runs through the
puff sets how opaque it is. The puff thins softly to its rim, where value noise
breaks it up, so that it is soft and ragged rather than a ball. The puffs blend
into a separate smoke layer. A last pass lays that layer over the view,
applying the 5-kilometre limit above to each pixel. Puffs fade out between 10
and 15 kilometres, or over the last third of the draw distance, and are drawn
in the rear-view mirror too.

Aircraft and building shadows are cast by the CPU after the GPU has drawn the
view, its clouds, and its dust and smoke. The GPU keeps, in each pixel's alpha,
how much of what lies behind them shows through, so that a shadow on the
ground under a dust cloud darkens it only that much. Frames with no shadows
landing, and frames with no dust or smoke, are drawn as before.

### Limitations

- Dust and smoke are drawn after the clouds, so a cloud between the eye and a
  plume does not hide it. Plumes rise less than 100 metres and clouds
  float 1 to 1.5 kilometres up, so this shows only from above the clouds,
  looking down through one at smoke on the ground.
- As with the clouds, no single order of whole puffs is right for every pixel
  where two overlap. Both are soft and coloured alike, so at most a patch of
  one's shading shows over its neighbour's.
- A trail seen from inside the cockpit thins its puffs near the eye, so that
  the newest one, around the eye itself, does not fill the view.
- A touchdown in a gap of more than a second between two frames, as when the
  game stalls just then, is not seen happen, so it raises no burst; the
  roll-out's dust follows as ever.

## Captures

CI's `dust-smoke` job captures nine scenes with dust and smoke off and on at
3840×2160 on the GPU renderer, with the replacement models. Each is captured in
the original colours, with haze and sun lighting, and with every other modern
look on but the ground texture, which came after this job, the clouds,
time-of-day skies and propeller discs and vapour among them. The files are `SCENE-LOOK-off.png`, `SCENE-LOOK-on.png` and a half-size
`SCENE-LOOK-beside.png`, with dust and smoke off on the left.

The job also:

- flies GEN-49's White Sands landing from the cockpit and from the chase
  camera, in the original colours and with every look but the ground texture,
  and a 25-second bombing of the White Sands runway, each with dust and smoke
  off and on side by side as video and key frames, checking that the flight and
  what is drawn are the same;
- times frames of the landing's roll-out at 1920×1080 and 3840×2160.

Its artifact, `dust-smoke`, holds them all.

That every still camera of the other capture jobs draws byte for byte as the
base commit's with dust and smoke off is checked by CI's `base-comparison` job,
which [capture.md](../capture.md) describes; dust and smoke joined it as a
look of their own, with the cameras of the jobs that came after its first 90:
the time-of-day skies job's New Atkinsville and Thin, the propellers and vapour
job's stills, the every-look job's GEN-90 scenes, the COBWORKS job's eight
stills and the README screenshots job's stills, 109 cameras in all; the ground
texture added three more of the time-of-day skies job's (GEN-62). The
`capture-tools` job runs the dust and smoke checks with the rest of the test
suite; this job keeps what they print as `tests.txt`.

| Scene | Arguments |
| --- | --- |
| `radar-wreck` | `--world=white_sands --flight --hold --seed=7 --eye=-5500,-150,70 --at=-5898.2,160,60 --fov=60 --destroy=37,38 --advance=2` |
| `generator-orb-wreck` | `--world=white_sands --flight --hold --seed=7 --eye=860,-70,120 --at=526.6,264.1,70 --fov=60 --destroy=47 --advance=2` |
| `crater` | `--world=white_sands --flight --pilot=-6000,-80,150 --attitude=180,0,0 --bomb-at=0.2 --seed=7 --eye=-5800,-250,40 --at=-6052,-80,15 --fov=60 --advance=6` |
| `trail-light` | `--world=white_sands --flight --chase --advance=1 --seed=7 --damage=6` |
| `trail-heavy` | `--world=white_sands --flight --chase --advance=1 --seed=7 --damage=30` |
| `rollout` | `--scene=white-sands-landing --chase --advance=31` |
| `rescue-van` | `--world=white_sands --pilot=900,600,7.2 --attitude=0,0,0 --hold --rescue-at=0.2 --seed=7 --fov=60 --advance=3`, looking at the van from where the replacement models job does |
| `night` | `trail-heavy`'s arguments in `--world=other_worlds/midnight` |
| `fade` | `radar-wreck`'s arguments with `--brightness=100` |

`--damage N` draws the aircraft's smoke as if it had taken N hits; the
simulation's own damage, which collisions read, is unchanged. In the trail scenes the aircraft is still on its take-off run, so its
wheels raise dust as well.

## Pictures

Each picture has dust and smoke off on the left and on on the right, at half
the size CI captures them. They were made locally from this change as first
pushed, with its capture tool and the job's own commands, drawn by Mesa
25.2.8's software OpenGL (llvmpipe), as CI draws them; CI's artifact holds its
own. The landing and bombing key frames come from 1920×1080 frames, with dust
and smoke off above and on below. The replacement models were rebuilt after
them on the original's look (GEN-74): where they show White Sands' tower or the
rescue van, it is the earlier replacement. Their "every look" is every look of
that time: time-of-day skies, the propeller discs and vapour and the ground
texture came after them and are off. In the bombing key frames the crater's smoke is whole from the
start, as it was then; a new crater's smoke now rises from when it is made.

**`radar-wreck`**, haze and sun lighting: the radar's wreck burning, its plume
leaning with the wind over the original's own black smoke.

![The burning radar wreck, dust and smoke off and on](radar-wreck-pair.png)

**`generator-orb-wreck`**, every look: the generator orb's wreck.

![The burning generator orb wreck, dust and smoke off and on](generator-orb-wreck-pair.png)

**`crater`**, original colours: a bomb's crater on the runway smoking 6 seconds
after it fell.

![A bomb crater smoking on the runway, dust and smoke off and on](crater-pair.png)

**`trail-light`**, original colours: lightly damaged, six hits, on the take-off
run.

![A lightly damaged aircraft, dust and smoke off and on](trail-light-pair.png)

**`trail-heavy`**, every look: badly damaged, thirty hits.

![A badly damaged aircraft trailing black smoke, dust and smoke off and on](trail-heavy-pair.png)

**`rollout`**, haze and sun lighting: GEN-49's landing rolling out, dust from
both main wheels.

![The landing's roll-out raising dust, dust and smoke off and on](rollout-pair.png)

**`rescue-van`**, original colours: the rescue van driving over White Sands.

![The rescue van raising dust, dust and smoke off and on](rescue-van-pair.png)

**`night`**, original colours: Midnight's smoke stays dark.

![A damaged aircraft at night, dust and smoke off and on](night-pair.png)

GEN-49's landing from the chase camera in the original colours: low over the
runway at 28 seconds, touchdown, one and two seconds after it, and the end of
the roll-out.

![Landing key frames from the chase camera, dust and smoke off above, on below](landing-key-frames-chase.png)

The same landing from the cockpit with every look: the dust shows in the
rear-view mirror.

![Landing key frames from the cockpit with every look, dust and smoke off above, on below](landing-key-frames-cockpit.png)

The bombing at 2, 5, 8, 12, 18 and 24 seconds: the explosion, then its smoke
drifting and fading over the crater's.

![Bombing key frames, dust and smoke off above, on below](bombing-key-frames.png)

## Not seen on a graphics card

Like the rest of the GPU renderer, dust and smoke have been drawn only by Mesa's
software OpenGL (llvmpipe), in CI and in development. Neither how they look on
a real graphics card nor what they cost there has been seen. The frame times
CI records say nothing about one.
