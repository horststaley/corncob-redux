#!/usr/bin/env bash
# Checks simulator-steps.sh's steps on a stand-in for simctl that stalls as each check says, as a slow simulator does:
# a check that times out is asked again rather than taken for the app's end, a stuck simulator is rebooted once and its hinge
# put back, a run lost to a slow launch, screenshot or simulator is taken again, as is a shaky hand's flight that was
# paused, one whose app crashed, ended early or hung is not, and the slow steps are listed. Checks simulator-send.sh's step
# that leaves the app as the receiver fails too, on made-up tries, that the finger's places come out where they were meant on
# the menus, by devicehubctl's arithmetic, that it goes from page to page as they come, and that nothing the app shows over
# the game clips, or has a mask, a shadow or a blur.
# The groups of checks, which mostly wait, run at the same time, each on a stand-in of its own; one can be run alone. Needs
# only bash, perl and python3.
#
#   ports/ios/simulator-steps-checks.sh [GROUP]
set -uo pipefail

groups=(setup answers ending stuck hinges unfolded unhinged refolded reopened launches losses crashes endings unshown belated wrongs leftovers pictures statuses takes pauses unmeasured unanswered touches walks views)
if (( $# == 0 )); then
  logs=$(mktemp -d) || exit 1
  running=()
  for group in "${groups[@]}"; do
    "$0" "$group" > "$logs/$group" 2>&1 &
    running+=($!)
  done
  problems=0
  for (( i = 0; i < ${#groups[@]}; ++i )); do
    wait "${running[i]}" || problems=1
    cat "$logs/${groups[i]}"
  done
  rm -rf "${logs:?}"
  exit "$problems"
fi
[[ " ${groups[*]} " == *" $1 "* ]] || { echo "There is no group $1: they are ${groups[*]}" >&2; exit 1; }

source "$(dirname "$0")/simulator-steps.sh" || exit 1
defaults="${tries[*]} / $launch_limit s / $first_frame_limit s / $linger_limit s / $takes takes / $lost_left s"               # As simulator-run.sh has them, checked below.
eval "real_$(declare -f within)"
eval "real_$(declare -f use)"
stand_in=$(mktemp -d) || exit 1
mkdir "$stand_in/bin" || exit 1
# The stand-in: how long each call of a kind stalls, a line each, is in STAND_IN/KIND-stalls, then none. The app is a
# process of its own, and the run's launch another, which ends with it, as simctl's does; a file STAND_IN/unlisted makes
# launchd list no app however, and a status in STAND_IN/KIND-failures for a call of a kind, a line each, makes it fail
# with that status after its stall, doing nothing. A launch runs its line of STAND_IN/app-scripts as the app, passes a
# signal on to it, and ends with 0 however the app ended, all as simctl does, or with the status in STAND_IN/launch-ends,
# or lingers first for the seconds in STAND_IN/linger-stalls, and then, with a file STAND_IN/named, names the app's
# process, as simctl does last. A screenshot is STAND_IN/shown, which sips's stand-in takes
# for a blank screen, one it can't measure, one upright or one upright that it can't turn, if it says blank, unmeasured,
# portrait or unturned.
cat > "$stand_in/bin/xcrun" << 'STAND_IN'
#!/usr/bin/env bash
kind=$2
echo "$kind" >> "$STAND_IN/calls"
echo "$*" >> "$STAND_IN/commands"
stall=$(sed -n "$(grep -cx "$kind" "$STAND_IN/calls")p" "$STAND_IN/$kind-stalls" 2> /dev/null)
sleep "${stall:-0}"
failing=$(sed -n "$(grep -cx "$kind" "$STAND_IN/calls")p" "$STAND_IN/$kind-failures" 2> /dev/null)
[[ -n $failing ]] && exit "$failing"
app=$(cat "$STAND_IN/app")
launched=$(cat "$STAND_IN/launched")
case $kind in
  spawn)
    echo 'PID	Status	Label'
    [[ ! -f $STAND_IN/unlisted ]] && kill -0 "$app" 2> /dev/null && echo "$app	0	UIKitApplication:com.example.app[1a2b][rb-legacy]"
    exit 0
    ;;
  terminate)
    kill "$app" 2> /dev/null || { echo "found nothing to terminate" >&2; exit 3; }
    pkill -P "$launched"
    kill "$launched" 2> /dev/null
    exit 0
    ;;
  launch)
    echo "$$" > "$STAND_IN/launched"
    # No child of the launch's, as the simulator's apps are none of simctl's.
    ( bash -c "$(sed -n "$(grep -cx launch "$STAND_IN/calls")p" "$STAND_IN/app-scripts")" "/$5/data/Corncob.app/Corncob" &
      echo "$!" > "$STAND_IN/app" )
    app=$(cat "$STAND_IN/app")
    trap 'kill "$app" 2> /dev/null' ALRM TERM
    while kill -0 "$app" 2> /dev/null; do sleep 0.2; done
    sleep "$(cat "$STAND_IN/linger-stalls" 2> /dev/null || echo 0)"
    [[ -f $STAND_IN/named ]] && echo "com.example.app: $app"
    exit "$(cat "$STAND_IN/launch-ends" 2> /dev/null || echo 0)"
    ;;
  io)
    cat "$STAND_IN/shown" > "${@: -1}"
    exit 0
    ;;
  get_app_container)
    echo "$STAND_IN/container"
    exit 0
    ;;
  shutdown)
    # The launch may outlive the simulator: it is for end_app to stop.
    kill "$app" 2> /dev/null
    # An iPhone Duo comes up folded.
    echo 0 > "$STAND_IN/hinge"
    exit 0
    ;;
esac
STAND_IN
cat > "$stand_in/bin/sips" << 'STAND_IN'
#!/usr/bin/env bash
case "$*" in
  *pixelWidth*)
    case $(cat "${@: -1}") in
      unmeasured) ;;
      portrait | unturned) printf '  pixelWidth: 402\n  pixelHeight: 874\n' ;;
      *) printf '  pixelWidth: 874\n  pixelHeight: 402\n' ;;
    esac
    ;;
  *"--rotate 270 "*) [[ $(cat "${@: -1}") != unturned ]] && echo turned > "${@: -1}" ;;
  *"-z 32 32 "*) python3 -I -c '
import struct, sys
blank = open(sys.argv[1]).read().strip() == "blank"
pixels = b"".join(bytes((0, 0, 0) if blank else (x * 8, y * 8, 0)) for y in range(32) for x in range(32))
open(sys.argv[2], "wb").write(b"BM" + struct.pack("<IIIIiiHH", 54 + len(pixels), 0, 54, 40, 32, 32, 1, 24) + bytes(24) + pixels)
' "$7" "$9" ;;
esac
STAND_IN
chmod +x "$stand_in/bin/xcrun" "$stand_in/bin/sips" || exit 1
export STAND_IN=$stand_in PATH="$stand_in/bin:$PATH"

device=device-$$
bundle=com.example.app
display=
crashing=0
export documents=$stand_in/documents                                  # For the apps' scripts too.
out=$stand_in/runs
mkdir -p "$documents/telemetry" "$out/telemetry" || exit 1
# simulator-run.sh's use, which installs the app again, wiping what it kept: no step is to call it.
use() {
  echo use >> "$stand_in/calls"
}

