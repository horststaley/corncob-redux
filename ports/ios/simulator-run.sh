#!/usr/bin/env bash
# Runs the iOS app in the simulator, as CI does. On a standard iPhone: free flight in White Sands with each renderer,
# flown by a made-up tilt while the throttle opens, logging frame times and what the tilt does to the aircraft, after a
# flight that isn't measured, and flown twice with the session's record on and twice with it off, to set their frame
# times side by side, with a screenshot of each renderer's; a shaky hand's flight, raw and steadied, measuring how much
# the tilt shakes the stick and the aircraft; a walking hand on foot, logging how the pilot turns, looks and strafes, with
# stills of it; stills of GEN-49's White Sands landing with each renderer at set moments, as the capture tool takes them; a
# short session played through a menu and back, and one that crashes, each read by read-telemetry.py; the home screen
# with the app's icon; and simulator-send.sh's sending of sessions. On that iPhone, the iPhone Duo, an iPad and a small
# iPhone: screenshots of the buttons in the main menu, before a flight and with one paused, and in flight and on foot,
# with their pop-out shut and open, and the screen each gives the app in each run's log. The Duo's are taken folded,
# on its outer screen, and then unfolded, on its inner one, by
# the devicehubctl that DEVICEHUBCTL names (github.com/ChrisThoma/devicehubctl), as simctl has no way to unfold it; with
# no DEVICEHUBCTL the Duo stays folded, and a devicehubctl that can't unfold it fails the unfolded runs alone.
# Unfolded, the walking hand walks there too, and a hold to each side rolls the aircraft. Each run's
# recorded session, where it recorded one, is kept in OUTPUT_DIRECTORY/telemetry, named for the run.
#
#   [DEVICEHUBCTL=PATH/TO/devicehubctl] ports/ios/simulator-run.sh PATH/TO/Corncob.app OUTPUT_DIRECTORY
#
# The output directory is made, or must be empty, so that nothing in it is from another run.
#
# Needs Xcode and an iOS simulator runtime. Each simulator is booted if it is not already, and shut down after its runs.
set -uo pipefail

app=${1:?the app to run, such as build-ios/Release-iphonesimulator/Corncob.app}
out=${2:?the folder for logs, screenshots and stills}
mkdir -p "$out" || exit 1
listing=$(ls -A "$out") || exit 1
[[ -z $listing ]] || { echo "$out has files in it already: give an empty or new folder for this run's" >&2; exit 1; }
mkdir -p "$out/telemetry" || exit 1
reader="$(dirname "$0")/read-telemetry.py"
bundle=$(/usr/libexec/PlistBuddy -c 'Print CFBundleIdentifier' "$app/Info.plist") || exit 1
source "$(dirname "$0")/simulator-steps.sh" || exit 1

