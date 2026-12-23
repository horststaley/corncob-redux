#!/usr/bin/env bash
# Runs the iOS app in the simulator, as CI does. On a standard iPhone: free flight in White Sands with each renderer,
# flown by a made-up tilt while the throttle opens, logging frame times and what the tilt does to the aircraft, with a
# screenshot of each; a shaky hand's flight, raw and steadied, measuring how much the tilt shakes the stick and the
# aircraft; stills of GEN-49's White Sands landing with each renderer at set moments, as the capture tool
# takes them; and the home screen with the app's icon. On that iPhone, the iPhone Duo, an iPad and a small iPhone:
# screenshots of the buttons in flight and on foot, with their pop-out shut and open, and the screen each gives the app
# in each run's log. The Duo's are taken folded, on its outer screen, and then unfolded, on its inner one, by the
# devicehubctl that DEVICEHUBCTL names (github.com/ChrisThoma/devicehubctl), as simctl has no way to unfold it; with no
# DEVICEHUBCTL the Duo stays folded, and a devicehubctl that can't unfold it fails those stills alone.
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
bundle=$(/usr/libexec/PlistBuddy -c 'Print CFBundleIdentifier' "$app/Info.plist") || exit 1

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
  mkdir -p "$documents"
}

display=                                                                       # The screen to take, where the device has more than one.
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
# COMMAND, stopped by SIGALRM, 142, after SECONDS; 127 if it can't be run.
within() {
  perl -e 'alarm shift; exec @ARGV or exit 127' "$@"
}
# A screenshot of the app on the screen, as NAME.png, turned upright, taken within SECONDS: the app is landscape, and
# the simulator, held landscape right, gives some devices' screens as they stand in portrait.
shoot() {
  local name=$1 seconds=$2
  (( seconds > 0 )) || seconds=1                                               # alarm 0 would be none.
  if ! within "$seconds" xcrun simctl io "$device" screenshot ${display:+--display="$display"} "$out/$name.png" > /dev/null 2> "$out/$name.err"; then
    rm -f "$out/$name.png"
    echo "::error::No screenshot of $name: $(cat "$out/$name.err")"
    failed=1
    return
  fi
  rm -f "$out/$name.err"
  # The app's output can reach its log late, and the simulator can stall, so the shot can come after the app has ended,
  # and show the home screen. An app still running as soon as the shot is taken was on the screen for it.
  if ! running; then
    echo "::error::$name had ended by its screenshot, which shows something else: it is removed"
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

# Whether the app is running on the device, as the simulator's launchd has it. The list is read whole before it is
# searched: grep -q would stop reading at the match, and launchctl, still writing, would die of SIGPIPE and fail the
# pipeline.
running() {
  local jobs
  jobs=$(within 30 xcrun simctl spawn "$device" launchctl list 2> /dev/null) || return
  grep -qF "UIKitApplication:$bundle[" <<< "$jobs"
}

# One run of the app: NAME, the seconds it may take, when to take a screenshot as NAME.png, in seconds from when the
# app is seen up (0 for none), then its options. simctl waits for the app to end, printing what it prints; a run that
# overstays is stopped, and fails. A run with a screenshot is for that alone: a screenshot can take the simulator a
# minute or more, so the app is given --seconds to spare for it, and is ended here once it is taken, within the run's
# seconds; one that stopped on an error, or ended by itself otherwise than well, fails.
run() {
  local name=$1 limit=$2 shot=$3
  shift 3
  echo "::group::$name: $*"
  local began=$SECONDS stopping=0
  within "$limit" xcrun simctl launch --console-pty --terminate-running-process "$device" "$bundle" "$@" > "$out/$name.log" 2>&1 &
  local launched=$!
  if (( shot > 0 )); then
    # From when the app is up: a launch can be slow to start, and its --press counts from its start. A log that says so
    # late only puts the shot later, which the app's time to spare allows for. A run that isn't up within a minute, or
    # before it ends, has no screenshot to take.
    local waited=0
    until up "$out/$name.log" || (( waited >= 60 )) || ! kill -0 "$launched" 2> /dev/null; do
      sleep 1
      (( waited += 1 ))
    done
    if up "$out/$name.log"; then
      local seen=$(( SECONDS - began ))
      sleep "$shot"
      local shooting=$(( SECONDS - began ))
      shoot "$name" $(( limit - (SECONDS - began) - 10 ))
      echo "$name: seen up $seen s after its launch, shot from $shooting s to $(( SECONDS - began )) s after it"
    else
      echo "::error::$name never showed its screen, so has no screenshot"
      failed=1
    fi
    # Only an app still running is ended here, so that how one ended by itself still counts, and only one ended here
    # goes unheeded.
    if running; then
      if within 30 xcrun simctl terminate "$device" "$bundle" 2> /dev/null; then
        stopping=1
      else
        echo "::error::$name could not be ended after its screenshot"
        failed=1
      fi
    fi
  fi
  wait "$launched"
  local ended=$?
  cat "$out/$name.log"
  echo "::endgroup::"
  # How a run the script ended ends is no matter, unless it overstayed (SIGALRM's 142); but an app that stopped on an
  # error, still showing, may have been shot.
  if (( shot > 0 )) && grep -q '^ERROR: ' "$out/$name.log"; then
    echo "::error::$name stopped on an error: its screenshot is removed"
    rm -f "$out/$name.png"
    failed=1
  fi
  if (( ended != 0 && (!stopping || ended == 142) )); then
    echo "::error::$name ended with $ended"
    within 30 xcrun simctl terminate "$device" "$bundle" 2> /dev/null
    failed=1
  fi
}

# The buttons, with the pop-out shut and open, as PREFIX-flight, PREFIX-walking and those with -more: in flight, flown by
# the made-up tilt, and on foot, where free flight starts without it, once Enter has put away the first radio message.
controls() {
  local more
  for more in "" "-more"; do
    run "$1-flight$more" 240 13 --theatre=white_sands --renderer=gpu --throttle-up=10 --simulate-tilt=wave --seconds=180 --no-sound \
      --no-music ${more:+--show-more}
    run "$1-walking$more" 240 11 --theatre=white_sands --renderer=gpu --press=enter@5 --seconds=180 --no-sound --no-music ${more:+--show-more}
  done
}

# The Duo's hinge swept to DEGREES by devicehubctl, within two minutes.
hinge() {
  within 120 "$DEVICEHUBCTL" "$device" hinge "$1"
}

# The Duo's buttons as PREFIX, as controls takes them, each still kept only if the app's log last put it on the screen
# that WHERE names: the inner one is more than 1600 pixels across, which the app says may be turned from the body, and
# the outer one is mounted as the body.
duo_controls() {
  local prefix=$1 where=$2 name
  controls "$prefix"
  for name in "$prefix"-{flight,walking}{,-more}; do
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
  run "warm-up-$role" 90 0 --seconds=8 --no-sound --no-music
  if [[ $role == iphone ]]; then
    for renderer in cpu gpu; do
      # --theatre starts free flight at once, as the PC game's does; the made-up tilt flies it from an aircraft in the air.
      began=$SECONDS
      # The simulator keeps the app's Documents from earlier runs on it.
      rm -f "$documents/flight-$renderer.log" || failed=1
      run "flight-$renderer" 120 0 --theatre=white_sands --renderer="$renderer" --throttle-up=25 --simulate-tilt=wave \
        --frame-times="flight-$renderer.log" --seconds=50 --no-sound --no-music
      cp "$documents/flight-$renderer.log" "$out/flight-$renderer-frame-times.log" || failed=1
      grep -q '^tilt at ' "$out/flight-$renderer.log" || { echo "::error::flight-$renderer flew without the made-up tilt"; failed=1; }
      (( SECONDS - began >= 50 )) || { echo "::error::flight-$renderer ended before its 50 seconds"; failed=1; }
      # Its screenshot, from a flight of its own, which is ended once it is taken: one taken in the timed flight could
      # outlast it.
      run "flight-$renderer-still" 240 24 --theatre=white_sands --renderer="$renderer" --throttle-up=25 --simulate-tilt=wave \
        --seconds=180 --no-sound --no-music
    done
    # The shaky hand's flight, as before GEN-144, raw, and steadied: how much the tilt shakes the stick and the aircraft.
    for flown in raw steadied; do
      raw_tilt=
      [[ $flown == raw ]] && raw_tilt=--raw-tilt
      run "shaky-$flown" 150 0 --theatre=white_sands --renderer=gpu --simulate-tilt=shaky ${raw_tilt:+"$raw_tilt"} --seconds=42 --no-sound --no-music
      for stretch in 'near centre' 'rolling into a bank'; do
        grep -q "^shaky hand, $stretch, $flown: " "$out/shaky-$flown.log" || { echo "::error::shaky-$flown measured no flight $stretch"; failed=1; }
      done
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
  fi
  xcrun simctl shutdown "$device" 2> /dev/null
done 3<<< "$devices"
exit "$failed"
