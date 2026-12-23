#!/usr/bin/env bash
# Checks in the simulator that the app sends each finished session once, and again only after a failed try, with
# stand-in-receiver.py for the receiver. The app is a copy given the stand-in's address, and leave to use HTTP, in its
# Info.plist; it takes the app's place on the device, and stays there. Played in order: a session sent as it ends; one the
# receiver fails to take, tried again when the app next starts, and a minute later once the receiver works; a crash, not
# sent while SEND or then LOG is off, and sent at the next start. Then a screenshot of the menu with its buttons.
#
#   ports/ios/simulator-send.sh DEVICE_UDID PATH/TO/Corncob.app OUTPUT_DIRECTORY
#
# The device must be booted. What the stand-in was sent, answered and kept, and each run's log, are left in the output
# directory, which is made.
set -uo pipefail

device=${1:?the UDID of a booted simulator}
app=${2:?the simulator app}
out=${3:?the folder for logs}
here=$(dirname "$0")
mkdir -p "$out" || exit 1
work=$(mktemp -d) || exit 1
python3 "$here/stand-in-receiver.py" "$out/kept" "$out/requests.txt" "$work/failing" "$work/port" > "$out/stand-in.log" 2>&1 &
stand_in=$!
trap 'kill "$stand_in" 2> /dev/null; rm -rf "$work"' EXIT
failed=0
complain() {
  echo "::error::Sending sessions: $1"
  failed=1
}

for (( waited = 0; waited < 30; ++waited )); do
  [[ -f $work/port ]] && break
  sleep 1
done
[[ -f $work/port ]] || { complain "the stand-in never listened: $(cat "$out/stand-in.log")"; exit 1; }

copy="$work/Corncob.app"
ditto "$app" "$copy" || exit 1
plutil -replace CorncobSessionReceiver -string "http://127.0.0.1:$(cat "$work/port")" "$copy/Info.plist" || exit 1
plutil -replace NSAppTransportSecurity -json '{"NSAllowsArbitraryLoads": true}' "$copy/Info.plist" || exit 1
bundle=$(plutil -extract CFBundleIdentifier raw "$copy/Info.plist") || exit 1
xcrun simctl terminate "$device" "$bundle" 2> /dev/null
xcrun simctl install "$device" "$copy" || { complain "the app could not be installed"; exit 1; }
data=$(xcrun simctl get_app_container "$device" "$bundle" data) || exit 1
sessions="$data/Documents/telemetry"
# None of the sessions of earlier runs is this one's.
rm -rf "$sessions" "$data/Library/Application Support/sent-sessions"

# A run of the app in its menus, NAME, for SECONDS, with any more options.
play() {
  local name=$1 seconds=$2
  shift 2
  echo "::group::send-$name"
  perl -e 'alarm shift; exec @ARGV or exit 127' $(( seconds + 90 )) xcrun simctl launch --console-pty --terminate-running-process "$device" "$bundle" \
    --skip-intro --seconds="$seconds" --no-sound --no-music "$@" > "$out/$name.log" 2>&1
  local ended=$?
  cat "$out/$name.log"
  echo "::endgroup::"
  (( ended != 142 )) || complain "the run $name never ended"
}

# The name of the newest session on the device.
newest() {
  local file
  file=$(ls -t "$sessions" | head -n 1)
  echo "${file%.log}"
}

# Adds requests, as NAME STATUS, to those there should have been, and compares.
expected=
expect() {
  local when=$1 request
  shift
  for request in "$@"; do expected+="$request"$'\n'; done
  if [[ $(cat "$out/requests.txt") != "${expected%$'\n'}" ]]; then
    complain "$when, the receiver should have been sent"
    printf '%s' "$expected"
    echo "and was sent"
    cat "$out/requests.txt"
    # So that each difference is said once.
    expected=$(cat "$out/requests.txt")$'\n'
  fi
}

play first 8
first=$(newest)
expect "once a session had ended" "$first 200"
play second 8
second=$(newest)
expect "once a second had" "$second 200"

touch "$work/failing"
play failing 8
third=$(newest)
expect "with the receiver failing" "$third 503"
# Fails again at the start, and works from then on: the next try comes a minute after.
play again 90 &
playing=$!
for (( waited = 0; waited < 120; ++waited )); do
  (( $(grep -c "^$third 503$" "$out/requests.txt") >= 2 )) && break
  sleep 1
done
rm "$work/failing"
wait "$playing"
# What complain did in the background is lost there.
grep -q "^session sending: $third sent" "$out/again.log" || complain "the session that failed wasn't sent while the app ran"
fourth=$(newest)
expect "once the receiver worked again" "$third 503" "$third 200" "$fourth 200"

play crash 30 --crash-at=5
crashed=$(newest)
expect "after a crash"
play send-off 8 -sendSessions NO
unsent=$(newest)
expect "with SEND off"
play log-off 8 --telemetry=off
[[ $(newest) == "$unsent" ]] || complain "a session was recorded with LOG off"
expect "with LOG off"
play last 8
last=$(newest)
expect "with both on again" "$crashed 200" "$unsent 200" "$last 200"

# Each arrived whole, is there once, and is still on the device.
all=$(printf '%s\n' "$first" "$second" "$third" "$fourth" "$crashed" "$unsent" "$last" | sort -u)
[[ $(wc -l <<< "$all") -eq 7 && $(ls "$sessions" | wc -l) -eq 7 && $(ls "$out/kept" | wc -l) -eq 7 ]] || complain "there should be 7 sessions, on the device and at the receiver"
for session in $all; do
  cmp "$sessions/$session.log" "$out/kept/$session"-????????????????.log || complain "$session did not arrive whole"
done
grep -q ' crash signal=' "$out/kept/$crashed"-*.log || complain "the crash isn't in the session sent"

# The menu with its LOG and SEND buttons, upright, of an app left running for it.
xcrun simctl launch --terminate-running-process "$device" "$bundle" --skip-intro --no-sound --no-music > /dev/null
sleep 15
if perl -e 'alarm shift; exec @ARGV or exit 127' 120 xcrun simctl io "$device" screenshot "$out/menu.png" > /dev/null 2>&1; then
  read -r width height < <(sips -g pixelWidth -g pixelHeight "$out/menu.png" | awk '/pixelWidth/ {w = $2} /pixelHeight/ {h = $2} END {print w, h}')
  (( width > height )) || sips --rotate 270 "$out/menu.png" > /dev/null
else
  complain "no screenshot of the menu"
fi
xcrun simctl terminate "$device" "$bundle" 2> /dev/null

(( failed )) || echo "Sending sessions: each was sent once, and again only after a failed try"
exit "$failed"
