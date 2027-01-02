# Corncob Redux on iPhone and iPad

The whole game, menus, campaigns, missions, COBWORKS and sound included, on
iPhone and iPad, flown by tilting the device. It is built from the same
sources as the PC and Mac games, with a platform layer of its own in
[src/](src) in place of their window, keyboard and OpenGL: a full-screen
landscape view drawn with Metal, the device's motion, touch buttons, a
hardware keyboard and game controllers. The PC and Mac builds don't use
anything here.

It needs iOS 17 or later, on any iPhone or iPad that runs it.

## Playing

### Flying by tilt

Hold the device in landscape, tilted back towards you as you would hold it to
read. How far back you hold it as a flight starts is the stick's fore-and-aft
centre; from side to side the centre is true level, so a device held level
never banks or turns, however it was held at the start. The centre stays
through radio messages and short pauses. Stepping out of an aircraft takes it
again, as at a flight's start, so the view on foot starts level, and so does
climbing into one. So does flying on after a minute or more in the menus,
paused, in the map or away: by then you have most likely put the device down or
sat otherwise, and the old centre could put you straight into a dive. If you
press **LEVEL** in the map, the minute counts from then.
**LEVEL**, top left, makes however you hold it then the centre, side to side
too, until the next is taken. If you play lying down or leaning, press
**LEVEL** once a flight, and again after changing position: a lean of more than
12 degrees that it takes stays your level through radio messages, stepping out,
climbing in and folding or unfolding, until the next flight starts, you are away
for a minute or more, or you press it again. A smaller lean lasts only until the
next centre is taken. From the centre:

- turn the screen like a steering wheel to roll: clockwise rolls right;
- tilt the top edge away from you to push the nose down, and towards you to
  pull it up.

On the iPhone Duo, unfolded, the screen is a quarter turn from the phone inside
it: the game's landscape is the phone held upright. The game knows this of the
Duo and allows for it, however you hold it; lying down or leaning, press
**LEVEL** as on any device. Folding or unfolding it takes how far back you hold
it as the centre again, on the screen you then hold.

The tilt is steadied before it moves the stick: held still, it is smoothed
hard, so a hand's tremor and the sensor's jitter shake the stick and the
aircraft's controls far less; moved, it is smoothed less the quicker it moves, so a
deliberate turn of the screen is followed at once. A quick move of 15 degrees is followed
about 14 ms behind, under a frame, and a slow drift about 45 ms behind, a
fraction of a degree. LEVEL, folding or unfolding the iPhone Duo, and turning
the screen over from one landscape to the other start the steadying afresh
from the new centre.

The first 2 degrees do nothing, so the aircraft stays steady in your hands;
full deflection comes 30 degrees beyond them, at 32. The stick goes through the
original's joystick response, as a PC joystick does, which squares it: the
stick sets how fast the aircraft rolls and pitches, gently for a small tilt
and quickly for a large one, so a few degrees make fine corrections and half
the turn rate comes at about 23 degrees.

