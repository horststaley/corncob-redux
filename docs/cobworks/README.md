# COBWORKS, Home & Yard

GEN-94 adds a new Other Worlds theatre: COBWORKS, Home & Yard, a giant
home-improvement store you fly through, orange and white, with its
departments, tall shelving, aisle and department signs, aliens locked in
cages, alien vacuums roaming the aisles like shopping carts, the orb in tool
rental that holds up the roof, the airstrip in the garden centre outside, the
only place UFOs fly, and six missions in and round the store. Its name is original, and nothing in it uses a real store's name, logo,
sign or slogan.

The store is the world `other_worlds/cobworks`, last in the Other Worlds menu,
after White Sands, with its own career files like any other world's; it is not
one that completing the campaign needs. It is written by
[tools/make_cobworks.py](../../tools/make_cobworks.py) in the world's own
formats: its objects in a CCT, its briefing in a TWR, and its buildings and
fittings as [world scenery](../world-scenery.md), flat polygons that both
renderers draw. The scenery, the layout, the briefing's text and the pictures
here are original work. The briefing's first line, the sun, gravity, air, stars
and atmosphere, is Morning's, from the original's `morning.twr`, so that the
aircraft flies as it does there. The objects are the original game's own, as
its worlds place them: the runway pieces and ends, the control tower and its
doorway, the aircraft, the UFOs, the orbs, the aliens, the ground vehicles, the
missions' targets and the roof's forcefield slabs. All but the aliens and the
ground vehicles are drawn with the original's models; with replacement models
on, as in the GPU half of the pictures here, the fork's replacement models
stand in for the original's where it has one, such as its orb, as they do in
every world. The aliens and the ground vehicles are drawn with the store's own
models, on both renderers and whatever the setting, in this world alone:
[the aliens and the vacuums](#the-aliens-and-the-vacuums) shows them.
[assets/worlds/cobworks/provenance.json](../../assets/worlds/cobworks/provenance.json)
lists each file.

## The roof

The store is enclosed, under the roof the original's theatres put over their
orbs. Milk Runs, Midnight, Wasteland, Tundra, Quari, Iceworld, Arrakis and
others roof an orb about 112 up with a level slab of forcefield over it, most
often at 328 but anywhere from about 225 to over 1,200, some with forcefield
walls round the orb as well and some with the slab alone. The store's roof, at
1,200 and 200 over its walls, is its own measure, as the owner asked. That slab
is the original's `forcefield_z` object, 655.32 units square, drawn as a flat
coloured square, which hurts an aircraft that touches it.

COBWORKS' roof is forty of those slabs, eight by five, edge to edge over the
store, each overlapping the next by two hundredths of a unit so that no seam is
left between them, alternately orange and white: the original's forcefield in
its second and seventh colours, the second being the store's orange. They float
at 1,200, 200 above the tops of the walls, so that the sky shows all round the
store between the walls and the roof, and an aircraft can fly in or out through
the gap. They are the original's objects, placed in the store's CCT as the
original's worlds place them, so they behave as the original's do, but for
what takes them down:

- they do not stop an aircraft: one that touches a slab is damaged, two hits
  at a time and at most once in 200 ticks, as by any forcefield, and flies on
  through it, as through the original's;
- they are as thin as the original's, 60 units for that damage, so the gap is
  170 clear between the walls' tops at 1,000 and the slabs' undersides;
- shots reveal them, as they do any forcefield, but do not damage them;
- when the orb in tool rental is destroyed, the whole roof goes, as the owner
  asked, though the missions' other orbs stand.

### The one rule COBWORKS changes: what takes the roof down

In the original, a neighbourhood's forcefields go once none of its orbs stands
and one lies destroyed, whatever each orb's goal. The neighbourhood is a tile
about 21,000 across, so the whole COBWORKS site is one, and the missions' six
orbs would hold the roof up until the last of them fell. The owner chose one
orb per mission, with tool rental's staying the orb that takes the roof down.

So a world can choose the rule its forcefields keep. `world::theatre` has a
`forcefields` setting, `any_orb` or `target_orbs`:

- `any_orb` is the original's rule, exactly as before. Every original world,
  and every saved copy of one, keeps it; no file sets it, and nothing else
  reads the setting.
- `target_orbs` counts only the orbs whose goal is their own destruction,
  qualities 0 and 4, in the same neighbourhood and in the same way. Orbs with
  other goals, such as clearing the vehicles, don't hold the forcefields up.
  Only COBWORKS chooses it, in the fork's own table of its worlds, and a saved
  COBWORKS takes it from there on loading, as it takes its scenery.

Tool rental's orb has quality 0. `forcefield_rule_checks` checks both rules on
the same orbs and forcefields, that every original world keeps `any_orb`, and
that COBWORKS's roof stands while the missions' other orbs fall and goes with
tool rental's. Captures of an Iceworld enclosure with none, one or all five of
its orbs destroyed, on both renderers, are byte for byte master's.

The flat grey ceiling of the first prototype, which read as runway overhead,
is gone.

## Sizes, and how an aircraft turns inside

The game's aircraft is about 52 units long and 58 across its wings; its control
tower stands 320 high.

| | First prototype | Now |
| --- | --- | --- |
| The store inside | 4,800 by 3,000 | 5,200 by 3,200 |
| Walls | 400 high | 1,000 high, with an orange band along their top 100 outside, and inside an orange band from 340 to 540 and a white stripe from 300 to 320 |
| Roof | a flat ceiling at 400 | forcefield slabs at 1,200: a gap of 200, 170 clear |
| Main aisle, garden doors to the east wall | 400 wide | 800 wide |
| Garden doors | 400 wide, 300 high | 600 wide, 600 high |
| Entrance, on the car park | 400 wide, 220 high | 400 wide, 400 high |
| Aisles between the shelving | 200 wide | 240 wide |
| Front and back aisles, along the south and north walls | 300 and 200 deep | 400 and 400 deep |
| Shelving | 120 to 220 high | 160 to 320 high |

The flight model sets the store's sizes. At the store's heights the aircraft
flies at 60 to 130 units a second; banked hard, at 80 degrees, with the stick
full back, it turns about 25 degrees a second, so that:

- a U-turn takes about 7 seconds and needs 390 to 450 units across, from the
  slowest to the fastest of those speeds, and the aircraft sinks 150 to 200
  units through it unless the pilot adds height;
- a turn of 90 degrees has a radius of about 200 to 225.

So the aircraft can turn inside in three ways:

- **Over the shelving.** The shelving stops at 320 at most and the roof starts
  at 1,170, so above the shelving there are 850 units of open air over the whole
  store, 5,200 by 3,200, room to circle without coming near a wall.
- **In the main aisle.** At 800 wide, it holds a hard U-turn at any speed, with
  room to spare for the wings either side, even below the tops of the shelves.
- **Into and out of the aisles.** A 90-degree turn from the main aisle into an
  aisle, swinging wide from the main aisle's far side, fits its 800; at an
  aisle's far end, the front and back aisles, 400 deep, hold the turn out of
  it, or the aircraft climbs over the shelving.

A 240-wide aisle leaves 91 units either side of the wings flying straight
down it; turning inside one is not possible, and is not meant to be. The
shelving is solid, and the aircraft's middle keeps 20 units off it, so the
aircraft has the middle 200 of an aisle to fly in.

These figures come from corncob_capture, flying the original's flight model in
the store with the stick held, for example:

```sh
corncob_capture --world=other_worlds/cobworks --flight --pilot=9000,9400,650 \
    --attitude=0,0,-80 --speed=5000 --stick=0,512 --frames=41 --fps=4 --output=turn/%04d.png
```

## Pictures

In each picture GPU mode, with haze, sun lighting, smooth edges and glow, is on
the left, and the CPU renderer's original look, in sixteen colours, on the
right. [tools/cobworks_stills.py](../../tools/cobworks_stills.py) takes them,
and CI's `cobworks` job takes them again on every run of the Build workflow,
which a change to the code, the assets, the tools or the workflows starts; a
change to the docs alone does not.

| View | Picture |
| --- | --- |
| A free flight's start: the aircraft on the runway, lined up for the garden doors, from the chase camera | [start.jpg](start.jpg) |
| The free flight's aircraft and its three spares, parked beside the runway, from across it | [spares.jpg](spares.jpg) |
| The livery on the inside walls: the south-east corner over hardware, 250 up | [inside-walls.jpg](inside-walls.jpg) |
| Down the main aisle from just inside the garden doors, 150 up | [main-aisle.jpg](main-aisle.jpg) |
| The roof and the gap over the walls, from inside, 450 up | [roof-from-inside.jpg](roof-from-inside.jpg) |
| The garden doors, the sign, the walls and the roof floating over them, from the garden | [garden-doors.jpg](garden-doors.jpg) |
| The whole store and what is round it, from 3,000 up | [overview.jpg](overview.jpg) |
| Down an aisle in tools, from over the main aisle, 140 up | [tools-aisle.jpg](tools-aisle.jpg) |
| The orb in tool rental, from over the main aisle | [tool-rental.jpg](tool-rental.jpg) |
| An alien in its cage in tools, from the main aisle | [caged-alien.jpg](caged-alien.jpg) |
| A vacuum setting off east down the main aisle | [vacuum.jpg](vacuum.jpg) |
| The garden doors and the sign from the airstrip, 60 up, as after a takeoff | [takeoff.jpg](takeoff.jpg) |
| The entrance and the sign from the car park, 60 up | [entrance.jpg](entrance.jpg) |
| The approach from the road: the roundabout, the road sign and the store beyond the car park, 60 up | [road.jpg](road.jpg) |
| A pass over the car park, 120 up, east along its rows | [car-park.jpg](car-park.jpg) |
| The loading dock and its lorries on the north wall, from the north-east | [loading-dock.jpg](loading-dock.jpg) |
| Gap Run's targets: the gap under the roof at the store's south-east corner and the site on that corner, from outside, just above the roof | [gap-run.jpg](gap-run.jpg) |

![A free flight's start: the aircraft on the runway from behind, lined up for the garden doors under the store's sign](start.jpg)

![Four aircraft parked in a line beside the airstrip's runway, noses toward it, the garden centre's fence and trees behind](spares.jpg)

![The store's south-east corner from inside: a wide orange band along both walls over the shelving, a white stripe below it at the shelves' tops](inside-walls.jpg)

![Down the main aisle: the shelving and its signs either side, the orange and white roof above and the sky between the roof and the walls](main-aisle.jpg)

![The roof from inside: orange and white slabs edge to edge, the sky in the gap above the walls, the shelving of tools and paint below](roof-from-inside.jpg)

![The garden doors from the garden: COBWORKS, Home & Yard on the wall above them, the orange band along the wall's top and the roof floating over it](garden-doors.jpg)

![The whole store from above: the orange and white roof over the walls, the garden centre with its airstrip and control tower, the car park with its cars, the road and its roundabout, the strip of units and the trees along the road](overview.jpg)

![The approach from the road: the roundabout, the tall COBWORKS sign by the road, the car park full of cars and the store behind](road.jpg)

![A pass over the car park: rows of parked cars, light poles, and the store's wall and sign on the left](car-park.jpg)

## Outside

Round the store, in the same flat orange and white style, built by
[tools/make_cobworks.py](../../tools/make_cobworks.py):

- **The car park**, with cars in about two bays in three, light poles along
  and between its rows, and trolley bays either side of the entrance. Eight
  bays of the far row are kept free, toward the east.
- **An access road** south from the entrance to a **roundabout**, on a road
  from west to east, with white dashes down its middle.
- **A tall roadside sign** on a pole by the access road, with the store's
  name on both faces.
- **A strip of six small units** across the road, each with a coloured fascia,
  a window and a door, and no names, behind a forecourt.
- **The loading dock** on the north wall, toward tool rental: four roller
  doors, two lorries backed up to them and stacks of pallets on a grey apron.
- **The lumber yard**, east of the store: stacks of lumber and of blocks on a
  grey yard.
- **Garden stock**: sheds for sale along the garden centre's north fence, and
  planters and stacks of pavers along its south.
- **Trees** along the road, along the car park's south edge and behind the
  units.

The units, the lorries, the sheds and the stacks of lumber are solid, as the
walls are. The cars, poles, signs, pallets and trees are not.

Most of the outside has far models: cars become blocks from 1,500 units off
and their roofs alone from 3,000, and roads lose their dashes. Trees keep only
their crowns, and the lights, units and lorries lose their detail.

The outside's polygon budget is that no view of the store and what is round
it draws more than 3,000 polygons. The heaviest views are the approach from
the road, the overview and the main aisle, which see the most.
[tests/world_scenery_checks.cpp](../../tests/world_scenery_checks.cpp) holds
those three views to that budget, the missions' objects included; other views
were measured, not tested. At 1920x1080 here,
the approach from the road draws 2,730 polygons on the CPU renderer in 4.4 ms
a frame, and 3,120 on the GPU in 8.3 ms; the budget is the CPU renderer's, as
the GPU also counts the strokes of the fork's replacement orbs and the
replacement aircraft. On master at 41042bd, before the spares and the livery,
the approach draws 2,730 and 3,214, the main aisle 2,593 and 3,077,
and the overview 2,233 and 2,718. With [the spares](#spare-aircraft) and
[the livery inside](#the-livery-inside) the approach draws 2,831 on the CPU
renderer and 4,278 on the GPU, the main aisle 2,688 and 4,135, and the overview
2,335 and 3,782.

## Missions

Six missions, as the owner chose them, each in the tower's briefing with its
direction and distance from the airstrip and a start in the air, as the
original's missions have. Each has its own orb at its spot, and the orb's
quality is its goal, as in the original's worlds. The whole site is one
neighbourhood to the original's goals, so each kind of goal is one mission's
alone. The floor plan numbers each mission's orb.

| | Mission | Goal: the orb's quality | What it sends you after | Start |
| --- | --- | --- | --- | --- |
| 1 | Aisle Patrol | 3: the ground vehicles and their sites | the three vacuums roaming the aisles, and two vacuum docks in the front aisle that send out more; the orb is in the front aisle by the entrance | in through the garden doors, at 300, east along the main aisle |
| 2 | Garden Party | 5: the saucers and their sites | the two UFOs over the garden centre and a UFO pad at its north-west corner; the orb is in its south-west corner | over the airstrip, at 400, heading for the garden doors |
| 3 | Gap Run | 2: the KLA and AAA sites | KLA and AAA sites on the walls' tops at the four corners and over the loading dock, in the gap under the roof; the orb is on the loading dock | south of the store at 1,085, level with the gap, heading north for it |
| 4 | Parking Enforcement | 1: the fuel dumps and tets | four tets in the car park's free bays, and four fuel tankers, two on the loading dock and two in the lumber yard; the orb is among the tets | south of the road at 600, heading north up the access road, over the roundabout and the road sign |
| 5 | Pest Control | 7: the aliens | the aliens in the cages, which stir only for a pilot on foot and fall only to bullets, the cannon's or the pistol's; the orb is on the main aisle, opposite the cages in tools | at the east end of the main aisle, at 300, heading west |
| 6 | Next Door | 6: the mindbenders | three mindbenders on the units' forecourt; the orb is on the grass just west of it | over the road from the west, at 300, heading east |

Tool rental's orb, quality 0, is the seventh: destroying it is its own goal,
and the roof stands for it alone ([the rule](#the-one-rule-cobworks-changes-what-takes-the-roof-down)).
The targets are the original's objects, with the flags and timers its worlds
give each kind; the sites and the vacuums are at quality 1, so that the store
is not the hardest place to fly. The KLA and AAA sites on the walls see the
whole site, as the original's do theirs, so they fire on the other missions
too until Gap Run clears them.

## What each part costs and risks

| | |
| --- | --- |
| Roof's collision | The slabs keep the original's forcefield contact, which damages an aircraft but doesn't stop it, as the owner asked. A camera block over them keeps the chase camera under the roof inside the store and above it outside. The block stays after tool rental's orb is destroyed, so the camera then stays below 1,170 inside, though the roof has gone. |
| Walls and shelving | Solid boxes in the store's [scenery](../world-scenery.md#solid-boxes-and-camera-blocks). They stop an aircraft as the original's buildings do: it bounces back at half speed and takes their 75 hits, at most once in 200 ticks. They stay solid however damaged it is. The aircraft's middle keeps 20 units off them, so it flies down a 240-wide aisle in the middle 200. A walking pilot stops at them, and the chase camera stays on the aircraft's side of them. Signs, cages, the toilets and tool rental's counter and machines aren't solid. |
| Camera and horizon | The gap shows the sky and the horizon all round the store at the walls' tops, and through the garden doors and the entrance. Inside, the roof and the walls hide the rest, and the cockpit's artificial horizon works as ever. The chase camera stays out of the walls, the shelving and the roof's slabs. |
| Space sequence | Unchanged: above half the atmosphere's height, 7,680 here. The roof at 1,200 does not stop a climb: an aircraft that climbs through it from inside is damaged and climbs on. Outside, over the garden centre, or out through the gap, it can climb to space unhurt, as in any expansion theatre. |
| Modern looks | All of them. Sun lighting lights the faces inside by the sun, as if there were no roof. Clouds, with that look, take their layer from the world's sky and air, the same in every session: COBWORKS' clouds have their bases from about 1,050 up, over the walls' tops, so none drifts into the store, though one may drift through the gap under the roof. A test holds them there. |
| Frame times | Down the main aisle at 1920x1080 here, the CPU renderer draws 2,593 polygons in about 4.5 ms a frame. That compares with about 1.5 ms for a view across Milk Runs. Mesa's software OpenGL draws the GPU's 2,983 in about 7.3 ms, about 1.9 ms of it the missions' orbs. Pieces out of view are left out, and distant shelving, beds, cages and signs are drawn plainer. [Frame times](#frame-times) gives the steps. |
| Risk | The roof goes with tool rental's orb, so once it is destroyed the store is open to the sky; the missions can count on that or end with it. |

The frame times are this machine's, with the CPU renderer's threads on 24
cores; CI's job times both renderers on its runner.

## Frame times

Each renderer's mean frame time at 1920x1080, in milliseconds, on this
machine's 24 cores, with Mesa's llvmpipe as the GPU. The looks are off, as in
CI's timing.

Each step's polygons are those the GPU renderer drew. The missions' step
includes the airstrip's control tower and its doorway, 22 polygons. The last
step, the store's models, draws the eight aliens and the three vacuums with
their own models, 27 and 30 polygons each, in every view, as the original
draws every object in range; it costs about 300 polygons and, within this
machine's noise, no time.

| View | Step | CPU | GPU | Polygons |
| --- | --- | --- | --- | --- |
| Down the main aisle, CI's view | the prototype | 4.75 | 8.95 | 4,116 |
| | culling | 4.26 | 8.76 | 3,037 |
| | far models | 4.30 | 5.47 | 2,307 |
| | the outside | 4.25 | 5.52 | 2,504 |
| | the missions | 4.27 | 7.85 | 2,680 |
| | the store's models | 4.54 | 7.33 | 2,983 |
| From the garden doors, looking away into the garden | the prototype | 1.72 | 4.53 | 4,116 |
| | culling | 1.67 | 4.42 | 1,118 |
| | far models | 1.32 | 4.02 | 734 |
| | the outside | 1.44 | 4.04 | 805 |
| | the missions | 1.43 | 4.26 | 981 |
| | the store's models | 1.23 | 3.96 | 1,284 |
| The overview, from high to the south-west | the prototype | 2.36 | 7.68 | 4,116 |
| | culling | 2.49 | 7.69 | 3,951 |
| | far models | 1.87 | 5.42 | 1,705 |
| | the outside | 1.98 | 5.78 | 2,224 |
| | the missions | 1.74 | 6.69 | 2,400 |
| | the store's models | 1.91 | 6.67 | 2,703 |
| The approach from the road | the outside | 3.70 | 6.72 | 2,641 |
| | the missions | 3.80 | 7.58 | 2,817 |
| | the store's models | 4.38 | 8.33 | 3,120 |
| A pass over the car park | the outside | 2.97 | 4.79 | 2,192 |
| | the missions | 3.14 | 5.37 | 2,368 |
| | the store's models | 3.55 | 6.48 | 2,671 |

The missions' cost on the GPU is their six orbs. The GPU renderer draws the
fork's replacement orb, which it draws in every world, with its panel lines as
thin strokes, and has no far model for it, so on llvmpipe each orb costs about
0.3 ms wherever it is, behind a wall or not. Down the main aisle, moving the
six away brings the frame back from 7.8 ms to 5.9; without replacement models
it is 5.8. The orb is shared by every world, so this change leaves it as it
is; a hardware GPU draws the strokes itself.

The far models, in [tools/make_cobworks.py](../../tools/make_cobworks.py), are
plainer stand-ins drawn from a distance:

- **Shelving**, from 1,500 units off: a band of the goods' colours along each
  shelf, without the bays, beams and uprights.
- **The garden centre's fences and beds**, from 1,500: the fence posts as flat
  slats, and the beds as plain green blocks, without their plants.
- **Cages**, from 1,000: the frame and corner bars alone.
- **Signs**, once each cell of their letters is about two pixels high at
  1920x1080: the board without its letters. That is 5,000 units off for a
  department's sign and 3,000 for an aisle's number.

The distances are measured from the nearest point a model reaches.

Plain lines for the far shelving's frame would cost more than they save. The
GPU renderer draws a thin stroke pixel by pixel, as the CPU renderer does, and
the aisle's frame took 14.5 ms with them.

With nothing to draw, Morning takes 2.3 ms on the GPU, and Milk Runs, with
7,019 polygons, 4.6 ms.

Before the far models, the GPU's frame down the main aisle split like this on
llvmpipe:

- **2.4 ms on the CPU, clipping each polygon** as the CPU renderer clips it,
  so that both fill the same pixels.
- **3.3 ms in llvmpipe's vertex work and binning.**
- **2.7 ms in its fill and the readback.**

Uploading the frame's vertices takes 0.2 ms of it. Keeping the store's
scenery in a buffer on the GPU, uploaded once, would save at most that much.
It would also have to leave out the CPU renderer's clipping, so that the two
renderers might no longer fill the same pixels. The far models were the
better step, and the buffer was dropped. The cost grows with the
size of the frame: looking away, 1.3 ms at 320x180 against 4.4 ms at
1920x1080. So llvmpipe is drawing the store's large, near polygons in
software, on the CPU. CI's runner, with few cores, takes about 24 ms. A
hardware GPU does the last two parts itself.

## The scripted flight

`cobworks-aisle` is a scripted flight down the store, as `white-sands-landing`
is a landing at White Sands ([docs/frame-times.md](../frame-times.md)). It
starts over the airstrip, 600 short of the garden doors, at 150 and half
throttle, flies in through them and holds 150 down the middle of the main aisle,
past the departments' shelving, signs, cages and the Pest Control orb, for 31
seconds, ending about 500 short of the east wall. Its pilot works the stick
alone, from the aircraft's state, so every run flies the same path, on either
renderer, at any frame rate. `tests/world_scenery_checks.cpp` checks that it
stays on the aisle's middle, unhurt, and CI's `cobworks` job flies it with both
renderers and checks that they fly the same path.

```sh
corncob_capture --scene=cobworks-aisle --frames=930 --size=1920x1080 --output=frames/%04d.png
Corncob --scene cobworks-aisle --frame-times store.csv
```

To time the store in GPU mode on a Mac, as for the landing in
[docs/frame-times.md](../frame-times.md#measuring-on-your-computer), with the
same `off` and `on` lists of flags:

```sh
mkdir -p frame-times
./corncob/Corncob.app/Contents/MacOS/Corncob --scene cobworks-aisle --frame-times frame-times/store-cpu-looks-off.csv --renderer cpu "${off[@]}"
./corncob/Corncob.app/Contents/MacOS/Corncob --scene cobworks-aisle --frame-times frame-times/store-gpu-looks-off.csv --renderer gpu "${off[@]}"
./corncob/Corncob.app/Contents/MacOS/Corncob --scene cobworks-aisle --frame-times frame-times/store-gpu-looks-on.csv --renderer gpu "${on[@]}"
./corncob/Corncob.app/Contents/MacOS/Corncob --scene cobworks-aisle --frame-times frame-times/store-gpu-replacements-only.csv --renderer gpu "${off[@]}" --replacement-models on
```

The last line is the GPU with only the replacement models on: on llvmpipe they
are what the missions' orbs cost ([frame times](#frame-times)).

## Floor plan

![The store from above: the garden centre and its airstrip on the left, the store on the right with the main aisle across its middle, lumber, tools, paint and tool rental north of it, lighting, bath and toilets, plumbing and hardware south of it, the car park, the roads and the units below, the loading dock above and the lumber yard to the right, and the six missions' orbs, numbered, with their targets](floor-plan.png)

North of the main aisle are lumber, by the garden doors, then tools, paint and,
in the north-east corner, tool rental, where its orb, the one the roof stands
for, stands beside the rental machines. South of it are lighting, bath and toilets, with toilets on show
along the main aisle, plumbing and hardware. The entrance is in the south wall,
on the car park, and a centre aisle runs north from it across the main aisle;
there are no checkouts. The locked cages stand at the ends of the shelving on
the main aisle, four in tools, two in lighting and one each in plumbing and
hardware: every caged item is an alien. The garden centre, outside to the west
behind its fence, has beds of plants either side of the airstrip, and the UFOs
fly over it alone. The vacuums roam the main aisle and the centre aisle. The
airstrip, seven runway pieces and two ends like White Sands', runs down the
garden centre toward the garden doors, so that an aircraft taking off flies
straight into the store. Its control tower stands north of it, as White Sands'
stands by its runway, and makes the airstrip home, as the original's towers do
within about 2,700 of themselves: a landing or a crash landing there counts as
at home, and a pilot on foot there needs no rescue van.

## The free flight's start

A free flight starts on the airstrip as the original's worlds' do. The pilot
starts on foot at the world's start, beside the runway, and boards the aircraft
parked there, which the original's rules move 80 south onto the runway's centre
line, heading east for the garden doors. With the throttle open and the stick a
little back, it leaves the ground about 730 down the runway, with some 1,450
of it still ahead, and flies on toward the doors. The six missions keep their starts in the air.

The tower sets the start each turn, 1,280.71 west and 160 south of itself. The
original's towers stand 240 north of their runways' centre lines, so that their
start is 80 north of it, beside the runway. COBWORKS' tower stood only 160
north, which put the start on the centre line and the boarded aircraft 80 south
of it, on the grass. It now stands 240 north, as the original's do.
`world_scenery_checks` flies the takeoff from the pilot's start on foot, and
CI's `cobworks` job flies it with both renderers, which must fly the same path.

## Spare aircraft

Three spares are parked beside the airstrip, as the original's airfields park
theirs: the original's aircraft, with the flags its worlds give a parked one,
in a line west from the start, 72 apart, nose to the south-east toward the
runway and tail down. The first in the line is the one a free flight boards.
The original lines up the aircraft by a tower this way each turn while the
pilot is within about 2,700 of it, so the line is where they stand in play
too. They stand 20 clear of the runway's edge, behind the start and away from
the takeoff, and far from the tower.

A pilot who bails out or crashes walks to one and boards it where it stands,
then taxis onto the runway. `world_scenery_checks` takes off, bails out over
the runway, lands, walks back and boards the first spare.

The GPU renderer draws each with the fork's replacement aircraft, about 340
polygons, at any distance, so the spares add about 1,030 polygons to the GPU's
count in every view and 66 to the CPU's. The GPU's frame times on llvmpipe
did not change measurably.

## The livery inside

The walls' inner faces wear the store's livery, all the way round: a wide
orange band from 340 to 540, over the tallest shelving at 320, and a white
stripe at shelf height, from 300 to 320. Over the entrance, whose top is at
400, the band starts there; over the garden doors, at 600, there is none. Both
are flat polygons in the palette's orange and white, half a unit inside each
wall's face, as the band outside is half a unit outside it, so that the CPU
renderer draws them in its sixteen colours as the GPU does;
`world_scenery_checks` looks at the east wall with it. The outside keeps its
look. They add two polygons to each of the walls' seventeen pieces that rise
from the floor and the band to the one over the entrance, 35 in all, and no
measurable time on either renderer.

The original's aliens stand in the cages and its ground vehicles in the aisles,
drawn as [the store's own](#the-aliens-and-the-vacuums).

## The aliens and the vacuums

The aliens and the ground vehicles are the original's objects, with its rules,
but this world draws them with models of its own, original work made by
[tools/make_cobworks.py](../../tools/make_cobworks.py) in the
[replacement models'](../replacement-models.md#a-worlds-own-models) format:
[alien.model](../../assets/worlds/cobworks/alien.model) and
[vacuum.model](../../assets/worlds/cobworks/vacuum.model). Both renderers draw
them, in the view and on the map alike, whether replacement models are on or
off, and no other world does.

- **The alien** is a squat, six-sided figure on three black legs, with two eyes
  on stalks, arms out and a price tag hanging from its right hand. Its body is
  coloured by its quality, as the original's alien is.
- **The vacuum** is a canister vacuum on four small wheels, with its hose arched
  over its lid to a floor head at the front, a single eye on top of the hose and
  a lamp on a stalk at the back. Its body and wheels are coloured by quality,
  as the original's ground vehicle is, and the lamp blinks when the original's
  would.

Each replaces the original's near model, the one Redux draws at every
distance, though the original switched to plainer ones far off, and stays within that model's bounds, give or take a little, so the
chase camera sees the object it always did; the original's hits are unchanged.
Neither is animated, as the original's are not.

## The sign

![COBWORKS, Home & Yard: white block letters on an orange panel, on a grey wall under an orange band, above the entrance](sign-cobworks.png)

The store wears its sign over the entrance and over the garden doors.

## How the pictures are made

```sh
python3 tools/make_cobworks.py --pictures docs/cobworks             # the world's files, the floor plan and the sign
python3 tools/cobworks_stills.py build-rel/corncob_capture docs/cobworks   # the stills, with Pillow
```

`python3 tools/make_cobworks.py --check` confirms that the world's files hold
what the script writes.