# The devices to run on, of the kinds some iOS runtime has: a standard iPhone, the newest iPhone Pro, or else the newest
# other iPhone; the iPhone Duo, Apple's foldable; an iPad; and a small iPhone. Each is a device of that kind there is
# already, on the newest runtime that has one, or else one made for the run on the newest runtime that takes it. One line
# each: its role, its UDID and its name.
devices=$(python3 -c '
import json, re, subprocess, sys
def simctl(*arguments):
    return json.loads(subprocess.run(["xcrun", "simctl", "list", "-j", *arguments], check=True, capture_output=True, text=True).stdout)
def version(text):
    return tuple(int(part) for part in re.findall(r"\d+", text)[:2])
# Newest first; a device of its own, such as the iPhone Duo, may have a runtime of its own too.
runtimes = sorted((r for r in simctl("runtimes")["runtimes"] if r.get("platform") == "iOS" and r.get("isAvailable")), key=lambda r: version(r["version"]), reverse=True)
print("Runtimes: " + ", ".join(r["identifier"] for r in runtimes), file=sys.stderr)
def packed(runtime):
    major, minor = (version(runtime["version"]) + (0, 0))[:2]
    return major << 16 | minor << 8
types = [t for t in simctl("devicetypes")["devicetypes"] if t.get("productFamily") in ("iPhone", "iPad")
         and any(t.get("minRuntimeVersion", 0) <= packed(r) <= t.get("maxRuntimeVersion", 1 << 62) for r in runtimes)]
print("Device types: " + ", ".join(t["name"] for t in types), file=sys.stderr)
existing = simctl("devices", "available")["devices"]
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
        made = subprocess.run(["xcrun", "simctl", "create", "Corncob " + kind["name"], kind["identifier"], runtime["identifier"]], capture_output=True, text=True)
        if made.returncode == 0:
            udid = made.stdout.strip()
            break
        print("No " + kind["name"] + " on " + runtime["identifier"] + ": " + made.stderr.strip(), file=sys.stderr)
    if udid:
        print(role + "\t" + udid + "\t" + kind["name"])
') || exit 1
echo "$devices"
[[ $devices == iphone* ]] || { echo "No iPhone simulator is available" >&2; exit 1; }

failed=0
# A kind of device with no simulator to be had has no runs, which fails, as its stills are wanted.
for role in duo ipad small; do
  grep -q "^$role"$'\t' <<< "$devices" || { echo "::error::No $role simulator could be had, so it has no runs"; failed=1; }
done
device=
documents=
# Boots the device with this UDID, if it is not already, and installs the app on it.
use() {
  device=$1
  xcrun simctl boot "$device" 2> /dev/null
  xcrun simctl bootstatus "$device" -b > /dev/null || return 1
  xcrun simctl install "$device" "$app" || return 1
  documents="$(xcrun simctl get_app_container "$device" "$bundle" data)/Documents" || return 1
  mkdir -p "$documents" || return 1
  # Sessions left by an earlier install are no run's here.
  rm -rf "$documents/telemetry"
}

display=                                                                       # The screen to take, where the device has more than one.
crashing=0                                                                     # 1 while the run is meant to crash.
# The colours in the BMP that is its argument, counted as its pixels' red, green and blue.
count_colours='
import sys
data = open(sys.argv[1], "rb").read()
offset = int.from_bytes(data[10:14], "little")
width = int.from_bytes(data[18:22], "little", signed=True)
height = abs(int.from_bytes(data[22:26], "little", signed=True))
step = int.from_bytes(data[28:30], "little") // 8
stride = (width * step + 3) // 4 * 4
print(len({data[offset + y * stride + x * step:offset + y * stride + x * step + 3] for y in range(height) for x in range(width)}))
'
# A screenshot of the app on the screen, as NAME.png, turned upright, taken within SECONDS: the app is landscape, and
# the simulator, held landscape right, gives some devices' screens as they stand in portrait.
shoot() {
  local name=$1 seconds=$2
  (( seconds > 0 )) || seconds=1                                               # alarm 0 would be none.
  local began=$SECONDS status
  within "$seconds" xcrun simctl io "$device" screenshot ${display:+--display="$display"} "$out/$name.png" > /dev/null 2> "$out/$name.err"
  status=$?
  if (( status != 0 )); then
    rm -f "$out/$name.png"
    took "$name: its screenshot, which failed" $(( SECONDS - began )) 30
    # One the simulator was too slow for, the app still running, is taken again.
    if (( status == 142 )) && kill -0 "$launched" 2> /dev/null; then
      echo "::warning::No screenshot of $name in its $seconds s, its app still running"
      late=1
      return
    fi
    echo "::error::No screenshot of $name, after $(( SECONDS - began )) s: $(cat "$out/$name.err")"
    failed=1
    return
  fi
  rm -f "$out/$name.err"
  echo "$name: screenshot taken in $(( SECONDS - began )) s"
  took "$name: its screenshot" $(( SECONDS - began )) 30
  # The app's output can reach its log late, and the simulator can stall, so the shot can come after the app has ended,
  # and show the home screen. An app still running as soon as the shot is taken was on the screen for it.
  local state
  running "$name"
  state=$?
  if (( state != 0 )); then
    if (( state == 1 )); then
      echo "::error::$name had ended by its screenshot, which shows something else: it is removed"
    else
      echo "::error::The simulator never said whether $name was still running by its screenshot, which may show something else: it is removed"
    fi
    failed=1
    rm -f "$out/$name.png"
    return
  fi
  # A screen that shows nothing, or next to nothing, as a display not yet live does, has a colour or a few in a 32x32
  # thumbnail; the app's flight and walking have hundreds, and even the CPU renderer's plainest flight over 400.
  local colours
  colours=$(sips -s format bmp -z 32 32 "$out/$name.png" --out "$out/$name.thumbnail.bmp" > /dev/null &&
    python3 -I -c "$count_colours" "$out/$name.thumbnail.bmp")
  rm -f "$out/$name.thumbnail.bmp"
  if ! [[ $colours =~ ^[0-9]+$ ]] || (( colours < 100 )); then
    echo "::error::The screenshot of $name is of a blank screen, or one that could not be read: it is removed"
    failed=1
    rm -f "$out/$name.png"
    return
  fi
  local width height
  read -r width height < <(sips -g pixelWidth -g pixelHeight "$out/$name.png" | awk '/pixelWidth/ {w = $2} /pixelHeight/ {h = $2} END {print w, h}')
  # A screenshot that can't be read or turned upright is no still of the run: it goes.
  if ! [[ $width =~ ^[0-9]+$ && $height =~ ^[0-9]+$ ]]; then
    echo "::error::The screenshot of $name could not be read"
    failed=1
    rm -f "$out/$name.png"
    return
  fi
  if (( height > width )) && ! sips --rotate 270 "$out/$name.png" > /dev/null; then
    echo "::error::The screenshot of $name could not be turned"
    failed=1
    rm -f "$out/$name.png"
  fi
}

# Whether the app whose log is LOG is up, which it says once it has presented its first frame.
up() {
  grep -q '^presented: ' "$1" 2> /dev/null
}

# One run of the app: NAME, the seconds it may take, when to take a screenshot as NAME.png, in seconds from when the
# app is seen up (0 for none), then its options. simctl waits for the app to end, printing what it prints; a run that
# overstays is stopped, and fails, unless it overstayed only while it was being ended after a still kept, or to be
# taken again. A run with a screenshot is for that alone: a screenshot can take the simulator a minute or more, so the
# app is given --seconds to outlast the run and every check and end of it after, and is ended here once it is taken;
# one that stopped on an error, or ended by itself otherwise than well, or with a screenshot at all, fails, unless it
# was meant to crash.
# The session the run recorded, if it recorded one, is kept, named for it.
run() {
  local name=$1 limit=$2 shot=$3
  shift 3
  echo "::group::$name: $*"
  # A session left from an earlier run of this script must not pass for this run's.
  rm -f "$out/telemetry/$name.log"
  local began=$SECONDS stopping=0
  within "$limit" xcrun simctl launch --console-pty --terminate-running-process "$device" "$bundle" "$@" > "$out/$name.log" 2>&1 &
  launched=$!
  late=0
  # How long the launch takes, until the app is up. A screenshot is taken from then: a launch can be slow to start, and
  # its --press counts from its start. A log that says so late only puts the shot later, which the app's time to spare
  # allows for. A run that isn't up within two minutes, or before it ends, has no screenshot to take; one without
  # one is watched till it is up or ends, however long that takes.
  local waited=0 hidden=0
  until up "$out/$name.log" || (( shot > 0 && waited >= 120 )) || ! kill -0 "$launched" 2> /dev/null; do
    sleep 1
    (( waited += 1 ))
  done
  local seen=$(( SECONDS - began ))
  if up "$out/$name.log"; then
    echo "$name: seen up $seen s after its launch"
    took "$name: its launch" "$seen" 30
  else
    echo "$name: not seen up $seen s after its launch"
    slow+="$name: not up $seen s after its launch"$'\n'
  fi
  if (( shot > 0 )); then
    if up "$out/$name.log"; then
      sleep "$shot"
      local shooting=$(( SECONDS - began ))
      shoot "$name" $(( limit - (SECONDS - began) - 10 ))
      echo "$name: shot from $shooting s to $(( SECONDS - began )) s after its launch"
    elif kill -0 "$launched" 2> /dev/null; then
      echo "::warning::$name was not seen up in $waited s, its app still launching, so has no screenshot"
      late=1
    else
      echo "::error::$name never showed its screen, so has no screenshot"
      failed=1
    fi
    # How an app ended here, or that may have been, goes unheeded; how one that ended by itself ended still counts, and
    # one whose launch ended past its deadline was ended here only if its alarm stopped it.
    end_app "$name" $(( began + limit ))
    case $? in
      0) stopping=1 ;;
      2) hidden=1 ;;
    esac
  fi
  wait "$launched"
  local ended=$?
  (( hidden && ended == 142 )) && stopping=1
  # A run whose still was kept, or that is to be taken again, doesn't fail for overstaying while a slow simulator was
  # ending it.
  if (( stopping && ended == 142 )) && { [[ -f $out/$name.png ]] || (( late )); }; then
    echo "::warning::$name overstayed its $limit s while it was being ended"
    ended=0
  fi
  # A run with a still gives the app --seconds to outlast it, and every check and end of it after, so an app that ended
  # by itself ended early, which fails, and is not taken again; nor is one that stopped on an error, as below.
  if (( shot > 0 && !stopping )); then
    echo "::error::$name ended by itself, before its --seconds"
    failed=1
    late=0
  fi
  cat "$out/$name.log"
  echo "::endgroup::"
  # How a run the script ended ends is no matter, unless it overstayed (SIGALRM's 142); but an app that stopped on an
  # error, still showing, may have been shot.
  if (( shot > 0 )) && grep -q '^ERROR: ' "$out/$name.log"; then
    echo "::error::$name stopped on an error: its screenshot is removed"
    rm -f "$out/$name.png"
    failed=1
    late=0
  fi
  if (( ended != 0 && (!(stopping || crashing) || ended == 142) )); then
    echo "::error::$name ended with $ended"
    within 30 xcrun simctl terminate "$device" "$bundle" 2> /dev/null
    failed=1
  fi
  local session
  for session in "$documents"/telemetry/session-*.log; do
    [[ -f $session ]] || continue
    mv "$session" "$out/telemetry/$name.log" || { failed=1; late=0; }
  done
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