problems=0
app=
# Says whether ACTUAL is EXPECTED, or with has, has it in it, or with matches, matches it, for the check DESCRIPTION.
check() {
  local description=$1 actual=$2 how=$3 expected=$4
  if [[ $how == is && $actual == "$expected" || $how == has && $actual == *"$expected"* || $how == matches && $actual =~ $expected ]]; then
    echo "ok: $description"
  else
    echo "FAILED: $description"
    problems=1
  fi
}
# The app, running for SECONDS, once it is there to be found by its name: its process has the name of this script at first.
begin_app() {
  local polled=0
  bash -c 'exec -a "$0" sleep "$1"' "/$device/data/Corncob.app/Corncob" "$1" &
  app=$!
  until pgrep -f "^/$device/data/Corncob\.app/Corncob $1" > /dev/null || ! kill -0 "$app" 2> /dev/null || (( polled >= 200 )); do
    command sleep 0.05
    (( polled += 1 ))
  done
}
# A fresh case: the app running, and its launch, as run's is, a shell with simctl's stand-in in it; nothing stalling,
# and nothing failed. The simulators rebooted are kept from case to case.
fresh() {
  pkill -P "$launched" 2> /dev/null
  kill "$app" "$launched" 2> /dev/null
  rm -f "$stand_in"/*-stalls "$stand_in"/*-failures "$stand_in/unlisted" "$stand_in/calls" "$stand_in/commands" "$stand_in/limits" \
    "$stand_in/late" "$stand_in/durations" "$stand_in/run-options" "$stand_in/launch-ends" "$stand_in/named"
  touch "$stand_in/calls"
  begin_app 600
  bash -c 'sleep 600; exit' > /dev/null 2>&1 &
  launched=$!
  echo "$app" > "$stand_in/app"
  echo "$launched" > "$stand_in/launched"
  failed=0
  slow=
  echo flying > "$stand_in/shown"
}
# The app and its launch, both ended, as by the app ending by itself, after SECONDS.
briefly() {
  pkill -P "$launched" 2> /dev/null
  kill "$app" "$launched" 2> /dev/null
  begin_app "$1"
  sleep "$1" &
  launched=$!
  echo "$app" > "$stand_in/app"
  echo "$launched" > "$stand_in/launched"
}
# within, as the steps have it, but noting each limit a simctl step is given, as LIMIT KIND, a line each, in
# STAND_IN/limits, and holding none longer than 8 s, so that a simctl step that stalls past its limit outlasts it.
within() {
  local seconds=$1
  shift
  if [[ $1 == xcrun ]]; then
    echo "$seconds $3" >> "$stand_in/limits"
    (( seconds > 8 )) && seconds=8
  fi
  real_within "$seconds" "$@"
}
# The commands the stand-in had, whole, a line each.
commands() {
  sed 's/^simctl //' "$stand_in/commands"
}
# The calls the stand-in had of KIND.
calls() {
  grep -cx "$1" "$stand_in/calls"
}
# PIDS, of the app and the run's launch, or the launch alone, ended, with what the launch ran.
stop() {
  pkill -P "$launched" 2> /dev/null
  kill "$@" 2> /dev/null
  wait "$@" 2> /dev/null
}
# COMMAND with these TRIES, in one word, for a check of a try that times out: 1.5 s outlasts one of 1 s. All else has
# simulator-run.sh's own, as does here each try that is to be answered, which a slow Mac may take seconds over.
trying() {
  local tries
  read -ra tries <<< "$1"
  shift
  "$@"
}

# The runs below are of the app that each launch's line of SCRIPTS is, on a device that no other run has, nor another group.
devices=0
# A script that ends in a plain sleep would run on as that, without the app's name: an exit after it keeps the name.
launching() {
  fresh
  stop "$app" "$launched"
  (( devices += 1 ))
  device=device-$$-$devices
  lost_left=1200
  printf '%s\n' "$@" > "$stand_in/app-scripts"
}
launch_limit=9
first_frame_limit=1
linger_limit=3
flying='echo "presented: the first frame"; exec -a "$0" sleep 600'                     # Still by the app's name.
crashes='echo "3.000 crash signal=SIGSEGV" > "$documents/telemetry/session-1.log"'
# How the runs went: the launches there were, whether anything failed, and the error lines, of the log in STAND_IN/out.
went() {
  echo "$(calls launch) $failed $(grep -c '^::error::' "$stand_in/out")"
}

# Making a device ready.
setup() {
  fresh
  ( app=an.app; real_use slow-device "a slow device" && echo "$documents" ) > "$stand_in/out" 2>&1
  check "use: a device is booted, the app installed and its folder found, each asked once" \
    "$(calls boot) $(calls bootstatus) $(calls install) $(calls get_app_container) $(tail -n 1 "$stand_in/out")" is "1 1 1 1 $stand_in/container/Documents"
  check "use: each step's time is told" "$(grep -cE '^(Booting|Installing the app on|Finding the app.s folder on) a slow device: [0-9]+ s$' "$stand_in/out")" is 3
  check "use: each is given its time" "$(tr '\n' , < "$stand_in/limits")" is "600 boot,600 bootstatus,600 install,300 get_app_container,"
  check "use: each is asked of that device, and of the app" "$(commands)" is "boot slow-device
bootstatus slow-device -b
install slow-device an.app
get_app_container slow-device com.example.app data"

  fresh
  echo 9 > "$stand_in/get_app_container-stalls"
  found=$(real_use slow-device "a slow device" 2> "$stand_in/out" && echo "$documents")
  check "use: a folder not found in its time is looked for again, and found" "$(calls get_app_container) $found" is "2 $stand_in/container/Documents"
  check "use: and given as long again" "$(grep -c '^300 get_app_container$' "$stand_in/limits")" is 2
  check "use: which is warned of" "$(cat "$stand_in/out")" has "::warning::Finding the app's folder on a slow device had not ended in 300 s"

  fresh
  echo 2 > "$stand_in/get_app_container-failures"
  ( real_use lost-device "a device that lost the app" ) > "$stand_in/out" 2>&1
  check "use: a device that has lost the app fails, and isn't asked again, which is all that is said" \
    "$? $(calls get_app_container) $(grep -c '^::error::' "$stand_in/out")" is "1 1 1"
  check "use: and says so" "$(cat "$stand_in/out")" matches "::error::Finding the app's folder on a device that lost the app failed, with 2 after [0-9]+ s"

  fresh
  rm -rf "${stand_in:?}/container"
  touch "$stand_in/container"
  ( real_use closed-device "a device with no room for the folder" ) > "$stand_in/out" 2>&1
  check "use: one whose folder can't be made fails, and says so" "$? $(grep '^::error::' "$stand_in/out")" is \
    "1 ::error::The app's folder on a device with no room for the folder could not be made"

  fresh
  echo 1 > "$stand_in/install-failures"
  ( real_use full-device "a full device" ) > "$stand_in/out" 2>&1
  check "use: a device the app can't be installed on fails, and has no more steps" "$? $(calls install) $(calls get_app_container)" is "1 1 0"

  fresh
  echo 1 > "$stand_in/bootstatus-failures"
  ( real_use dead-device "a dead device" ) > "$stand_in/out" 2>&1
  check "use: so does one that doesn't boot" "$? $(calls bootstatus) $(calls install)" is "1 1 0"

  fresh
  printf '%s\n' 3 3 > "$stand_in/install-stalls"
  ready "Installing on a stuck device" 1 xcrun simctl install stuck > "$stand_in/out" 2>&1
  check "ready: a step that never answers fails after two tries" "$? $(calls install)" is "1 2"
  check "ready: and says so, with its time" "$(cat "$stand_in/out")" matches "::error::Installing on a stuck device failed, with 142 after [0-9]+ s, each try given 1 s"
}

# Within, and whether the app is running.
answers() {
  # The real within.
  ( real_within 1 sleep 3 ) 2> /dev/null
  alarmed=$?
  ( real_within 1 bash -c 'trap "exit 0" ALRM TERM; sleep 3 & wait' ) > /dev/null 2>&1
  alarmed_launch=$?
  began=$SECONDS
  held=$(real_within 1 bash -c 'trap "" TERM; sleep 9 & sleep 9')
  held=$(( SECONDS - began ))
  ( real_within 5 bash -c 'exit 7' )
  passed_on=$?
  killed=$(real_within 5 bash -c 'kill -KILL $$'; echo "$?")
  missing=$(real_within 5 "$stand_in/no-such-command" 2> /dev/null; echo "$?")
  check "the steps' own tries and time for retakes" "$defaults" is "30 60 120 / 240 s / 60 s / 30 s / 3 takes / 1200 s"
  check "within: a command that outlasts its seconds is stopped with 142" "$alarmed" is 142
  check "within: so is one that ends well on a signal, as simctl launch does once that has killed the app" "$alarmed_launch" is 142
  check "within: what it started is killed too, whatever signals it ignores, so that nothing waits for that" "$(( held < 6 ))" is 1
  check "within: one that ends in time ends as it did" "$passed_on" is 7
  check "within: one that is killed in its time doesn't pass for one that ended well" "$killed" is 137
  check "within: nor does one that can't be run" "$missing" is 127

  fresh
  running quick > /dev/null
  check "running: an app launchd lists is running" "$?" is 0
  check "running: launchd is asked once" "$(calls spawn)" is 1

  fresh
  echo 1.5 > "$stand_in/spawn-stalls"
  trying "1 30 60" running stalled > "$stand_in/out"
  check "running: launchd answering only on the second try still finds the app running" "$?" is 0
  check "running: launchd is asked twice" "$(calls spawn)" is 2
  check "running: the stalled try is warned of" "$(cat "$stand_in/out")" has "gave no list of jobs (it ended with 142 after"
  check "running: the stalled try is a slow step" "$slow" has "stalled: launchd gave no list of jobs"

  fresh
  printf '%s\n' 1.5 2.5 4.5 > "$stand_in/spawn-stalls"
  trying "1 2 4" running stuck > /dev/null
  check "running: launchd never answering is unknown, not ended" "$?" is 2
  check "running: launchd is asked three times, each given longer" "$(tr '\n' , < "$stand_in/limits")" is "1 spawn,2 spawn,4 spawn,"

  fresh
  touch "$stand_in/unlisted"
  running unlisted > /dev/null
  check "running: an app launchd doesn't list has ended" "$?" is 1

  fresh
  printf '%s\n' 1.5 2.5 3 > "$stand_in/spawn-stalls"
  briefly 2
  trying "1 2 30" running ended-since > /dev/null
  check "running: an app launchd lists no more only after a timed-out try, its launch ended since, has ended" "$?" is 1

  fresh
  briefly 2
  echo 6 > "$stand_in/spawn-stalls"
  running ended-during-slow-answer > /dev/null
  check "running: an app launchd lists no more in a slow first answer, its launch ended since, has ended" "$? $(calls spawn)" is "1 1"

  fresh
  printf '%s\n' 1.5 > "$stand_in/spawn-stalls"
  touch "$stand_in/unlisted"
  trying "1 30 60" running unlisted-late > /dev/null
  check "running: an app launchd lists no more after a timed-out try, its launch still going, has ended" "$?" is 1

  fresh
  stop "$app" "$launched"
  running gone > /dev/null
  check "running: an app whose launch has ended has ended" "$?" is 1
  check "running: launchd isn't asked then" "$(calls spawn)" is 0
}

# Ending the app.
ending() {
  fresh
  end_app quick > /dev/null
  check "end_app: an app simctl ends is ended here" "$?" is 0
  check "end_app: simctl is asked once" "$(calls terminate)" is 1
  check "end_app: nothing fails" "$failed" is 0

  fresh
  echo 1.5 > "$stand_in/terminate-stalls"
  trying "1 30 60" end_app stalled > "$stand_in/out"
  check "end_app: simctl ending the app late is no failure" "$?" is 0
  check "end_app: the stalled try is warned of" "$(cat "$stand_in/out")" has "did not end the app (it ended with 142 after"
  check "end_app: nothing fails, though it stalled" "$failed" is 0
  check "end_app: the simulator isn't rebooted" "$(calls shutdown)" is 0

  fresh
  stop "$app" "$launched"
  end_app gone > /dev/null
  check "end_app: an app whose launch had ended by itself is left, and how it ended counts" "$?" is 1
  check "end_app: simctl isn't asked then" "$(calls terminate)" is 0

  fresh
  stop "$launched"
  end_app launch-gone > /dev/null
  check "end_app: nor is it for an app whose launch alone has ended, which counts too" "$? $(calls terminate)" is "1 0"

  fresh
  briefly 2
  echo 3 > "$stand_in/terminate-failures"
  end_app ending > /dev/null
  check "end_app: an app whose launch ends soon after simctl finds nothing to end ended by itself, and how it ended counts" "$?" is 1
  check "end_app: simctl is asked once then" "$(calls terminate)" is 1

  fresh
  briefly 2.5
  echo 1.5 > "$stand_in/terminate-stalls"
  printf '%s\n' "" 3 > "$stand_in/terminate-failures"
  trying "1 30 60" end_app ending-after-timeout > /dev/null
  check "end_app: an app whose launch ends after a try timed out, then one failed, may have been ended here" "$? $(calls terminate)" is "0 2"

  fresh
  echo 1 > "$stand_in/terminate-failures"
  end_app failing > "$stand_in/out"
  check "end_app: simctl failing to end the app, which goes on, is tried again and ends it" "$? $(calls terminate)" is "0 2"
  check "end_app: the failed try is warned of, with how long simctl took, not the wait" "$(grep -cE 'did not end the app \(it ended with 1 after [0-4] s of 30\)' "$stand_in/out")" is 1
}

# Ending the app on a stuck simulator, and stopping a launch and an app that take no notice.
stuck() {
  fresh
  stop "$app" "$launched"
  bash -c 'trap "" TERM; sleep 600; sleep 5; exit' > /dev/null 2>&1 &
  launched=$!
  bash -c 'trap "" TERM; exec -a "$0" sleep 600' "/$device/data/Corncob.app/Corncob" > /dev/null 2>&1 &
  polled=0
  until child=$(pgrep -P "$launched") && app_runs || (( polled >= 10 )); do
    sleep 0.5
    (( polled += 1 ))
  done
  stop_launch
  kill_app
  sleep 0.5
  check "stop_launch: a launch is stopped, with what it ran, by a signal it can neither ignore nor pass on" \
    "$([[ -n $child ]] && ! kill -0 "$child" 2> /dev/null && ! kill -0 "$launched" 2> /dev/null && echo stopped)" is stopped
  check "kill_app: so is an app" "$(app_runs && echo running)" is ""

  fresh
  polled=0
  until child=$(pgrep -P "$launched") || (( polled >= 10 )); do
    sleep 0.5
    (( polled += 1 ))
  done
  printf '%s\n' 9 9 9 > "$stand_in/terminate-stalls"
  late=1
  trying "1 2 4" end_app stuck > "$stand_in/out"
  check "end_app: a stuck simulator's app goes unheeded" "$?" is 0
  check "end_app: simctl is asked three times, each given longer" "$(grep ' terminate$' "$stand_in/limits" | tr '\n' ,)" is \
    "1 terminate,2 terminate,4 terminate,"
  check "end_app: a stuck simulator is shut down and booted again" "$(calls shutdown) $(calls boot) $(calls bootstatus)" is "1 1 1"
  check "end_app: each step of the reboot is asked of the device" "$(commands | tail -n 3)" is "shutdown $device
boot $device
bootstatus $device -b"
  check "end_app: each step of the reboot is given its time" "$(grep -E ' (shutdown|boot|bootstatus)$' "$stand_in/limits" | tr '\n' ,)" is \
    "120 shutdown,120 boot,600 bootstatus,"
  check "end_app: the app isn't installed again, which would wipe what it kept, such as the run's session" "$(calls use)" is 0
  sleep 0.5
  check "end_app: the run's launch is stopped" "$(kill -0 "$launched" 2> /dev/null && echo running)" is ""
  check "end_app: and what it ran" "$([[ -n $child ]] && ! kill -0 "$child" 2> /dev/null && echo stopped)" is stopped
  check "end_app: nothing fails on the first stuck simulator" "$failed" is 0
  check "end_app: a run lost before it was rebooted is still taken again" "$late" is 1
  check "end_app: the reboot is a slow step" "$slow" has "stuck: the simulator rebooted as stuck"
  check "end_app: the reboot is warned of" "$(cat "$stand_in/out")" has "s: its simulator is stuck, so it is to be rebooted"

  fresh
  printf '%s\n' 9 9 9 > "$stand_in/terminate-stalls"
  late=1
  trying "1 2 4" end_app stuck-again > /dev/null
  check "end_app: a simulator stuck again after its reboot fails" "$failed" is 1
  check "end_app: and its run isn't taken again" "$late" is 0
  check "end_app: it isn't rebooted again" "$(calls shutdown)" is 0

  device=77777777-$$
  fresh
  printf '%s\n' 9 9 9 > "$stand_in/terminate-stalls"
  echo 1 > "$stand_in/shutdown-failures"
  late=1
  trying "1 2 4" end_app stuck-for-good > "$stand_in/out"
  check "end_app: a stuck simulator that doesn't shut down fails, and isn't booted" "$failed $(calls boot)" is "1 0"
  check "end_app: and its run isn't taken again" "$late" is 0
  check "end_app: the shutdown that failed is told of" "$(cat "$stand_in/out")" has "could not be shut down"
  check "end_app: and listed as no reboot" "$slow" has "stuck-for-good: the simulator stuck, and not shut down to reboot it"
  check "end_app: not as a reboot" "$slow" is "${slow/rebooted as stuck/}"

  device=88888888-$$
  fresh
  printf '%s\n' 9 9 9 > "$stand_in/terminate-stalls"
  echo 4 > "$stand_in/bootstatus-failures"
  late=1
  trying "1 2 4" end_app stuck-unbooted > "$stand_in/out"
  check "end_app: a stuck simulator that doesn't boot again isn't taken again on" "$late" is 0
  check "end_app: a stuck simulator that doesn't boot again fails" "$failed $(calls shutdown) $(calls boot)" is "1 1 1"
  check "end_app: and is listed as not booted again" "$slow" has "stuck-unbooted: the simulator stuck, and not booted again"

  device=99999999-$$
  fresh
  printf '%s\n' 9 9 9 > "$stand_in/terminate-stalls"
  echo 9 > "$stand_in/boot-stalls"
  late=1
  trying "1 2 4" end_app stuck-boot-stalled > "$stand_in/out"
  check "end_app: a stuck simulator that doesn't boot again in its time fails, not waited for, and isn't taken again on" \
    "$failed $late $(calls bootstatus)" is "1 0 0"
  check "end_app: and says so" "$(cat "$stand_in/out")" has "could not be booted again"
}

# A stand-in for devicehubctl that keeps the hinge's degrees in STAND_IN/hinge and fails as xcrun's does; the simulator is stuck
# on the run after the hinge is first put at the degrees in STAND_IN/sticks. The steps' own waits are cut short: the stand-ins' stalls, and the
# limits on them, are as long as they say.
hinged_device() {
  DEVICEHUBCTL=devicehubctl
  cat > "$stand_in/bin/devicehubctl" << 'STAND_IN'
#!/usr/bin/env bash
echo hinge >> "$STAND_IN/calls"
echo "$*" >> "$STAND_IN/commands"
failing=$(sed -n "$(grep -cx hinge "$STAND_IN/calls")p" "$STAND_IN/hinge-failures" 2> /dev/null)
[[ -n $failing ]] && exit "$failing"
echo "$3" > "$STAND_IN/hinge"
if [[ $3 == $(cat "$STAND_IN/sticks" 2> /dev/null) ]]; then
  rm "$STAND_IN/sticks"
  { sed -n 's/^terminate$//p' "$STAND_IN/calls"; printf '%s\n' 9 9 9; } > "$STAND_IN/terminate-stalls"
fi
STAND_IN
  chmod +x "$stand_in/bin/devicehubctl"
  sleep() { command sleep 0.2; }
}

# The iPhone Duo's hinge after the reboot of a stuck simulator, which leaves it folded.
hinges() {
  hinged_device
  # A simulator stuck as NAME, its hinge last put at DEGREES, or never, and devicehubctl failing with each STATUS in turn.
  stick() {
    device=$1-$$
    fresh
    hinged=$2 unhinged=0 late=1
    printf '%s\n' 9 9 9 > "$stand_in/terminate-stalls"
    printf '%s\n' "${@:3}" > "$stand_in/hinge-failures"
    trying "1 1 1" end_app "$1" > "$stand_in/out"
  }
  stick unfolded 180
  check "end_app: a rebooted simulator's hinge is put back, once it has booted" "$(commands | tail -n 2)" is "bootstatus $device -b
$device hinge 180"
  check "end_app: which fails nothing, and its lost run is still taken again" "$failed $late $unhinged" is "0 1 0"
  check "end_app: and is told of" "$(cat "$stand_in/out")" has "unfolded: the rebooted simulator's hinge put back at 180 degrees in "
  stick unhinged ""
  check "end_app: a device whose hinge was never moved is asked for none" "$(calls bootstatus) $(calls hinge) $failed" is "1 0 0"
  stick slow-hinge 180 1
  check "end_app: a hinge that doesn't move is tried once more" "$(calls hinge) $(cat "$stand_in/hinge") $failed $late" is "2 180 0 1"
  stick broken-hinge 180 1 1
  check "end_app: one that can't be put back fails, in one line, and its run isn't taken again" \
    "$(calls hinge) $failed $late $(grep -c '^::error::' "$stand_in/out")" is "2 1 0 1"
  check "end_app: which says what went wrong" "$(cat "$stand_in/out")" has \
    "::error::The simulator stuck on broken-hinge was rebooted, but its hinge could not be put back at 180 degrees"
  take left-there 5 0 > "$stand_in/out"
  check "take: no more runs are begun there, nor are they errors of their own" "$(went) $(cat "$stand_in/out")" is \
    "0 1 0 left-there is not run: the hinge could not be put back at 180 degrees"
  hinge 0
  check "hinge: once it moves again, runs are made again" "$hinged $unhinged" is "0 0"
}

# All of simulator-run.sh's runs on the Duo, but for what their sessions say, on an app that says which screen it is on; one
# with a still goes on until it is ended. The simulator is stuck on the first one with the hinge at DEGREES, and devicehubctl
# fails with each STATUS in turn.
duo_stuck() {
  local name i
  hinged_device
  for name in controls walk_by_hand duo_controls duo; do
    eval "$(sed -n '/^'"$name"'() {$/,/^}$/p' "$(dirname "$0")/simulator-run.sh")"
  done
  recorded() { :; }
  local app_script='[[ $(cat "$STAND_IN/hinge") == 180 ]] && on="may be turned from the body" || on="mounted as the body"
    echo "screen: 951x669 points, $on"; echo "presented: the first frame"
    for i in {1..18}; do echo "walking hand, stretch $i: as meant"; done
    echo "tilt at 2 s: stick +50 , roll +9"; echo "tilt at 3 s: stick -50 , roll -9"
    tail -n 1 "$STAND_IN/commands" | grep -q -e --seconds=1200 && exec -a "$0" sleep 600; exit'
  launching ""
  for i in {1..40}; do echo "${app_script//$'\n'/;}"; done > "$stand_in/app-scripts"
  echo "$1" > "$stand_in/sticks"
  printf '%s\n' "${@:2}" > "$stand_in/hinge-failures"
  trying "5 5 5" duo > "$stand_in/out" 2>&1
}

# The Duo's runs where its hinge is put back after the reboot.
unfolded() {
  duo_stuck 180
  check "duo: with its hinge put back after a reboot, every run is on the screen it is for, and none fails" \
    "$failed $(grep '^::error::' "$stand_in/out")" is "0 "
  check "duo: with as many stills unfolded as folded" "$(calls shutdown) $(ls "$out" | grep -c '^controls-duo-unfolded-.*png$')" is \
    "1 $(ls "$out" | grep '^controls-duo-.*png$' | grep -vc unfolded)"
  check "duo: its hinge is folded, unfolded, put back and folded again" "$(commands | sed -n 's/.* hinge //p' | tr '\n' ' ')" is "0 180 180 0 "
}

# And where it can't be, nor folded after that.
unhinged() {
  duo_stuck 180 "" "" 1 1 1 1
  check "duo: with its hinge not put back, that is the one error" "$failed $(grep '^::error::' "$stand_in/out")" matches \
    "^1 ::error::The simulator stuck on controls-duo-unfolded-menu was rebooted, but its hinge could not be put back at 180 degrees[^:]*$"
  check "duo: the still taken before stays, no more runs are made, and it is asked to fold again" \
    "$(ls "$out" | grep '^controls-duo-unfolded-') $(commands | sed -n 's/.* hinge //p' | tr '\n' ' ')" is "controls-duo-unfolded-menu.log
controls-duo-unfolded-menu.png 0 180 180 180 0 0 "
}

# And where it can't be for the folded runs, nor moved at all after that.
refolded() {
  duo_stuck 0 "" 1 1 1 1 1 1
  check "duo: with its hinge not put back folded, nor unfolded after, that is the one error" "$failed $(grep '^::error::' "$stand_in/out")" matches \
    "^1 ::error::The simulator stuck on controls-duo-menu was rebooted, but its hinge could not be put back at 0 degrees[^:]*$"
  check "duo: and no more runs are made" "$(ls "$out" | grep '^controls-duo-') $(commands | sed -n 's/.* hinge //p' | tr '\n' ' ')" is "controls-duo-menu.log
controls-duo-menu.png 0 0 0 180 180 0 0 "
}

# But where it can be unfolded again.
reopened() {
  duo_stuck 0 "" 1 1
  check "duo: with its hinge not put back folded, but unfolded after, that is the one error" "$failed $(grep -c '^::error::' "$stand_in/out")" is "1 1"
  check "duo: and every unfolded run is made, on the screen it is for" \
    "$(ls "$out" | grep -c '^controls-duo-unfolded-.*png$') $(ls "$out" | grep -c '^rolling-.*log$')" is \
    "$(grep -c '^::group::controls-duo-unfolded-' "$stand_in/out") 2"
}

# Runs on a slow simulator, kept or taken again.
launches() {
  launching 'echo "presented: the first frame"; sleep 2; exit'
  echo 4 > "$stand_in/launch-stalls"
  take slow-launch 5 0 > "$stand_in/out"
  check "run: a slow launch takes none of the run's own time" "$(went)" is "1 0 0"
  check "run: the seconds from its launch to its end are kept" "$(( ran >= 6 ))" is 1

  # As an app said it once, of a session it had tried to send at that moment.
  launching 'printf "session sending: an-earlier failed, status presented: the first frame\n503\n"; sleep 2; exit'
  take mixed 5 0 > "$stand_in/out"
  check "run: an app whose first frame is told amid what another thread says is seen" "$(went)" is "1 0 0"

  launching '' '' 'echo "presented: the first frame"; echo picture > "$documents/no-launch.png"'
  printf '%s\n' 60 60 > "$stand_in/launch-stalls"
  launch_limit=2
  take no-launch 5 0 --capture=no-launch.png > "$stand_in/out" 2>&1
  fetch no-launch no-launch.png no-launch.png >> "$stand_in/out"
  launch_limit=9
  check "run: a run whose launch never began the app is taken again, twice, and its picture kept" "$(went) $(cat "$out/no-launch.png")" is "3 0 0 picture"
  check "run: its simulator, which answers, isn't rebooted" "$(calls shutdown)" is 0
  check "run: the warning names the launch and its time" "$(cat "$stand_in/out")" matches "take 1, logged as no-launch-take1.log, was lost to its launch, which had not begun the app in [0-9]+ s"

  launching '' "$flying"
  echo 4 > "$stand_in/launch-stalls"
  echo 1 > "$stand_in/launch-failures"
  launch_limit=2
  take launch-fails-late 5 1 > "$stand_in/out"
  launch_limit=9
  check "run: a launch that fails just after it was given up on, having begun no app, is lost all the same" "$(went)" is "2 0 0"

  launching 'echo "presented: the first frame"; echo "3.000 end" > "$documents/telemetry/session-1.log"'
  echo 60 > "$stand_in/linger-stalls"
  take lingering 2 0 > "$stand_in/out"
  check "run: an app that ended well, though its launch goes on, passes" "$(went)" is "1 0 0"

  launching 'sleep 20; exit' 'echo "presented: the first frame"; sleep 1'
  echo 4 > "$stand_in/launch-stalls"
  launch_limit=2
  take app-too-late 5 0 > "$stand_in/out"
  launch_limit=9
  check "run: an app begun only once its launch was given up on is ended before the next take" \
    "$(went) $(pgrep -f "/$device/data/Corncob" > /dev/null && echo left)" is "2 0 0 "

  launching 'sleep 4; echo "presented: the first frame"; sleep 1'
  launch_limit=2
  first_frame_limit=9
  take late-frame 5 0 > "$stand_in/out"
  launch_limit=9
  first_frame_limit=1
  check "run: an app begun as its launch runs out of time still has time to show itself" "$(went)" is "1 0 0"
}

# Runs whose screenshot, or the check after it, is slow.
losses() {
  launching 'echo "presented: the first frame"; echo "3.000 frames n=60" > "$documents/telemetry/session-1.log"; exec -a "$0" sleep 600'
  display=3
  take still 5 1 --seconds=9 --no-sound > "$stand_in/out"
  display=
  check "run: a run with a still, ended here once that is taken, its session open, passes" "$(went) $(cat "$out/still.png")" is "1 0 0 flying"
  check "run: simctl is asked of its device, app, options and screen" "$(commands)" is \
    "launch --console-pty --terminate-running-process $device com.example.app --seconds=9 --no-sound
io $device screenshot --display=3 $out/still.png
spawn $device launchctl list
terminate $device com.example.app"

  launching "$flying"
  take one-screen 5 1 > "$stand_in/out"
  check "run: no screen is named where the device has one" "$(commands | grep '^io ')" is "io $device screenshot $out/one-screen.png"

  launching "$flying"
  echo 3 > "$stand_in/launch-stalls"
  echo 6 > "$stand_in/io-stalls"
  take slow-shot 10 1 > "$stand_in/out"
  check "run: a slow launch and a slow screenshot, each in its own time, leave the still kept" "$(went) $(cat "$out/slow-shot.png")" is "1 0 0 flying"

  launching "$flying" "$flying"
  echo 9 > "$stand_in/io-stalls"
  take lost-shot 4 1 > "$stand_in/out"
  check "run: a run whose screenshot is too slow is taken again" "$(went) $(cat "$out/lost-shot.png")" is "2 0 0 flying"
  check "run: the warning names the screenshot and its time" "$(cat "$stand_in/out")" matches "was lost to its screenshot, not taken in [0-9]+ s"

  launching "$flying" "$flying"
  printf '%s\n' 1.5 2.5 4.5 > "$stand_in/spawn-stalls"
  trying "1 2 4" take lost-list 9 1 > "$stand_in/out"
  check "run: a run whose simulator never says if the app still ran is taken again" "$(went) $(cat "$out/lost-list.png")" is "2 0 0 flying"
}

# Runs that fail by themselves, never taken again, and one meant to crash.
crashes() {
  launching "echo 'presented: the first frame'; sleep 2; $crashes" "$flying"
  echo 9 > "$stand_in/io-stalls"
  take crash-in-slow-shot 5 1 > "$stand_in/out"
  check "run: an app that crashes during a screenshot too slow to take fails, and isn't taken again" "$(calls launch) $failed" is "1 1"
  check "run: and says so" "$(cat "$stand_in/out")" has "::error::crash-in-slow-shot crashed, as its session says"

  launching "echo 'presented: the first frame'; $crashes; exec -a \"\$0\" sleep 600" "$flying"
  echo 9 > "$stand_in/io-stalls"
  take crash-and-lost-shot 4 1 > "$stand_in/out"
  check "run: nor is one that crashed, its launch still going as its screenshot was given up on" "$(went)" is "1 1 1"

  launching 'echo "presented: the first frame"; sleep 7; echo "7.000 end" > "$documents/telemetry/session-1.log"' "$flying"
  echo 9 > "$stand_in/io-stalls"
  printf '%s\n' 4 4 3 > "$stand_in/terminate-stalls"                   # Asked to end some 3 to 5 s on, ended by 9 at the soonest.
  trying "1 2 30" take end-in-slow-end 4 1 > "$stand_in/out"
  check "run: nor is one that ended by itself while the simulator was slow to end it" "$(went)" is "1 1 1"
  check "run: which its session tells" "$(cat "$stand_in/out")" has "::error::end-in-slow-end ended by itself, as its session says"

  launching 'echo "presented: the first frame"; sleep 5.5; echo "5.500 end" > "$documents/telemetry/session-1.log"' "$flying"
  printf '%s\n' 4 4 3 > "$stand_in/terminate-stalls"                   # Asked to end some 2 to 5 s on, ended by 8 at the soonest.
  trying "1 2 30" take end-in-slow-end-shot 9 1 > "$stand_in/out"
  check "run: nor is one that did so with its screenshot taken, which goes" "$(went) $([[ -f $out/end-in-slow-end-shot.png ]] && echo kept)" is "1 1 1 "

  launching 'echo "presented: the first frame"; echo "3.000 frames n=60" > "$documents/telemetry/session-1.log"; sleep 5.5; exit' "$flying"
  echo 60 > "$stand_in/linger-stalls"
  echo 6 > "$stand_in/terminate-stalls"                               # Asked to end some 1 to 5 s on, and looks 6 later.
  take killed-as-asked 9 1 > "$stand_in/out"
  check "run: nor is one that is killed just before simctl looks for it, though its launch goes on" "$(went)" is "1 1 2"
  check "run: whose simulator, which isn't stuck, isn't rebooted" "$(calls shutdown)" is 0

  launching "echo 'presented: the first frame'; $crashes" "$flying"
  take crash-without-still 5 0 > "$stand_in/out"
  check "run: an app that crashes fails at once, though its launch ends with 0" "$(went)" is "1 1 1"

  # As a run's session had it (#95): the service that ran the app's drawing had gone, which the app's own drawing may cause.
  cat > "$stand_in/driver-crash" << 'SESSION'
8.781 crash signal=SIGABRT number=6 code=0 address=0x1015bcb14
8.781 bt n=0 addr=0x100449994 image=Corncob base=0x10041c000 symbol=_ZN7corncob3ios9telemetry11write_crashEiPKvi offset=0x914
8.781 bt n=4 addr=0x1015e3970 image=libsystem_kernel.dylib base=0x1015b0000 symbol=abort_with_payload_wrapper_internal offset=0x0
8.781 bt n=6 addr=0x10230e728 image=MTLSimDriver base=0x10230c000 symbol=_Z27sendXPCMessageWithReplySyncPU24objcproto13OS_xpc_object8NSObjectS1_ offset=0xc4
8.781 bt n=7 addr=0x10230fe9c image=MTLSimDriver base=0x10230c000 symbol=-[MTLSimDevice_newBufferWithLength:options:pointer:copyBytes:deallocator:] offset=0x134
8.781 bt n=12 addr=0x104e82a80 image=MetalSerializer base=0x104e70000 symbol=-[MTLSerializerRenderCommandEncoder_setFragmentBytes:length:atIndex:] offset=0x28
SESSION
  launching 'echo "presented: the first frame"; cp "$STAND_IN/driver-crash" "$documents/telemetry/session-1.log"' "$flying"
  take driver-crash 5 0 > "$stand_in/out"
  check "run: so does one that aborts in the simulator's Metal driver, as whose fault that is can't be told" "$(went)" is "1 1 1"
  check "run: and says so" "$(cat "$stand_in/out")" has "::error::driver-crash crashed, as its session says"

  launching 'echo "presented: the first frame"; echo "3.000 frames n=60" > "$documents/telemetry/session-1.log"' "$flying"
  take killed 5 0 > "$stand_in/out"
  check "run: an app that ends without closing its session fails at once" "$(went)" is "1 1 1"

  launching 'echo "presented: the first frame"; echo "3.000 end" > "$documents/telemetry/session-1.log"'
  take closed 5 0 > "$stand_in/out"
  check "run: one that closed it doesn't" "$(went)" is "1 0 0"

  launching "echo 'presented: the first frame'; $crashes"
  crashing=1
  take meant-crash 5 0 > "$stand_in/out"
  crashing=0
  check "run: an app meant to crash may" "$(went)" is "1 0 0"
}

# Runs that end early or hang, never taken again.
endings() {
  launching 'echo "presented: the first frame"; sleep 2' "$flying"
  echo 3 > "$stand_in/io-stalls"
  take early-end 9 1 > "$stand_in/out"
  check "run: an app that ends before its still fails at once" "$(calls launch) $failed $([[ -f $out/early-end.png ]] && echo kept)" is "1 1 "
  check "run: and is said to have ended by itself" "$(cat "$stand_in/out")" has "::error::early-end ended by itself"

  launching "$flying" "$flying"
  take overstay 2 0 > "$stand_in/out"
  check "run: an app that is up and never ends is ended, fails, and isn't taken again" "$(went)" is "1 1 1"
  check "run: and is told from one that ended by itself, with its limit and its launch's time" "$(cat "$stand_in/out")" matches \
    "::error::overstay had not ended 2 s after it was up, its limit, so it is ended here \(its launch took [0-9]+ s\)"

  launching "echo 'presented: the first frame'; $crashes" "$flying"
  echo 60 > "$stand_in/linger-stalls"
  take crash-lingering 2 0 > "$stand_in/out"
  check "run: an app that crashed fails at once, though its launch goes on" "$(went)" is "1 1 1"

  launching 'echo "presented: the first frame"; sleep 2; echo "3.000 frames n=60" > "$documents/telemetry/session-1.log"' "$flying"
  echo 60 > "$stand_in/linger-stalls"
  echo 9 > "$stand_in/io-stalls"
  echo 4 > "$stand_in/terminate-stalls"
  trying "1 30 60" take killed-in-slow-shot 5 1 > "$stand_in/out"
  check "run: an app killed before it was to be ended fails at once, though its launch goes on and simctl is slow" "$(calls launch) $failed" is "1 1"
  check "run: and is said to have ended by itself" "$(cat "$stand_in/out")" has "::error::killed-in-slow-shot ended by itself"
}

# Runs that end or hang before they are seen up, never taken again.
unshown() {
  launching 'echo "screen: 874x402"; sleep 20; exit' "$flying"
  launch_limit=2
  take no-frame 5 0 > "$stand_in/out"
  launch_limit=9
  check "run: an app that began, but shows nothing, fails, and isn't taken again" "$(went)" is "1 1 1"
  check "run: and says so" "$(cat "$stand_in/out")" matches "::error::no-frame began, but had shown nothing [0-9]+ s after its launch"

  launching 'echo "screen: 874x402"' "$flying"
  echo 60 > "$stand_in/linger-stalls"
  launch_limit=2
  take gone-unseen 5 0 > "$stand_in/out"
  launch_limit=9
  check "run: an app that began and ended unseen, its launch going on, fails, and isn't taken again" "$(went)" is "1 1 1"

  launching 'sleep 20; exit' "$flying"
  launch_limit=2
  take silent 5 0 > "$stand_in/out"
  launch_limit=9
  check "run: an app whose process began, but says nothing at all, fails, and isn't taken again" "$(went)" is "1 1 1"

  launching 'echo "3.000 end" > "$documents/telemetry/session-1.log"'
  take unshown 5 0 > "$stand_in/out"
  check "run: a run without a still that ended well before it was shown passes" "$(went)" is "1 0 0"

  launching 'echo "3.000 end" > "$documents/telemetry/session-1.log"' "$flying"
  take unshown-still 5 1 > "$stand_in/out"
  check "run: but one with a still, which it hasn't got, fails, and isn't taken again" "$(went)" is "1 1 1"

  launching 'echo "3.000 end" > "$documents/telemetry/session-1.log"'
  echo 60 > "$stand_in/linger-stalls"
  launch_limit=2
  take unshown-lingering 5 0 > "$stand_in/out"
  check "run: one without a still whose launch goes on passes too, that stopped" "$(went) $(( ran < 30 ))" is "1 0 0 1"
  launch_limit=5

  launching 'echo "3.000 end" > "$documents/telemetry/session-1.log"; exec -a "$0" sleep 600' "$flying"
  take hung-unshown 5 0 > "$stand_in/out"
  launch_limit=9
  check "run: but not one that wrote its session's end and never ended" "$(went)" is "1 1 1"

  launching "$crashes"
  crashing=1
  take meant-crash-unshown 5 0 > "$stand_in/out"
  crashing=0
  check "run: so does one that was meant to crash, and did" "$(went)" is "1 0 0"

  launching "$crashes"
  take crash-unshown 5 0 > "$stand_in/out"
  check "run: one that crashed before it was shown, though not meant to, fails, and both are said" "$(went)" is "1 1 2"

  launching 'echo "3.000 frames n=60" > "$documents/telemetry/session-1.log"'
  take killed-unshown 5 0 > "$stand_in/out"
  check "run: one that was killed before it was shown fails" "$(calls launch) $failed" is "1 1"

  launching 'echo "screen: 874x402"' "$flying"
  take ends-at-once 5 1 > "$stand_in/out"
  check "run: an app that ends before showing anything fails at once" "$(went)" is "1 1 1"
}

# Runs whose app begins only once their launch has been given up on.
belated() {
  launching 'echo "com.example.app: 4242"' "$flying"
  echo 4 > "$stand_in/launch-stalls"
  launch_limit=2
  take gone-late 5 0 > "$stand_in/out"
  launch_limit=9
  check "run: an app that began and ended just after its launch was given up on fails, and isn't taken again" "$(went)" is "1 1 1"

  launching 'echo "3.000 end" > "$documents/telemetry/session-1.log"' "$flying"
  echo 4 > "$stand_in/launch-stalls"
  launch_limit=2
  take closed-late 5 0 > "$stand_in/out"
  check "run: but one without a still that ended well then passes" "$(went)" is "1 0 0"

  launching 'echo "3.000 end" > "$documents/telemetry/session-1.log"' "$flying"
  echo 4 > "$stand_in/launch-stalls"
  echo 4 > "$stand_in/terminate-stalls"
  trying "1 30 60" take closed-late-slowly 5 0 > "$stand_in/out"
  check "run: and does though the simulator is slow to be asked to end it" "$(went)" is "1 0 0"

  launching 'echo "3.000 end" > "$documents/telemetry/session-1.log"' "$flying"
  echo 4 > "$stand_in/launch-stalls"
  take closed-late-still 5 1 > "$stand_in/out"
  check "run: but one with a still, which it hasn't got, fails, and isn't taken again, its launch given up on" "$(went)" is "1 1 1"

  launching "$crashes" "$flying"
  echo 4 > "$stand_in/launch-stalls"
  crashing=1
  take meant-crash-late 5 0 > "$stand_in/out"
  crashing=0
  check "run: one that was meant to crash, and then did, passes too" "$(went)" is "1 0 0"

  launching "$crashes" "$flying"
  echo 4 > "$stand_in/launch-stalls"
  take crash-late 5 0 > "$stand_in/out"
  check "run: but not one that crashed, though not meant to, and both are said" "$(went)" is "1 1 2"

  launching "$flying" 'echo "presented: the first frame"; sleep 1'
  echo 4 > "$stand_in/launch-stalls"
  first_frame_limit=9
  take shown-late 5 0 > "$stand_in/out"
  first_frame_limit=1
  check "run: a launch that hasn't begun the app by its limit is given no more time, and its run taken again" "$(went)" is "2 0 0"

  launching 'exit' "$flying"
  echo 4 > "$stand_in/launch-stalls"
  echo 6 > "$stand_in/linger-stalls"
  touch "$stand_in/named"
  linger_limit=7
  take gone-unsaid 5 0 > "$stand_in/out"
  check "run: one that began and ended without a word just after that fails, as its launch says when it ends" "$(went)" is "1 1 1"

  launching "$flying" 'echo "presented: the first frame"; sleep 1'
  echo 10 > "$stand_in/launch-stalls"
  linger_limit=6
  take stopped-in-time 5 0 > "$stand_in/out"
  linger_limit=3
  check "run: a launch given up on that begins the app even so is stopped, and its run taken again" "$(went)" is "2 0 0"

  launching 'exit' 'echo "presented: the first frame"; echo "3.000 end" > "$documents/telemetry/session-1.log"'
  echo 30 > "$stand_in/launch-stalls"
  bash -c 'exec -a "$0" sleep 600' "/$device/data/Corncob.app/Corncob" > /dev/null 2>&1 &
  local left=$!
  echo "3.000 end" > "$documents/telemetry/session-0.log"
  take left-over 5 0 > "$stand_in/out"
  kill "$left" 2> /dev/null
  launch_limit=9
  check "run: an app and a session left by a launch given up on don't pass for a run's" "$(went)" is "2 0 0"

  launching 'echo "3.000 frames n=60" > "$documents/telemetry/session-1.log"' "$flying"
  echo 4 > "$stand_in/launch-stalls"
  echo 60 > "$stand_in/linger-stalls"
  launch_limit=2
  take killed-late 5 0 > "$stand_in/out"
  launch_limit=9
  check "run: one killed just after its launch was given up on fails, though that goes on" "$(went)" is "1 1 2"
}

# Runs that stop on an error, or show or leave the wrong thing, never taken again.
wrongs() {
  launching 'echo "ERROR: no Metal device"; echo "presented: the first frame"; exec -a "$0" sleep 600' "$flying"
  echo 9 > "$stand_in/io-stalls"
  take error-in-slow-shot 4 1 > "$stand_in/out"
  check "run: an app that stopped on an error fails at once, however slow its screenshot" "$(went)" is "1 1 1"

  launching "$flying" "$flying"
  echo blank > "$stand_in/shown"
  take blank 5 1 > "$stand_in/out"
  check "run: a blank screen fails at once" "$(went) $([[ -f $out/blank.png ]] && echo kept)" is "1 1 1 "

  launching "$flying" "$flying"
  echo blank > "$stand_in/shown"
  printf '%s\n' 1.5 2.5 4.5 > "$stand_in/spawn-stalls"
  trying "1 2 4" take blank-and-lost-list 9 1 > "$stand_in/out"
  check "run: so does one whose simulator never says if the app still ran" "$(went)" is "1 1 1"

  launching 'echo "presented: the first frame"'
  echo earlier > "$documents/unmade.png"
  take unmade 5 0 --capture=unmade.png > "$stand_in/out"
  fetch unmade unmade.png unmade.png >> "$stand_in/out"
  check "fetch: a picture the run didn't make fails, an earlier one not taken for it" "$(went) $([[ -f $out/unmade.png ]] && echo kept)" is "1 1 1 "
  check "fetch: and says so" "$(cat "$stand_in/out")" has "::error::unmade left no unmade.png"

  fresh
  echo 'screen: the outer one' > "$out/screens-take1.log"
  echo 'no screen yet' > "$out/screens-take2.log"
  printf '%s\n' 'screen: the outer one' 'screen: the inner one' > "$out/screens.log"
  touch "$out/screens.png"
  on_screen screens 'the outer one' > /dev/null
  check "on_screen: a run whose last take was on another screen fails" "$failed $([[ -f $out/screens.png ]] && echo kept)" is "1 "
  failed=0
  on_screen screens 'the inner one' > "$stand_in/out"
  check "on_screen: so does one whose earlier take was, however slow the simulator was then" "$failed $(cat "$stand_in/out")" has "1 ::error::screens was not on the screen it was for, as screens-take1.log says"
  failed=0
  echo 'screen: the inner one' > "$out/screens-take1.log"
  on_screen screens 'the inner one' > /dev/null
  check "on_screen: one whose takes all were on its screen passes" "$failed" is 0
  echo 'presented: the first frame' > "$out/screens-take1.log"
  on_screen screens 'the inner one' > /dev/null
  check "on_screen: one whose earlier take was shown, but named no screen, fails" "$failed" is 1
  failed=0
  printf 'session sending: an-earlier failed, status presented: the first frame\n503\n' > "$out/screens-take1.log"
  on_screen screens 'the inner one' > /dev/null
  check "on_screen: so does one that said so amid what another thread says" "$failed" is 1
  failed=0
  : > "$out/screens-take1.log"
  on_screen screens 'the inner one' > /dev/null
  check "on_screen: one whose earlier take was never shown doesn't" "$failed" is 0
  echo 'presented: the first frame' > "$out/unnamed.log"
  on_screen unnamed 'the inner one' > /dev/null
  check "on_screen: one whose log names no screen fails" "$failed" is 1

  fresh
  unrecorded silent > /dev/null
  check "unrecorded: a run without a session passes" "$failed" is 0
  touch "$out/telemetry/silent-2.log" "$out/telemetry/silent-2-take1.log"
  unrecorded silent > /dev/null
  check "unrecorded: so does one beside another's sessions" "$failed" is 0
  touch "$out/telemetry/silent-take1.log"
  unrecorded silent > "$stand_in/out"
  check "unrecorded: one whose earlier take recorded one fails" "$failed $(cat "$stand_in/out")" is "1 ::error::silent recorded a session with --telemetry=off, kept as silent-take1.log"
  failed=0
  rm "$out/telemetry/silent-take1.log"
  touch "$out/telemetry/silent.log"
  unrecorded silent > "$stand_in/out"
  check "unrecorded: so does one whose last take did" "$failed $(cat "$stand_in/out")" is "1 ::error::silent recorded a session with --telemetry=off, kept as silent.log"
}

# What an earlier run left, and what can't be removed or kept.
leftovers() {
  launching 'echo "presented: the first frame"; exit'
  echo old > "$documents/flight.log"
  take stale-flight 5 0 --frame-times=flight.log > "$stand_in/out"
  fetch stale-flight flight.log flight.log >> "$stand_in/out"
  check "run: frame times that an earlier run left don't pass for its own" "$(went)" is "1 1 1"

  launching 'echo "presented: the first frame"; exit'
  echo old > "$documents/flight.log"
  chmod a-w "$documents"
  take unremoved-flight 5 0 --frame-times=flight.log > "$stand_in/out" 2>&1
  chmod u+w "$documents"
  check "run: one whose earlier frame times can't be removed fails" "$(calls launch) $failed" is "1 1"
  check "run: and says so" "$(cat "$stand_in/out")" has "::error::unremoved-flight: an earlier flight.log could not be removed"

  launching 'echo "presented: the first frame"; exit'
  echo "3.000 end" > "$documents/telemetry/session-0.log"
  chmod a-w "$documents/telemetry"
  take unremoved-session 5 0 > "$stand_in/out" 2>&1
  chmod u+w "$documents/telemetry"
  check "run: so does one before which a session can't be removed" \
    "$failed $(grep -c '::error::unremoved-session: an earlier session could not be removed' "$stand_in/out")" is "1 1"
  rm -f "$documents/telemetry/session-0.log"

  launching 'echo "presented: the first frame"; echo "3.000 end" > "$documents/telemetry/session-1.log"'
  chmod a-w "$out/telemetry"
  take unkept-session 5 0 > "$stand_in/out" 2>&1
  chmod u+w "$out/telemetry"
  check "run: and one whose session can't be kept" "$(went)" is "1 1 1"
}

# Runs whose picture is no good, never taken again, and which don't keep it.
pictures() {
  # Whether the run NAME kept its picture.
  kept() {
    [[ -f $out/$1.png ]] && echo kept || echo none
  }

  launching "$flying" "$flying"
  echo 1 > "$stand_in/io-failures"
  take failed-shot 5 1 > "$stand_in/out"
  check "run: a screenshot that fails, though in its time, fails at once" "$(went) $(kept failed-shot)" is "1 1 1 none"

  launching "$flying" "$flying"
  echo unmeasured > "$stand_in/shown"
  take unmeasured 5 1 > "$stand_in/out"
  check "run: so does one that can't be measured" "$(went) $(kept unmeasured)" is "1 1 1 none"

  launching "$flying" "$flying"
  echo unturned > "$stand_in/shown"
  take unturned 5 1 > "$stand_in/out"
  check "run: and one that can't be turned" "$(went) $(kept unturned)" is "1 1 1 none"

  launching "$flying"
  echo portrait > "$stand_in/shown"
  take portrait 5 1 > "$stand_in/out"
  check "run: one that can be is turned, and kept" "$(went) $(cat "$out/portrait.png")" is "1 0 0 turned"

  launching 'echo "ERROR: no Metal device"; echo "presented: the first frame"; exec -a "$0" sleep 600' "$flying"
  take error-shot 5 1 > "$stand_in/out"
  check "run: and one taken well of an app that stopped on an error" "$(went) $(kept error-shot)" is "1 1 1 none"

  launching "echo 'presented: the first frame'; $crashes; exec -a \"\$0\" sleep 600" "$flying"
  take crash-shot 5 1 > "$stand_in/out"
  check "run: and one taken well of an app that crashed" "$(went) $(kept crash-shot)" is "1 1 1 none"
}

# What the launch ends with, where it isn't 0.
statuses() {
  launching "$flying" "$flying"
  echo 1 > "$stand_in/launch-failures"
  take failed-launch 5 0 > "$stand_in/out"
  check "run: a launch that fails at once fails, and isn't taken again" "$(calls launch) $failed" is "1 1"
  check "run: and says with what" "$(cat "$stand_in/out")" has "::error::failed-launch ended with 1, "

  launching 'echo "presented: the first frame"; echo "3.000 end" > "$documents/telemetry/session-1.log"' "$flying"
  echo 1 > "$stand_in/launch-ends"
  take failed-end 5 0 > "$stand_in/out"
  check "run: so does one that fails as an app that seemed to end well does" "$(went)" is "1 1 1"

  launching "$flying"
  echo 1 > "$stand_in/launch-ends"
  take ended-here 5 1 > "$stand_in/out"
  check "run: what it ends with is no matter where the app was ended here" "$(went)" is "1 0 0"

  launching "echo 'presented: the first frame'; $crashes"
  echo 1 > "$stand_in/launch-ends"
  crashing=1
  take meant-crash-failing 5 0 > "$stand_in/out"
  crashing=0
  check "run: nor where the app was meant to crash" "$(went)" is "1 0 0"
}

# Taking runs again, and the slow steps.
takes() {
  # The runs take takes from here on: as run, but each only logs which take of the run it is, and records a session; is
  # late as STAND_IN/late says for each, a line each, then not, and takes the seconds STAND_IN/durations says, or none:
  # the stand-in's own work can take a second more, as a second ticks over.
  run() {
    echo run >> "$stand_in/calls"
    echo "$*" >> "$stand_in/run-options"
    echo "take $(calls run) of $1" > "$out/$1.log"
    late=$(sed -n "$(calls run)p" "$stand_in/late" 2> /dev/null)
    late=${late:-0}
    lost_to="its slow step"
    # 1 is a screenshot that timed out, with its error and a session; 2 an app not seen up in time, with neither.
    [[ $late != 2 ]] && { echo "session of take $(calls run)" > "$out/telemetry/$1.log"; } 2> /dev/null
    [[ $late == 1 ]] && { echo "error of take $(calls run)" > "$out/$1.err"; } 2> /dev/null
    [[ $late == 2 ]] && late=1
    local duration
    duration=$(sed -n "$(calls run)p" "$stand_in/durations" 2> /dev/null)
    SECONDS=$(( SECONDS + ${duration:-0} ))
    ran=${duration:-0}
  }

  fresh
  lost_left=1200
  echo 100 > "$stand_in/durations"
  take quick-still 300 13 --seconds=360 > "$stand_in/out"
  check "take: a run the simulator was quick enough for is taken once, and nothing fails" "$(calls run) $failed" is "1 0"
  check "take: it is run as asked" "$(cat "$stand_in/run-options")" is "quick-still 300 13 --seconds=360"
  check "take: no time is spent on lost takes" "$lost_left" is 1200

  fresh
  lost_left=1200
  echo 1 > "$stand_in/late"
  printf '%s\n' 250 40 > "$stand_in/durations"
  take slow-still 300 13 --seconds=360 --show-more > "$stand_in/out"
  check "take: a run the simulator was too slow for is taken again, and nothing fails" "$(calls run) $failed" is "2 0"
  check "take: it is taken again as asked" "$(cat "$stand_in/run-options")" is \
    $'slow-still 300 13 --seconds=360 --show-more\nslow-still 300 13 --seconds=360 --show-more'
  check "take: its first take's log is kept" "$(cat "$out/slow-still-take1.log")" is "take 1 of slow-still"
  check "take: the second take's log is the run's" "$(cat "$out/slow-still.log")" is "take 2 of slow-still"
  check "take: the first take's screenshot error is kept beside its log, not left as the run's" \
    "$(cat "$out/slow-still-take1.err") / $([[ -f $out/slow-still.err ]] && echo left)" is "error of take 1 / "
  check "take: and its session, the second take's being the run's" \
    "$(cat "$out/telemetry/slow-still-take1.log") / $(cat "$out/telemetry/slow-still.log")" is "session of take 1 / session of take 2"
  check "take: taking it again is warned of" "$(cat "$stand_in/out")" has "::warning::slow-still is taken again"
  check "take: and is a slow step" "$slow" has "slow-still: taken again, take 1 lost to its slow step"
  check "take: the time the lost take and the one after it took is spent of the time left for that" \
    "$(( lost_left >= 908 && lost_left <= 910 ))" is 1

  fresh
  lost_left=1200
  echo 2 > "$stand_in/late"
  take unseen-still 300 13 > "$stand_in/out"
  check "take: a run whose app wasn't seen up in time, with no screenshot error or session, is taken again" "$(calls run) $failed" is "2 0"

  fresh
  lost_left=1200
  echo 1 > "$stand_in/late"
  touch "$out/telemetry/unkept-session.log"
  chmod a-w "$out/telemetry"
  take unkept-session 300 13 > "$stand_in/out" 2>&1
  chmod u+w "$out/telemetry"
  check "take: a run whose session can't be kept isn't taken again, and fails" "$(calls run) $failed" is "1 1"
  check "take: and says so" "$(cat "$stand_in/out")" has "could not be kept to take it again"

  fresh
  lost_left=1200
  printf '%s\n' 1 1 1 > "$stand_in/late"
  take stuck-still 200 13 > "$stand_in/out"
  check "take: a run the simulator was too slow for in each of its takes fails" "$(calls run) $failed" is "3 1"
  check "take: and says so" "$(cat "$stand_in/out")" has "::error::stuck-still was lost in each of its 3 takes, the last to its slow step"
  check "take: each time it is taken again is warned of" "$(grep -c '::warning::stuck-still is taken again' "$stand_in/out")" is 2
  check "take: and is a slow step" "$slow" is $'stuck-still: taken again, take 1 lost to its slow step\nstuck-still: taken again, take 2 lost to its slow step\n'
  check "take: each take's log is kept" "$(cat "$out/stuck-still-take1.log") / $(cat "$out/stuck-still-take2.log")" is \
    "take 1 of stuck-still / take 2 of stuck-still"

  fresh
  lost_left=300
  echo 1 > "$stand_in/late"
  printf '%s\n' 290 40 > "$stand_in/durations"
  take just-in-time-still 300 13 > /dev/null
  check "take: a run lost with some time left is taken again" "$(calls run) $failed" is "2 0"
  take next-still 300 13 > /dev/null
  check "take: once a retake that passed used up the time, the next run is still begun" "$(calls run) $failed" is "3 0"

  fresh
  lost_left=200
  echo 1 > "$stand_in/late"
  echo 200 > "$stand_in/durations"
  take late-still 300 13 > "$stand_in/out"
  check "take: a run with no time left to take it again fails, not taken again" "$(calls run) $failed" is "1 1"
  check "take: and says so" "$(cat "$stand_in/out")" has "no time is left to take it again"
  failed=0
  take next-still 300 13 > "$stand_in/out"
  check "take: once a run has failed for want of time, no more are begun, and each fails, and says so" \
    "$(calls run) $failed $(cat "$stand_in/out")" is "1 1 ::error::next-still is not run: lost takes have used up their time"
  check "fetch: what it left none of is told of without another run's time" "$(fetch next-still flight.log flight.log)" is \
    "::error::next-still left no flight.log"
  out_of_time=0
  check "take: its log stays the run's" "$(cat "$out/late-still.log")" is "take 1 of late-still"

  fresh
  lost_left=1200
  echo 1 > "$stand_in/late"
  chmod a-w "$out"
  take unkept-still 300 13 > "$stand_in/out" 2>&1
  chmod u+w "$out"
  check "take: a run whose log can't be kept isn't taken again, and fails" "$(calls run) $failed" is "1 1"
  check "take: and says so" "$(cat "$stand_in/out")" has "could not be kept to take it again"

  fresh
  lost_left=400
  printf '%s\n' 1 1 1 > "$stand_in/late"
  printf '%s\n' 100 450 > "$stand_in/durations"
  take overrun-still 300 13 > "$stand_in/out"
  check "take: a second lost take that overran leaves no time for a third, which fails" "$(calls run) $failed" is "2 1"
  check "take: the overrun is spent" "$(( lost_left <= -150 && lost_left >= -153 ))" is 1

  fresh
  took "a quick step" 3 10
  took "a slow step" 12 10
  check "slow_steps: a slow step is listed, a quick one not" "$(slow_steps)" is $'Slow steps:\n  a slow step: 12 s'
  slow=
  check "slow_steps: none, when none were slow" "$(slow_steps)" is "Slow steps: none"
}

# What a flight of the shaky hand logs for its stretches, near centre and then rolling into a bank: measured, as
# FLOWN says, or raw, or paused, or not measured for the reason given, or nothing if that is empty.
of_stretch() {
  case $2 in
    measured) echo "shaky hand, $1, $flown: stick sd 91 126 of 32767" ;;
    raw) echo "shaky hand, $1, raw: stick sd 473 667 of 32767" ;;
    paused) echo "shaky hand, $1: a pause, or time out of flight, fell in it, so it isn't measured" ;;
    ?*) echo "shaky hand, $1: $2, so it isn't measured" ;;
  esac
}
# The next flight's log and session: its stretches as of_stretch has them, then what its session says after its first
# context, up to its end, if ENDS is not empty; and the last second it logged of its flight, 41 if LAST isn't given.
flights=0
flight() {
  local near=$1 bank=$2 more=${3:-} ends=${4-"42.510 end"} last=${5-41}
  (( flights += 1 ))
  { echo "presented: the first frame"; of_stretch 'near centre' "$near"; of_stretch 'rolling into a bank' "$bank"
    echo "tilt at 7 s: stick +0 +0 of 32767"; [[ -z $last ]] || echo "tilt at $last s: stick +0 +0 of 32767"; } > "$stand_in/flight-$flights.log"
  printf '%s\n' "0.046 app state=foreground" "0.717 context $in_flight" "0.717 flight $in_air" ${more:+"$more"} ${ends:+"$ends"} > "$stand_in/flight-$flights.session"
}
in_flight="scene=white_sands:flying:cockpit:gpu page=flight kind=free_flight world=white_sands aircraft=standard player=flying remote=0 view=cockpit paused=0 renderer=gpu drawing=gpu"
in_air="speed=136 alt=968 heading=316 pitch=-4.1 roll=0.0 throttle=160 flaps=0 ground=0 stalled=0 autopilot=0"
# Flies the flights made since the last, as the takes of the shaky hand's flight FLOWN.
flying_shaky() {
  local number scripts=()
  for (( number = 1; number <= flights; ++number )); do
    scripts+=("cat \"\$STAND_IN/flight-$number.log\"; cp \"\$STAND_IN/flight-$number.session\" \"\$documents/telemetry/session-1.log\"")
  done
  rm -f "$out/shaky-$flown"* "$out/telemetry/shaky-$flown"*
  launching "${scripts[@]}"
  flights=0
}

# That the next flight, as flight takes it after DESCRIPTION, fails at once, though the one after would be measured.
at_once() {
  local description=$1
  shift
  flight "$@"
  flight measured measured
  flying_shaky
  fly_shaky steadied > "$stand_in/out"
  check "shaky: $description fails at once" "$(calls launch) $failed" is "1 1"
}

# The shaky hand's flight taken again where a pause kept it from being measured.
pauses() {
  local flown stretch near bank options
  check "shaky: its stretches are the app's" \
    "$(grep 'shaky_windows\[\]' "$(dirname "$0")/src/made_up_tilt.h" | grep -o '"[^"]*"' | tr '\n' ,)" is '"near centre","rolling into a bank",'
  check "shaky: and so are its words for a pause" "$(cat "$(dirname "$0")/src/touch_game.cpp")" has \
    '"shaky hand, " << window.name << ": a pause, or time out of flight, fell in it'
  for flown in raw steadied; do
    options="--telemetry=on --theatre=white_sands --renderer=gpu --simulate-tilt=shaky"
    [[ $flown == raw ]] && options+=" --raw-tilt"
    flight measured measured
    flying_shaky
    fly_shaky "$flown" > "$stand_in/out"
    check "shaky, $flown: a flight measured whole is flown once, and nothing fails" "$(went)" is "1 0 0"
    check "shaky, $flown: it is flown as asked" "$(commands)" is \
      "launch --console-pty --terminate-running-process $device com.example.app $options --seconds=42 --no-sound --no-music"

    while IFS=: read -r -u 4 stretch near bank; do
      flight "$near" "$bank"
      flight measured measured
      flying_shaky
      fly_shaky "$flown" > "$stand_in/out"
      check "shaky, $flown: one paused $stretch is flown again, and nothing fails" "$(went)" is "2 0 0"
      check "shaky, $flown: which is warned of, with why" "$(cat "$stand_in/out")" has \
        "::warning::shaky-$flown is taken again: take 1, logged as shaky-$flown-take1.log, was lost to a pause in its flight $stretch"
      check "shaky, $flown: the paused take's log and session are kept" \
        "$(cmp "$stand_in/flight-1.log" "$out/shaky-$flown-take1.log" 2>&1)$(cmp "$stand_in/flight-1.session" "$out/telemetry/shaky-$flown-take1.log" 2>&1)" is ""
    done 4<<< $'near centre:paused:measured\nrolling into a bank:measured:paused'
  done

  flown=steadied
  flight paused paused
  flight measured measured
  flying_shaky
  fly_shaky steadied > "$stand_in/out"
  check "shaky: one paused in both is flown again" "$(went)" is "2 0 0"
  check "shaky: and both are named" "$(cat "$stand_in/out")" has "was lost to a pause in its flight near centre and rolling into a bank"

  flight paused measured "" "" 40
  flight measured measured
  flying_shaky
  printf '%s\n' "3.000 context $in_flight" "3.000 flight $in_air" "45.100 end" > "$stand_in/flight-1.session"
  fly_shaky steadied > "$stand_in/out"
  check "shaky: one paused whose first frame was slow is flown again" "$(went)" is "2 0 0"

  flight paused measured
  flight measured paused
  flight paused measured
  flight measured measured
  flying_shaky
  fly_shaky steadied > "$stand_in/out"
  check "shaky: one paused in each of its three takes fails, and isn't flown a fourth time" "$(calls launch) $failed" is "3 1"
  check "shaky: and says so" "$(cat "$stand_in/out")" has "::error::shaky-steadied was lost in each of its 3 takes, the last to a pause"
  check "shaky: and what it didn't measure" "$(cat "$stand_in/out")" has "::error::shaky-steadied measured no flight near centre"

  flight measured measured
  flight paused measured
  flight measured paused
  flight measured measured
  flying_shaky
  echo 60 > "$stand_in/launch-stalls"
  launch_limit=2
  fly_shaky steadied > "$stand_in/out" 2>&1
  launch_limit=9
  check "shaky: a launch that never began the app counts among the three takes" "$(calls launch) $failed" is "3 1"

  flight paused measured
  flight measured measured
  flying_shaky
  lost_left=0
  fly_shaky steadied > "$stand_in/out"
  check "shaky: one paused with no time left for lost takes fails, and isn't flown again" "$(calls launch) $failed" is "1 1"
  check "shaky: and says so" "$(cat "$stand_in/out")" has "was lost to a pause in its flight near centre, and no time is left to take it again"
  out_of_time=0

  flight paused measured
  flight measured measured
  flying_shaky
  failed=1
  fly_shaky steadied > "$stand_in/out"
  check "shaky: a run that failed before it doesn't keep it from being flown again, and still counts" "$(calls launch) $failed" is "2 1"
}

# The shaky hand's flight not measured, or paused, in ways that aren't the simulator's: each fails at once.
unmeasured() {
  local flown=steadied wrong
  at_once "one that left the flight for the menus" paused measured "9.000 context scene=menu:menu page=menu player=flying remote=0 view=cockpit paused=0 renderer=gpu drawing=gpu"
  at_once "one whose player left the aircraft" paused measured "9.000 context ${in_flight/player=flying/player=on_foot}"
  at_once "one whose game was paused" paused measured "9.000 context ${in_flight/paused=0/paused=1}"
  at_once "one whose view changed" paused measured "9.000 context ${in_flight/view=cockpit/view=chase}"
  at_once "one whose aircraft came down" "the aircraft came down in it" measured
  at_once "one paused that also came down" paused "the aircraft came down in it"
  at_once "one that came down in the stretch it was paused in" paused measured "9.000 flight ${in_air/alt=968/alt=12}"
  at_once "one that touched down between two seconds" paused measured "9.500 event name=touchdown speed=136"
  at_once "one whose app was left for long, with no session after" paused measured "20.000 left part=1"
  at_once "one whose recording was turned off" paused measured "20.000 telemetry state=off"
  at_once "one that may have dipped too low between two" paused measured "9.000 flight ${in_air/alt=968/alt=655}"
  at_once "one on the ground in it" paused measured "9.000 flight ${in_air/ground=0/ground=1}"
  at_once "one with too few frames" measured "too few frames"
  at_once "one that says nothing of a stretch" measured ""
  at_once "one steadied that was measured raw" measured raw
  at_once "one paused that says nothing of the other stretch" paused ""
  at_once "one paused that crashed" paused measured "" "42.000 crash signal=SIGSEGV"
  at_once "one paused that didn't close its session" paused measured "" ""
  at_once "one paused that ended early" paused measured "" "31.000 end" 30
  at_once "one paused that ended early, but took until later to close its session" paused measured "" "42.510 end" 39
  at_once "one paused that says no more of its flight after 7 s" paused measured "" "42.510 end" ""

  # In the wrong context from its first frame to its last.
  for wrong in "${in_flight/player=flying/player=on_foot}" "${in_flight/page=flight/page=menu}" "${in_flight/paused=0/paused=1}" \
      "${in_flight/drawing=gpu/drawing=cpu}"; do
    in_flight=$wrong at_once "one in the wrong context throughout, ${wrong#scene=* }," paused measured
  done

  flight paused measured
  flight measured measured
  flying_shaky
  printf '%s\n' "0.717 flight $in_air" "42.510 end" > "$stand_in/flight-1.session"
  fly_shaky steadied > "$stand_in/out"
  check "shaky: one whose session doesn't say where it was fails at once" "$(calls launch) $failed" is "1 1"

  flight paused measured
  flight measured measured
  flying_shaky
  printf '%s\n' "0.717 context $in_flight" "42.510 end" > "$stand_in/flight-1.session"
  fly_shaky steadied > "$stand_in/out"
  check "shaky: nor does one whose session doesn't say how high it was pass for one" "$(calls launch) $failed" is "1 1"

  # The app begins another session once back from a long absence: the last, which is kept, says nothing of the menu.
  flight paused measured "9.000 context ${in_flight/page=flight/page=menu}" "20.000 left part=1"
  flight paused measured
  flight measured measured
  flying_shaky
  launching "cat \"\$STAND_IN/flight-1.log\"; for part in 1 2; do cp \"\$STAND_IN/flight-\$part.session\" \"\$documents/telemetry/session-\$part.log\"; done" \
    "cat \"\$STAND_IN/flight-3.log\"; cp \"\$STAND_IN/flight-3.session\" \"\$documents/telemetry/session-1.log\""
  fly_shaky steadied > "$stand_in/out"
  check "shaky: one paused that recorded a second session fails at once" "$(calls launch) $failed" is "1 1"

  flight paused measured
  flight measured measured
  flying_shaky
  echo "ERROR: something" >> "$stand_in/flight-1.log"
  fly_shaky steadied > "$stand_in/out"
  check "shaky: one paused that stopped on an error fails at once" "$(calls launch) $failed" is "1 1"

  flight paused paused
  flight measured measured
  flying_shaky
  take another 5 0 > "$stand_in/out"
  check "shaky: no other run is taken again for such a line" "$(went)" is "1 0 0"
}

# simulator-send.sh's step that leaves the app while the receiver fails, its own lines, with a made-up app and receiver.
unanswered() {
  local send step
  send=$(dirname "$0")/simulator-send.sh
  eval "$(sed -n '/^complain() {$/,/^}$/p; /^expect() {$/,/^}$/p; /^await() {$/,/^}$/p' "$send")"
  step=$(sed -n '/^start left-failing$/,/^expect /p' "$send")
  work=$stand_in/work
  mkdir "$work"
  sleep() { :; }
  start() { echo left > "$work/newest"; }
  go_home() { :; }
  quit() { :; }
  newest() { cat "$work/newest"; }
  play() {
    echo next > "$work/newest"
    printf '%s' "$next" >> "$out/requests.txt"
  }
  # The step, where the app says SAID of its try, the receiver was sent HAD by then, and NEXT at the app's next start, each
  # request a line; then whether it failed, and its warnings.
  leaving() {
    local said=$1 had=$2 next=$3
    printf 'presented: the first frame\r\n%s\r\n' "$said" > "$out/left-failing.log"
    printf '%s' "$had" > "$out/requests.txt"
    touch "$work/failing"
    expected=
    failed=0
    eval "$step" > "$stand_in/out"
    ended="$failed $(grep -c '^::warning::' "$stand_in/out")"
  }
  local no_answer='session sending: left failed, status 0, NSURLErrorDomain -999, given up as its background time ran out'
  local failing='session sending: left failed, status 503' once=$'left 200\nnext 200\n'

  leaving "$failing" $'left 503\n' "$once"
  check "left-failing: a try the receiver failed, sent at the next start, passes" "$ended" is "0 0"
  leaving "$no_answer" "" "$once"
  check "left-failing: so does one that got no answer, and never reached the receiver, with a warning" "$ended" is "0 1"
  check "left-failing: which has the app's own words" "$(cat "$stand_in/out")" is \
    "::warning::Sending sessions: the try from the background got no answer: $no_answer"
  leaving "" "" "$once"
  check "left-failing: a session never tried fails" "$ended" is "1 0"
  leaving "session sending: left failed, status 500" $'left 500\n' "$once"
  check "left-failing: so does one answered with another status" "$ended" is "1 0"
  leaving "session sending: left sent, status 200" $'left 200\n' $'next 200\n'
  check "left-failing: and one the receiver took" "$ended" is "1 0"
  leaving "$no_answer" $'left 503\n' "$once"
  check "left-failing: and one the app had no answer to, though the receiver gave it" "$ended" is "1 1"
  leaving "$no_answer" $'left 200\n' "$once"
  check "left-failing: and one the receiver took unknown to the app, so sent twice" "$ended" is "1 1"
  leaving "$failing" "" "$once"
  check "left-failing: and one the app says was answered, though the receiver had nothing" "$ended" is "1 0"
  leaving "$no_answer" "" $'next 200\n'
  check "left-failing: and one with no answer, then lost" "$ended" is "1 1"
  leaving "$no_answer" "" $'left 200\n'"$once"
  check "left-failing: and one with no answer, then sent twice" "$ended" is "1 1"
  leaving "$failing" $'left 503\n' $'left 200\n'"$once"
  check "left-failing: and one the receiver failed, then sent twice" "$ended" is "1 0"

  failed=0
  await left-failing left 200 > "$stand_in/out"
  check "await: a try that failed is no 200, which the other steps wait for" "$failed" is 1
  leaving "$no_answer" "" "$once"
  failed=0
  await left-failing left 200 > "$stand_in/out"
  check "await: nor is one with no answer" "$failed" is 1
  # Its two ways to run the app, where that says at the same moment that it shows its first frame and that a try failed.
  eval "$(sed -n '/^play() {$/,/^}$/p; /^start() {$/,/^}$/p' "$send")"
  within() { printf 'session sending: left failed, status presented: the first frame\n503\n'; }
  took() { :; }
  failed=0
  play again 8 > "$stand_in/out"
  start left >> "$stand_in/out"
  check "simulator-send.sh: a first frame told amid what another thread says is seen" "$failed $(grep -c 'never showed' "$stand_in/out")" is "0 0"
  check "simulator-send.sh: only the step with the receiver failing takes a try with no answer" "$(grep -c '^ *await .*|0' "$send")" is 1
}

# What the app shows over the game is put together with every frame of it, so nothing there may need a picture of its own for
# that: five labels clipped to their rounded corners made a frame wait 8 ms longer for the GPU.
views() {
  local costly='clipsToBounds|masksToBounds|maskView|\.mask\b|shadow(Opacity|Path|Radius)|UIVisualEffect|UIBlurEffect'
  check "views: a view that clips is found" "$(grep -cE "$costly" <<< '  count.clipsToBounds = YES;')" is 1
  check "views: none of the app's clips, or has a mask, a shadow or a blur" "$(grep -nE "$costly" "$(dirname "$0")"/src/*.mm)" is ""
}

# Where touches at places given to devicehubctl, for a screenshot WIDTH by HEIGHT, come out on the menu of the screen in
# LINE: units across of its 640, and the percentage of the way down, of each. devicehubctl's part is its quarterTurns and
# touchPoints, at the commit ios.yml names, with no turn of its own recorded; then the glass, as the iPhone stands in
# portrait, is seen by an app held landscape right or left.
comes_out='
import re, sys
line, width, height = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
across, down, top, left, bottom, right = map(float, re.match(r"screen: (\d+)x(\d+) points .*? insets top (\d+) left (\d+) bottom (\d+) right (\d+)", line).groups())
places = list(map(float, sys.argv[4:]))
column = 1.3 * min(max((down - top - bottom) / 6, 44), 76)
left, right = left + column, right + column
scale = min((across - left - right) / 640, (down - top - bottom) / 400)
for x, y in zip(places[::2], places[1::2]):
    for turn in range(1 if width > height else 0):
        x, y = y, 1 - x
    x, y = (y, 1 - x) if "landscape right" in line else (1 - y, x)
    print(round((x * across - left - (across - left - right - 640 * scale) / 2) / scale),
          round(100 * (y * down - top) / (down - top - bottom)), end=" ")
'

# Where a finger touches the menus: each way up of the iPhone, and each of the screenshots the simulator may save.
touches() {
  local held size places sent line
  # As the app logs it. The simulator of run 51970023917 saved 2622x1206 with it.
  local screen='screen: 874x402 points at 3x, safe area insets top 0 left 62 bottom 20 right 62, landscape right, size classes compact wide and compact high'
  places=$(python3 -I -c "$menu_places" "$screen")
  # shellcheck disable=SC2086
  check "touches: places sent as they show, on a landscape screenshot, come out half a turn off, as that run's did" \
    "$(python3 -I -c "$comes_out" "$screen" 2622 1206 $places)" is "480 20 480 20 480 65 "
  for held in right left; do
    line=${screen/landscape right/landscape $held}
    for size in '2622 1206' '1206 2622'; do
      # shellcheck disable=SC2086
      sent=$(python3 -I -c "$touch_places" "$line" $size $places)
      # shellcheck disable=SC2086
      check "touches: held landscape $held, with a screenshot of ${size/ /x}, Options is tapped, and dragged up" \
        "$(python3 -I -c "$comes_out" "$line" $size $sent)" is "160 85 160 85 160 40 "
    done
  done
  # shellcheck disable=SC2086
  python3 -I -c "$touch_places" "${screen/landscape right/portrait}" 1206 2622 $places > /dev/null 2>&1
  check "touches: an app that isn't held landscape is sent none" "$(( $? != 0 ))" is 1
  # shellcheck disable=SC2086
  python3 -I -c "$touch_places" "$screen" "" "" $places > /dev/null 2>&1
  check "touches: nor is one whose screenshot didn't come" "$(( $? != 0 ))" is 1
  python3 -I -c "$touch_places" "$screen" 2622 1206 > /dev/null 2>&1
  check "touches: nor is one whose menus have no known place" "$(( $? != 0 ))" is 1
  # Flight's controls, as the app logs them on that iPhone, in points: the rudder's middle and to its right, the guns' middle,
  # and up and down the throttle's track.
  local controls='flight controls: of 874x402 points, throttle 70.0 60.0 60.0 313.0, idle at 309.0, full 229.0 above, rudder 146.0 203.7 180.0 52.0, guns 712.0 180.7 92.0 92.0'
  check "touches: flight's controls are dragged and touched where the app says they are" \
    "$(python3 -I -c "$flight_places" "$controls" | awk '{for(i = 1; i <= NF; ++i) printf "%.0f ", $i * (i % 2 ? 874 : 402)}')" \
    is "236 230 299 230 758 227 100 194 100 265 100 309 100 172 "
  python3 -I -c "$flight_places" "$screen" > /dev/null 2>&1
  check "touches: and not at all by another line" "$(( $? != 0 ))" is 1
}

# A finger that goes from page to page, on a stand-in for the app that shows the next line of STAND_IN/pages at each touch,
# or, at an empty one, nothing new.
walks() {
  local DEVICEHUBCTL=devicehubctl name=walk said
  tap_waits=(0 1 3)
  cat > "$stand_in/bin/devicehubctl" << 'STAND_IN'
#!/usr/bin/env bash
echo "${*:2}" >> "$STAND_IN/touched"
line=$(sed -n "$(grep -c '' "$STAND_IN/touched")p" "$STAND_IN/pages")
[[ -z $line ]] || echo "to tap: on $line" >> "$STAND_IN/runs/walk.log"
STAND_IN
  chmod +x "$stand_in/bin/devicehubctl"
  # Walks through the steps after the pages that the touches bring, given as lines.
  walk() {
    printf '%s\n' "$1" > "$stand_in/pages"
    shift
    rm -f "$stand_in/touched" "$out/walk.touched" "$out/walk.over"
    printf '%s\n' 'screen: 874x402 points at 3x, landscape left, size' 'presented: the first frame' 'to tap: on flight of 874x402 points; MENU 844.0 30.0' > "$out/walk.log"
    said=$(finger_through "$name" "$@")
  }
  local paused='menu of 874x402 points; item 0 437.0 100.5; item 3 437.0 301.5; MENU 1.0 1.0' asked='quit_confirmation of 874x402 points; item 0 655.5 100.5'
  walk "$paused"$'\n'"$asked"$'\nmenu of 874x402 points' flight:MENU 'menu:item 3' 'quit_confirmation:item 0' menu:
  check "walks: each page's own is tapped where the app says it is" "$(cat "$stand_in/touched")" is "touch 0.9657 0.0746
touch 0.5000 0.7500
touch 0.7500 0.2500"
  check "walks: and the last reached is all it was to do" "$(ls "$out"/walk.touched; grep -c warning <<< "$said")" is "$out/walk.touched
0"
  walk $'\n'"$paused" flight:MENU menu:
  check "walks: a tap that did nothing is made again, and said" "$(grep -c '' "$stand_in/touched") $(ls "$out" | grep -c walk.touched) $said" \
    matches "^2 1 .*the tap on flight:MENU did nothing, and is made again"
  walk "" flight:MENU menu:
  check "walks: but twice at most, and the walk isn't done" "$(grep -c '' "$stand_in/touched") $(ls "$out" | grep -c walk.touched) $said" \
    matches "^3 0 .*menu: didn't show in 3 s: the app last had to tap: on flight of"
  walk $'radio of 874x402 points; NEXT 800.0 201.0\n'"$paused"$'\n'"$asked" flight:MENU 'menu:item 3' quit_confirmation:
  check "walks: a radio message that comes meanwhile is gone on from" "$(sed -n 2p "$stand_in/touched") $(ls "$out" | grep -c walk.touched)" is "touch 0.9153 0.5000 1"
  walk "$asked" flight:MENU 'menu:item 0' menu:
  check "walks: what another page has by the same name isn't tapped" "$(grep -c '' "$stand_in/touched") $(ls "$out" | grep -c walk.touched)" is "1 0"
  walk "$paused" flight:MENU 'menu:item 7' menu:
  check "walks: nor is anything for what the page lacks" "$(grep -c '' "$stand_in/touched") $(ls "$out" | grep -c walk.touched)" is "1 0"
  touch "$out/walk.over"
  said=$(finger_through "$name" 'menu:item 0' menu:)
  check "walks: once the run has ended, nothing more is" "$(grep -c '' "$stand_in/touched") $(ls "$out" | grep -c walk.touched)" is "1 0"
}

"$1"

pkill -P "$launched" 2> /dev/null
kill "$app" "$launched" 2> /dev/null
rm -rf "$stand_in"
exit "$problems"
