# Every look on together

While the [GPU renderer](../gpu-renderer) draws, every modern look starts on,
and so will each new look. These pictures show the key scenes with every look
on together, beside the GPU's default before (GEN-77): every look then but
living people, the aircraft and building shadows, replacement models,
time-of-day skies and propellers and vapour, which started off. A look you turn off
in Options, under Graphics, or with its flag, stays off.

## Captures

CI's `every-look` job captures 22 scenes at 1920×1080 on the GPU renderer, with
the looks before and with every look on, and checks that every look on changes
each one. It also checks that each scene draws byte for byte as the base
commit's on the CPU renderer, with no look and with every look, and on the GPU
renderer with both sets of looks given by their flags, but for the captures a
change redraws on purpose, in the scenes it names, which it keeps beside the
base's. The `pull` scenes
are sequences of 45 frames, 1.5 seconds, of which the last is kept. These 17
were captured at commit 5941a12 (run 49003033556), and those GEN-90 changed at
commit 5603782 (run 49040610525): Morning's final approach and chase camera,
Dusk's final approach and sun, the pull at Dusk and Morning's airfield. All
were captured before [dust and smoke](../dust-smoke) came (GEN-59) and the
[ground texture](../ground-texture) (GEN-62): the job now turns them on with
every look too, and leaves each off in its comparison with a base whose capture
tool does not know it yet. Each pair has the looks before on the left and every look on on the right, at half
size; six scenes follow at full size with every look on.

All of it was drawn with Mesa's software OpenGL (llvmpipe), not on a real
graphics card.

### Morning, dusk and midnight

From the cockpit on Morning's final approach, and looking into Morning's low sun:

![Morning's final approach from the cockpit, before and with every look on](morning-view-pair.jpg)

![Looking into Morning's low sun, before and with every look on](morning-sun-pair.jpg)

The chase camera a second into a flight on Morning:

![The chase camera on Morning, before and with every look on](morning-chase-pair.jpg)

Dusk's final approach and its setting sun:

![Dusk's final approach from the cockpit, before and with every look on](dusk-view-pair.jpg)

![Looking into Dusk's setting sun, before and with every look on](dusk-sun-pair.jpg)

Midnight's final approach and its chase camera:

![Midnight's final approach from the cockpit, before and with every look on](midnight-view-pair.jpg)

![The chase camera at Midnight, before and with every look on](midnight-chase-pair.jpg)

### A landing

GEN-49's White Sands landing at 12 s, past the tower at 20 s, at touchdown,
and from the chase camera at 26 s:

![The White Sands landing at 12 s, before and with every look on](landing-pair.jpg)

![The White Sands landing passing the tower, before and with every look on](landing-tower-pair.jpg)

![The White Sands landing at touchdown, before and with every look on](landing-touchdown-pair.jpg)

![The White Sands landing from the chase camera, before and with every look on](landing-chase-pair.jpg)

### A hard pull

A full pull from an 80 degree bank, 600 m up, from the chase camera, over White
Sands and at Dusk:

![A hard pull over White Sands, before and with every look on](pull-pair.jpg)

![A hard pull at Dusk, before and with every look on](pull-dusk-pair.jpg)

### The airfield, its crew and its tower

Parked aircraft on Morning's airfield, the pilot on foot walking towards White
Sands' crew, the White Sands tower, and the airfield from above:

![Morning's airfield and its parked aircraft, before and with every look on](airfield-pair.jpg)

![The pilot on foot at White Sands, before and with every look on](crew-pair.jpg)

![The White Sands tower, before and with every look on](tower-pair.jpg)

![White Sands' airfield from above, before and with every look on](overview-pair.jpg)

### At full size, every look on

![The chase camera on Morning with every look on](morning-chase.jpg)

![Looking into Dusk's setting sun with every look on](dusk-sun.jpg)

![The chase camera at Midnight with every look on](midnight-chase.jpg)

![The White Sands landing from the chase camera with every look on](landing-chase.jpg)

![A hard pull at Dusk with every look on](pull-dusk.jpg)

![The pilot on foot at White Sands with every look on](crew.jpg)

## How they sit together

The shadows, replacement models, living people, propeller disc and vapour keep
the flat, palette-coloured look of the rest, and by night little changes but
the replacement models and the disc. Two things sat less well when every look
first started on (GEN-77), and GEN-90 settled them:

- **Dusk's sun.** Time-of-day skies paled every low sun's disc towards its
  glow and white, which turned Dusk's red sun, part of the original's dusk,
  peach inside an orange glow. A sun already redder than the sunset's glow
  now keeps its own colour, so Dusk's stays red while the sky around it
  warms; the Morning's yellow sun pales to gold as before.
- **Long shadows under a low sun.** The tower's shadow, 1.4 km long in the
  Morning and 2.4 km at Dusk, showed from afar as a thin line running to the
  horizon. While the GPU draws, a building's shadow now fades out along the
  ground between 400 and 800 metres from the part that casts it, in its own
  steps of shade, and ends. White Sands' tower, 320 metres long under its 45
  degree sun, is drawn whole, and the CPU renderer draws every shadow as
  before.

### GEN-90, before and after

CI's `every-look` job at commit 5603782 (run 49040610525) kept the 11 GPU
captures with every look on that GEN-90 changed, the base's (7d8ffce) on the
left and GEN-90's on the right, at half size. Its other 77 captures were byte
for byte the base's, among them every one on the CPU renderer and every White
Sands and Midnight scene. The scenes are the ones above, the chase camera at
Dusk, Morning's and Dusk's towers from 900 metres up, east of them, and the
Other Worlds' copies of Morning and Dusk.

Dusk's sun, and the Other Worlds' Dusk:

![Into Dusk's setting sun with every look on, before and after GEN-90](gen-90-dusk-sun.jpg)

![Into the Other Worlds' Dusk sun with every look on, before and after GEN-90](gen-90-other-dusk-sun.jpg)

The tower's shadow: the Morning's chase camera and its Other Worlds copy, the
pull at Dusk, the towers from above, the chase camera at Dusk, the final
approaches and Morning's airfield:

![The chase camera on Morning, before and after GEN-90](gen-90-morning-chase.jpg)

![The chase camera on the Other Worlds' Morning, before and after GEN-90](gen-90-other-morning-chase.jpg)

![A hard pull at Dusk, before and after GEN-90](gen-90-pull-dusk.jpg)

![Morning's tower and its shadow from above, before and after GEN-90](gen-90-morning-tower.jpg)

![Dusk's tower and its shadow from above, before and after GEN-90](gen-90-dusk-tower.jpg)

![The chase camera at Dusk, before and after GEN-90](gen-90-dusk-chase.jpg)

![Dusk's final approach, before and after GEN-90](gen-90-dusk-view.jpg)

![Morning's final approach, before and after GEN-90](gen-90-morning-view.jpg)

![Morning's airfield, before and after GEN-90](gen-90-airfield.jpg)

## Frame times

CI's `every-look` job times three cameras at 1920×1080, 100 frames each, the
median of three alternating rounds, with the looks before and with every look
on. Mesa's software OpenGL on the 4-core runner says nothing about a graphics
card, only how much more work every look is:

| Camera | Looks before, mean | Every look on, mean |
| --- | ---: | ---: |
| Passing the tower on the landing | 76.55 ms | 117.34 ms (+53%) |
| The chase camera on Morning | 85.49 ms | 117.88 ms (+38%) |
| The hard pull over White Sands | 47.97 ms | 74.66 ms (+56%) |

The `frame-times` job flies the White Sands landing in the game under Xvfb,
also on software OpenGL: the GPU default with every look on ran at 147.02 ms a
frame on average (6.8 fps), against 119.40 ms (8.4 fps) with the GPU default
before. Both jobs measured these at 5941a12, before
[dust and smoke](../dust-smoke) came (GEN-59); they now turn them on with every
look and the GPU default, so their numbers there include them.
[Frame times](../frame-times.md) says how to measure them on your own computer.