# The buttons in the main menu, as PREFIX-menu, and with a flight paused, as PREFIX-paused; and with the pop-out shut and
# open, as PREFIX-flight, PREFIX-walking and those with -more: in flight, flown by the made-up tilt, and on foot, where
# free flight starts without it, once Enter has put away the first radio message.
controls() {
  local more
  take "$1-menu" 300 5 --skip-intro --seconds=900 --no-sound --no-music
  take "$1-paused" 300 13 --theatre=white_sands --renderer=gpu --throttle-up=8 --simulate-tilt=wave --press=escape@8 --seconds=900 \
    --no-sound --no-music
  for more in "" "-more"; do
    take "$1-flight$more" 300 13 --theatre=white_sands --renderer=gpu --throttle-up=10 --simulate-tilt=wave --seconds=900 --no-sound \
      --no-music ${more:+--show-more}
    take "$1-walking$more" 300 11 --theatre=white_sands --renderer=gpu --press=enter@5 --seconds=900 --no-sound --no-music ${more:+--show-more}
  done
}

# The walking hand as NAME: it steps out of an aircraft with the screen held left side down for half a second more, holds it
# level, turns the pilot left, then right, looks up, then down, back to level after each, and strafes by the buttons, held
# level, and says of each of its stretches whether the pilot did as meant. Then it tilts the screen from 30 degrees back to 45 and strafes the pilot back
# into the aircraft. Its session says the centre was taken on a screen QUARTERS quarter turns from the body: as the flight
# started, on stepping out, and on climbing back in, that last one from the screen tilted back 45 degrees again.
walk_by_hand() {
  local name=$1 quarters=$2 meant
  run "$name" 180 0 --telemetry=on --theatre=white_sands --renderer=gpu --simulate-tilt=walk --seconds=120 --no-sound --no-music
  # The console's lines end in a carriage return, so the line's end isn't matched.
  meant=$(grep -c '^walking hand, .*: as meant' "$out/$name.log")
  (( meant == 12 )) || { echo "::error::$name: ${meant:-0} of the walking hand's 12 stretches went as meant"; failed=1; }
  recorded "$name" "tilt event=centre cause=flight .* quarters=$quarters x="
  recorded "$name" "tilt event=centre cause=stepped_out .* quarters=$quarters x="
  recorded "$name" "tilt event=centre cause=boarded .* quarters=$quarters x=.* z=-0\\.7"
}

