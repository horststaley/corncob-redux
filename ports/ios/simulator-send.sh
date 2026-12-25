#!/usr/bin/env bash
# Checks in the simulator that the app sends each finished session once, and again only after a failed try, with
# stand-in-receiver.py for the receiver. The app is a copy given the stand-in's address, and leave to use HTTP, in its
# Info.plist; it takes the app's place on the device, and stays there. Played in order: a session sent as it ends; one the
# receiver fails to take, tried again when the app next starts, and a minute later once the receiver works; a crash, not
# sent while SEND or then LOG is off, and sent at the next start. Then the app is left for the home screen and never
# quit: the play so far is sent from there, a brief absence leaves its session whole, and a crash after coming back is
# in the play's next session; nothing is sent from there with SEND or LOG off, and what the receiver fails to take from
# there goes at the next start. Last, a screenshot of the menu with its buttons.
#
#   ports/ios/simulator-send.sh DEVICE_UDID PATH/TO/Corncob.app OUTPUT_DIRECTORY
#
# The device must be booted. What the stand-in was sent, answered and kept, each run's log and the steps a slow simulator
# held up are left in the output directory, which is made.
set -uo pipefail

device=${1:?the UDID of a booted simulator}
app=${2:?the simulator app}
out=${3:?the folder for logs}
here=$(dirname "$0")
mkdir -p "$out" || exit 1
source "$here/simulator-steps.sh" || exit 1
work=$(mktemp -d) || exit 1
python3 "$here/stand-in-receiver.py" "$out/kept" "$out/requests.txt" "$work/failing" "$work/port" > "$out/stand-in.log" 2>&1 &
stand_in=$!
trap 'kill "$stand_in" 2> /dev/null; rm -rf "$work"' EXIT
failed=0
complain() {
  echo "::error::Sending sessions: $1"
  failed=1
}

# simctl with these arguments, each try given longer than the last where the simulator doesn't answer in time; what it
# ended with.
simctl() {
  local seconds began status
  for seconds in "${tries[@]}"; do
    began=$SECONDS
    within "$seconds" xcrun simctl "$@" > /dev/null 2>&1
    status=$?
    took "sending: simctl $1" $(( SECONDS - began )) 10
    (( status == 142 )) || return "$status"
    echo "::warning::Sending sessions: simctl $1 didn't end in $seconds s"
  done
  return 142
}

for (( waited = 0; waited < 30; ++waited )); do
  [[ -f $work/port ]] && break
  sleep 1
done
[[ -f $work/port ]] || { complain "the stand-in never listened: $(cat "$out/stand-in.log")"; exit 1; }

copy="$work/Corncob.app"
ditto "$app" "$copy" || exit 1
plutil -replace CorncobSessionReceiver -string "http://127.0.0.1:$(cat "$work/port")" "$copy/Info.plist" || exit 1
plutil -insert NSAppTransportSecurity -json '{"NSAllowsArbitraryLoads": true}' "$copy/Info.plist" || exit 1
bundle=$(plutil -extract CFBundleIdentifier raw "$copy/Info.plist") || exit 1
simctl terminate "$device" "$bundle"
ready "Sending sessions: installing the app" 600 xcrun simctl install "$device" "$copy" > /dev/null || exit 1
data=$(ready "Sending sessions: finding the app's folder" 300 xcrun simctl get_app_container "$device" "$bundle" data) || exit 1
sessions="$data/Documents/telemetry"
# None of the sessions of earlier runs is this one's.
rm -rf "$sessions" "$data/Library/Application Support/sent-sessions"

