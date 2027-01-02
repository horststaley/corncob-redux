# Stanfrost Shopping Center

GEN-245 adds a new Other Worlds theatre: an open-air shopping centre at
Christmas, under snow, with more snow falling. You take off from a runway in
its north car park and fly down its walkways, over its roofs, or land and walk.

It has five big stores, some sixty shops with made-up names, a tall tree with
twinkling lights in the plaza, Santa in a pavilion with a line of alien children
waiting, and shoppers walking about. It has [a mission to fly](#the-mission) and
[two on foot](#the-missions-on-foot), and nothing here attacks until you hit one of
its flying saucers.

It is the world `other_worlds/snowmall`, last in the Other Worlds menu, with its
own career files like any other world's; it is not one that completing the
campaign needs. [tools/make_snowmall.py](../../tools/make_snowmall.py) writes it,
in the same formats as [COBWORKS](../cobworks): its objects in a CCT, its
briefing in a TWR, its shops and snow as [world
scenery](../world-scenery.md), and two [models](../replacement-models.md). [assets/worlds/snowmall/provenance.json](../../assets/worlds/snowmall/provenance.json)
lists each file.

## The mission

**Present Danger**: five flying saucers hover over the car parks. They are after
the presents under the big tree. Shoot all five down and the mission is won, with
the usual message, score and career record. F2 lists it with its briefing, and
starts it in the air west of the runway; it can be flown from the runway or on
foot just as well.

**The mall can still be explored in peace.** The saucers doze at their posts, 450
up, over every roof, and leave you alone until you hit one. The first hit on any
of them, a stray shot or a collision included, wakes all that are left. The game's
radio box says so. Then they fly over the mall, and send homing KLAs. They are of
the original's strength 1, where 0 is the weakest and 7 the strongest.

**Awake, they stay over the mall.** The original's circle the runway, and may fly
any distance from it. The mall's fly the same way, but round the tree in the plaza,
about 1,450 up, and one that passes the mall's edges turns back. They steer apart
when two come within 1,500 of each other, so they don't gather over the tree. To the
west, south and east the edges are those of the outermost shops and car parks. In the
north the edge is a line across the mall 1,600 south of the runway, so most of
Zoomingdale's, and the few shops nearer the runway, are past it. The saucers don't
fire at anyone past the edges, so you can wait on the runway and take off in peace.

Nobody else is in it. The shoppers, Santa and the children are scenery, which
nothing can hit or aim at, and the mission's text never says otherwise.

**A saucer shot down bursts in the air.** The original's falls first, and breaks up
near the ground. Over the mall it would come down through roofs and walkways.

**No saucer brings itself down.** The original's also drop bombs near the runway and
fire anti-aircraft shells, and the mall's do neither. The bombs would fall among the
cars, or go off beside the saucer that dropped them. The shells burst at your height,
so one from a saucer level with you would burst beside that saucer. With them, a
pilot who woke the saucers and then only chased them, without firing again, still
won 43 flights of 192.

**On the next flight, the saucers you left are asleep again**, and whole. They take
the first posts of these: the north car park, the north-east one, the west one, the
one by the boulevard, and the one west of Snowstrom. Those shot down stay down. A
mall career saved before the mission existed keeps its scores and all else it had,
and is given the five saucers, once.

[tests/saucer_posts_checks.cpp](../../tests/saucer_posts_checks.cpp) flies it by the
player's own controls: flights that win it, flights that lose it, and one visitor on
foot and one in the air who only look round and are left alone. It also checks that
the saucers stay over the mall, apart and above the roofs, and shoot at nobody who
takes off, the rule below, and that a career saved in any other world loads byte for byte as it
was saved.

![The mission's saucers over the north and north-east car parks](saucers.jpg)

![A saucer dozing over the west car park](saucer.jpg)

### The one rule the mall changes

The original puts saucers to sleep too, in some of its worlds, but only at strength
4 and up, and each wakes alone, once it has lost half its health. So a world can
choose otherwise. `world::theatre` has a `saucers` setting:

- `none` is the original's behaviour, exactly as before. Every other world keeps
  it; no file sets it.
- `asleep` is the mall's: objective saucers of any strength stay at their posts.
- `awake` is what the first hit turns `asleep` into, for the rest of the flight.
  They then fly within the world's `grounds`: the place they circle, the edges they
  turn back at, and how near each other they come.

With either of the last two, saucers drop no bombs and fire no shells, and one shot
down bursts at once.
A saved career doesn't hold the setting; it is taken again from the world, as
[COBWORKS's](../cobworks) forcefield rule is. What it does hold is the world's
edition, in a byte of the original's file that nothing reads, the first tile's
storage flags: 1 since the mission, 0 before. That is how a save from before is
known, and why it gets the saucers only once.

## The missions on foot

GEN-323 adds two more, for a walk instead of a flight. F2 lists them with Present
Danger, in any order. "Start there" puts you on foot on the long walk near the
mall's middle, wherever you were. An aircraft you were flying is parked at the
airfield, and one that stood stays where it was: neither costs you an aircraft, points
or a mark against the flight.

**Lost Presents**: the wind has blown eight presents from under the big tree all
over the mall. Each has three balloons, to tell it from the presents that are only
scenery. Walk up to one to pick it up, and when you have all eight, walk back to the
tree. A walk straight round takes about four and a half minutes.

**Parked Saucer**: an empty saucer stands across the lane of the small south car park,
with nobody near it. Walk up to it, plant the charge you carry, get clear, and set it
off. Straight there and back a little takes about three and a half minutes. If a charge goes off in the wrong
place, or is never set off, you are given another.

Along the top of the view, in gold on a dark plate, is what to do next, an arrow that turns to point the
way, and how many steps are left. A step is three quarters of a real metre. With touch
buttons it is lower, under their top row and its hint, and a radio box covers all of it. Without them the box is below the line.

![Where Lost Presents starts](lost-presents.jpg)

![One of the presents to find, and the way to it](present.jpg)

![The parked saucer, from the lane beside it](parked-saucer.jpg)

![The charge planted by the saucer](charge.jpg)

- **Nothing attacks, and there is no way to lose.** There is no time limit. A win within ten
  minutes adds up to 150 points, more the quicker it is, before the score is
  multiplied as ever. A slower one still wins, with the mission's usual points.
- **The saucers sleep through both.** While a mission on foot is under way, nothing
  hits or wakes the five over the car parks. If you had woken them, a mission on foot that
  begins sends those that are left back to their posts and to sleep, and takes away the KLAs
  they sent. Those shot down stay down and still count, and those hit stay as badly hit.
- **Time can pass fast** all the way. Even then a step is about a twentieth of a present's reach.
- **Each is won by itself**, and the other goes on if you had begun it. It stays won in the career, told when you win, not when you
  land. One left unfinished begins again whole on the next flight. A career saved
  before these missions keeps all it had, and is given both.
- **They can be met by chance.** A present you walk past is picked up, and begins Lost
  Presents, as planting a charge by the saucer begins Parked Saucer. Boarding an aircraft puts the
  guide away.
- With two players there are no missions on foot.

Which are won is kept where the [edition](#the-one-rule-the-mall-changes) is, one tile on: the
second tile's storage flags, which nothing else reads. Each present is an object of the original's
`survey_marker` type, and the parked saucer one of its `saucer`, drawn in this world alone
from [present.model](../../assets/worlds/snowmall/present.model) and
[parked_saucer.model](../../assets/worlds/snowmall/parked_saucer.model), by both
renderers. Only the charge can burst the saucer.

A briefing says that its mission is on foot with a fifth number after its
start's heading, 1 or 2. No original briefing has one.
[src/world/errands.h](../../src/world/errands.h) has the rules, and
[tests/errands_checks.cpp](../../tests/errands_checks.cpp) plays both missions by the player's own
controls.

## The layout

![The mall's plan: the big stores in red, other shops in tan, car parks in blue-grey, garages in green-grey, walkways in light grey, the saucers' posts in green, the presents in red, the parked saucer in pale blue](map.png)

Buildings, walkways, car parks and roads are where a real open-air mall's are,
from OpenStreetMap's data: © [OpenStreetMap
contributors](https://www.openstreetmap.org/copyright), under the [Open Database
License 1.0](https://opendatacommons.org/licenses/odbl/1-0/). The outlines in the
script, the layout in `snowmall.scenery` and the plan above are derived from that
data and are under the same licence. Everything else is original: the names and
signs are made up, and no real mall's, shop's or city's name, logo or sign is used.

Two things are changed from the real place:

- **It is turned 43 degrees anticlockwise.** Nearly all of the real buildings
  share one grid. Turned so, their walls lie along the world's axes, as [solid
  boxes](../world-scenery.md#solid-boxes-and-camera-blocks) must, and an aircraft
  that brushes a wall flying down a walkway bounces off its flat face.
- **It is bigger.** A real metre is 16 units, each a hundred of the world's own, and each building stands back
  4 real metres from its outline. An aircraft here is about 52 units long, so at
  a unit to the metre most walkways would be narrower than it is long. At this
  scale the long walk is about 300 to 380 units across between its shops' walls. One-storey
  shops are 136 tall, two-storey ones 192, each under 3 of snow. The whole site still fits in the 21,000
  or so units of one of the world's neighbourhoods, so that all of it is awake at
  once. The aircraft and the pilot keep their own size, so the mall is vast on
  foot, its doors many times a walker's height, as COBWORKS's shelves are.

Every building is solid, with the plant and the glass house on the roofs, and so
are Santa's stage, and the Christmas tree within its branches, with the presents
round it. The thirteen shops with fronts of their own have solid windows, and what
stands on their roofs is solid too. The pavilion and the two canopies over the
walkways are solid roofs on posts: an aircraft can fly under them. No snow falls
there, or under the shops' awnings and the big stores' canopies. Posts, awnings,
canopies over doors, lanterns, other trees, tables, people and parked cars stop
nothing.

## The shops

Thirteen shops have fronts of their own, each with something on its roof to know
it by: C's Candies, with a peppermint, a gingerbread house and a gumball machine
in its windows, and twelve more. Forty-nine others have a sign and what they sell
in the window. They stand along the walkways about where shops of their kind
stand in the real mall. [tools/snowmall_shops.py](../../tools/snowmall_shops.py)
has every name and front. From further off a shop loses its goods, then its
sign's letters, and a plain shopfront its awning too.

![The thirteen shops with fronts of their own](shops.jpg)

## Christmas

[tools/snowmall_people.py](../../tools/snowmall_people.py) draws the people and
the tree. All of what moves is [strollers](../world-scenery.md#strollers): it goes
by the session's clock alone, so a recording played again shows the same, and
nothing here can be hurt, hit or aimed at.

- **Santa** sits on a stage in the pavilion, facing the long walk, with presents,
  candy canes and two small trees, and waves twice every three seconds.
- **The line** of sixteen alien children goes from the stage's step out along the
  shops. Every other one can't keep still, and hops now and then.
- **The tree** stands in the plaza in front of Hermits. Half its lights are on at a
  time, changing every 0.8 seconds, and three children run round it. Its lower
  branches are solid.
- **The shoppers** stand at the windows, chat in twos, look at the tree, or walk up
  and down the walkways, some with a child after them. The script refuses a walk
  that goes through a wall, a lantern or someone standing, and anyone who stands or
  sits in a wall.
- **The tables** stand two outside each of seven places to eat, each under an
  umbrella with two people at it.

A shopper is about 28 units tall, 1.75 of the real mall's metres at this scale, so
that people fit the shops' doors and windows. That is about three times the
walking pilot, who keeps their own size.

## The snow

The ground, the roofs and the trees are white or the pale blue of snow in shade.
Each walkway has a path swept down its middle, with ragged edges and patches of
snow blown back over it. On either side the snow lies up to the shops, where it
has drifted along the feet of the walls. The sky is a grey-blue well below
the snow's white, so that roofs, signs and the runway stand out against it in the
CPU renderer too, which has no haze or lighting to part them. The ground's dots,
black by day elsewhere, are grey here. The briefing's first line, with the sun,
gravity, air, stars and atmosphere, is Morning's, from the original's
`morning.twr`, but for a smaller and paler sun, so that the aircraft flies as it
does there.

**The car parks are the bare ground.** Nothing is laid over it, so that in GPU mode
the [ground texture](../ground-texture) runs on across them, and beside the
walkways' paths too: it draws on a world's ground alone, never on scenery. What
makes them car parks is marked on the snow:

- **Bays**: a pale line at the head of each row of bays and between the bays.
- **Tyre tracks**: a pair wanders down the aisle before each row, worn through to
  grey slush, and others turn off into the bays where cars stand or have left.
- **Ploughed edges**: low, ragged banks of snow. They are at most 4.5 high, under a
  walking pilot's eye, and stop nothing. None is within 15 of the real mall's
  metres of the runway's middle.

Neither renderer gives the ground a depth, so a mark close over it can't flicker
against it, and marks of two colours lie at two heights. From 400, 1,000 and 2,200
off, the marks round a place give way to plainer ones: the tracks lose their pale
sides, then the bays the lines between them, and at last the lines at their heads.
The tracks' grey stays the same at any distance, so that nothing jumps as it changes
and the car parks still show from over the whole mall.

[Falling snow](../world-scenery.md#falling-snow) says how the flakes are made.
They fall in this world alone, whatever the settings.

What they cost, from this script's long-walk and overview cameras at 1920x1080, on
a 24-core x86-64 Linux machine busy with other work. Each figure is the middle of
ten runs' median frames, with the snow and with it taken out of the scenery. The
GPU renderer drew through Mesa's software OpenGL, which a real graphics card would
be far faster than:

| Renderer | Long walk, without | with | Overview, without | with |
| --- | --- | --- | --- | --- |
| CPU | 2.9 ms | 3.7 ms | 2.0 ms | 3.3 ms |
| GPU | 9 ms | 10 ms | 9 ms | 12 ms |
| GPU with haze, sun lighting, smooth edges and glow | 73 ms | 88 ms | 37 ms | 48 ms |

Working out where the 77,000 flakes are, and which 14,000 or so show round the
eye, takes about 0.7 ms of that, in either renderer. The rest is drawing them. The
other work moves these figures from run to run by more than the snow costs.

The CPU renderer draws about 2,090 polygons for the long-walk still and 2,700 for the
overview, some 150 of them the presents and the parked saucer, which take no time that
can be measured. The checks' own views, much like them but at 640x350, take about 2,230 and
2,830, and are held under 2,300 and 2,900.
The cockpit's mirror draws the view behind as well: the scripted flight below
draws 5,140 to 6,690 a frame in all at 640x350, where COBWORKS's draws up to 7,200.
Three things keep that down:

- Buildings, trees, cars and the marks on the snow have plainer models from afar.
- Each building has [screens](../world-scenery.md#what-is-left-out) within its walls,
  so that what is wholly behind it isn't drawn.
- Walls, roofs, signs and cars are drawn from their front alone, unless the eye is
  in a building or among them, as in a car. What stands off a wall, such as an awning or a window, is drawn
  from both sides, as it can be seen past a corner.

With the GPU renderer's looks on, most of the work outside the graphics card is
finding the pixels along every edge, for smooth edges. Over the scripted flight at
1920x1080 the mall has about 298,000 a frame, falling snow and all, and COBWORKS
about 340,000 over [its own](../cobworks/README.md#the-scripted-flight). More than half of
them lie behind a nearer wall, shelf or roof, and are
[left out](../gpu-renderer/README.md), which leaves about 131,000 and 163,000 to draw.

## The scripted flight

`snowmall-walk` flies by itself south down the long walk at 90 for 19 seconds,
from over the car park, under the mall's sign, in between the shops and under the
canopy, to short of the pavilion, through the snow. It flies the same path in
either renderer and at any frame rate, as `cobworks-aisle` does.

```sh
corncob_capture --scene=snowmall-walk --frames=570 --size=1920x1080 --output=frames/%04d.png
Corncob --scene snowmall-walk --frame-times mall.csv
```

[tests/snowmall_checks.cpp](../../tests/snowmall_checks.cpp) checks that it stays
in the middle of the walk, unhurt, and that a flight into the shops beside it is
stopped by them. CI's `snowmall` job flies it with both renderers and compares
their paths.

## The Nintendo 64

The [N64 port](../../ports/n64) flies White Sands alone, so the mall can't be
chosen there. Its files are on the cartridge with the other worlds', but for the two
models. The saucers' setting is fixed at `none` when that port is compiled, and the
missions on foot are left out, so its program is the same with them as without.

## Pictures

GPU mode with the modern looks and the ground texture on the left, the CPU renderer on the right:

A free flight's start on the runway, from the chase camera:

![A free flight's start on the runway, from the chase camera](start.jpg)

A walking pilot's first steps from the runway towards the shops:

![A walking pilot's first steps from the runway towards the shops](first-steps.jpg)

The whole mall from the south-west, 2,600 up:

![The whole mall from the south-west, 2,600 up](overview.jpg)

The mall from over the north road:

![The mall from over the north road](north.jpg)

The mall's sign over the north end of the long walk, 90 up:

![The mall's sign over the north end of the long walk, 90 up](long-walk.jpg)

The path swept down the long walk, with snow either side up to the shops, 60 up:

![The path swept down the long walk, with snow either side up to the shops, 60 up](swept-path.jpg)

The east walkway from its north end, 90 up:

![The east walkway from its north end, 90 up](east-walk.jpg)

Santa's pavilion and the line of children, from the walkway north of it, 40 up:

![Santa's pavilion and the line of children, from the walkway north of it, 40 up](pavilion.jpg)

Santa waving:

![Santa waving](santa.jpg)

Alien children in line, and one hopping:

![Alien children in line, and one hopping](children.jpg)

The plaza, its tree and Neiman Martians, 120 up:

![The plaza, its tree and Neiman Martians, 120 up](plaza.jpg)

The tree with half its lights on, and children running round it:

![The tree with half its lights on, and children running round it](tree.jpg)

C's Candies among its neighbours:

![C's Candies among its neighbours](candies.jpg)

People at a table outside Pizza the Moon, under an umbrella:

![People at a table outside Pizza the Moon, under an umbrella](cafe.jpg)

Shoppers on the long walk:

![Shoppers on the long walk](shoppers.jpg)

Spacey's and its sign, from the walkway north of it:

![Spacey's and its sign, from the walkway north of it](spaceys.jpg)

Zoomingdale's from its south:

![Zoomingdale's from its south](zoomingdales.jpg)

Restoration Spaceware and its roof garden, from the south-east:

![Restoration Spaceware and its roof garden, from the south-east](spaceware.jpg)

Snowstrom across the south road:

![Snowstrom across the south road](snowstrom.jpg)

The plaza at a walking pilot's height:

![The plaza at a walking pilot's height](on-foot.jpg)

Over the north car park and its runway, 150 up:

![Over the north car park and its runway, 150 up](car-park.jpg)

## How the pictures are made

```sh
python3 tools/snowmall_stills.py build/corncob_capture docs/snowmall
python3 tools/make_snowmall.py --pictures docs/snowmall
```

The first needs the [capture tool](../capture.md), and both need Pillow. The views
are listed in [tools/snowmall_stills.py](../../tools/snowmall_stills.py).