# The Duo's hinge swept to DEGREES by devicehubctl, within two minutes, or two more if a slow simulator doesn't do it.
hinge() {
  within 120 "$DEVICEHUBCTL" "$device" hinge "$1" || within 120 "$DEVICEHUBCTL" "$device" hinge "$1"
}

# The Duo's buttons as PREFIX, as controls takes them, each still kept only if the app's log last put it on the screen
# that WHERE names: the inner one is more than 1600 pixels across, which the app says may be turned from the body, and
# the outer one is mounted as the body.
duo_controls() {
  local prefix=$1 where=$2 name
  controls "$prefix"
  for name in "$prefix"-{menu,paused} "$prefix"-{flight,walking}{,-more}; do
    if ! grep '^screen: ' "$out/$name.log" | tail -n 1 | grep -qF "$where"; then
      echo "::error::$name was not on the screen it was for: its still is removed"
      failed=1
      rm -f "$out/$name.png"
    fi
  done
}

# The Duo's buttons folded, on its outer screen, then unfolded, on its inner one: devicehubctl folds it first, in case
# an earlier run left it open, sweeps its hinge open for the unfolded runs, and folds it again after them.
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
    echo "::error::devicehubctl could not unfold the iPhone Duo, so it has no unfolded stills"
    failed=1
    hinge 0
    return
  fi
  sleep 3
  # The inner screen, as devicehubctl numbers it: the outer is 1.
  display=3
  duo_controls controls-duo-unfolded 'may be turned from the body'
  # On the inner screen, a quarter turn from the body: the walking hand; and a hold 20 degrees to each side in flight, which
  # rolls the aircraft to that side, its roll positive to the right.
  walk_by_hand walking-tilt-duo-unfolded 3
  local side
  for side in right:20:+ left:-20:-; do
    local rolling="rolling-${side%%:*}-duo-unfolded" roll=${side#*:}
    run "$rolling" 90 0 --telemetry=on --theatre=white_sands --renderer=gpu --simulate-tilt="${roll%:*},40" --seconds=6 --no-sound --no-music
    recorded "$rolling" 'tilt event=centre cause=flight .* quarters=3 x='
    grep -Eq "^tilt at [23] s: stick +[${side##*:}][0-9]+ .* roll +[${side##*:}][1-9]" "$out/$rolling.log" ||
      { echo "::error::$rolling didn't roll the aircraft that way"; failed=1; }
  done
  display=primary
  hinge 0 || { echo "::error::devicehubctl could not fold the iPhone Duo again"; failed=1; }
}

