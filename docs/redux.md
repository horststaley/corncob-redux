# Redux behaviour and development

Rendering uses a depth buffer, full-detail source models and wider intermediate
coordinates; it no longer depends on the DOS projection tiers or streamed tiles.
A zero draw-distance setting has no far clipping plane. Distant polygons naturally
become subpixel. Ground dots and model points/lines scale up to the screen size
of one original-mode pixel nearby, tapering towards a physical pixel with
distance. A one-metre footprint controls that taper (one native EGA pixel at
300 metres with its original focal length); it does not enlarge authored discs
or stars. A ground dot's footprint is instead a two-hundredth of the camera's
height, so that the dots look the same from the runway as from altitude, and
ground dots taper only to the square root of an original-mode pixel's width,
rounded to whole pixels (two from about 1500 to 4000 pixels across), so that
they still show towards the horizon on a large frame. Line width and
reciprocal depth vary along each segment, including
viewport clipping and occlusion. The rear view uses its own panel scale.
Authored discs retain their model diameters and a physical-pixel minimum.
The ground crew's eyes and mouth share the head disc's depth, keeping the full
face visible from an angle while still respecting foreground occlusion. The
injured pose's blood backdrop uses that same layer behind the head.
Ground-point generation has a separate spread multiplier, defaulting to eight
rather than the DOS radius of 32 times camera height. The larger field lets
points shrink before they reach its edge. `--ground-detail-range` and the saved
menu setting change this spread independently of the point count; a value of
one restores the DOS field extent. The points belong to the world rather than
to the flight: each scale of distance has a grid, twice as coarse as the last,
with one point in every cell, placed there by a hash of the cell. A point shows
while the camera is within its reach, between twice the camera's height and the
configured limit. A point's reach grows a little faster than its grid's scale,
so each doubling of distance holds 1.32 times the points of the one before and
they crowd towards the horizon. The configured count is what an even share for
each doubling would draw, and is the share the nearest one keeps; with the
points added towards the horizon about three times as many are drawn at the
default range, the count varying a little with position. Options therefore
shows the setting as a density, a multiple of the DOS game's eighty points, as
`--ground-detail` takes it. The points drawn
depend only on where the camera is, so a climb from the runway, a descent or a
long flight cannot bunch them up or line them up, and looking away does not
replace them. They are chosen again only when the camera has moved, and not
while ground detail is off or a map shows. Where world coordinates wrap, the
points beyond the wrap are drawn the short way round.
Point sizes have no added random variation.
Palette indices and authored coplanar markings remain intact. The 3D view has
configurable horizontal FOV and equal horizontal/vertical focal lengths for
square pixels, including the rear-view inset. Keeping the DOS focal ratio here
compressed model geometry vertically while billboard discs remained circular.
Authored model dimensions are unchanged; the ground crew's outstretched arms
really are wider than their height.
Cockpit instruments render on the original panel, which is scaled with nearest
neighbour sampling and centred on wider screens. Menus retain their original
pixel dimensions. The cockpit's rear display is a mirror: objects behind the
left wing appear on its left. The DOS game instead used a rear-facing camera.
The reflection applies to scenery, the sun, stars and the banked horizon.

F6 selects the cockpit (or first-person view on foot); F7 selects the chase view.
F8 remains unassigned. These are ordinary configurable bindings, appended so old
saved binding indices stay valid. The view choice survives boarding, ejection,
maps and menus within a sortie. It starts in first person for a new sortie.
The chase view follows the current pose immediately, without interpolation or
camera lag. Its position and orientation follow the aircraft's full pitch, yaw
and bank, including inverted flight; the on-foot camera stays upright. Existing
look controls still work. The camera stays above the ground or the current
supporting platform. The on-foot figure uses a private copy of the standing
crew model with a red shirt and no face on the back of its head.
The chase camera also keeps a small clearance outside the boxes around nearby
solid models as they are drawn, wrecks included, and the GPU renderer's
replacement models while it draws them, such as parked aircraft, the tower and
hangars. When its point falls inside one, it moves straight back
towards the aircraft or pilot it follows until it is just outside, never coming
lower than its usual height above the ground. It ignores the followed aircraft,
craters, runways, force fields, portals, explosions, burning shards and other
short-lived effects, and a box the followed position is itself inside, such as a
hangar's. The rescue van counts as solid although its type is marked temporary.
When the aircraft or pilot is nearer a model than the clearance, the camera
keeps just outside the model itself. Only the drawn view moves; the logical
camera, collisions and the models are unchanged, and the DOS game had no chase
view.

