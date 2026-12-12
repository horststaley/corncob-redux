# Every look on together

While the [GPU renderer](../gpu-renderer) draws, every modern look starts on,
and so will each new look. These pictures show the key scenes with every look
on together, beside the GPU's default before (GEN-77): every look then but the
aircraft and building shadows, replacement models, time-of-day skies and
propellers and vapour, which started off. A look you turn off in Options and
controls, or with its flag, stays off.

## Captures

CI's `every-look` job captures 17 scenes at 1920×1080 on the GPU renderer, with
the looks before and with every look on, and checks that every look on changes
each one. It also checks that each scene draws byte for byte as the base
commit's on the CPU renderer, with no look and with every look, and on the GPU
renderer with both sets of looks given by their flags: turning the looks on by
default changes no look's drawing. The `pull` scenes are sequences of 45
frames, 1.5 seconds, of which the last is kept. These were captured at commit
d5f8793 (run 48967252804). Each pair has the looks before on the left and every
look on on the right, at half size; six scenes follow at full size with every
look on.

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

Most scenes sit well together: the shadows, replacement models, propeller disc
and vapour keep the flat, palette-coloured look of the rest, and by night
little changes but the replacement models and the disc. Two things look less
settled, each a matter for its look's own ticket rather than for the defaults:

- **Dusk's sun.** With time-of-day skies, Dusk's red sun disc turns a pale
  yellow-white inside a broad orange glow, where before it was red in a pink
  sky.
- **Long shadows under a low sun.** Under Morning's and Dusk's low suns the
  tower's shadow, far longer than the tower is tall, reaches the horizon as a
  thin dark line, and in the dusk pull it crosses the view as a stray line.

## Frame times

CI's `every-look` job times three cameras at 1920×1080, 100 frames each, the
median of three alternating rounds, with the looks before and with every look
on. Mesa's software OpenGL on the 4-core runner says nothing about a graphics
card, only how much more work every look is:

| Camera | Looks before, mean | Every look on, mean |
| --- | ---: | ---: |
| Passing the tower on the landing | 80.07 ms | 108.64 ms (+36%) |
| The chase camera on Morning | 86.93 ms | 120.47 ms (+39%) |
| The hard pull over White Sands | 48.70 ms | 75.61 ms (+55%) |

The `frame-times` job flies the White Sands landing in the game under Xvfb,
also on software OpenGL: the GPU default with every look on ran at 202.36 ms a
frame on average (4.9 fps), against 166.10 ms (6.0 fps) with the GPU default
before. [Frame times](../frame-times.md) says how to measure them on your own
computer.