while IFS=$'\t' read -r -u 3 role udid name; do
  echo "::group::$role: $name"
  if ! use "$udid"; then
    echo "::endgroup::"
    echo "::error::The $name simulator could not be booted, or the app installed on it"
    failed=1
    xcrun simctl shutdown "$udid" 2> /dev/null
    continue
  fi
  echo "::endgroup::"
  # The iPhone Duo has two screens, so simctl is told which to take: the outer one, as simctl can't unfold it.
  display=
  [[ $role == duo ]] && display=primary
  # The first launch on a device just booted is slow: this one is for that alone.
  run "warm-up-$role" 180 0 --seconds=8 --no-sound --no-music
  if [[ $role == iphone ]]; then
    for renderer in cpu gpu; do
      # A flight with each renderer that isn't measured first: a renderer's first launch sets up what it draws with, and
      # the simulator can still be busy from the boot for many seconds; neither is any setting's.
      run "warm-up-$renderer" 180 0 --theatre=white_sands --renderer="$renderer" --throttle-up=25 --simulate-tilt=wave --seconds=30 \
        --no-sound --no-music --telemetry=off
      # --theatre starts free flight at once, as the PC game's does; the made-up tilt flies it from an aircraft in the air.
      # Each flight is flown twice with the session's record on and twice with it off, on, off, off, on, so that a
      # machine growing faster or slower over the runs favours neither.
      for take in on:1 off:1 off:2 on:2; do
        telemetry=${take%:*}
        flight="flight-$renderer"
        [[ $telemetry == off ]] && flight="flight-$renderer-telemetry-off"
        [[ ${take#*:} == 2 ]] && flight="$flight-2"
        began=$SECONDS
        # The simulator keeps the app's Documents from earlier runs on it.
        rm -f "$documents/$flight.log" || failed=1
        run "$flight" 120 0 --theatre=white_sands --renderer="$renderer" --throttle-up=25 --simulate-tilt=wave \
          --frame-times="$flight.log" --seconds=50 --no-sound --no-music --telemetry="$telemetry"
        cp "$documents/$flight.log" "$out/$flight-frame-times.log" || failed=1
        grep -q '^tilt at ' "$out/$flight.log" || { echo "::error::$flight flew without the made-up tilt"; failed=1; }
        (( SECONDS - began >= 50 )) || { echo "::error::$flight ended before its 50 seconds"; failed=1; }
        if [[ $telemetry == on ]]; then
          read_session "$flight" > /dev/null
        elif [[ -f $out/telemetry/$flight.log ]]; then
          echo "::error::$flight recorded a session with --telemetry=off"
          failed=1
        fi
      done
      # Its screenshot, from a flight of its own, which is ended once it is taken: one taken in the timed flight could
      # outlast it.
      take "flight-$renderer-still" 300 24 --theatre=white_sands --renderer="$renderer" --throttle-up=25 --simulate-tilt=wave \
        --seconds=900 --no-sound --no-music
    done
    # Frame times with the session's record on and off: each flight, then the two of each setting together. The median
    # frame is the steadiest measure, as a stall of the machine's moves it least. Like the game's own summary of a
    # flight, the medians and the flights together leave out each flight's first second, its warm-up.
    python3 - "$out" > "$out/telemetry/overhead.md" <<'PYTHON' || failed=1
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
    # The shaky hand's flight, as before GEN-144, raw, and steadied: how much the tilt shakes the stick and the aircraft.
    for flown in raw steadied; do
      raw_tilt=
      [[ $flown == raw ]] && raw_tilt=--raw-tilt
      run "shaky-$flown" 150 0 --theatre=white_sands --renderer=gpu --simulate-tilt=shaky ${raw_tilt:+"$raw_tilt"} --seconds=42 --no-sound --no-music
      for stretch in 'near centre' 'rolling into a bank'; do
        grep -q "^shaky hand, $stretch, $flown: " "$out/shaky-$flown.log" || { echo "::error::shaky-$flown measured no flight $stretch"; failed=1; }
      done
    done
    # The walking hand, its pilot stepping out of an aircraft with the screen held left side down and tilted back less
    # than it flew, then level. Then stills of it, each from a walk of its own, taken by the app once the pilot has walked
    # to its moment, whatever pauses and slow frames came first: on starting to walk, turning left, turning right, and back
    # level after looking up and down.
    walk_by_hand walking-tilt 0
    recorded walking-tilt 'walk source=made_up roll=-?[0-9.]+ pitch=-?[0-9.]+ turn=-[1-9][0-9.]* look='
    for moment in start@2 turning-left@10 turning-right@20 level@45; do
      still="walking-${moment%@*}"
      rm -f "$documents/$still.png" || failed=1
      run "$still" 150 0 --theatre=white_sands --renderer=gpu --simulate-tilt=walk --capture="$still.png" \
        --capture-at="${moment#*@}" --no-sound --no-music --no-controls
      cp "$documents/$still.png" "$out/$still.png" || failed=1
    done
    # The landing, held at a moment of the scene's flight and captured at the 3D view's 1920x1080.
    for renderer in cpu gpu; do
      for at in 0 12 24; do
        still="landing-$renderer-$at"
        rm -f "$documents/$still.png" || failed=1
        run "$still" 120 0 --scene=white-sands-landing --hold-at="$at" --resolution=1920x1080 --renderer="$renderer" --capture="$still.png" \
          --capture-at=2 --no-sound --no-music --no-controls
        cp "$documents/$still.png" "$out/$still.png" || failed=1
      done
    done
    # A short session, played as the read-telemetry.py check wants: free flight by the made-up tilt, Escape to the menu
    # and Escape back, as the MENU button does; then a run that crashes. Each is recorded, and read.
    run session 120 0 --telemetry=on --theatre=white_sands --renderer=gpu --throttle-up=20 --simulate-tilt=wave --press=escape@20,escape@25 --seconds=35 \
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
    crashing=1
    run crash 60 0 --telemetry=on --theatre=white_sands --simulate-tilt=wave --crash-at=10 --seconds=30 --no-sound --no-music
    crashing=0
    grep -q '^Crashing, as --crash-at asks' "$out/crash.log" || { echo "::error::The crash run didn't crash"; failed=1; }
    read_session crash
    recorded crash 'crash signal=SIG[A-Z]+ '
    recorded crash 'bt n=0 '
  fi
  if [[ $role == duo ]]; then
    duo
  else
    controls "controls-$role"
  fi
  if [[ $role == iphone ]]; then
    # The home screen, with the app's icon and name among the simulator's own apps, once the app has ended: an app the
    # simulator installs goes on its first page while there is room.
    xcrun simctl terminate "$device" "$bundle" 2> /dev/null
    sleep 3
    xcrun simctl io "$device" screenshot "$out/home-screen.png" > /dev/null 2>&1 || { echo "::error::No screenshot of the home screen"; failed=1; }
    # Last on this device, as it leaves a copy of the app there that sends its sessions.
    "$(dirname "$0")/simulator-send.sh" "$device" "$app" "$out/sending" || failed=1
  fi
  xcrun simctl shutdown "$device" 2> /dev/null
done 3<<< "$devices"
slow_steps | tee "$out/slow-steps.txt" || failed=1
exit "$failed"