On foot, the tilt is for walking rather than flying. Stepping out of an
aircraft makes how far back you hold the phone then the centre, so you can tilt
it back however suits walking; **LEVEL** centres it again. Climbing into an
aircraft takes the centre afresh in the same way, for flying. You can also turn
and look by dragging a finger on the picture ([Buttons](#buttons)), instead of
tilting or together with it.

Tilt the phone to a side and hold it there, and you keep turning that way: more
tilt turns you faster, and back to level you stop. You never have to turn round
with the phone. Turn the screen like a wheel, clockwise to the right, or push
one side of it away, the right side to turn right, or both at once: with the
limits below, either works however you hold the phone, upright, leaning back,
nearly flat, over your face as you lie on your back, or, once you have pressed
**LEVEL**, lying on your side. The first 5 degrees do nothing, so that a phone
resting a few degrees off level doesn't keep you turning. Beyond them the rate
rises quickly at first, and then more slowly:

| Tilt | 5° or less | 6° | 8° | 10° | 15° | 20° | 25° or more |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Turn, degrees a second | 0 | 9 | 25 | 39 | 68 | 84 | 90 |

What turns you is how far the phone leans to that side. Held further back it
leans less for the same turn of the wheel, so it takes more of one to begin: 6.5
degrees held 40 back from upright. Held nearly upright, a side pushed away
hardly leans the phone but swings it about the vertical, and nearly flat a turn
of the wheel does. So that swing strengthens the lean, by up to 2.8 degrees for
each degree the phone leans beyond the first, which over your face tells a turn
of the wheel from a push: with a wide swing, 3 degrees of lean turn you at 25 to 30
degrees a second, 4 at about 50 and 5 at about 70. You turn at the same rate for as long
as you hold the tilt, and stop when you bring the phone back to level. Let a wide push
part of the way back, and you go on turning as for a push that far; but only the first 50
degrees of a swing count, so from wider than that you may stop. Once the tilt no longer
turns you, the swing is forgotten within a second or so, unless over your face a lean the
other way only holds it in check. Pushed back and forth dozens of times with only 3
degrees of lean, one side may come to turn you up to a quarter slower, until you hold the
phone level a moment.

A swing that doesn't lean the phone is you turning round with it, and does nothing:
on a chair, in a car's bend or walking about, you go on facing the way you faced.
So these do little or nothing:

- a side pushed away exactly about the vertical, so that the phone doesn't lean at
  all, as when it is held exactly upright, or a turn of the wheel with the phone
  exactly flat: let the phone lean a few degrees with it, as a hand does by itself;
- a side pushed away with the phone tipped 5 to 20 degrees past upright, towards you;
  pushed 40 degrees or more there, or tipped further than you held it as the centre was
  taken, it may even turn you the other way: turn it like a wheel instead, or press
  **LEVEL** with it held 20 degrees or more past upright;
- a turn of the wheel with the phone over your face, within about 10 degrees of flat,
  unless it is a wide one;
- a tilt made very slowly where the lean alone does little: nearly upright, over
  more than 3 seconds, or for a push of only 15 degrees more than about 1; over your
  face, over more than 1 or 2, where the lean may even turn you the other way: by a
  degree or two a second, or at up to some 50 for a turn of the wheel by 90 degrees
  over 10 seconds;
- both at once with the phone over your face, where they lean the phone to opposite
  sides and may cancel: about as much of the one as of the other some 45 degrees past
  upright, twice as much of the wheel at 60, and more of it nearer flat. Do one or the
  other.

Turning round quickly while leaning the phone 3 or 4 degrees to the side a push would,
or leaning it so within about half a second after, is the same motion as a push, and
turns you until you level it; a second later it doesn't, or over your face up to three.
Turning round with the phone leaning so all along doesn't either.

Once a tilt turns you, though, turning round may make that turn faster or slower. With
the phone nearly upright and one side pushed away, turning round to that same side
undoes the push: by about as much as you pushed, it may stop the turn. Hold the phone
level for 3 seconds, then push again; sooner, the push may do little or nothing.
Over your face, turning round while you push a side away, or once that push turns you,
may slow or stop the turn, or turn you the other way: the two together can be the same
motion as a turn of the wheel to the other side.

Pressing **LEVEL** as you lie on your side works best with the screen facing you. With
the phone on its side but leaning back 40 degrees or more, a turn of the wheel may do
nothing, or turn you the other way; and with it leaning 30 to 50 degrees to a side, a
side pushed away may do little. Leaning about 55 to 70 degrees, looking up or down by
more than some 10 degrees turns you too.

If the phone rests well off level and turns you when you mean nothing, press **LEVEL**.
Resting only 3 or 4 degrees off, it may do so too after a push that hardly turned you, or
that you bring back well past the middle: that can be the same motion as a push the other
way, and turns you until you level the phone, mostly at up to 20 degrees a second, and at
up to some 60 with the phone held nearly upright.

[aristotle-spec.md](src/aristotle-spec.md) states what this turn should keep to, under
`gen273/`, some of it more strictly than was meant. What it says of a swivel, one degree
for one, in `tilt_swivel_rate` and `tilt_swivel_step`, and of a zone of 6.5 degrees in
`tilt_walk_turn`, is of the turn as it was until then.

The arrow keys of a keyboard turn you too, at 90 degrees a second, and look up and
down, at 60. While one turns you, and for half a second after, the tilt doesn't.
A view the keys raised or lowered stays so, and the tilt moves
it from there, until **LEVEL** or the next centre levels it. What the keys do to
it as you tumble after ejecting, or swing below the parachute, the tilt undoes
once that is over; with no tilt to walk you, the view stays where that left it.
With tilt off or a controller connected, **LEVEL** levels a view that a finger has
dragged up or down, and leaves one that only the keys or the stick have moved.
Once the tilt walks you again, it goes on from there if a key or a finger has moved
the view since the last centre, tumble or swing, and otherwise levels it. Fast forward walks you faster, but turns you and looks about no faster.

Tilting the top towards you looks up and away from you looks down, as far as
you hold it: 2 degrees of view for each degree of tilt beyond the 5 that do
nothing, up to the game's limit of nearly straight up or down. The view stays
where it is while you hold the phone still, and comes back level when you bring
the phone back to the middle. Once the keys or a finger have moved the view, the
tilt moves it on from there, by as much as you tip the phone from how you held it
then. The sensitivity below scales the tilt's turn and look as it does the stick.

That middle isn't how you held the phone at the moment you stepped out, with a
thumb just pressing **EJECT**, but how you hold it once you have settled: the
median of the third to the fifth second after that. Until then the view stays
level, and after it until the phone has come near the middle, so that it never
jumps. If you hold the phone elsewhere by then, as when you have sat up, it takes
that hold as the middle instead, once you have kept it steady for 3 seconds.
**LEVEL** makes how you hold the phone the middle at once, at any time. Turning
has no such wait: it is measured from true level, as before.

A controller's left stick on foot works as before, as a mouse does on the PC:
it turns you, and looks up and down at a rate, through the original's joystick
response, and its view stays where the stick leaves it.

**TILT**, at the top left of the main menu, which is the paused menu too, steps
the sensitivity through ×0.5, ×0.75, ×1, ×1.5 and ×2 (full deflection at 62,
42, 32, 22 and 17 degrees, and on foot the full turn at 45, 32, 25, 18 and
15), and shows the new one across the screen for a moment. At ×2 it asks for a
second tap to turn tilt off, which counts for the 4 seconds that the request shows; off, the device's motion
is ignored, for flying with a controller or a keyboard. The setting is kept,
but one made in a build before these safeguards is not: the tilt starts again
at ×1.

**TILT**, and **LOG** and **SEND** below it, change a setting, so they are kept
from stray touches. They show on that menu alone, not on radio messages or other
pages, far from where **MENU** is in play. A touch counts only if it begins a
second or more after the menu shows, or shows anew as an iPhone Duo is folded or
unfolded, and lasts no more than a second: a thumb at
rest, or a quick second tap after **MENU**, changes nothing. Nor does one beside
the button.

### Menus

Tap an item to choose it, and drag a long list or a text to scroll it. Where a
list shows a choice beside it, as those of the missions, the worlds, the pilots
and the airfields do, a tap shows it, and the button beneath what it tells takes
it. Whatever can't be undone asks first, and only a short tap answers it. A
keyboard and a controller work as well. A page takes no tap in its first quarter second, or
first second after flight, nor do **NEXT**, a flight's outcome and its report,
so that thumbs still on the controls choose nothing there.

Every page has the whole screen, and its own **Back** at the top left. The
manual, the hints and the mission builder's instructions are the texts of 1992:
they name keys, and say so. **Classic menus**, among the options for the game,
brings the original pages back, keys and all; there, words that name a key can
be tapped, and the arrows, **OK** and **BACK** stand beside the page, in a
column at each edge, or on a folded iPhone Duo in a row below it. **TILT**, **LOG** and **SEND** stand in the same places
beside the main menu and the paused one.

**MENU** in flight pauses: **Resume** goes on, and **End sortie** asks first and
says what the flight scores as it stands. Only a short tap ends it: a thumb at
rest there does nothing, and a second tap in the same place keeps flying.

A flight's other pages are of large boxes too. **HELP**, and **Controls and
help** in the options, show the buttons and what each does, in flight and on
foot; with a hardware keyboard connected, a third tab, **Keyboard**, lists the
game's key bindings. **MISSION** is the tower's briefing, which scrolls as you
drag it, with a **Start there** box for each place it offers. **SCORE** has
**Keep flying**, and the reports after a flight have **Go on** and **Fly
again**. A radio message closes at a tap anywhere. The pictures between pages
have **NEXT**, and the story's and the title's **SKIP** as well. None of these
pages names a key unless a keyboard is connected.

### Buttons

Every control in the game's key bindings is on the screen but the stick's pitch
and roll, which the tilt flies, and turning and looking about on foot, which a
finger on the picture and the tilt do; so are the mission, score and help pages.
They are laid out for flying and for walking: the buttons change when you leave
the aircraft or climb into one, and show only the controls that work there. The
ones used most are on the screen; **MORE** opens a pop-out of the rest between
them, while they all still work, and closes it
again, as does leaving the aircraft or climbing into one. Over the map the only control left
is **MAP**, in the pop-out, which closes it, as only its key does there;
**MENU** there is the Escape key, which closes the map too. The buttons
stay off the gauges, standing above them where the panel is as wide as the
screen, as it is on an iPad or the unfolded iPhone Duo. A button whose control
is on, such as the flaps when they are down, is lit amber. Each does what its
key does, as **Keys** in the game's options lists them.

In flight, the throttle and the rudder are sliders at the left thumb, the
weapons round buttons at the right, and the rest a row along the top:

| Control | Where | Does |
| --- | --- | --- |
| Throttle | left edge | a tall slider from idle to full, which stays where you leave it |
| Brakes | the throttle's foot, marked BRAKE | on while you hold the slider pulled below idle |
| RUDDER | beside the throttle | a sideways slider, which steers on the ground, and centres itself when let go |
| GUNS | right, bottom, the largest | guns while held |
| CANNON | up and left of GUNS | heavy cannon while held |
| MISSILE | left of GUNS | missile |
| BOMB | above GUNS | drops a bomb |
| LEVEL | top left | recentres the tilt |
| FLAPS | top left | the flaps, lit while down |
| AUTO | top left | the autopilot, lit while on |
| FAST | top, middle | fast forward while held: time passes quicker |
| MORE | top, middle | opens and closes the pop-out |
| VIEW | top right | the cockpit or the chase camera, lit while chasing |
| MENU | top right | the game's menu, which pauses: the **P** key's pause and options |

The **throttle** shows the engine's own setting, so it moves by itself when a
key, a controller, damage or a restart changes that; the part of the track that
damage has taken is red. Put a thumb anywhere on it, or between it and the
screen's edge, and drag: the throttle moves by as far as the thumb does, and
never jumps to it. A thumb or a palm that only rests there does nothing. If
something else moves the throttle while you hold it, that counts, and your next
movement goes on from there.

Drag on past idle and the **brakes** come on, and stay on for as long as you
hold them there. Let go and the slider springs back to idle; push back up and
they are off before the throttle opens. While you brake, the same thumb steers
if you move it sideways, so on the ground one thumb does both; or use another
finger on the rudder.

The **rudder** goes as far over as your finger moves from where you put it
down, so there is no need to find its middle.

The number on a weapon is how many it has ready. For bombs that is how many are
left. The game doesn't count out the others' shots, but a weapon fired too fast
overheats and stops: theirs is how many you can fire one after another before
that, and it grows again as the weapon cools. The guns and the cannon heat
together, so they have the same number, and none with **Sustained gunfire** on,
as nothing then limits them. At nought the button dims.

On an iPhone you feel a light tap at each ninth of the throttle, as the brakes
go on and off, and as you press a weapon; iPads can't do that. VoiceOver names
every control, and swiping up or down on the throttle moves it by a ninth. On foot
the stick is four buttons to it, each of which walks for a moment.

A call, a system gesture, the menu, folding the iPhone Duo, or leaving the
aircraft lets go of everything you were holding: the brakes, the rudder and
the guns stop, and the throttle stays where it was.

In flight's pop-out: **ROCKET** (rocket booster), **EJECT**, **CHUTE** (opens
the parachute), **LOOK** (look around), **REAR** (the chase view's rear-view
mirror), **PANEL** (shows the cockpit), **MAP**, **RADIO** (radio messages),
**GROUND** (ground detail), **REMOTE** (remote aircraft control) and **SOUND**
(sound effects), each but ROCKET and EJECT lit while on; and **MISSION**,
**SCORE** and **HELP**, the pages the keyboard's F2, F3 and F4 show.

On foot, a round thumb stick is at the left thumb, round buttons are at the
right, and the rest is the same row along the top:

| Control | Where | Does |
| --- | --- | --- |
| Stick | left, bottom | walks the way you push it: forward, back, to either side or between |
| The picture | anywhere no control is | drag it to turn and to look up and down |
| FIRE | right, bottom, the largest | the pistol while held; move that finger to aim |
| JUMP | left of FIRE | jumps while held |
| PLANT | above FIRE | plants the charge you carry, and is dim once you have none |
| BOOM | above PLANT | detonates the charge; there only while one you planted waits |
| DROP | up and left of FIRE | drops through what you stand on while held; there only while you stand on something, and until you let go of it |
| LEVEL | top left | recentres the tilt, which levels the view; with tilt off or a controller connected, it levels a view that a finger has dragged up or down |
| VIEW | top right | your own eyes or the camera behind you |
| MENU | top right | the game's menu, which pauses |
| FAST | top, middle | fast forward while held: you walk quicker, but turn and look no faster |
| MORE | top, middle | opens and closes the pop-out |

The **stick** starts wherever your thumb lands in the lower left corner, so there
is no need to find its middle. There is one walking speed, however far you push
it, and you stop as you let go.

**Dragging** turns you to the right as your finger goes right, and looks up as it
goes up: a drag across half the screen turns you by 135 degrees, and as far for each
point up or down. The view stays where your finger leaves it. The first few points
do nothing, so a finger that only rests there doesn't turn you. A finger keeps to
what it went down on: one that began on the picture presses no button it passes
over, even one that comes up under it, and one that began on the stick or a button
turns nothing. Only **FIRE**'s also turns and looks as it moves, and goes on firing.
While one finger drags, a second one on the picture does nothing.

The tilt turns you while you drag, and the two add up. Up and down, the finger has
the view while it drags; from there the tilt then moves it on, until **LEVEL**
levels it. The arrow keys go before a finger, which can't move the view up and
down while one of them does.

On your first walks a line under the row says how to turn. It is gone for good once
five of them have lasted 2 seconds or more, or once in one you have dragged the
view by about 15 degrees, any way, or turned as far by the tilt. Looking up or down
by the tilt doesn't count.

On foot's pop-out: **RESCUE** (calls rescue), **CHUTE**, **MAP**, **RADIO**,
**GROUND**, **REMOTE**, **MISSION**, **SCORE** and **HELP**. With **REMOTE** on, you fly the remote aircraft with
the flight controls, from where you stand.

Beside the original menus, the arrows move as the arrow keys do, **OK** is Enter
and **BACK** is Escape. The main menu has nothing to go back to, so there is no
**Back** there and Escape does nothing: only **Exit game**, under **More**, or
**Exit** in the original menus, closes the app, and it asks first. Where the
game asks for a name, the on-screen keyboard comes up, and a tap on the name
brings it back; beside an original page, **ABC** does. The pages of
large boxes fill the screen, with as many rows as fit it at a thumb's height,
more of them on an unfolded iPhone Duo; the original menus keep their own shape,
between the buttons. The options leave out the mouse's, the window's and the
flight input's, which do nothing here. On the main menu, **LOG ON**, below **TILT**, turns the
record of play sessions off, and **LOG OFF** on again; **SEND ON** and **SEND
OFF**, below it, do so for sending them, in a build that can (see [Play sessions](#play-sessions)).

A hardware keyboard works as on the PC, every key binding included: the arrow
keys fly the aircraft, and on foot turn you and look up and down. A game
controller flies with its left stick, the right stick's sideways movement as
the rudder, the triggers as the throttle, A to fire the guns, B for a missile,
X for the brakes, Y to change the view and Menu for the menu; in the menus, the
D-pad and A and B.

### Renderers

The game starts on the CPU renderer, the original's look. **Renderer** in
the options, under Graphics, draws the 3D views with Metal once set to GPU, and
turns on every modern look not chosen otherwise, as on the Mac and PC. Saves
and settings stay in the app's own storage. The Files app shows its Documents folder, where the
developer options below write frame times and stills.

Leaving the app, for the home screen or a call, pauses the flight in the menu,
as the PC game does when its window loses focus.

### Play sessions

Each time the game is played, it keeps a record of how the session went on the
device itself, for the developer to read afterwards. It is on unless turned
off. The owner's TestFlight build also [sends each finished session](#sending-sessions)
to the owner's own computer; any other build sends nothing anywhere.

**Where they are.** In the Files app, **On My iPhone** (or iPad), **Corncob**,
**telemetry**: one file per session, named for when it began, in UTC, such as
`session-20261222-153012.log`. The folder is left out of iCloud and computer
backups, so a session leaves the device only when sent or shared, and is lost
if the device is restored from a backup. The newest 20 are kept, and at most about
50 MB of them; older ones are deleted as a new session begins. A session stops
growing at 10 MB, which takes many hours of play.

**Sharing one.** In the Files app, touch and hold the file, then **Share**:
AirDrop it to a Mac, or save it and attach it to a message. On a Mac, Finder
shows the same folder for a connected iPhone, under **Files**, **Corncob**.

**Turning it off.** **LOG ON**, at the top left of the main menu, below **TILT**,
stops the session being recorded and turns the record off, and the app
remembers it; **LOG OFF** turns it on again, starting a new session. Sessions
already kept stay until deleted in the Files app. While it is off, nothing is
sent either.

**What is recorded,** each line with the seconds since the session began:

- the app's version, build and binary UUID; the device's model, such as
  `iPhone18,1`, and iOS version; the screen's size and scale, and, each time it
  changes, the screen and view size, the safe area, the orientation and
  whether the screen may be turned from the body, which show a foldable
  folding and unfolding;
- frame times: once a second, the shortest, mean and longest time between
  frames shown, the frames dropped, the time the app spent on them, and how
  many took each millisecond; and each frame over 50 ms on its own line, with
  the scene it was in;
- the device's heat (nominal, fair, serious or critical) and low power mode
  as they change, memory warnings, and the app going to the background and back;
- where the player is: the menu page, or the kind of flight (free flight,
  sortie, training, the builder or a demonstration), the world, the aircraft,
  walking or flying, the view, the renderer chosen and the one drawing, and
  paused; the aircraft touching down and lifting off, landing, crashing,
  ejecting and the like, and each sortie's result and score;
- each tap on a menu, as `item`, with the page, how long it was held and what
  it took: a choice's number, with `+` or `-` for a step of an option's value, a
  key such as `enter`, `any` on a page any key
  leaves, or `none`; and each drag, with the rows it scrolled;
- each on-screen button pressed, by name, and how long it was held: a game
  control by the control's name, such as `jump`, `gun` or `parachute`,
  those in MORE's pop-out too, and the rest by theirs, such as `more`,
  `level`, `view` or `ok`; the session's first lines list every button the pad
  may show and those in the pop-out;
- each finger on flight's sliders, as `slide`, once it has gone: the
  `throttle`'s setting as it came and as it went and how long it was there, in
  seconds; if it pulled the `brakes`, how long they were on, and the furthest
  it steered with them, from -1, left, to 1, right; and the `rudder`'s furthest
  to the left and right, 0 to 1, and how long it was held. VoiceOver's swipes
  on the throttle are written the same way, as held for no time. Builds before
  GEN-262 had buttons there, and recorded their presses as `throttle_up`,
  `throttle_down`, `brakes`, `rudder_left` and `rudder_right`;
- each finger on the `stick` on foot, as `slide` too: how long it was there and
  how long it pushed `forward`, `back`, `left` and `right`, in seconds; and each
  that dragged the picture, as `drag`: how far it turned the view each way, there
  and back counted, in degrees, and for how long. Builds before GEN-285 had
  buttons for walking, and recorded their presses as `forward`, `backward`,
  `strafe_left` and `strafe_right`;
- the line that says how to turn on foot, as `hint`: how many walks of 2
  seconds or more it has counted, all 5 once it isn't needed any more, and whether
  it shows now;
- the tilt's centre each time it is taken,
  with the attitude, the quarter turns the screen is mounted at and why:
  `flight`, a flight's start, `level`, **LEVEL**, `stepped_out`, leaving an
  aircraft, `boarded`, climbing into one, `long_pause`, a minute or more away,
  with the seconds, or `screen`, folding or unfolding; each time it is kept,
  and through what: `radio`, a radio message, or `menu`, any other pause, with
  the seconds away, or since **LEVEL** if pressed meanwhile; and, as a session
  begins with a centre already in force, as one does after a longer absence,
  that centre as `carried`, with why it was taken, each with `lean`, in
  degrees, clockwise positive, while a lean **LEVEL** took is kept; on foot the
  view's `middle` once the hold has settled, with its `pitch` from that centre,
  but none for **LEVEL**, whose centre is the middle too; the screen
  turning over; the stick the tilt or a controller gives, once a second, as the
  game's stick values, the tilt's as flown, after its steadying; on foot, where
  the tilt walks rather than flies, once a second instead, how far the
  device rolls and pitches from the centre; `tilt`, the tilt to a side that
  makes, and `lean`, the part of it the lean gives alone; the turn it asks for in
  degrees a second and the view's pitch it holds; and since the last, `swing`,
  how far the device swung about the vertical, positive clockwise from above, so
  that the right side pushed away is negative, and `lean_turn` and `swing_turn`,
  how far the pilot turned by the lean and by what the swing added to it, positive
  to the right; where a finger dragged the picture, `drag_turn` and `drag_look`, how
  far it turned the pilot and the view, positive to the right and up, but for
  looking past the view's limits or as the pilot tumbled or swung; and, as `by`,
  what has turned the pilot: `key`, `drag`, `tilt`, those of them that did with a `+`
  between, or `none`, as where a finger only looked up or down,
  but for the part of a second in which a walk ends; where a key turned the pilot or a finger moved the view
  while no tilt walks them, as with tilt off or a controller connected,
  `source=none` with those two and `by` alone, what the tilt turned them since its
  last line waiting for its next; each time the tilt starts or stops turning the pilot on
  foot, or turns them to the other side, a `turn` line, a quarter of a second or
  more after the last: the `side`, `left`, `right` or `none`, the `rate` in
  degrees a second and the `lean` in degrees, both positive to the right, the
  `swing` still kept, in degrees, positive clockwise from above, and `peak`, how
  fast at most the turn before it was; on foot, once a second, the way the pilot faces, in
  degrees by the compass; the tilt's sensitivity; controllers connecting and
  disconnecting, by their kind;
- the aircraft once a second: airspeed in mph and altitude in feet, as the
  dials read, heading, pitch (positive nose down) and roll in degrees, as the
  game keeps them, throttle (0 to 200), flaps, on the ground, stalled, the
  autopilot; and, whatever they were worked by, whether the brakes were on and
  the furthest the rudder went (-512, right, to 512, left) since the last such
  line;
- the graphics chip falling behind, as `chip`: a wait for it that ran out after
  3 seconds, `state=late`, with which, `buffers`, `screen`, `views`, `readback`
  or `closing`, and how long it `waited`, or the last three pictures for the
  screen having ended in an error, with how many were `lost`; and the chip
  completing something again, or a picture, `state=back`, with the seconds
  `after`. In between, the game stands still and shows no frames. While pictures
  are lost, it gives the last again once a second, to see whether that is lost too.
  Where that lasts 5 seconds, the graphics are set up
  again, `state=renewed`, at most twice in a play, which `times` counts, the
  second time, or if there is no GPU renderer to be had, with `processor=1`: the
  processor draws until the app restarts, whatever the settings say, and they
  stay as they are. `state=not_renewed` if the way to the screen could not be
  set up; and `state=failed`, with the `reason`, if the GPU renderer's work ended
  in an error, as when the system stops it, since when the processor draws too;
- a crash: the signal, and each frame of the stack with its image, its address
  and where the image was loaded, so that `atos` can name the app's frames
  against the build's dSYM; an Objective-C exception's name; and an error that
  stops the game, as what failed, without the file or anything else it names.

**What is not:** names, the pilot's or the device's, the Apple ID or any
account, the location, contacts, photos, any identifier of the device or the
person, the raw motion sensors' readings, the keys typed or what is on the
screen.

**Reading one.** [read-telemetry.py](read-telemetry.py), Python 3 with nothing
to install, on Linux or a Mac, prints a summary: frame-time percentiles by
scene, the worst seconds and slowest frames, time in each context, the controls
used and never used, the game's events and results, heat and throttling, and
any crash with its backtrace. `--csv FOLDER` writes each kind of line to a CSV
file of its own for deeper digging, and `--strict` fails on a file it can't
read whole.

```sh
ports/ios/read-telemetry.py session-20261222-153012.log --csv session-csv
```

Several sessions that are [parts of one play](#sending-sessions) are read as one.

Each line is `SECONDS KIND name=value ...`, with no spaces in a value. Lines
are kept in memory and written by a thread of their own four times a second,
and before the app is suspended, so recording costs the frame next to nothing:
`telemetry_checks` measures it, at most about 10 µs a frame. The
[simulator runs](#from-ci), after a flight with each renderer that isn't
measured, fly each renderer twice with it on and twice with it off, in the order on, off, off,
on, and set their frame times side by side in `overhead.md`.

### Sending sessions

A build told of a receiver sends it each finished session by itself. The
receiver, [tools/session-receiver](../../tools/session-receiver/README.md), is a
small server on a computer of the developer's, reached over HTTPS inside their
private [Tailscale](https://tailscale.com) network alone, so the device must be
signed in to that network. Only the TestFlight build is told of one, at
`CORNCOB_IOS_RECEIVER`; without it, as in the apps CI keeps and any you build
yourself, there is no **SEND** button and nothing is sent.

**What is sent** is the session's file, whole, as [listed above](#play-sessions),
and its name; nothing else. It stays on the device too.

**When.** Soon after you leave the app, as for the home screen or by locking the
device. After 10 seconds away the session is closed and sent, in the 30 seconds
or so that iOS lets an app run on for; coming back then begins another. A
shorter absence leaves the session whole, and so do a notification, Control
Center and the app switcher, which don't leave the app. Quitting from the
game's menu sends the session too, and gives it up to 3 seconds to go before
the app closes. Whatever wasn't sent goes when the app next starts, the oldest
first: a session that ended in a crash, one that iOS gave no time for, one cut
short by closing the app in the app switcher, and those kept before the app
could send. Where iOS gives no time and you come back first, or where sessions
aren't sent, one goes on however long you are away.

**One play, several files.** The sessions either side of a long absence are parts
of one play, unless the app was closed meanwhile, by iOS or by you: starting it
again begins a new play. Each says which near its start, in the line
`play first=NAME part=N`, where `first` is the name of the play's first session,
and one closed as you were away has the line `left` near its end. Give them all
to [read-telemetry.py](read-telemetry.py), in any order, to read them as one.

**Once.** A session is marked as sent only when the receiver says it is safely
kept. Where it can't be reached, the app tries again after a minute, and then
after twice as long each time, up to half an hour, while it runs, and also when
you leave it, come back to it or next start it. One cut off halfway, as by iOS
suspending the app, is sent again, and the receiver keeps it once. A session
the receiver refuses for what it is waits until the app next starts. One
deleted, by hand or to make room for newer ones, before it could be sent is
never sent.

**Turning it off.** **SEND ON**, at the top left of the main menu, below **LOG**,
stops sending, at once if a session is on its way, and the app remembers it;
**SEND OFF** turns it on again. Both **SEND** and **LOG** must be on for
anything to be sent.

Sending runs on a queue of its own, off the game's thread, and the game never
waits for it. The app sends for itself in the time iOS gives it, rather than
handing the file to a background `URLSession`: iOS starts a transfer handed over
by an app already in the background
[when it sees fit](https://developer.apple.com/documentation/foundation/urlsessionconfiguration/isdiscretionary),
which can mean once the device is charging and on Wi-Fi.

### The icon

![The app's icon](../../assets/icon/corncob-icon-ios-1024.png)

The icon is the desktop game's, the corncob plane in a blue sky, drawn by
`tools/make_icon.py` (see [assets/README.md](../../assets/README.md#the-app-icon)).
The desktop icon frames the picture in a rounded square on a transparent
margin; the iOS one, `assets/icon/corncob-icon-ios-1024.png`, is the square
alone at 1024 by 1024 pixels with no transparency, because iOS rounds an icon's
corners itself and App Store Connect refuses an icon that can be seen through.
The build puts it in an asset catalog, from which Xcode makes every other size.

## Installing from Xcode

Until a build reaches TestFlight, this is the way onto a phone. You need a Mac with
Xcode 16 or later (Xcode 26 or later to upload, and Xcode 27 from April 2027,
as under [TestFlight](#testflight)), CMake 3.30 or later (`brew install cmake`), and an Apple ID;
a free one will do. With a free Apple ID the app stays installed for 7 days,
after which you install it again the same way; with a paid developer account it
stays for a year.

1. In Xcode, open **Settings**, then **Accounts**, and add your Apple ID.
   Choose its team, then **Manage Certificates**, and add an **Apple
   Development** certificate with **+** if there is none. The team's ID, ten
   letters and digits, is on a paid account's **Membership details** page at
   developer.apple.com; for a free account's **Personal Team** it is that
   certificate's **Organisational Unit** in Keychain Access, where it is named
   **Apple Development: your Apple ID**.
2. Generate the Xcode project, with your team and a bundle identifier. The
   owner's paid account can use `io.github.horststaley.corncobredux`, the App
   ID that TestFlight uploads use; anyone else gives one of their own.

   ```sh
   cmake -S . -B build-ios -G Xcode -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_ARCHITECTURES=arm64 \
     -DCORNCOB_IOS_TEAM=YOURTEAMID -DCORNCOB_IOS_BUNDLE_ID=io.github.horststaley.corncobredux
   open build-ios/corncob.xcodeproj
   ```

3. Connect the iPhone or iPad with a cable and unlock it. On the device, turn
   on **Developer Mode** in **Settings**, **Privacy & Security**, if iOS asks
   for it, which it does after the first attempt to install.
4. In Xcode's toolbar choose the **corncob_ios** scheme and your device, then
   **Product**, **Run**. The first build takes several minutes.
5. The first time, iOS refuses to open an app from a developer it doesn't
   know: in **Settings**, **General**, **VPN & Device Management**, choose your
   Apple ID and trust it.

To play without Xcode attached, stop it in Xcode and start it from the home
screen, where it is named **Corncob**, with the icon above. Choose the
**Release** configuration in the scheme's **Run** settings (**Product**,
**Scheme**, **Edit Scheme**) for full speed: Debug is several times slower.

### In the simulator

The same project builds for the iOS Simulator: choose a simulator instead of
the device. The simulator has no motion sensor, so fly it with a keyboard or
controller, or with the made-up tilt below. Without a team, `-DCORNCOB_IOS_TEAM`
left out, the app is built unsigned, which the simulator runs as it is.

### From CI

The [iOS workflow](../../.github/workflows/ios.yml) builds the app for the
simulator and for devices, unsigned, on every change to `master`, and keeps both
for 7 days as `corncob-redux-ios-simulator` and
`corncob-redux-ios-device-unsigned`. A pull request's pushes build the simulator
app alone; `gh workflow run ios.yml --ref BRANCH`, once, on its final head, builds
both, and archives the device's as for TestFlight but without signing or
uploading it.

No push runs the game in GitHub's simulator, as that takes a scarce Mac some 90
minutes: the same runs are made [on a Linux machine](#on-a-linux-machine), by
hand. Where there is none, or for the flights' speeds, which only a Mac tells,
add `-f simulator=true` to that command. The scripts that make the runs are
checked on stand-ins each time the workflow runs.

The jobs that build or run the app, the TestFlight upload's among them, run on
GitHub's `xcode-27` image with Xcode 27.1 and its iOS 27.1 SDK, the Xcode with
which `horststaley/v3studio` builds and uploads its iPhone app. It is that
image's default, but is named by its path in the workflow's `DEVELOPER_DIR`, so
that the image changing its default doesn't change the build; each of them
prints the Xcode it uses. The
simulator build installs with `xcrun simctl install booted Corncob.app`; the
device build has to be signed before a device will install it. Neither names a
receiver for [play sessions](#sending-sessions).

## TestFlight

On pushes to `master`, the iOS workflow's TestFlight job archives the app
unsigned ([archive.sh](archive.sh)), signs it as it exports the archive, through
an App Store Connect API key alone, and uploads it to TestFlight for internal
testers only. The signing is automatic, with a distribution certificate that
Apple makes and holds and a profile that Xcode makes. The job signs a copy
first, and uploads only if its application identifier, team, bundle identifier
and build number are right and it can't be debugged; it warns of entitlements
that the app doesn't ask for. Nothing is released to the App Store. The
job reads its secrets from the repository's `apple-testflight` environment, and
is skipped, passing, until all but the optional one are set. Each upload's build number is the
workflow run's number and its attempt, such as `57.1`, so that rerunning a
run that uploaded still gives a new one.

App Store Connect takes only apps built with the iOS 26 SDK or later, and from
April 2027 the iOS 27 SDK or later, which comes with Xcode 27. The job builds
with Xcode 27.1, as under [From CI](#from-ci), and fails before it archives if
its iOS SDK is older than 27. Each archive carries the app's dSYM, so App Store
Connect can symbolicate crash reports; the job warns if it doesn't.

The archive is unsigned because signing it takes an Apple Development
certificate. Each run is on a new Mac without one, so Xcode would make another
every time, its key lost with the Mac, until Apple refused more: "Your account
has reached the maximum number of certificates". If the job fails with that,
revoke the certificates no longer used, such as the development ones named
**Created via API**, under **Certificates, Identifiers & Profiles**,
**Certificates**, and rerun the job. Nothing revokes any by itself; the job
warns if it finds that it made one. An unsigned archive carries no entitlements:
the app has none of its own, and one that gets a capability needs its archive
signed ad hoc with them before the export.

| In `apple-testflight` | What it is |
| --- | --- |
| secret `APPLE_API_KEY` | the API key's `.p8` file, its whole text |
| secret `APPLE_API_KEY_ID` | the API key's ID |
| secret `APPLE_API_ISSUER` | the issuer ID shown above the keys |
| secret `SESSION_RECEIVER_URL`, optional | the address [sessions are sent to](#sending-sessions), such as `https://receiver.example.ts.net:8147`; without it the build sends nothing |
| variable `APPLE_TEAM_ID` | the developer team's ID, from the account's **Membership details** |

The receiver's address names a private network, so it is a secret, not a
variable, which a log would show. [mask-receiver.sh](mask-receiver.sh) masks it
and its parts in the job's log, it goes only into the app's Info.plist and the
build tree, which the job never prints, and the job keeps no artifact. Each run
builds the app with a made-up address as well, checks that the build doesn't print it
([receiver-address-checks.sh](receiver-address-checks.sh)), and then looks
through the run's logs and artifacts for any such address
([receiver-address-search.sh](receiver-address-search.sh)). Anyone who has the
TestFlight build could read the address in it, but only the owner's login gets
anything past the receiver.

The app's bundle identifier is `com.corncobredux.game` unless the repository
variable `IOS_BUNDLE_ID` names another. The app asks for no capabilities: no
App Groups, push notifications or extensions.

This is set up for `horststaley/corncob-redux`: the `apple-testflight`
environment, deployable from `master` only, holds the variable and the
three secrets that an upload needs, and is where the optional
`SESSION_RECEIVER_URL` goes; the repository variable `IOS_BUNDLE_ID` is
`io.github.horststaley.corncobredux`, an App ID registered with no
capabilities; and App Store Connect has the app, **Corncob** (SKU `corncob`),
with an internal TestFlight group, **Internal**, that the owner is in and that
gets each build automatically.

To set it up again, or for a fork, once:

1. In App Store Connect, under **Users and Access**, **Integrations**, **App
   Store Connect API**, make a team key with the Admin role, which automatic
   signing needs, and download its `.p8` file. A key made for another of the
   account's apps serves as well.
2. Create the environment: in the repository's **Settings**, **Environments**,
   **New environment**, named `apple-testflight`, and limit its deployment
   branches to `master`.
3. Add the secrets and the variable, the key read from its file so that it
   never passes through the terminal's history:

   ```sh
   gh secret set APPLE_API_KEY -e apple-testflight -R horststaley/corncob-redux < AuthKey_KEYID.p8
   gh secret set APPLE_API_KEY_ID -e apple-testflight -R horststaley/corncob-redux
   gh secret set APPLE_API_ISSUER -e apple-testflight -R horststaley/corncob-redux
   gh secret set SESSION_RECEIVER_URL -e apple-testflight -R horststaley/corncob-redux
   gh variable set APPLE_TEAM_ID -e apple-testflight -R horststaley/corncob-redux --body YOURTEAMID
   gh variable set IOS_BUNDLE_ID -R horststaley/corncob-redux --body io.github.horststaley.corncobredux
   ```

   `gh secret set` without `<` asks for the value. Leave out
   `SESSION_RECEIVER_URL` for a build that sends no play sessions.
4. Register the bundle identifier as an App ID, with no capabilities, under
   **Certificates, Identifiers & Profiles**, **Identifiers**. Then, in App
   Store Connect, under **Apps**, add a new iOS app with it: the API can't
   create apps, so the first upload fails until it exists.
5. In the app's **TestFlight** tab, add an internal testing group with
   automatic distribution, and yourself to it. Each build that finishes
   processing then reaches the TestFlight app on your phone.

## For developers

### Launch options

The app takes options, from `xcrun simctl launch` or the arguments in Xcode's
scheme, for tests and stills; each is `--name` or `--name=value`.

| Option | Does |
| --- | --- |
| `--theatre=NAME` | starts in free flight there, as the PC game's `--theatre` does |
| `--skip-intro` | starts at the main menu |
| `--renderer=cpu` or `gpu` | the renderer, set in the settings as the PC game's `--renderer` does, so kept if the settings are saved during the run |
| `--resolution=WxH` | the 3D view's resolution, rather than the screen's |
| `--scene=NAME` | flies a scripted scene, such as `white-sands-landing` |
| `--hold-at=SECONDS` | stops the `--scene` that far into its flight, still drawn, as the capture tool's `--advance` does |
| `--capture=FILE.png` | saves the frame shown at `--capture-at` seconds, or once a scene holds after that, then ends unless `--seconds` is given; a run that ends before it fails |
| `--capture-at=SECONDS` | when `--capture` saves, which needs it: `--capture=still.png --capture-at=10`; with `--simulate-tilt=walk`, in a session the walking hand walks, once the pilot has walked that long |
| `--frame-times=FILE` | logs each flight frame's time, as the PC game's option does |
| `--seconds=N` | ends the app after N seconds |
| `--simulate-tilt=ROLL,BACK`, `wave`, `shaky` or `walk` | a made-up tilt, sampled 60 times a second and steadied as the device's is: the screen turned ROLL degrees and tilted BACK from upright, or rolling and pitching to and fro, or a shaky hand, holding near the centre and then rolling into a bank, with a hand's tremor and the sensor's noise; free flight then starts in an aircraft 300 metres up rather than on foot, and it prints what the tilt does to the aircraft once a second, and for the shaky hand, whose hold and turn are timed from launch, as the wave is, how much the stick and the aircraft shook in its first flight and how far the steadying trails the tilt. A set hold starts at 0,40 and is made half a second into the flight. `walk` walks only a free flight, whose pilot it first seats in an aircraft on the ground: in training, a demonstration, the builder or a flight from the reserve's aircraft it holds no tilt that steers, and a controller connected flies as it does without a made-up tilt. The app reads it and a set hold as it reads the device's, on the unfolded iPhone Duo as a body a quarter turn from the screen measures them. It holds the screen 8.5 degrees left side down, tilted back 45 as the flight starts and 10, nearly upright, for half a second as the pilot steps out a second later, then level, runs by the seconds the game has walked the pilot, which a pause holds, turns left, then right, resting a few degrees to that side after each, looks up, then down, back to level after each, turns round to the right with the screen, as on a chair, then left, which turns nobody, pushes the right side of the screen away and holds it, then the left, and, held level, holds the arrow keys to turn right, then left, and pushes the stick to strafe left, then right; last, tilted back 45 again, it strafes the pilot back into the aircraft, which ends the walk; it prints the tilt, the turn, the heading and the view's pitch once a second, and for each stretch whether the pilot turned, looked and strafed as meant |
| `--raw-tilt` | flies the wave's or the shaky hand's samples unsteadied, mapped to the stick as before GEN-144, to compare |
| `--parked` | starts free flight in an aircraft on the ground, its engine idling, rather than on foot |
| `--throttle-up=SECONDS` | holds the throttle open from the start |
| `--press=KEY@SECONDS,…` | presses keys at set times, 0 seconds or more: `enter`, `escape`, `space`, `f2`, `pagedown`, the arrows or a letter |
| `--no-sound`, `--no-music` | silence |
| `--no-controls` | hides the buttons |
| `--show-more` | opens the buttons' pop-out from the start, and again on stepping out of an aircraft |
| `--tell-taps` | prints the page shown and all there is to tap, each with its place in points, whenever that changes |
| `--show-slides=open` or `brakes` | holds flight's sliders without a finger: the throttle about half open and the rudder fully right, or the brakes on; on foot, either pushes the stick forward and shows every action's button and the hint |
| `--save-dir=PATH` | keeps saves and settings there |
| `--telemetry=on` or `off` | records the session, or doesn't, for this run alone, whatever the setting |
| `--crash-at=SECONDS` | crashes the app that far in, to check that the session records the crash |
| `--stall-chip=SECONDS@SECONDS` | keeps the graphics chip from finishing anything for the first, up to 60, from the second on, to check that the game outlasts it, by a row of waits of 2 seconds, as Metal ends one after 5 on GitHub's Macs |
| `--stall-in-one` | does so by one wait, to see the system end it, which the app prints |

Files are in the app's Documents folder. [simulator-run.sh](simulator-run.sh)
is what CI runs in the simulator: free flight in White Sands with each
renderer, flown by the made-up tilt, with the session's record on and off;
the shaky hand's flight raw and steadied; the walking hand on foot with stills
of it starting, turning left, turning right, back level and with the right side pushed away,
the first two drawn by the CPU as well; stills of the White Sands
landing; a short session through the menu and a crash, each read by
read-telemetry.py; a finger, by the devicehubctl below, that taps **Options** on
the main menu and drags their list, and another, in an aircraft on the ground,
that drags the rudder, touches the guns, pulls the brakes and drags the throttle
up, where the app's log says they are, all of which the session's record must
show; a third, there too, that pauses the flight, opens its controls, asks for
its score, ends it and goes on through the outcome and the reports to the main
menu, each by the page's own buttons, which `--tell-taps` places, and so through
the missions, worlds, airfields and training, and through the pilots, the high
scores, the campaigns and the manual;
sessions sent to a stand-in for the receiver, by
[simulator-send.sh](simulator-send.sh);
and on a standard iPhone, the iPhone Duo, an iPad and a small iPhone,
screenshots of the buttons in the main menu, before a flight and with one
paused, in flight and on foot, there also with every action's button and the
stick in use, and on the iPhone and the iPad with the flight
sliders in use. The Duo's are taken folded,
and again unfolded by [devicehubctl](https://github.com/ChrisThoma/devicehubctl),
which `DEVICEHUBCTL` names, as `simctl` has no way to unfold it. CI builds it
from one pinned commit in the simulator job alone.

A slow simulator can take a minute or more to answer, so simulator-run.sh asks
it again, with longer, before it takes an unanswered check for the app's end,
reboots a simulator that never ends the app once, and lists the slow steps at
the end of its log and in `slow-steps.txt`. An iPhone Duo comes up folded from
such a reboot, so its hinge is put back where the runs under way have it; if it
can't be, one error says so, and the rest of those runs aren't made. Waiting for
a device to boot, installing the app and finding its folder have ten, ten and
five minutes, and are tried once more if they aren't answered in that time, as
all of the device's runs would be lost with them; one that fails in its time, as
on a device that has lost the app, isn't. A run's own time counts from when
the app is up; its launch has four minutes to begin the app, which then has at
least one more to show itself. A run with a still gives the app `--seconds` to
outlast every step, so that a slow screenshot never comes back after the app has
ended on time.

A run lost to the simulator, because its launch never began the app, or its
screenshot or the check after it never came, is taken again: up to three takes
in all, while lost takes and those after them have cost less than 20 minutes,
each earlier take's log and session kept as `NAME-takeN.log`. So is a shaky
hand's flight, raw or steadied, if a pause of over a second in a stretch it was
to measure is all that went wrong: the app's log says so, and that it flew to
within 2 seconds of the end, and its session, the only one it recorded, shows
that it never left the flight and stayed up. A pause that lasts until the flight
is to end leaves the app no time to say so, and fails. Once a run has failed for
want of any of those 20 minutes, the runs left are not begun, and fail.

An app that crashes, stops on an error, ends early or without closing its
session, begins but shows nothing, or never ends fails at once, and is never
taken again; only a run without a still may end well, as its session says,
before the simulator has shown it. A crash in `MTLSimDriver`, the simulator's
own Metal driver, is no exception: it aborts the app when the service that runs
the app's drawing is lost, and the stack doesn't show whether that drawing was
the cause. A shaky hand's flight not measured for any other reason than a pause
fails at once too. Each failure's error line names the run and, if it was lost,
what to: the step that was slow, with its time, or the pause.
[simulator-steps-checks.sh](simulator-steps-checks.sh) tries all this on a
stand-in for `simctl` that stalls, on any machine, as CI does each time the
workflow runs. Its `touches` group checks, in under a second, that the finger is
sent where the menus' Options is, whichever way up the iPhone is held and its
screenshot saved, and where the flight controls are.

A session sent as the app is left can end with no answer, as when iOS gives the
app no more time for it. simulator-send.sh warns of that, rather than fails,
only where the stand-in receiver was to fail the session anyway, had nothing of
it, and gets it once at the app's next start. simulator-steps-checks.sh tries
that too.

### On a Linux machine

[x86sim/x86sim.sh](x86sim/x86sim.sh) runs the same simulator-run.sh on a Linux
machine with an NVIDIA card, in [x86Sim](https://github.com/x86sim/x86sim), which
runs Apple's simulators without a Mac. It takes the app that GitHub built of a
commit and that commit's own scripts, and leaves the same logs, stills and
recorded sessions as CI, but that a file which several of its jobs make, such as
`slow-steps.txt`, has the job's name in all but the first:

```sh
ports/ios/x86sim/x86sim.sh setup            # once
ports/ios/x86sim/x86sim.sh run COMMIT       # or --run ID, a run of the iOS workflow
ports/ios/x86sim/x86sim.sh run COMMIT --only duo --only crash
ports/ios/x86sim/x86sim.sh remove
```

**Before you set it up:** Apple's terms allow its simulators and systems only on
Apple's own computers. Whether to use them on another is for whoever sets it up
to decide, so `setup` asks a person at the terminal before it downloads anything
of Apple's. Before that it makes the container's image, for which it downloads
Ubuntu and x86Sim without asking. Nothing of Apple's is in this repository or in
the container's image: it is all in a podman volume on that machine, which
`remove` deletes. `setup --copy-from VOLUME` takes Apple's systems from a podman
volume that has them for x86Sim already, which it only reads, instead of
downloading them. That is for the first time: once the volume here is made,
`remove` has to come first.

It needs podman, `gh` signed in, git, jq, unzip, 110 GiB of free disk to set up
and 40 for a run, and 40 GiB of free memory, of which a run uses at most 24, with
12 processors, and leaves the rest to the machine's other work. It waits until
that memory and disk and 6 processors are free, for an hour, or as long as `--wait`
gives a run, and for another run of its own to end. Its timed flights and the
shaky hand's run first, with no other simulator of its own beside them; the rest
then run at the same time, on five simulators.

A run here tells whether the flights work, not how fast the app is: GitHub's Macs
are what tells that. The machine's other work slows the flights, and has frozen
them for seconds at a time. One that is frozen as its 50 seconds end fails, as it
should, and wants another run, by `--only flights`. `results.txt` has how many
processors the other work kept busy during each job, and for each timed flight its
freezes beside what the container then had of the processors, the disk, memory and
the graphics card; `logs/flights-machine.csv` has that second by second.

x86Sim's phone can stop answering launches altogether. Where that was seen, iOS's
PosterBoard, which has the wallpaper, had answered nobody since soon after the
boot, the process that draws the icons waited for it, and the app's icon was still
blank. So an install looks at the icon, and where it stays blank ends first the
one and then the other, for iOS to start them again; `results.txt` has a warning
each time, and an install whose icon is blank even then fails. `logs/JOB-icon.png`
is the icon as last seen. Ending PosterBoard alone has brought such a phone back;
why it stops isn't known. Another of iOS's wallpapers crashes minutes later, and
its dumps are kept from the disk; they weren't the cause, as a phone stopped in
the same way without them. A job whose phone still stops answering, by x86Sim's
own message for the app and then for iOS's Settings too, is ended at once and
fails. Its error in `results.txt` says so, with the `--only` that runs it again,
and `logs/JOB-stuck*` and `logs/JOB-after.log` tell of the phone then. A job
whose very last launch it is can end before that is seen, and then fails by that
step's own error. Run it again: if that happens each time, the app may be what
brings the phone to a stop.

On about one freshly started iPhone Duo in seven, iOS never draws on the inner
screen, and apps stay on the outer one. So the Duo is unfolded and folded once
before anything is installed, and where the inner screen stays blank for 20 s its
`backboardd`, which has the screens, is restarted, at most twice, each time with a
warning in `results.txt`. One that can't be unfolded even then fails the job.

It tests only an app that GitHub built of that commit's own files: the build keeps
the id of what it was made from, `source-tree.txt`, and any other is refused. With
no app of the commit itself, it takes the newest of an earlier commit on its
branch, or on `master`, from which it differs only in files that never go into the
app: this folder's test scripts, the session receiver and documents, listed in
x86sim.sh's `outside_app`. `run.txt` then names that commit and those files. A
pull request's build is of its last commit merged with `master`, so it is refused
once `master` has moved on, until that is merged too or `gh workflow run ios.yml
--ref BRANCH` has built the commit itself.

The container that runs the app has no network at all, no capabilities and no
way to gain any, and works on a layer over the volume that goes with it. Only the
download from Apple has a network, with private addresses and the machine's own
closed. `gh` and its sign-in stay outside.

In place of the Mac's tools, [x86sim/bin](x86sim/bin) has small ones of the same
names that do what the scripts ask of them, `simctl` and devicehubctl by x86Sim,
and refuse anything else, so that no step is passed over in silence. A part that
is asked for and not made fails the run.
[x86sim/checks.sh](x86sim/checks.sh) checks all this on stand-ins, without
podman, a simulator or a graphics card.

### How it is built

The top-level CMakeLists.txt builds the app when `CMAKE_SYSTEM_NAME` is `iOS`,
with Apple's Clang, and leaves out GLFW, OpenGL and Boost, which the app
doesn't use. The game's libraries are built as for the PC; the Metal renderer,
[src/metal](../../src/metal), takes the place of the OpenGL renderer, drawing
the same geometry with the same shaders in Metal's language, and finishing the
frame on the GPU as the OpenGL renderer does. The tilt's mapping and its
steadying, in plain C in [src/tilt.c](src/tilt.c), are checked on every
platform by the `ios_tilt` test, which also flies the game's aircraft by it,
the shaky hand's flight raw and steadied among it, and walks its pilot by it. It
also checks when the centre is taken and kept, in
[src/tilt_centre.cpp](src/tilt_centre.cpp), and, on a screen turned from the
body as the unfolded iPhone Duo's is, that tilting and strafing go the right way
in the picture.

What a finger does to the flight controls, and where each control is on each
size of screen, are plain C++ in
[src/flight_controls.cpp](src/flight_controls.cpp), checked on every platform by
the `ios_flight_controls` test: the drags, the brakes, lost and cancelled
touches, the throttle changed by something else under a finger, and that no
control is over another or over the gauges on any iPhone or iPad that can have
the app, with Display Zoom or without. With it, the smallest iPhones have
smaller weapons and smaller buttons in MORE's pop-out.
[src/flight_views.mm](src/flight_views.mm) draws them, each a view of its own
that is moved rather than drawn again. They are plain translucent colours: the
system's blur would be worked out again over every frame of the game. So would
clipping to rounded corners, masks and shadows, and
[simulator-steps-checks.sh](simulator-steps-checks.sh) checks that the app's
views have none.

On a Mac, `-DCORNCOB_METAL=ON` with Apple's Clang builds the Metal renderer
into the capture tool too, as CI's `metal-looks` job does to hold it to the
CPU renderer and set it beside the OpenGL renderer.

Left out: the App Store, Apple Watch and Apple TV.
