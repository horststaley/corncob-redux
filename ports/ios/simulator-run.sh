#!/usr/bin/env bash
# Runs the iOS app in the simulator, as CI does. On a standard iPhone: free flight in White Sands with each renderer,
# flown by a made-up tilt while the throttle opens, logging frame times and what the tilt does to the aircraft, with a
# screenshot of each; stills of GEN-49's White Sands landing with each renderer at set moments, as the capture tool
# takes them; and the home screen with the app's icon. On that iPhone, the iPhone Duo, an iPad and a small iPhone:
# screenshots of the buttons in flight and on foot, with their pop-out shut and open, and the screen each gives the app
# in each run's log.
#
#   ports/ios/simulator-run.sh PATH/TO/Corncob.app OUTPUT_DIRECTORY
#
# Needs Xcode and an iOS simulator runtime. Each simulator is booted if it is not already, and shut down after its runs.
set -uo pipefail

app=${1:?the app to run, such as build-ios/Release-iphonesimulator/Corncob.app}
out=${2:?the folder for logs, screenshots and stills}
mkdir -p "$out" || exit 1
bundle=$(/usr/libexec/PlistBuddy -c 'Print CFBundleIdentifier' "$app/Info.plist") || exit 1

# The devices to run on, from the newest iOS runtime: a standard iPhone, its first iPhone Pro, or else its first iPhone;
# the iPhone Duo, Apple's foldable; an iPad; and a small iPhone. Each is the runtime's own device of that kind, or one
# made for the run where the runtime has the kind but no device of it. One line each: its role, its UDID and its name.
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
         and t.get("minRuntimeVersion", 0) <= packed(runtimes[0]) <= t.get("maxRuntimeVersion", 1 << 62)]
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
    "iphone": first(r"iPhone \d+ Pro", r"iPhone \d+", r"iPhone.*"),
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
inner=
outer=
# A screenshot of the screen shown, as NAME.png, turned upright: the app is landscape, and the simulator, held landscape
# right, gives some devices' screens as they stand in portrait.
shoot() {
  local name=$1
  if ! xcrun simctl io "$device" screenshot ${display:+--display="$display"} "$out/$name.png" > /dev/null 2> "$out/$name.err"; then
    echo "::error::No screenshot of $name: $(cat "$out/$name.err")"
    failed=1
    return
  fi
  rm -f "$out/$name.err"
  local width height
  width=$(sips -g pixelWidth "$out/$name.png" | awk '/pixelWidth/ {print $2}')
  height=$(sips -g pixelHeight "$out/$name.png" | awk '/pixelHeight/ {print $2}')
  if (( height > width )); then
    sips --rotate 270 "$out/$name.png" > /dev/null || { echo "::error::The screenshot of $name could not be turned"; failed=1; }
  fi
}

# A foldable's screens: the larger the inner one, shown unfolded, the smaller the outer, shown folded, each as simctl
# names it, found by taking a screenshot of each that simctl lists.
find_screens() {
  local listed best_area=0 least_area=0 candidate area
  listed=$(xcrun simctl io "$device" enumerate 2>&1)
  echo "$listed"
  inner=
  outer=
  for candidate in $( (grep -oE '[0-9A-Fa-f]{8}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{12}|(Internal|External)-[0-9]+' <<< "$listed"; echo internal; echo primary) | awk '!seen[$0]++'); do
    if xcrun simctl io "$device" screenshot --display="$candidate" "$out/screen-probe.png" > /dev/null 2>&1; then
      area=$(( $(sips -g pixelWidth "$out/screen-probe.png" | awk '/pixelWidth/ {print $2}') * $(sips -g pixelHeight "$out/screen-probe.png" | awk '/pixelHeight/ {print $2}') ))
      echo "Screen $candidate: $area pixels"
      (( area > best_area )) && { best_area=$area; inner=$candidate; }
      (( least_area == 0 || area < least_area )) && { least_area=$area; outer=$candidate; }
    fi
  done
  rm -f "$out/screen-probe.png"
  echo "Inner screen: ${inner:-none}; outer screen: ${outer:-none}"
  [[ -n $inner && -n $outer && $inner != "$outer" ]]
}

# Folds or unfolds the foldable: one screen's power off and the other's on, as closing or opening it does.
fold() {
  echo "Folding: the inner screen off and the outer on"
  xcrun simctl io "$device" screenConfig --display="$inner" power off || echo "::warning::The inner screen could not be turned off"
  xcrun simctl io "$device" screenConfig --display="$outer" power on || echo "::warning::The outer screen could not be turned on"
  display=$outer
}
unfold() {
  echo "Unfolding: the outer screen off and the inner on"
  xcrun simctl io "$device" screenConfig --display="$outer" power off || echo "::warning::The outer screen could not be turned off"
  xcrun simctl io "$device" screenConfig --display="$inner" power on || echo "::warning::The inner screen could not be turned on"
  display=$inner
}

