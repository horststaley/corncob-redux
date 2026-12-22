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

# One run of the app: NAME, the seconds it may take, the seconds into it to take a screenshot (0 for none), then its
# options. simctl waits for the app to end, printing what it prints; a run that overstays is stopped, and fails.
run() {
  local name=$1 limit=$2 shot=$3
  shift 3
  echo "::group::$name: $*"
  perl -e 'alarm shift; exec @ARGV' "$limit" \
    xcrun simctl launch --console-pty --terminate-running-process "$device" "$bundle" "$@" > "$out/$name.log" 2>&1 &
  local launched=$!
  if (( shot > 0 )); then
    sleep "$shot"
    # simctl takes the screen the way up the app shows it.
    xcrun simctl io "$device" screenshot "$out/$name.png" > /dev/null 2>&1 || { echo "::error::No screenshot of $name"; failed=1; }
  fi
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
  if [[ $role == iphone ]]; then
    for renderer in cpu gpu; do
      # --theatre starts free flight at once, as the PC game's does; the made-up tilt flies it from an aircraft in the air.
      began=$SECONDS
      run "flight-$renderer" 120 25 --theatre=white_sands --renderer="$renderer" --throttle-up=25 --simulate-tilt=wave \
        --frame-times="flight-$renderer.log" --seconds=50 --no-sound --no-music
      cp "$documents/flight-$renderer.log" "$out/flight-$renderer-frame-times.log" || failed=1
      grep -q '^tilt at ' "$out/flight-$renderer.log" || { echo "::error::flight-$renderer flew without the made-up tilt"; failed=1; }
      (( SECONDS - began >= 50 )) || { echo "::error::flight-$renderer ended before its 50 seconds"; failed=1; }
    done
    # The landing, held at a moment of the scene's flight and captured at the 3D view's 1920x1080.
    for renderer in cpu gpu; do
      for at in 0 12 24; do
        still="landing-$renderer-$at"
        run "$still" 120 0 --scene=white-sands-landing --hold-at="$at" --resolution=1920x1080 --renderer="$renderer" --capture="$still.png" \
          --capture-at=2 --no-sound --no-music --no-controls
        cp "$documents/$still.png" "$out/$still.png" || failed=1
      done
    done
  fi
  # The buttons on each device, with the pop-out shut and open: in flight, flown by the made-up tilt, and on foot, where
  # free flight starts without it.
  for more in "" "-more"; do
    run "controls-$role-flight$more" 90 14 --theatre=white_sands --renderer=gpu --throttle-up=10 --simulate-tilt=wave --seconds=20 --no-sound --no-music \
      ${more:+--show-more}
    run "controls-$role-walking$more" 90 12 --theatre=white_sands --renderer=gpu --seconds=18 --no-sound --no-music ${more:+--show-more}
  done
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
