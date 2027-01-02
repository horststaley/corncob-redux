#!/usr/bin/env bash
# Runs the iOS app in the simulator, as CI does. On a standard iPhone: free flight in White Sands with each renderer,
# flown by a made-up tilt while the throttle opens, logging frame times and what the tilt does to the aircraft, after a
# flight that isn't measured, and flown twice with the session's record on and twice with it off, to set their frame
# times side by side, with a screenshot of each renderer's; a shaky hand's flight, raw and steadied, measuring how much
# the tilt shakes the stick and the aircraft; a walking hand on foot, logging how the pilot turns, looks and strafes, with
# stills of it; stills of GEN-49's White Sands landing with each renderer at set moments, as the capture tool takes them; a
# short session played through a menu and back, and one that crashes, each read by read-telemetry.py; a finger, by the
# devicehubctl below, that taps Options on the main menu and drags them, and one that drags the rudder, the brakes and the
# throttle and touches the guns, and one that pauses a flight, reads its pages, ends it and goes through its outcome and
# reports, tapping each page's own buttons, as others do the pages before a flight and those of careers; the home screen
# with the app's icon; and simulator-send.sh's sending of sessions. On that
# iPhone, the iPhone Duo, an iPad and a small iPhone: screenshots of the buttons in the main menu, before a flight and with
# one paused, and in flight and on foot, with their pop-out shut and open, and the screen each gives the app in each run's
# log; on the iPhone and the iPad, also of the flight sliders in use, and on the iPhone of a mission on foot. The Duo's are taken folded, on its outer screen, and then unfolded, on its inner one, by the devicehubctl that DEVICEHUBCTL names (github.com/ChrisThoma/devicehubctl), as simctl has no way to unfold it; with
# no DEVICEHUBCTL the Duo stays folded and no finger taps, and a devicehubctl that can't unfold it, or can't tap, fails the
# unfolded runs, or the finger's, alone.
# Unfolded, the walking hand walks there too, and a hold to each side rolls the aircraft. Each run's
# recorded session, where it recorded one, is kept in OUTPUT_DIRECTORY/telemetry, named for the run.
#
#   [DEVICEHUBCTL=PATH/TO/devicehubctl] ports/ios/simulator-run.sh PATH/TO/Corncob.app OUTPUT_DIRECTORY
#
# The output directory is made, or must be empty, so that nothing in it is from another run.
#
# Needs Xcode and an iOS simulator runtime. Each simulator is booted if it is not already, and shut down after its runs.
#
# x86sim/inside.sh runs it on simulators of its own, several at once, each with some of the runs. SIMULATORS names those to
# run on, a line each: role, UDID and name, a tab between; and IPHONE_PARTS the parts of the iPhone's runs to make. The
# parts made are listed in OUTPUT_DIRECTORY/parts.txt at the end, and all there are by:
#
#   ports/ios/simulator-run.sh --parts
set -uo pipefail

roles=(iphone duo ipad small)
iphone_parts=(flights shaky walking landing session menus slides pages missions records crash controls home sending)
if [[ ${1:-} == --parts ]]; then
  printf 'iphone:%s\n' "${iphone_parts[@]}"
  printf '%s\n' "${roles[@]:1}"
  exit
fi
app=${1:?the app to run, such as build-ios/Release-iphonesimulator/Corncob.app}
out=${2:?the folder for logs, screenshots and stills}
mkdir -p "$out" || exit 1
listing=$(ls -A "$out") || exit 1
[[ -z $listing ]] || { echo "$out has files in it already: give an empty or new folder for this run's" >&2; exit 1; }
mkdir -p "$out/telemetry" || exit 1
reader="$(dirname "$0")/read-telemetry.py"
bundle=$(plutil -extract CFBundleIdentifier raw "$app/Info.plist") || exit 1
source "$(dirname "$0")/simulator-steps.sh" || exit 1

