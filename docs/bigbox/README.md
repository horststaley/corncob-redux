# GEN-94's store: the prototypes

GEN-94 adds a new Other Worlds theatre: a giant home-improvement store you fly
through, orange and white, with its departments, tall shelving, aisle and
department signs, aliens locked in cages, alien vacuums roaming the aisles like
shopping carts, the orb in tool rental, and the airstrip in the garden centre
outside, the only place UFOs fly. Until its name is chosen, it is called
`bigbox` in the code.

This folder holds the first step, for the owner to choose from: the store in
two versions, roofless and enclosed, three names for it with their signs, and
its floor plan. The store is not in any menu yet. The two versions are the
worlds `prototype/bigbox-roofless` and `prototype/bigbox-enclosed`, which only
[corncob_capture](../capture.md) loads. Every model in them is original work,
written by [tools/make_bigbox.py](../../tools/make_bigbox.py) in the world's own
formats: its objects in a CCT, its briefing in a TWR, and its buildings and
fittings as [world scenery](../world-scenery.md), flat polygons that both
renderers draw. [assets/worlds/bigbox/provenance.json](../../assets/worlds/bigbox/provenance.json)
lists each file.

## The two versions

In each picture the roofless store is on the left and the enclosed store on
the right. The `-gpu` pictures are GPU mode with haze, sun lighting, smooth
edges and glow; the `-cpu` pictures are the CPU renderer's original look, in
sixteen colours. [tools/bigbox_stills.py](../../tools/bigbox_stills.py) takes
them, and CI's `bigbox-prototypes` job takes them again on every change.

| View | GPU | CPU |
| --- | --- | --- |
| Down the main aisle from just inside the garden doors, 100 up | [main-aisle-gpu.jpg](main-aisle-gpu.jpg) | [main-aisle-cpu.jpg](main-aisle-cpu.jpg) |
| Down an aisle in tools, from over the main aisle, 120 up | [tools-aisle-gpu.jpg](tools-aisle-gpu.jpg) | [tools-aisle-cpu.jpg](tools-aisle-cpu.jpg) |
| The orb in tool rental, from over the main aisle | [tool-rental-gpu.jpg](tool-rental-gpu.jpg) | [tool-rental-cpu.jpg](tool-rental-cpu.jpg) |
| The garden doors and the sign from the airstrip, 60 up, as after a takeoff | [takeoff-gpu.jpg](takeoff-gpu.jpg) | [takeoff-cpu.jpg](takeoff-cpu.jpg) |
| The garden centre, its UFOs and the store from the south-west, 150 up | [garden-gpu.jpg](garden-gpu.jpg) | [garden-cpu.jpg](garden-cpu.jpg) |
| The entrance and the sign from the car park, 40 up | [entrance-gpu.jpg](entrance-gpu.jpg) | [entrance-cpu.jpg](entrance-cpu.jpg) |
| The whole store from 2,500 up | [overview-gpu.jpg](overview-gpu.jpg) | [overview-cpu.jpg](overview-cpu.jpg) |

![The main aisle in GPU mode: on the left under the open sky, on the right under a grey ceiling with rows of white lights](main-aisle-gpu.jpg)

![The whole store from above in GPU mode: on the left its departments, shelving and tool rental open to the sky, on the right under its flat grey roof](overview-gpu.jpg)

The store is big enough to fly through: the game's aircraft is about 52 units
long and 58 across its wings, and its control tower stands 320 high. The store
is 4,800 by 3,000 inside, its walls 400 high. Its main aisle is 400 wide, from
the garden doors, 400 wide and 300 high, to the east wall; the aisles between
the shelving are 200 wide, and the shelves 120 to 220 high. The airstrip, seven
runway pieces and two ends like White Sands', runs down the garden centre
toward the garden doors, so that an aircraft taking off flies straight into
the store. The enclosed store's ceiling is at 400.

## What each costs and risks

Both versions need the same new engine work for the build-out: the walls,
shelves, signs and cages must stop an aircraft, as the original's buildings
do, and the chase camera must stay out of them, as it already stays out of the
original's solid objects. The enclosed store adds its roof to the same
collision, and that is all it adds to the engine.