The chase view of an aircraft you fly shows a green HUD, which tells what the
cockpit's panel would: so far the airspeed, boxed to the left of the view's
middle, in miles an hour as the airspeed dial reads, and the altitude, boxed to
the right, in feet to the nearest ten as the altimeter reads. Its strokes and
lettering (`src/graphics/chase_hud.cpp`, in the sharp instruments' lettering)
are drawn on the processor at the window's own resolution, scaled with the view
as the gunsight is, with a thin dark edge that keeps the green legible over
sand and sky, white on the monochrome display, and fading with the palette.
A frame the GPU renderer finishes on the card takes them in the processor's
layer, partly covering pixels and all, and the card blends them over its views
exactly as the processor does. The HUD shows only there: not from the cockpit,
on foot, flying by remote control, or on the map. It changes only what is drawn.
Its sight, a small green cross open at its middle, takes the grey gunsight's
place, at the size the gunsight's setting multiplies.

The HUD also shows a rear-view mirror: what is behind the aircraft, from the
pilot's seat, mirrored and with the same angle of view as the cockpit's rear
view, in a framed box half as wide as the window, in the middle along its
bottom edge, 72 of the original display's pixels high to the cockpit's 91. The
rear view's key (R) turns it off and on, as it does the cockpit's, and the two
share the one setting. The views of a frame share one camera and may not
overlap, so the mirror, which lies over the chase view, is a frame of its own:
a second renderer draws it on the processor (`scene_renderer::draw_mirror`),
with the looks the processor draws, whichever renderer draws the view around
it, so while the GPU draws, its mirror lacks the clouds, time-of-day skies,
ground texture, dust, smoke and replacement models. A sight that would lie over
the mirror, as in a steep dive, is left out.

The chase view's sight for an aircraft's guns marks where their rounds go.
The camera looks down on the line of fire from 26 m above it, so a point near
along that line shows below the points farther along it, and the sight used to
mark one 300 m ahead of the nose, below everything the rounds reached beyond
it. It now marks where a machine-gun round fired at that moment would meet the
ground, or else where it would expire, about 4.6 km on: straight along the nose
at the airflow's speed and its own, less its sink, as `combat::shoot` starts it
and `combat::move` carries it (`session::gun_aim`). Missiles fly close to the
same line. The heavy cannon's rounds are slower, sink more and expire about
500 m on, so they fall below the sight, as they fall below the cockpit's. The
grey gunsight shows at the same place when the HUD is off; the pistol's, on
foot, stays 300 m along the pilot's own line. Only the drawn sight moves.
The saved `chase_hud` setting (Options row "Third-person HUD",
`--chase-hud on|off`) is on unless you turn it off.

The optional living people look (`--living-people`, on while the GPU
draws) replaces that figure, and the standing and gesturing ground crew,
with the same flat figures cut at the joints, in `graphics/living_people`: flat
panels in the crew model's own outline and colours, its flat head and face, and
the gesture's hand and finger growing as a forearm rises. Every motion comes from what
`render_camera()` shows the renderer: the camera carries a `player_presence`
(the pilot's or aircraft's position, whether a walking control is held, the
pilot's climb and the parachute's swing), and the renderer keeps the pilot's
stride from frame to frame, advancing it by the distance actually walked so the
feet stay planted. Crew turn towards that presence and blend into their gesture
by distance, with a seeded sway from the render timer; the game's own
`ground_crew` pose still decides when they gesture. Nothing in `session` or the
world reads any of it, so positions, contact range, collisions, captures, the
spy's contact, randomness and recordings are as without it, and with it off the
renderer draws exactly what it drew before. The figures are recorded into the
frame's drawing list like every model, so they come out the same on any number
of render threads.

`session::camera()` remains the logical observer for weapons, interactions,
audio and mission rules. Only `render_camera()` offsets the display and supplies
a temporary player model; it never changes world objects or saved missions.
The external gunsight projects a point 300 metres along the weapon's forward
axis, rather than aiming along the camera centre. It is a direction reference,
not a prediction of projectile drop or a lock-on indicator.

The gunsight's four solid strokes, gap and thickness scale together from the
640x350 display, using the smaller of the horizontal and vertical scale factors.
Its saved size multiplier ranges from 0.5 to 3, with 1 as the default. It remains
an indexed overlay and retains the original four-stroke artwork.

The original guns keep a firing-rate average (`weapon_supply::gun_average`): each
round adds two, each gun period (two BIOS ticks for the machine gun, one for
the cannon) takes one away, and a held trigger fires only while it is at most
32. A held gun therefore halves its rate after about 32 rounds. With the average
in force the separate 32-slot bullet pool is never the limit. At full rate it
holds a single gun's stream (a round expires before the 32nd after it is fired,
so at most 31 are live) but not two overlapping ones: switching from a
full-rate machine gun to the cannon fills the pool within a few steps, and
`shoot` drops cannon rounds, with no bullet or sound, for about two seconds
until older rounds expire. The shared average avoids this in the original by
bringing the cannon in at half rate. The
saved `sustained_fire` setting (Options row "Sustained gunfire",
`--sustained-fire on|off`, default off) lets aircraft guns fire every period and
holds the average at 32, so turning it off mid-sortie resumes as a hot gun
rather than a locked-out one. The setting travels in `weapon_controls`, which
recorded playback rebuilds from the recording, so demonstrations keep the
original cadence; the pistol keeps its own.