# One run of the app: NAME, the seconds it may take, what to do while it runs, then its options. What to do is a list
# of SECONDS:ACTION, in order of their seconds from the start: shot, a screenshot as NAME.png; shot-SUFFIX, one as
# NAME-SUFFIX.png; fold; or unfold. simctl waits for the app to end, printing what it prints; a run that overstays is
# stopped, and fails.
run() {
  local name=$1 limit=$2 events=$3
  shift 3
  echo "::group::$name: $*"
  perl -e 'alarm shift; exec @ARGV' "$limit" \
    xcrun simctl launch --console-pty --terminate-running-process "$device" "$bundle" "$@" > "$out/$name.log" 2>&1 &
  local launched=$! began=$SECONDS event at action
  for event in $events; do
    at=${event%%:*}
    action=${event#*:}
    (( at > SECONDS - began )) && sleep $(( at - (SECONDS - began) ))
    case $action in
      shot) shoot "$name" ;;
      shot-*) shoot "$name-${action#shot-}" ;;
      fold) fold ;;
      unfold) unfold ;;
    esac
  done
  wait "$launched"
  local ended=$?
  cat "$out/$name.log"
  echo "::endgroup::"
  if (( ended != 0 )); then
    echo "::error::$name ended with $ended"
    xcrun simctl terminate "$device" "$bundle" 2> /dev/null
    failed=1
  fi
}

while IFS=$'\t' read -r -u 3 role udid name; do
  echo "::group::$role: $name"
  if ! use "$udid"; then
    echo "::endgroup::"
    echo "::error::The $name simulator could not be booted, or the app installed on it"
    failed=1
    continue
  fi
  echo "::endgroup::"
  # The first launch on a device just booted is slow: this one is for that alone.
  run "warm-up-$role" 90 "" --seconds=8 --no-sound --no-music
  if [[ $role == iphone ]]; then
    for renderer in cpu gpu; do
      # --theatre starts free flight at once, as the PC game's does; the made-up tilt flies it from an aircraft in the air.
      began=$SECONDS
      run "flight-$renderer" 120 25:shot --theatre=white_sands --renderer="$renderer" --throttle-up=25 --simulate-tilt=wave \
        --frame-times="flight-$renderer.log" --seconds=50 --no-sound --no-music
      cp "$documents/flight-$renderer.log" "$out/flight-$renderer-frame-times.log" || failed=1
      grep -q '^tilt at ' "$out/flight-$renderer.log" || { echo "::error::flight-$renderer flew without the made-up tilt"; failed=1; }
      (( SECONDS - began >= 50 )) || { echo "::error::flight-$renderer ended before its 50 seconds"; failed=1; }
    done
    # The landing, held at a moment of the scene's flight and captured at the 3D view's 1920x1080.
    for renderer in cpu gpu; do
      for at in 0 12 24; do
        still="landing-$renderer-$at"
        run "$still" 120 "" --scene=white-sands-landing --hold-at="$at" --resolution=1920x1080 --renderer="$renderer" --capture="$still.png" \
          --capture-at=2 --no-sound --no-music --no-controls
        cp "$documents/$still.png" "$out/$still.png" || failed=1
      done
    done
  fi
  display=
  if [[ $role == duo ]]; then
    # The Duo starts folded, the outer screen shown: the buttons there, then unfolded for the rest.
    if find_screens; then
      display=$outer
      run "controls-duo-folded-flight" 90 14:shot --theatre=white_sands --renderer=gpu --throttle-up=10 --simulate-tilt=wave --seconds=20 --no-sound --no-music
      unfold
      sleep 3
    else
      echo "::warning::The iPhone Duo's inner and outer screens could not be told apart, so it was not unfolded"
    fi
  fi
  # The buttons, with the pop-out shut and open: in flight, flown by the made-up tilt, and on foot, where free flight
  # starts without it, once Enter has put away the first radio message.
  for more in "" "-more"; do
    run "controls-$role-flight$more" 90 14:shot --theatre=white_sands --renderer=gpu --throttle-up=10 --simulate-tilt=wave --seconds=20 --no-sound --no-music \
      ${more:+--show-more}
    run "controls-$role-walking$more" 90 12:shot --theatre=white_sands --renderer=gpu --press=enter@5 --seconds=18 --no-sound --no-music ${more:+--show-more}
  done
  if [[ $role == duo && -n $display ]]; then
    grep -q '^screen: 9[0-9][0-9]x' "$out/controls-duo-flight.log" || echo "::warning::The app was not given the unfolded Duo's inner screen"
    # Folded mid-flight and unfolded again.
    run "controls-duo-refold" 90 "8:fold 13:shot-folded 18:unfold 24:shot-unfolded" --theatre=white_sands --renderer=gpu --throttle-up=10 \
      --simulate-tilt=wave --seconds=30 --no-sound --no-music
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