| | Roofless | Enclosed |
| --- | --- | --- |
| Flight | Unrestricted: over the walls and shelving as well as down the aisles. | Inside, the ceiling at 400 caps it; outside, over the garden centre and the car park, it is unrestricted. |
| Ceiling | None. | A new collision with the roof, from below and from above, with the same box collision the walls and shelves need: flying into it would crash the aircraft, as flying into a building does. |
| Camera and horizon | The sky and the horizon show above the walls, as in any theatre. | Inside, the ceiling and walls hide the sky and the horizon, except through the garden doors and the entrance; the rows of lights and the aisles show which way is up, and the cockpit's artificial horizon works as ever. The chase camera, which sits behind and above the aircraft, must be kept under the ceiling as well as out of the shelving. |
| Space sequence | As in any expansion theatre: above half the atmosphere's height, 7,680 here, anywhere. | The same outside: an aircraft that leaves by the garden doors can still climb to space over the garden centre. Inside, the ceiling at 400 stops it long before. The trigger itself does not change. |
| Modern looks | All of them, as in any theatre. | Sun lighting lights the faces inside by the sun, as if there were no roof; the white lights on the ceiling do not glow. Clouds, about 1,000 up and higher, stay above the roof. |
| CPU renderer | 4,600 polygons in view down the main aisle, at about 6 ms a frame at 1920x1080 here, against about 1.2 ms for a view across Milk Runs. | 4,864 polygons, the roof's lights and trusses added, at 6 to 7 ms. |
| Risk | Players can fly over the shelving and skip the aisles, so the missions cannot count on the aisles. | The aisles are the way through, so the missions can use them; a camera or collision mistake at the ceiling is the new risk. |

The frame times are this machine's, with the CPU renderer's threads on 24
cores; CI's job times both renderers on its runner, where Mesa's software
OpenGL draws the GPU's frames.

**Recommendation: the enclosed store.** Flying through a giant store, down its
aisles under its lights, is the point of the theatre, and the enclosed store
makes the aisles the way through. It costs the engine little more than the
roofless one, since walls and shelves need the same collision, and it keeps
the open sky, the UFOs and the climb to space over the garden centre outside.

## Names

Three original names for the store, each on its sign, white on orange as the
store wears it over its entrance and its garden doors. None uses a real
store's name, logo, sign or slogan.

| Name | Sign |
| --- | --- |
| **Cobworks**, Home & Yard (recommended) | [sign-cobworks.png](sign-cobworks.png) |
| **Hangar 9**, Home Supply | [sign-hangar-9.png](sign-hangar-9.png) |
| **Plank & Bolt**, Home Improvement | [sign-plank-and-bolt.png](sign-plank-and-bolt.png) |

![Cobworks, Home & Yard: white block letters on an orange panel, on a grey wall under an orange band, above the entrance](sign-cobworks.png)

**Recommendation: Cobworks.** It is short, so its sign stays large and cheap
in polygons, it belongs to Corncob and to nothing else, and it says what the
store is. Hangar 9 nods to the airstrip and the original's nine airfields;
Plank & Bolt is the plainest. The prototypes wear Cobworks' sign.

## Floor plan

![The store from above: the garden centre and its airstrip on the left, the store on the right with the main aisle across its middle, lumber, tools, paint and tool rental north of it, lighting, bath and toilets, plumbing and hardware south of it, and the car park below](floor-plan.png)

North of the main aisle are lumber, by the garden doors, then tools, paint and,
in the north-east corner, tool rental, where the orb stands among the rental
machines. South of it are lighting, bath and toilets, with toilets on show
along the main aisle, plumbing and hardware. The entrance is in the south wall,
on the car park, and a centre aisle runs north from it across the main aisle;
there are no checkouts. The locked cages stand at the ends of the shelving on
the main aisle, four in tools, two in lighting and one each in plumbing and
hardware: every caged item is an alien. The garden centre, outside to the west
behind its fence, has beds of plants either side of the airstrip, and the UFOs
fly over it alone. The vacuums roam the main aisle and the centre aisle.

In the prototypes, the original's aliens stand in the cages and its ground
vehicles in the aisles, to show where they go and how big they are; the
build-out gives them their own original models.

## How the pictures are made

```sh
python3 tools/make_bigbox.py --pictures docs/bigbox             # the world's files, the floor plan and the signs
python3 tools/bigbox_stills.py build-rel/corncob_capture docs/bigbox   # the stills, with Pillow
```

`python3 tools/make_bigbox.py --check` confirms that the world's files hold
what the script writes.