Options include independent 0..100 percent music and effects sliders. Zero mutes
that stream while its playback/synthesis continues, so raising the level does not
restart music or leave stale effects. Gain requests are atomic; the PCM callback
applies a short ramp on live changes. Existing music and sound on/off controls
remain available independently of the volume settings.

Alt+Enter and the fullscreen menu option share the saved preference. Fullscreen
uses the current desktop mode on the monitor containing most of the window;
Wayland uses the primary monitor because window positions are compositor-owned.
Returning restores the previous window geometry and maximized state. Switching
resets the simulation timestamp and mouse deltas. CLI switches `--fullscreen`
and `--windowed` override the saved choice for that run; the gunsight and volume
controls also have command-line overrides.

The platform calls `session::update_frame(timestamp, input, accelerated)` with
monotonic seconds. Native GLFW supplies its timestamp; a future browser callback
can supply the requestAnimationFrame timestamp after converting milliseconds to
seconds. Live simulation advances immediately by elapsed game time and renders
its latest state. There is no display interpolation or prediction, and no buffered
frame but the GPU renderer's, which shows each frame a frame late when
`--direct-present off --deferred-readback on` is given: see [the GPU renderer's page](gpu-renderer/README.md#reading-each-frame-back-a-frame-late).
Each integration step is at most 1/60 second. Long foreground intervals are capped
at 100 ms of wall time before fast-forward is applied; suspension resets the
host timestamp, so menus, lost focus and hidden tabs have no catch-up burst.
Fast-forward turns the pilot on foot, looks up and down and glances aside with
Ctrl no faster than without it: the walking controls are taken by the time that
passes for the player, as the mouse is.

Flight evaluates the original force and control laws using the current state,
with elapsed-time integration, exponential inertia and retained fractional
position, velocity and orientation. Walking, falling, projectiles, model spin,
KLA/turret steering and saucer rotation advance on each substep. New collision
contacts react immediately; persistent overlap damage retains its reference-time
cadence instead of multiplying with frame rate. Map and editor
movement also use elapsed time. Small numerical integration differences between
callback cadences are expected; physical speeds and game timings are tested
across regular and irregular callbacks.

A frame is split into steps of 1/60 second and a remainder, so a frame a little
longer than 1/60 or 1/30 second leaves a remainder step of a few microseconds
or a millisecond. The stall protection's angle-of-attack forecast and the
autopilot's vertical-airflow damping look one reference interval ahead from
the rate of change over the previous step. A whole-unit change over so short a
step is mostly rounding, and scaled up to a reference interval it once switched
the stall protection on in level flight and multiplied the pitch rate. Steps
shorter than an eighth of a reference interval (about 4.3 ms) are therefore
measured together, the last estimate holding until they add up to that or a
longer step comes; a longer step is always measured on its own, as before.

The stall protection decides whether to act once per reference interval, as
the original's did, and the steps between hold its decision: while it is on,
each step's pitch target is scaled down whenever the original's own test for
continuing the protection allows; while it is off, none is. Deciding afresh on
every step, with the remainder steps of 60 fps frames or the short steps of
faster displays, switched it on about twice as often as the original near the
stall edge, and the nose's response there was uneven. Scaling every held step
regardless of that test would compound the scaling within an interval and slam
the nose, so the test stays.

AI random decisions, production countdowns, effect lifetimes and authored
animation advance on elapsed-game-time clocks at their original reference pace
(about 29.13 passes per second). This preserves their intended durations without
limiting continuous motion or collision checks to that frequency. Recorded
demonstrations retain their original sampled pose cadence. The explicit
`session::advance` reference-step path remains for native comparison checks;
normal play uses the timestamp entry point.

On the ground at a crawl, below 32 units of forward airspeed (a six-hundredth of
a turn of the airspeed dial), the angle of attack measures only rounding and the
bounce of the undamped suspension. The original's longer passes kept its stall
flag set there; short steps sampled the bounce and the brakes' pull, which
divides by the speed, and the stall light and warning flickered several times a
second. Between elapsed steps the aircraft therefore shows still air there, as
the original reads a stationary aircraft: an angle of an eighth turn, stalled.
The instruments, sound and anything inspecting the aircraft see that; the force
and control laws still get the original's own reading, so no trajectory changes.
Once the brakes bring the aircraft to a full stop it runs no flight pass until the
throttle rises, so the last reading would stay up; as in the original, a
standstill instead shows level airflow and no stall.

Above that crawl, the original's fixed-point arithmetic shapes the ground roll
itself. Its rotations of the velocity between the world and the aircraft round
down, its accelerations and moves are whole units, and its rotation of the
attitude loses turns of a few units. Together they slow the takeoff roll and the
rollout, settle the aircraft lower on its suspension, and hold the tail where the
ground pitch law leaves it. Integrated exactly, the roll reached 1000 units of
airspeed an eighth sooner, rode 20 units higher on a suspension bouncing half as
much again, and rolled out two fifths farther at idle. In ground contact, each
elapsed step therefore takes the reference pass's own change of velocity,
attitude and position, as its share of a reference interval, as the landing
pass's spring and brakes already did. The landing pass measures its change from
its own projection of the body's velocity, which the reference pass leaves as it
is, so the rounding isn't taken twice. Airborne flight is unchanged.

Holding T multiplies elapsed game time by ten, using the same bounded integration
steps. It accelerates enemies, projectiles, production, expiry and the sortie
clock along with the player. Its binding is configurable for flying and walking.
Map inspection, the mission builder and paused play do not accelerate.
Actor movement, production and expiry run across the world. Production caps,
mission censuses and force-field checks remain local to each installation.
Weapon targeting ranges remain gameplay rules. Map and menu screens pause the
sortie. Visual drawing has its own random stream, so resolution, FOV, ground
point density and display frame rate cannot consume gameplay randomness.
Drawing the 3D view on several threads takes that visual stream in the same
order as one thread does: shapes in stippled colours, the only ones that use
it, are drawn whole, one at a time and in turn, so the render thread count
cannot change a frame.

The 3D view is drawn on several of the computer's cores at once, which keeps
high resolutions such as 4K smooth. Each core draws its own strips of the
frame's rows. Every frame is exactly the same picture, pixel for pixel, however
many threads draw it, including the stippled colours' pattern, and the
simulation is untouched. `--render-threads auto` uses the machine's cores, up to
eight, and fewer at small resolutions, where one thread draws a frame faster
than several can share it; `--render-threads 1` draws on the main thread alone,
as before. The setting lasts for that run and is not saved.

Walking retains the ten-unit reference gait as a rate, with fractional
centimetres carried between elapsed-time updates. This gives a steady pace of about
29 metres per second along the axes. T also restores the original fifty-unit
walking stride, accounting for the tenfold clock acceleration already in force;
accelerated walking covers about 25 times the normal distance per real second.
Fractional centimetres carry between updates, including changes in walking speed.
The DOS game applies time scaling twice to walking and also gates steps by its
hardware timer, so its real walking speed varies with rendering frame rate.

Grounded aircraft exits use a heading-relative position just aft of the left
wing, with extra aft clearance for the experimental aircraft. Airborne ejection
still transfers the aircraft's position and velocity without that offset.

Craters retain their original blast volume against enemy structures. They are
excluded from player contact and abandoned-aircraft collisions. The preceding
explosion and physical debris retain their original damage.

`redux.cfg` is a separate, readable settings file under the Redux save directory.
It records display preferences, walking mouse options and keyboard/mouse
bindings independently of the active pilot. CLI display options override it;
menu edits save the current settings. Each modern look is saved as `on`, `off`
or `default`, never chosen, which follows the renderer drawing: on while the
GPU draws, every look and every new one, and off while the CPU does.
Older files saved every look as `1` or `0` whether chosen or not: `1` reads as
chosen on, and `0` as never chosen, but for the replacement models, on by
default then, where `0` reads as chosen off. Rebinding replaces a conflicting binding
within the same control context. Flight and walking can reuse a key. F1-F4 and
Escape retain their interface roles. Original joystick buttons remain supported
for flight, and the analogue flight response is unchanged. While the joystick is
chosen but none is connected, Flight input in Options, under Controls, says that
the keyboard flies. With Classic menus on, the main menu's Control line shows
Keyboard, the input actually in use, and the Options row says no joystick is
found.

With two players on one screen, `game::split_screen` draws the two views with a
`scene_renderer` each, at half the height, one after the other: on the
processor, or with the one GPU backend, whose picture of each view is read back
and joined to the other's, so `--direct-present` and `--deferred-readback` have
no effect there. On macOS that is OpenGL, as in the game for one: Metal draws
only the iPhone app and the capture tool. Each player's view has the other's
aircraft, or the other on foot, added to it. `platform::poll_pad` reads a
controller through GLFW's own table of layouts; of one GLFW doesn't know, the
first two axes fly, and the first five buttons are guns, missiles, throttle up,
throttle down and bombs. The keyboard's player is always the first, whom the
sound is for. The world starts afresh from the embedded White Sands, whichever
campaign is chosen, and the game is never saved.

`redux.cfg` sits at the top of the save directory whichever campaign is chosen;
earlier builds saved it inside the Other Worlds or practice folder while one of
those was chosen, where it was never read back. It also records the campaign or
world group last chosen, as `world_group`, and the menus open on it at the next
start, so a named pilot's open Other Worlds or practice theatres are listed
again rather than the Earth campaign's. The DOS game had only the Earth
campaign. Watching a recorded demonstration or the Other Worlds title animation
does not change it, but opening a theatre, from its list or with the builder's
B shortcut, records the group listed, and activating an open theatre records
that theatre's own group. Recording the group changes only that key in the
file, so settings given on the command line for one run are not saved with it.
The opening still shows the Earth title with the Earth title music whichever
campaign is restored; that campaign's menu music follows.
An explicit `--flight-model` still holds over the restored pilot's
setting. A file without the key opens on Earth, as before. The trainee's
theatres are still forgotten each run, as in DOS.

The airfield is named "RDU International Airport" on the starting-airfield and
survey screens and wherever the tower's text names it, as in its welcome and
the directions some Other Worlds towers give. The DOS text reads
"RDU ^international", and its screens show the caret. The practice theatre
"Mission builder: empty airfields" is called "Builder: empty airfields", which
fits the theatre menus' 27 columns; a theatre saved under the old, cut-off
title shows the new one.

The window's title names the screen shown by the heading or title it draws,
such as "Corncob Redux - Main Menu", a dialog's own heading or a report's title
row, and in flight the latest notice, as before. It is plain "Corncob Redux" on
screens that draw no heading, such as the documentation and the title picture.

Run the checks with `BUILD_TESTING=ON`. Native reference checks remain for
unchanged subsystems. Redux-specific depth, real tower-door occlusion, full-world
visibility, local objectives, enemy production, input, settings and PDF tests
replace assertions that required the old bugs. `tools/rebuild_documentation.py`
regenerates the checked-in manuals and embedded documentation deterministically.