# The devices to run on, of the kinds some iOS runtime has: a standard iPhone, the newest iPhone Pro, or else the newest
# other iPhone; the iPhone Duo, Apple's foldable; an iPad; and a small iPhone. Each is a device of that kind there is
# already, on the newest runtime that has one, or else one made for the run on the newest runtime that takes it. One line
# each: its role, its UDID and its name.
devices=${SIMULATORS:-}
[[ -n $devices ]] || devices=$(python3 -c '
import json, re, subprocess, sys
# Asked again if it has not answered in its time, as a slow simulator may yet.
def simctl(*arguments):
    command = ["xcrun", "simctl", *arguments]
    try:
        return subprocess.run(command, capture_output=True, text=True, timeout=600)
    except subprocess.TimeoutExpired:
        print("::warning::simctl " + arguments[0] + " had not answered in 600 s: it is asked again", file=sys.stderr)
        return subprocess.run(command, capture_output=True, text=True, timeout=600)
def listed(*arguments):
    answer = simctl("list", "-j", *arguments)
    answer.check_returncode()
    return json.loads(answer.stdout)
def version(text):
    return tuple(int(part) for part in re.findall(r"\d+", text)[:2])
# Newest first; a device of its own, such as the iPhone Duo, may have a runtime of its own too.
runtimes = sorted((r for r in listed("runtimes")["runtimes"] if r.get("platform") == "iOS" and r.get("isAvailable")), key=lambda r: version(r["version"]), reverse=True)
print("Runtimes: " + ", ".join(r["identifier"] for r in runtimes), file=sys.stderr)
def packed(runtime):
    major, minor = (version(runtime["version"]) + (0, 0))[:2]
    return major << 16 | minor << 8
types = [t for t in listed("devicetypes")["devicetypes"] if t.get("productFamily") in ("iPhone", "iPad")
         and any(t.get("minRuntimeVersion", 0) <= packed(r) <= t.get("maxRuntimeVersion", 1 << 62) for r in runtimes)]
print("Device types: " + ", ".join(t["name"] for t in types), file=sys.stderr)
existing = listed("devices", "available")["devices"]
def number(name):
    found = re.search(r"\d+", name)
    return int(found.group()) if found else 0
def first(*patterns):
    for pattern in patterns:
        matching = sorted((t for t in types if re.fullmatch(pattern, t["name"])), key=lambda t: number(t["name"]), reverse=True)
        if matching:
            return matching[0]
    return None
roles = {
    "iphone": first(r"iPhone \d+ Pro", r"iPhone \d+", r"iPhone (?!Duo).*"),
    "duo": first(r"iPhone Duo.*", r".*Duo.*"),
    "ipad": first(r"iPad Pro 11.*", r"iPad Air 11.*", r"iPad Pro.*", r"iPad.*"),
    "small": first(r"iPhone \d+e", r"iPhone SE.*", r"iPhone \d+ mini"),
}
for role, kind in roles.items():
    if not kind:
        print("No " + role + " device type in this Xcode", file=sys.stderr)
        continue
    udid = next((d["udid"] for r in runtimes for d in existing.get(r["identifier"], []) if d.get("deviceTypeIdentifier") == kind["identifier"]), None)
    for runtime in ([] if udid else runtimes):
        made = simctl("create", "Corncob " + kind["name"], kind["identifier"], runtime["identifier"])
        if made.returncode == 0:
            udid = made.stdout.strip()
            break
        print("No " + kind["name"] + " on " + runtime["identifier"] + ": " + made.stderr.strip(), file=sys.stderr)
    if udid:
        print(role + "\t" + udid + "\t" + kind["name"])
') || { echo "::error::The simulators could not be listed or made, each step given two tries of 600 s"; exit 1; }
echo "$devices"
[[ -n ${SIMULATORS:-} || $devices == iphone* ]] || { echo "No iPhone simulator is available" >&2; exit 1; }

failed=0
# A kind of device with no simulator to be had has no runs, which fails, as its stills are wanted.
for role in "${roles[@]:1}"; do
  [[ -n ${SIMULATORS:-} ]] || grep -q "^$role"$'\t' <<< "$devices" || { echo "::error::No $role simulator could be had, so it has no runs"; failed=1; }
done
device=
documents=
display=                                                                       # The screen to take, where the device has more than one.
crashing=0                                                                     # 1 while the run is meant to crash.
made=()                                                                        # The parts made, as --parts lists them.

# Whether this device is the iPhone and PART of its runs is to be made, which is then noted as made.
part() {
  [[ $role == iphone && " ${IPHONE_PARTS:-${iphone_parts[*]}} " == *" $1 "* ]] && made+=("iphone:$1")
}

# Reads a run's session with the reader, strictly, into NAME.txt and NAME-csv beside it, and prints the summary; what
# goes wrong goes to stderr, which a caller that silences the summary still shows.
read_session() {
  local name=$1
  if [[ ! -f $out/telemetry/$name.log ]]; then
    echo "::error::$name recorded no session" >&2
    failed=1
    return 1
  fi
  python3 "$reader" --strict "$out/telemetry/$name.log" --csv "$out/telemetry/$name-csv" > "$out/telemetry/$name.txt" \
    || { echo "::error::read-telemetry.py could not read the session of $name" >&2; failed=1; }
  cat "$out/telemetry/$name.txt"
}

# Whether the session of a run has a line that goes on, after its time, as this regular expression says.
recorded() {
  grep -Eq "^[0-9]+\.[0-9]{3} $2" "$out/telemetry/$1.log" 2> /dev/null || { echo "::error::The session of $1 has no line '$2'"; failed=1; }
}

# Whether the session of a run, on the GPU renderer throughout, stood still while the graphics chip was behind and flew on
# after.
outlasted() {
  awk '
    $2 == "chip" && $3 == "state=late" { late = 1; next }
    $2 == "chip" && $3 == "state=back" { late = 0; back = 1; next }
    $2 == "flight" && late { unseen++ }
    $2 == "flight" && back { after++ }
    $2 == "context" && / drawing=cpu/ { fell++ }
    END { exit !(back && !unseen && after >= 3 && !fell) }' "$out/telemetry/$1.log" 2> /dev/null \
    || { echo "::error::The flight of $1 did not stand still while the graphics chip was behind and go on after"; failed=1; }
}

# Whether the session of a run, stuck for long enough to have its graphics set up again twice, had them so, stood still
# whenever the graphics chip was behind, and flew on after, drawn by the processor only since the second time, and shown: a
# second's frames lines tell only of those that reached the screen.
renewed() {
  awk '
    $2 == "chip" && $3 == "state=late" { late = 1; next }
    $2 == "chip" && $3 == "state=back" { late = 0; next }
    $2 == "chip" && $3 == "state=renewed" { late = 0; renewals++; if($4 != "times=" renewals) wrong++; next }
    $2 == "flight" && late { wrong++ }
    $2 == "flight" && renewals == 2 { after++ }
    $2 == "frames" && renewals == 2 && /=white_sands:flying:[a-z]+:cpu$/ { shown++ }
    $2 == "context" && /=white_sands:flying/ && / drawing=cpu/ && renewals < 2 { wrong++ }
    $2 == "context" && / drawing=cpu/ && / renderer=gpu/ && renewals == 2 { fell++ }
    END { exit !(renewals == 2 && !wrong && after >= 3 && shown >= 3 && fell) }' "$out/telemetry/$1.log" 2> /dev/null \
    || { echo "::error::The flight of $1 did not have its graphics set up again twice and go on, drawn by the processor"; failed=1; }
}

# The buttons in the main menu, as PREFIX-menu, and with a flight paused, as PREFIX-paused; and with the pop-out shut and
# open, as PREFIX-flight, PREFIX-walking and those with -more: in flight, flown by the made-up tilt, and on foot in the
# mall, whose snow is the hardest ground to read white on. There the pilot starts beside an aircraft and climbs in at once,
# which E leaves again once Enter has put away the first radio message.
controls() {
  local more
  take "$1-menu" 300 5 --skip-intro --seconds=1200 --no-sound --no-music
  take "$1-paused" 300 13 --telemetry=on --theatre=white_sands --renderer=gpu --throttle-up=8 --simulate-tilt=wave --press=escape@8 \
    --seconds=1200 --no-sound --no-music
  (( unhinged )) || recorded "$1-paused" 'context scene=menu:menu '
  for more in "" "-more"; do
    take "$1-flight$more" 300 13 --theatre=white_sands --renderer=gpu --throttle-up=10 --simulate-tilt=wave --seconds=1200 --no-sound \
      --no-music ${more:+--show-more}
    take "$1-walking$more" 300 11 --theatre=other_worlds/snowmall --renderer=gpu --press=enter@5,e@7 --seconds=1200 --no-sound --no-music ${more:+--show-more}
  done
  # Every action's button, the hint and the stick in use.
  take "$1-walking-slides" 300 11 --theatre=other_worlds/snowmall --renderer=gpu --press=enter@5,e@7 --show-slides=open --seconds=1200 --no-sound --no-music
}

# Stills as PREFIX of flight's sliders in use, in an aircraft parked on the ground: the throttle about half open with the
# rudder over, and the brakes pulled.
sliders() {
  local held
  for held in open brakes; do
    take "$1-sliders-$held" 300 5 --theatre=white_sands --renderer=gpu --parked --show-slides="$held" --seconds=1200 --no-sound --no-music
  done
}

# The walking hand as NAME: it steps out of an aircraft with the screen held left side down for half a second more, holds it
# level, turns the pilot left, then right, resting a few degrees to that side after each, looks up, then down, back to level
# after each, turns round to the right with the screen, then left, which turns nobody, pushes the right side of the screen
# away and holds it, then the left, turns right and left by the arrow keys and strafes by the stick, held level, and says
# of each of its stretches whether the pilot did as meant. Then it tilts the screen from 10 degrees back to 45 and strafes
# the pilot back into the aircraft. Its session says the centre was taken on a screen QUARTERS quarter turns from the body:
# as the flight started, on stepping out, and on climbing back in, that last one from the screen tilted back 45 degrees again.
walk_by_hand() {
  local name=$1 quarters=$2 meant
  take "$name" 190 0 --telemetry=on --theatre=white_sands --renderer=gpu --simulate-tilt=walk --seconds=140 --no-sound --no-music
  (( unhinged )) && return
  # The console's lines end in a carriage return, so the line's end isn't matched.
  meant=$(grep -c '^walking hand, .*: as meant' "$out/$name.log")
  (( meant == 18 )) || { echo "::error::$name: ${meant:-0} of the walking hand's 18 stretches went as meant"; failed=1; }
  # Turned round, the pilot isn't; and pushed away nearly upright, the swing strengthens the lean.
  recorded "$name" 'walk source=made_up .* swing=[12][0-9]\.[0-9] lean_turn=0\.0 swing_turn=0\.0 by=none$'
  recorded "$name" 'walk source=made_up .* lean_turn=0\.0 swing_turn=[1-9][0-9.]* by=tilt$'
  recorded "$name" 'walk source=made_up .* by=key$'
  recorded "$name" 'pilot heading=[0-9.]+$'
  recorded "$name" "tilt event=centre cause=flight .* quarters=$quarters x="
  recorded "$name" "tilt event=centre cause=stepped_out .* quarters=$quarters x="
  recorded "$name" "tilt event=centre cause=boarded .* quarters=$quarters x=.* z=-0\\.7"
}

# A finger on the screen of the run NAME, once it is up and its log has a line that begins as LINE says: it touches and drags
# as GESTURES says, a word each, at the places that the Python program PLACES works out from that line, one for a touch and
# two for a drag. What it does shows in the session's record; what goes wrong is said here, and where it touches. It
# leaves NAME.touched once all are done, and begins nothing more once NAME.over says that the run has ended.
finger() {
  local name=$1 line=$2 where=$3 gestures=$4 log=$out/$1.log screen width height places gesture count
  until up "$log" && grep -q "^$line" "$log"; do
    [[ -f $out/$name.over ]] && return
    sleep 1
  done
  sleep 3
  look
  # shellcheck disable=SC2046
  places=$(python3 -I -c "$touch_places" "$screen" "$width" "$height" $(python3 -I -c "$where" "$(grep "^$line" "$log" | tail -n 1)")) ||
    { echo "::warning::$name: no telling where to touch: the screenshot is ${width:-?}x${height:-?}, and the app says '$screen'"; return; }
  # shellcheck disable=SC2086
  set -- $places
  echo "$name: the screenshot is ${width}x$height, the app $(grep -o 'landscape [a-z]*' <<< "$screen"): $gestures at $places"
  for gesture in $gestures; do
    [[ -f $out/$name.over ]] && return
    count=2
    [[ $gesture == drag ]] && count=4
    within 60 "$DEVICEHUBCTL" "$device" "$gesture" "${@:1:count}" || { echo "::warning::$name: devicehubctl could not $gesture the screen"; return; }
    shift "$count"
    sleep 2
  done
  [[ -f $out/$name.over ]] || touch "$out/$name.touched"
}

# The app worked by a finger, as NAME, through the system's own touches, and once more as NAME-again if a slow simulator
# kept the finger from it: HAND is what works it, finger or finger_through, with the ARGUMENTS up to -- after the run's name,
# and the rest are the app's options. The app runs for 330 s, which leaves finger, once the app is up, up to a minute each
# for the screenshot and each gesture, of which there are four at the most, and two or three seconds of waiting between
# them; and finger_through's dozen taps some twenty seconds each. The run it worked in is left in worked; without one that
# is empty, and this returns 1.
worked=
by_finger() {
  local first=$1 name by hand=()
  shift
  while [[ $1 != -- ]]; do
    hand+=("$1")
    shift
  done
  shift
  worked=
  if [[ -z ${DEVICEHUBCTL:-} ]]; then
    echo "::warning::No DEVICEHUBCTL to touch the screen of $first with"
    return 1
  fi
  command -v "$DEVICEHUBCTL" > /dev/null || { echo "::error::There is no $DEVICEHUBCTL to run, so nothing was touched in $first"; failed=1; return 1; }
  for name in "$first" "$first-again"; do
    "${hand[0]}" "$name" "${hand[@]:1}" &
    by=$!
    take "$name" 370 0 --telemetry=on --seconds=330 --no-sound --no-music "$@"
    # It has had the app's time to finish in, or never saw it up. A touch still under way is waited for, a minute at most,
    # as it would go on into the next run if only this shell's part of it were stopped.
    touch "$out/$name.over"
    wait "$by"
    rm "${out:?}/${name:?}.over"
    # A run taken again has a new session, which may lack what the finger did in the take that was lost.
    worked=
    rm "${out:?}/${name:?}.touched" 2> /dev/null && worked=$name && [[ ! -f $out/$name-take1.log ]] && return
  done
  [[ -n $worked ]] || { echo "::error::$first: the finger didn't get to do all it was to, as the warnings above say"; failed=1; return 1; }
}

# The main menu: Options tapped, then its list dragged up.
tap_menus() {
  by_finger "$1" finger 'screen: ' "$menu_places" 'touch drag' -- --skip-intro || return
  recorded "$worked" 'touch control=item held=[0-9.]+ page=menu item=3$'
  recorded "$worked" 'context scene=menu:control_setup '
  recorded "$worked" 'scroll page=control_setup rows=[1-9][0-9]*$'
}

# The flight controls, in an aircraft parked on the ground: the rudder dragged right, the guns touched, the brakes pulled,
# and the throttle, still idling, dragged up. The session's record must say that each was dragged as far as it was, and, in
# the lines the game gives of the aircraft, that its rudder, positive to the left, its brakes and its engine had it.
slide_controls() {
  by_finger "$1" finger 'flight controls: ' "$flight_places" 'drag touch drag drag' -- --theatre=white_sands --renderer=gpu --parked || return
  recorded "$worked" 'slide control=rudder left=0\.00 right=0\.6[0-9] held='
  recorded "$worked" 'touch control=gun held='
  recorded "$worked" 'slide control=brakes held=[0-9.]+ steer=0\.00$'
  recorded "$worked" 'slide control=throttle from=20 to=20 held='
  recorded "$worked" 'slide control=throttle from=20 to=1[12][0-9] held='
  recorded "$worked" 'flight .* rudder=-[1-3][0-9][0-9]$'
  recorded "$worked" 'flight .* brakes=1 '
  recorded "$worked" 'flight .* throttle=1[12][0-9] '
}

# A finger that goes through the STEPs, as finger_through takes them, in the run NAME, whose app has the options after --.
# The session's record must say that each page came, and that each tap on one was taken by what it was for. That a tap in a
# page's first second does nothing can't be shown here, as devicehubctl's can't be timed so closely: menu_settings_checks
# and menu_touch_checks show it.
tap_through() {
  local first=$1 step steps=()
  shift
  while [[ $1 != -- ]]; do
    steps+=("$1")
    shift
  done
  shift
  by_finger "$first" finger_through "${steps[@]}" -- --renderer=gpu --tell-taps "$@" || return
  for step in "${steps[@]}"; do
    [[ $step == flight:* ]] || recorded "$worked" "context scene=menu:${step%%:*} "
    [[ $step != *":item "* ]] || recorded "$worked" "touch control=item held=[0-9.]+ page=${step%%:*} item=${step#*:item }\$"
  done
}

# The pages of a flight, in an aircraft parked on the ground: paused by MENU; the controls and back; Resume; SCORE, in the
# pop-out, and back; End sortie and its answer; the outcome's NEXT; the sortie's summary and the career's report, and on to
# the main menu.
tap_pages() {
  tap_through "$1" flight:MENU 'menu:item 2' 'bindings:item escape' 'menu:item 0' flight:MORE flight:SCORE 'current_score:item enter' \
    flight:MENU 'menu:item 3' 'quit_confirmation:item 0' outcome:NEXT 'sortie_summary:item enter' 'post_mission_report:item enter' menu: \
    -- --theatre=white_sands --parked
}

# The pages before a flight, from the main menu: the missions; the worlds and back; a mission of another campaign, its
# airfields and one's details, and back; training's settings, and back to the main menu.
tap_missions() {
  tap_through "$1" 'menu:item 0' 'missions:item m' 'theatres:item escape' 'missions:item o' 'missions:item 0' 'mission:item a' 'starting_airfield:item i' \
    'airfield_information:item escape' 'starting_airfield:item escape' 'missions:item t' 'missions:item m' 'training:item escape' 'missions:item escape' menu: \
    -- --skip-intro
}

# The pilots, and naming one, and back; then under More the high scores, the campaigns and a chapter of the manual.
tap_records() {
  tap_through "$1" 'menu:item 2' 'roster:item 0' 'pilot_name:item escape' 'roster:item escape' 'menu:item 4' 'more:item 0' 'high_score_menu:item 0' \
    'high_scores:item enter' 'high_score_menu:item escape' 'more:item 1' 'campaigns:item escape' 'more:item 6' 'documentation:item 0' 'documentation:item enter' \
    -- --skip-intro
}

# The Duo's buttons as PREFIX, as controls takes them, each still kept only if the app's log last put it on the screen
# that WHERE names: the inner one is more than 1600 pixels across, which the app says may be turned from the body, and
# the outer one is mounted as the body.
duo_controls() {
  local prefix=$1 where=$2 name
  controls "$prefix"
  for name in "$prefix"-{menu,paused,walking-slides} "$prefix"-{flight,walking}{,-more}; do
    on_screen "$name" "$where"
  done
}

# The Duo's buttons folded, on its outer screen, then unfolded, on its inner one: devicehubctl folds it first, in case
# an earlier run left it open, sweeps its hinge open for the unfolded runs, and folds it again after them. Runs not made, as
# a reboot's hinge could not be put back, have failed already, so nothing more is asked of them, nor is it an error of its
# own that the hinge doesn't move after that either; if it does, the unfolded runs are made.
duo() {
  if [[ -z ${DEVICEHUBCTL:-} ]]; then
    echo "::warning::No DEVICEHUBCTL to unfold the iPhone Duo with: its stills are folded only"
  elif ! hinge 0; then
    # Which screen the folded runs were on, their logs tell.
    echo "::warning::devicehubctl could not fold the iPhone Duo first"
  fi
  duo_controls controls-duo 'mounted as the body'
  [[ -n ${DEVICEHUBCTL:-} ]] || return
  if ! hinge 180; then
    (( unhinged )) || echo "::error::devicehubctl could not unfold the iPhone Duo in two tries of 120 s, so it has no unfolded stills"
    failed=1
    hinge 0
    return
  fi
  # The inner screen, as devicehubctl numbers it: the outer is 1.
  display=3
  duo_controls controls-duo-unfolded 'may be turned from the body'
  # On the inner screen, a quarter turn from the body: the walking hand; and a hold 20 degrees to each side in flight, which
  # rolls the aircraft to that side, its roll positive to the right.
  walk_by_hand walking-tilt-duo-unfolded 3
  local side
  for side in right:20:+ left:-20:-; do
    local rolling="rolling-${side%%:*}-duo-unfolded" roll=${side#*:}
    take "$rolling" 90 0 --telemetry=on --theatre=white_sands --renderer=gpu --simulate-tilt="${roll%:*},40" --seconds=6 --no-sound --no-music
    (( unhinged )) && break
    recorded "$rolling" 'tilt event=centre cause=flight .* quarters=3 x='
    grep -Eq "^tilt at [23] s: stick +[${side##*:}][0-9]+ .* roll +[${side##*:}][1-9]" "$out/$rolling.log" ||
      { echo "::error::$rolling didn't roll the aircraft that way"; failed=1; }
  done
  display=primary
  hinge 0 || (( unhinged )) || { echo "::error::devicehubctl could not fold the iPhone Duo again in two tries of 120 s"; failed=1; }
}

while IFS=$'\t' read -r -u 3 role udid name; do
  echo "::group::$role: $name"
  if ! use "$udid" "$name"; then
    echo "::endgroup::"
    failed=1
    within 120 xcrun simctl shutdown "$udid" 2> /dev/null
    continue
  fi
  echo "::endgroup::"
  # The iPhone Duo has two screens, so simctl is told which to take: the outer one, as simctl can't unfold it.
  display=
  [[ $role == duo ]] && display=primary
  # The first launch on a device just booted is slow: this one is for that alone.
  take "warm-up-$role" 180 0 --seconds=8 --no-sound --no-music
  if part flights; then
    for renderer in cpu gpu; do
      # A flight with each renderer that isn't measured first: a renderer's first launch sets up what it draws with, and
      # the simulator can still be busy from the boot for many seconds; neither is any setting's.
      take "warm-up-$renderer" 180 0 --theatre=white_sands --renderer="$renderer" --throttle-up=25 --simulate-tilt=wave --seconds=30 \
        --no-sound --no-music
      # --theatre starts free flight at once, as the PC game's does; the made-up tilt flies it from an aircraft in the air.
      # Each flight is flown twice with the session's record on and twice with it off, on, off, off, on, so that a
      # machine growing faster or slower over the runs favours neither.
      for flown in on:1 off:1 off:2 on:2; do
        telemetry=${flown%:*}
        flight="flight-$renderer"
        [[ $telemetry == off ]] && flight="flight-$renderer-telemetry-off"
        [[ ${flown#*:} == 2 ]] && flight="$flight-2"
        take "$flight" 120 0 --theatre=white_sands --renderer="$renderer" --throttle-up=25 --simulate-tilt=wave \
          --frame-times="$flight.log" --seconds=50 --no-sound --no-music --telemetry="$telemetry"
        fetch "$flight" "$flight.log" "$flight-frame-times.log"
        grep -q '^tilt at ' "$out/$flight.log" || { echo "::error::$flight flew without the made-up tilt"; failed=1; }
        # By the app's own account, which it gives as it ends: a slow launch must not count towards them.
        grep -Eq '^# shown: .* over (49|50|51)\.[0-9]+ s of flight' "$out/$flight-frame-times.log" 2> /dev/null ||
          { echo "::error::$flight did not fly its 50 seconds${ran:+, ending $ran s after its launch}"; failed=1; }
        if [[ $telemetry == on ]]; then
          read_session "$flight" > /dev/null
        else
          unrecorded "$flight"
        fi
      done
      # Its screenshot, from a flight of its own, which is ended once it is taken: one taken in the timed flight could
      # outlast it.
      take "flight-$renderer-still" 300 24 --theatre=white_sands --renderer="$renderer" --throttle-up=25 --simulate-tilt=wave \
        --seconds=1200 --no-sound --no-music
    done
    # Frame times with the session's record on and off: each flight, then the two of each setting together. The median
    # frame is the steadiest measure, as a stall of the machine's moves it least. Like the game's own summary of a
    # flight, the medians and the flights together leave out each flight's first second, its warm-up.
    python3 - "$out" > "$out/telemetry/overhead.md" <<'PYTHON' || { echo "::error::The flights' frame times could not be set side by side"; failed=1; }
import csv, re, statistics, sys
out = sys.argv[1]
def flight(name):
    found = {}
    rows = []
    with open(f"{out}/{name}-frame-times.log") as log:
        for line in log:
            match = re.match(r"# (mean|1% low|worst): ([0-9.]+) ms", line)
            if match:
                found[match.group(1)] = float(match.group(2))
            match = re.match(r"# shown: ([0-9.]+) frames a second", line)
            if match:
                found["shown"] = float(match.group(1))
            if not line.startswith("#"):
                rows.append(line)
    found["frames"] = [float(row["total_ms"]) for row in csv.DictReader(rows) if float(row["start_s"]) >= 1.0]
    found["median"] = statistics.median(found["frames"]) if found["frames"] else None
    return found
def cell(value):
    return "-" if value is None else f"{value:.2f}"
print("| Renderer | Telemetry | Flight | Median ms | Mean ms | 1% low ms | Worst ms | Shown a second |")
print("| --- | --- | --- | --- | --- | --- | --- | --- |")
pooled = {}
for renderer in ("cpu", "gpu"):
    for label, base in (("on", f"flight-{renderer}"), ("off", f"flight-{renderer}-telemetry-off")):
        for take, name in (("1", base), ("2", f"{base}-2")):
            times = flight(name)
            pooled.setdefault((renderer, label), []).append(times)
            print(f"| {renderer} | {label} | {take} | " + " | ".join(cell(times.get(key)) for key in ("median", "mean", "1% low", "worst", "shown")) + " |")
print()
print("| Renderer | Telemetry | Median ms, both flights | Mean ms, both flights | Shown a second, both flights |")
print("| --- | --- | --- | --- | --- |")
for (renderer, label), flights in pooled.items():
    frames = [frame for times in flights for frame in times["frames"]]
    mean = sum(frames) / len(frames) if frames else None
    shown = sum(times.get("shown", 0) for times in flights) / len(flights)
    print(f"| {renderer} | {label} | {cell(statistics.median(frames) if frames else None)} | {cell(mean)} | {shown:.2f} |")
PYTHON
    cat "$out/telemetry/overhead.md"
  fi
  if part shaky; then
    # The shaky hand's flight, as before GEN-144, raw, and steadied: how much the tilt shakes the stick and the aircraft.
    fly_shaky raw
    fly_shaky steadied
  fi
  if part walking; then
    # The walking hand, its pilot stepping out of an aircraft with the screen held left side down and tilted back less
    # than it flew, then level. Then stills of it, each from a walk of its own, taken by the app once the pilot has walked
    # to its moment, whatever pauses and slow frames came first: on starting to walk, turning left, turning right, back
    # level after looking up and down, and with the right side pushed away; and the first two drawn by the CPU too, to set
    # beside the GPU's.
    walk_by_hand walking-tilt 0
    recorded walking-tilt 'walk source=made_up roll=-?[0-9.]+ pitch=-?[0-9.]+ tilt=-[0-9.]+ lean=-[0-9.]+ turn=-[1-9][0-9.]* look='
    for moment in start@2 turning-left@10 turning-right@20 level@45 pushed-right@58 start-cpu@2 turning-left-cpu@10; do
      still="walking-${moment%@*}"
      renderer=gpu
      [[ $still == *-cpu ]] && renderer=cpu
      take "$still" 150 0 --theatre=white_sands --renderer="$renderer" --simulate-tilt=walk --capture="$still.png" \
        --capture-at="${moment#*@}" --no-sound --no-music --no-controls
      fetch "$still" "$still.png" "$still.png"
    done
  fi
  if part landing; then
    # The landing, held at a moment of the scene's flight and captured at the 3D view's 1920x1080.
    for renderer in cpu gpu; do
      for at in 0 12 24; do
        still="landing-$renderer-$at"
        take "$still" 120 0 --scene=white-sands-landing --hold-at="$at" --resolution=1920x1080 --renderer="$renderer" --capture="$still.png" \
          --capture-at=2 --no-sound --no-music --no-controls
        fetch "$still" "$still.png" "$still.png"
      done
    done
  fi
  if part session; then
    # A short session, played as the read-telemetry.py check wants: free flight by the made-up tilt, Escape to the menu
    # and Escape back, as the MENU button does. It is recorded, and read, as the run that crashes is.
    take session 120 0 --telemetry=on --theatre=white_sands --renderer=gpu --throttle-up=20 --simulate-tilt=wave --press=escape@20,escape@25 --seconds=35 \
      --no-sound --no-music
    read_session session
    recorded session 'context scene=menu:menu '
    recorded session 'context scene=white_sands:flying:cockpit:(cpu|gpu) '
    recorded session 'flight speed=[0-9]+ '
    recorded session 'stick source=made_up '
    recorded session 'frames n=[0-9]+ '
    recorded session 'device model=[^ ]+ '
    recorded session 'layout screen=[0-9]+x[0-9]+ '
    recorded session 'storage backed_up=0$'
    recorded session 'end$'
    # The graphics chip kept from finishing anything for 6 seconds in flight: a wait runs out, and the flight goes on after.
    # In one wait, which a Mac's Metal ends itself after 5, with an error, and x86Sim doesn't.
    take stalled 120 0 --telemetry=on --theatre=white_sands --renderer=gpu --throttle-up=20 --simulate-tilt=wave --stall-chip=6@12 --stall-in-one --seconds=35 \
      --no-sound --no-music
    grep -q '^Stalling the graphics chip, as --stall-chip asks' "$out/stalled.log" || { echo "::error::The graphics chip was not stalled"; failed=1; }
    grep "^The graphics chip's stall ended" "$out/stalled.log" || { echo "::error::The stall of the graphics chip did not end"; failed=1; }
    read_session stalled
    recorded stalled 'chip state=late wait=(buffers|screen) waited=3\.'
    recorded stalled 'chip state=back after=[0-9.]+$'
    recorded stalled 'end$'
    outlasted stalled
    # Kept so for 28 seconds, each new queue too: the graphics are set up again after about 8 and 16, the second time with
    # the processor drawing, and the flight goes on. The other 12 are for a slow simulator, whose new renderer takes a
    # while to draw enough frames for one to wait. Its frame times are kept, to tell what the first after a stall wait for.
    take stuck 120 0 --telemetry=on --theatre=white_sands --renderer=gpu --throttle-up=20 --simulate-tilt=wave --stall-chip=28@12 \
      --frame-times=stuck.log --seconds=55 --no-sound --no-music
    fetch stuck stuck.log stuck-frame-times.log
    read_session stuck
    recorded stuck 'chip state=renewed times=2 processor=1$'
    recorded stuck 'end$'
    renewed stuck
  fi
  if part menus; then
    tap_menus tapped-menus
  fi
  if part slides; then
    slide_controls slid-controls
    sliders controls-iphone
  fi
  if part pages; then
    tap_pages tapped-pages
  fi
  if part missions; then
    tap_missions tapped-missions
  fi
  if part records; then
    tap_records tapped-records
  fi
  if part crash; then
    crashing=1
    # Late enough for a slow simulator to have shown a second of frames, which the reader wants of a session.
    take crash 90 0 --telemetry=on --theatre=white_sands --simulate-tilt=wave --crash-at=30 --seconds=60 --no-sound --no-music
    crashing=0
    grep -q '^Crashing, as --crash-at asks' "$out/crash.log" || { echo "::error::The crash run didn't crash"; failed=1; }
    read_session crash
    recorded crash 'crash signal=SIG[A-Z]+ '
    recorded crash 'bt n=0 '
  fi
  if [[ $role == duo ]]; then
    duo
    made+=(duo)
  elif [[ $role != iphone ]]; then
    controls "controls-$role"
    [[ $role != ipad ]] || sliders "controls-$role"
    made+=("$role")
  elif part controls; then
    controls "controls-$role"
    # Lost Presents begun from the mission page, with the buttons on foot and, clear of them, what the mission says.
    take "controls-$role-lost-presents" 300 13 --theatre=other_worlds/snowmall --renderer=gpu --press=enter@5,f2@6,pagedown@7,enter@8,enter@10 --seconds=1200 --no-sound --no-music
  fi
  if part home; then
    # The home screen, with the app's icon and name among the simulator's own apps, once the app has ended: an app the
    # simulator installs goes on its first page while there is room.
    within 60 xcrun simctl terminate "$device" "$bundle" 2> /dev/null
    kill_app
    sleep 3
    within 300 xcrun simctl io "$device" screenshot "$out/home-screen.png" > /dev/null 2>&1 ||
      within 300 xcrun simctl io "$device" screenshot "$out/home-screen.png" > /dev/null 2>&1 ||
      { echo "::error::No screenshot of the home screen in two tries of 300 s"; failed=1; }
  fi
  if part sending; then
    # Last on this device, as it leaves a copy of the app there that sends its sessions.
    "$(dirname "$0")/simulator-send.sh" "$device" "$app" "$out/sending" || failed=1
  fi
  within 120 xcrun simctl shutdown "$device" 2> /dev/null
done 3<<< "$devices"
printf '%s\n' ${made[@]+"${made[@]}"} > "$out/parts.txt" || { echo "::error::The parts made could not be kept"; failed=1; }
slow_steps | tee "$out/slow-steps.txt" || { echo "::error::The slow steps could not be kept"; failed=1; }
exit "$failed"
