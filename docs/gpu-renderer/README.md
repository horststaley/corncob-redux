# GPU renderer

The GPU renderer is the first step of an optional renderer that draws the 3D
views, ahead and in the rear-view mirror, with OpenGL 3.3 (4.1 on macOS) on the
graphics card, from the same world, models and camera as the original
renderer, with a real depth buffer and no far plane. It draws the original
sixteen colours, fades and colour cycling, and the runway detail, and, when
they are on, haze and the sky gradient, sun lighting, with haze or without
it, smooth edges, glow, aircraft and building shadows and living people, as the original
renderer draws them; the cockpit panel, instruments and gunsight are drawn
over it exactly as before. Smooth edges blend each edge's fringe, found by the
original renderer's own code, in linear light, and glow spreads from the
lights the graphics card marks, as it does from the original renderer's.
Aircraft and building shadows are cast on the processor, by the
original renderer's own code, onto the depth and colours of the views, so they
cover the same pixels. By default it draws in the game window's own OpenGL
context, finishes each frame there and the window shows it from there: see
[presenting each frame from the graphics card](#presenting-each-frame-from-the-graphics-card).
If no OpenGL 3.3 context can be made, or drawing
fails, the original renderer draws instead and the game says why: Options shows
"GPU unavailable, using CPU". The map and the monochrome display keep the
original renderer. It changes only what is drawn. It has been tested only with Mesa's software OpenGL
(llvmpipe), in CI and in development: none of its looks has been seen on a
real graphics card, whose rounding may move a few edge pixels, and its frame
times say nothing about one; [frame times](../frame-times.md) says how to
measure them on yours. Choose it in Options, under Graphics,
where it is saved and takes effect at once, or with `--renderer gpu`. While
it draws, every modern look starts on: runway detail, haze and the sky
gradient, sun lighting, smooth edges, glow, living people, the aircraft and
building shadows, sharp instruments, the replacement models, and the
[clouds](../clouds), [time-of-day skies](../time-of-day-skies),
[propeller discs and vapour](../prop-vapour), [dust and smoke](../dust-smoke)
and the [ground texture](../ground-texture), which it alone draws; a new look
starts on with it when it comes; [every look on together](../every-look) shows
them so at the key scenes. A look you turn off there stays off,
and one you turn on stays on with either renderer, saved as your choice; a flag
such as `--glow off` chooses for that run. Options shows a look the GPU turns
on by itself as "On", marked "GPU default". Settings saved before this keep each look saved as on, while one
saved as off counts as never chosen, since they saved every look whether you
chose it or not; replacement models saved as off, which were on by default
then, stay off as your choice. With the CPU renderer, looks you never chose stay off, as
before; so they do when the GPU renderer cannot draw, and on the monochrome
display, which it never draws, so that falling back is no slower than choosing
the CPU. The
White Sands landing flown with each renderer, side by side, is described in
[the screenshot tool's page](../capture.md#frame-sequences-and-the-white-sands-landing).

Smooth edges' fringes are tested against the depth the shapes before them
drew, so they are drawn into a second target that doesn't hold that depth. On
graphics cards that draw in tiles, as Apple's do, every switch between targets
stores and reloads each whole target, and switching for every fringe cost an
Apple M3 over 100 ms a frame. So the fringes of each pass of a view are drawn
together at its end. Each shape also marks the pixels it drew with its place in
the drawing order, and a fringe leaves out each pixel that a shape after it
drew over, so the picture is the same as if each fringe were drawn in its turn.

Finding those fringes takes much of the processor's share of a crowded world's
frame, such as the Christmas mall's or COBWORKS's, and about half of them are hidden
behind a nearer wall, shelf or roof. So each pass first notes, for each 8x8 tile
of the view that a face wholly covers, how near whatever shows there must be. A
fringe surely behind that is never looked for. Only what the depth test would
have left out is skipped, so the picture stays the same. Hidden or not, all the
shapes of a kind that follow one another are drawn together, where smooth edges
once drew each on its own.

## Presenting each frame from the graphics card

Once the card has drawn a frame's views, the rest of the frame used to be
finished on the processor: the views came back, with their depth, and in the
sixteen colours their palette indices, and the processor darkened the shadows
on them, spread their glow, and put the gunsight and the cockpit around and
over them, before handing the whole frame back to the window. Reading the views
back means waiting for the card to finish them, about 4 to 6 ms a frame on an
Apple M3, and the frame then crosses to the card a second time.

With `--direct-present on`, the default, nothing of a flight frame comes back.
The game's window has an OpenGL core profile context (4.1 on macOS, 3.3
elsewhere), the GPU renderer draws in it, and the card finishes the frame
where it drew the views:

- **Shadows** are still cast on the processor, by the original renderer's own
  code, polygon by polygon, but instead of testing each pixel against the depth
  read back, it records the pixel, the depth at most which it shows, and what
  it does there: in full colour its strength and the haze over the surface it
  lies on, and in the sixteen colours its level. A pixel that a shadow recorded
  before it would always outdo is left out. The card tests each against the
  views' depth and the clouds, dust and smoke over it, keeps the strongest that shows on each
  pixel and the first's haze or level, and shades the pixel as the processor
  does, in whole numbers: towards the colours the processor works out for each
  weight of haze, or in the palette's colours by the shadow's level, the ground
  texture's variation kept.
- **Glow** spreads on the card as the processor spreads it, over a grid of
  cells starting at each glowing view's corner. Its sums are added in the
  processor's order, each rounded as the processor rounds it: multiply-adds
  fuse into one rounding where the processor's do (on Apple silicon, say),
  which takes OpenGL 4.0 there, and the square roots are corrected to the
  nearest. Beyond a light's reach its glow is exactly none, so the whole-view
  grid gives what the processor's grid around the lights gives.
- **The cockpit** panel, its instruments, sharp or not, and the gunsight are
  still drawn on the processor, into a layer of the frame's size that is clear
  where the views show. Only the rows that changed since the last frame go to
  the card, mostly the needles', and the card puts the layer over the views.

Every frame is the same, byte for byte, as the processor finishes it; CI
compares the captures with every look on and off against the base commit's,
finished on the card and on the processor. Its checks also look, before every
draw, at each sampler the drawing program has: there must be a texture on its
unit, given its first level, of a kind the sampler can read and not the one
drawn to, even where the program reads none of it then. macOS's OpenGL logs
such a texture as unloadable and reads zeros from it; Mesa says nothing. The window then
shows the finished frame straight from the card. The frame-time readout,
Alt+F, is drawn on the processor, as before, and shown over the frame.

What still needs the frame on the processor reads the finished frame back,
once, as a picture of the frame's size, about as long as reading the views
back took: a radio message, which shows over the last frame; a paused frame,
and the mission builder's, drawn through the same path as a preview; and the
screenshot tool's captures. The ending's first page is the last indexed
frame, which the processor redraws, as before. Should the window's core
profile context not be made, or not present, the game says so and presents from the processor
as with `--direct-present off`; should the card fail to finish a frame, that
frame and the rest are drawn on the processor, from where it began.

With `--direct-present off`, the GPU renderer draws in a hidden window of its
own, reads each frame's views back and the processor finishes them, as before;
only then does `--deferred-readback` apply.

## Reading each frame back a frame late

With `--direct-present off`, each frame's views come back from the graphics
card to the processor, which casts the shadows on them, spreads their glow and
draws the cockpit around them. Reading them back as soon as they are drawn means waiting for the card
to finish them: about 4 to 6 ms a frame on an Apple M3 with every look on. So,
with `--deferred-readback on`, the processor has the card start on a frame's
views and goes on without them: it finishes the frame before, and works out the next frame's
flight and scene. Only just before the next frame's views are drawn over them
does it read them back, by when the card has had all that time to finish
them, and finish the frame, which shows while the next is drawn.

Reading them back into buffers of the card's own behind a fence, which on
other drivers lets the processor go on while the card copies, doesn't help on
the M3: there, Apple's OpenGL waits for the card inside the read, as long as
reading them straight back does. Reading them later does: on the M3, the read
fell from about 3.9 to 2.4 ms a frame with every look on. Should anything else
be drawn with the card before a frame is finished, a preview behind a menu
say, the frame's views are read back first and kept until it is.

Everything a frame shows is worked out in its own turn, from the world, the
camera and the random draws as they were then: its shadows are cast and its
cockpit instruments drawn before the next frame begins. Only the work on its
pixels waits: darkening the shadows, spreading the glow, the gunsight and
putting the cockpit around the views. So each frame comes out exactly as it
would at once, pixel for pixel, but reaches the screen a frame later than the
flight and the controls it shows: about 17 ms later at 60 frames a second.
Flight, collisions, AI, randomness and recordings are untouched.

It is off by default. On the M3, with every look on, it took the mean frame
from about 18.9 to 17.8 ms (from 53 to 56 frames a second), which is short of
the 60 a second it was meant to reach, and every frame then shows about 17 ms
later: a small gain for a frame of latency. By default, and with
`--deferred-readback off`, each frame is read back at once, waiting for the
card, as before. Captures, the mission builder and the CPU renderer always draw each
frame at once. The first frame after a menu, a pause, the map, the builder or
the CPU drawing is drawn at once, and shows again while the frame after it is
drawn, a frame late. The other way round, the frame still being read back when
flight ends, a menu, the map or the builder opens or the game pauses is never
shown: what comes next, drawn at once, comes when it would have, in its place.

The M3's times here were measured before [dust and smoke](../dust-smoke) came,
which every look now includes.

## Pictures

The pictures in this folder are CI's captures of the White Sands landing drawn by both renderers: key frames and enlarged crops; [the screenshot tool's page](../capture.md) gives the scenes they show and how CI captured them.