# A run of the app in its menus, NAME, for SECONDS, with any more options.
play() {
  local name=$1 seconds=$2
  shift 2
  echo "::group::send-$name"
  local began=$SECONDS
  # With minutes to spare for a launch on a slow simulator.
  within $(( seconds + 240 )) xcrun simctl launch --console-pty --terminate-running-process "$device" "$bundle" \
    --skip-intro --seconds="$seconds" --no-sound --no-music "$@" > "$out/$name.log" 2>&1
  local ended=$?
  took "sending: the run $name, beyond its $seconds s" $(( SECONDS - began - seconds )) 30
  cat "$out/$name.log"
  echo "::endgroup::"
  # The crash that one asks for is looked for in its session.
  if (( ended == 142 )); then
    complain "the run $name never ended"
    kill_app
  elif (( ended != 0 )) && [[ $name != crash ]]; then
    complain "the run $name ended with $ended"
  elif ! grep -q '^presented: ' "$out/$name.log"; then
    complain "the run $name never showed its screen"
  else
    return 0
  fi
  return 1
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
while kill -0 "$playing" 2> /dev/null; do
  (( $(grep -c "^$third 503$" "$out/requests.txt") >= 2 )) && break
  sleep 1
done
rm "$work/failing"
# What complain noted in the background is lost there.
wait "$playing" || failed=1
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

# Starts the app in its menus as NAME, with any more options, and waits until it shows them: to be left, and ended with
# quit. One that hasn't ended after 10 minutes, more than any here takes, is let go of.
started=
start() {
  local name=$1
  started=$1
  shift
  echo "send-$name: $*"
  within 600 xcrun simctl launch --console-pty --terminate-running-process "$device" "$bundle" --skip-intro --no-sound --no-music "$@" > "$out/$name.log" 2>&1 &
  launched=$!
  local began=$SECONDS
  until grep -q '^presented: ' "$out/$name.log"; do
    if (( SECONDS - began >= 240 )) || ! kill -0 "$launched" 2> /dev/null; then
      complain "the run $name never showed its screen"
      break
    fi
    sleep 1
  done
  took "sending: the launch of $name" $(( SECONDS - began )) 30
  sleep 3
}
quit() {
  kill -0 "$launched" 2> /dev/null || complain "the run $started had ended by itself"
  simctl terminate "$device" "$bundle"
  await_end
}
await_end() {
  wait "$launched"
  (( $? != 142 )) || { complain "the run $started never ended"; kill_app; }
}

# How often the sessions say that the app came to STATE.
states() {
  cat "$sessions"/session-*.log | grep -c " app state=$1\$"
}

# Leaves the app for the home screen, or, where the simulator won't show that, another app.
go_home() {
  local before other waited
  before=$(states background)
  for other in com.apple.springboard com.apple.Preferences; do
    simctl launch "$device" "$other"
    for (( waited = 0; waited < 20; ++waited )); do
      (( $(states background) > before )) && return
      sleep 1
    done
  done
  complain "the app could not be left"
}

# Comes back to the app, which must still be running.
come_back() {
  kill -0 "$launched" 2> /dev/null || complain "the app had ended, rather than being left"
  local before waited
  before=$(states foreground)
  simctl launch "$device" "$bundle"
  for (( waited = 0; waited < 60; ++waited )); do
    (( $(states foreground) > before )) && break
    sleep 1
  done
  (( waited < 60 )) || complain "the app could not be come back to"
  sleep 3
}

# Waits up to a minute for the app started as RUN to say that it sent SESSION and was answered STATUS: once it says so, it
# has also marked a session it sent. STATUS may be any of several, as A|B; 0 is a try that got no answer.
await() {
  local run=$1 session=$2 status=$3 waited
  for (( waited = 0; waited < 60; ++waited )); do
    grep -Eq "^session sending: $session [a-z]*, status ($status)" "$out/$run.log" && return
    sleep 1
  done
  complain "$session was not sent and answered $status within a minute"
}

# The sessions of the play that began as this one, in order.
parts() {
  local file
  for file in $(grep -lE " play first=$1 part=[0-9]+$" "$sessions"/session-*.log | sort); do basename "$file" .log; done
}

start left
go_home
left=$(newest)
await left "$left" 200
kill -0 "$launched" 2> /dev/null || complain "the app had ended, rather than being left"
expect "once the app had been left" "$left 200"
grep -q ' left part=1$' "$sessions/$left.log" && ! grep -q ' crash ' "$sessions/$left.log" || complain "the session doesn't say that the app was left"
come_back
back=$(newest)
grep -q " play first=$left part=2$" "$sessions/$back.log" || complain "coming back began no second part of the play"
go_home
come_back
if [[ $(newest) == "$back" ]]; then
  # Long enough for it to have been closed and sent, had it been going to be.
  sleep 15
  expect "after a brief absence"
  [[ $(newest) == "$back" ]] || complain "a brief absence split the session"
else
  echo "::warning::The simulator took too long over leaving and coming back for a brief absence"
fi
go_home
again=$(newest)
await left "$again" 200
rest=()
for name in $(parts "$left"); do [[ $name == "$left" ]] || rest+=("$name 200"); done
expect "once the app had been left again" ${rest[@]+"${rest[@]}"}
quit
# None was closed before its 10 seconds were up.
for name in $(parts "$left"); do
  awk '/ app state=background$/ {away = $1} / left part=/ {if ($1 - away < 9.9) exit 1}' "$sessions/$name.log" || complain "a brief absence split the session $name"
done
# shellcheck disable=SC2046 # Names without spaces, a word each.
python3 "$here/read-telemetry.py" --strict $(parts "$left" | sed "s|.*|$sessions/&.log|") > "$out/play.txt" || complain "read-telemetry.py could not join the play's parts"

# Crashed from outside, by the signal of a real one, so that it comes after the return however slow the simulator is.
start crash-back
go_home
left=$(newest)
await crash-back "$left" 200
come_back
pkill -SEGV -f "/$device/.*/Corncob.app/Corncob" || { complain "the app could not be crashed"; simctl terminate "$device" "$bundle"; }
await_end
crashed_back=$(newest)
expect "after a crash on coming back" "$left 200"
[[ $(parts "$left") == "$left"$'\n'"$crashed_back" ]] || complain "the crash isn't in the play's second part"
grep -q ' crash signal=' "$sessions/$crashed_back.log" || complain "a crash after coming back isn't recorded"
! grep -q ' crash ' "$sessions/$left.log" || complain "the part before the crash says it crashed"

start left-send-off -sendSessions NO
go_home
left_unsent=$(newest)
sleep 20
quit
expect "from the background with SEND off"
start left-log-off --telemetry=off
simctl launch "$device" com.apple.Preferences || complain "the app could not be left"
sleep 20
quit
expect "from the background with LOG off"
play after-off 8
expect "once both were on again" "$crashed_back 200" "$left_unsent 200" "$(newest) 200"

touch "$work/failing"
start left-failing
go_home
left=$(newest)
# The try may also get no answer, as when iOS gives the app no more time for it. It has failed too, but then the receiver
# must have had nothing of it.
await left-failing "$left" '503|0'
refused=("$left 503")
if unanswered=$(grep -m 1 "^session sending: $left failed, status 0" "$out/left-failing.log"); then
  echo "::warning::Sending sessions: the try from the background got no answer: ${unanswered%$'\r'}"
  refused=()
fi
quit
rm "$work/failing"
play after-failing 8
expect "with the receiver failing as the app was left" ${refused[@]+"${refused[@]}"} "$left 200" "$(newest) 200"

# Each arrived whole, is there once, and is still on the device.
[[ $(ls "$sessions" | wc -l) -eq $(ls "$out/kept" | wc -l) ]] || complain "the device has $(ls "$sessions" | wc -l) sessions, and the receiver $(ls "$out/kept" | wc -l)"
for file in "$sessions"/session-*.log; do
  session=$(basename "$file" .log)
  cmp "$file" "$out/kept/$session"-????????????????.log || complain "$session did not arrive whole"
done
grep -q ' crash signal=' "$out/kept/$crashed"-*.log || complain "the crash isn't in the session sent"

# The menu with its LOG and SEND buttons, upright, of an app left running for it.
start menu
sleep 5
if simctl io "$device" screenshot "$out/menu.png"; then
  read -r width height < <(sips -g pixelWidth -g pixelHeight "$out/menu.png" | awk '/pixelWidth/ {w = $2} /pixelHeight/ {h = $2} END {print w, h}')
  (( width > height )) || sips --rotate 270 "$out/menu.png" > /dev/null
else
  complain "no screenshot of the menu"
fi
quit

slow_steps | tee "$out/slow-steps.txt"
(( failed )) || echo "Sending sessions: each was sent once, and again only after a failed try"
exit "$failed"
