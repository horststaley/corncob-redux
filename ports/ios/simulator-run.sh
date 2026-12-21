#!/usr/bin/env bash
# Runs the iOS app in an iPhone simulator, as CI does: free flight in White Sands with each renderer, flown by a made-up
# tilt while the throttle opens, logging frame times and what the tilt does to the aircraft, with a screenshot of each;
# stills of GEN-49's White Sands landing with each renderer at set moments, as the capture tool takes them; and the home
# screen with the app's icon.
#
#   ports/ios/simulator-run.sh PATH/TO/Corncob.app OUTPUT_DIRECTORY
#
# Needs Xcode and an iOS simulator runtime. The simulator is booted if it is not already, and left booted.
set -uo pipefail

app=${1:?the app to run, such as build-ios/Release-iphonesimulator/Corncob.app}
out=${2:?the folder for logs, screenshots and stills}
mkdir -p "$out" || exit 1
bundle=$(/usr/libexec/PlistBuddy -c 'Print CFBundleIdentifier' "$app/Info.plist") || exit 1

# The newest iOS runtime's first iPhone Pro, or else its first iPhone.
device=$(xcrun simctl list devices available -j | python3 -c '
import json, re, sys
runtimes = json.load(sys.stdin)["devices"]
def version(name):
    found = re.search(r"iOS-(\d+)-(\d+)", name)
    return (int(found.group(1)), int(found.group(2))) if found else (0, 0)
for runtime in sorted((r for r in runtimes if "iOS" in r), key=version, reverse=True):
    phones = [d for d in runtimes[runtime] if d["name"].startswith("iPhone")]
    pro = [d for d in phones if "Pro" in d["name"] and "Max" not in d["name"]]
    if pro or phones:
        chosen = (pro or phones)[0]
        print(chosen["udid"])
        print(chosen["name"] + ", " + runtime.rsplit(".", 1)[-1], file=sys.stderr)
        break
') || exit 1
[[ -n $device ]] || { echo "No iPhone simulator is available" >&2; exit 1; }
xcrun simctl boot "$device" 2> /dev/null
xcrun simctl bootstatus "$device" -b > /dev/null || exit 1
xcrun simctl install "$device" "$app" || exit 1
documents="$(xcrun simctl get_app_container "$device" "$bundle" data)/Documents" || exit 1
mkdir -p "$documents" || exit 1

failed=0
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
    if xcrun simctl io "$device" screenshot "$out/$name.png" > /dev/null 2>&1; then
      # simctl keeps the screen as the device holds it upright; the app is landscape, so the shot is turned to match.
      sips --rotate 270 "$out/$name.png" > /dev/null || { echo "::error::The screenshot of $name could not be turned"; failed=1; }
    else
      echo "::error::No screenshot of $name"
      failed=1
    fi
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
# The home screen, with the app's icon and name among the simulator's own apps, once the app has ended: an app the
# simulator installs goes on its first page while there is room.
xcrun simctl terminate "$device" "$bundle" 2> /dev/null
sleep 3
xcrun simctl io "$device" screenshot "$out/home-screen.png" > /dev/null 2>&1 || { echo "::error::No screenshot of the home screen"; failed=1; }
exit "$failed"
