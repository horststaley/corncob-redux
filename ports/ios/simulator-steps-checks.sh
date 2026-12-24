#!/usr/bin/env bash
# Checks simulator-steps.sh's steps on a stand-in for simctl that stalls as each check says, as a slow simulator does:
# a check that times out is asked again rather than taken for the app's end, a stuck simulator is rebooted once, and the
# slow steps are listed. Needs only bash and perl.
#
#   ports/ios/simulator-steps-checks.sh
set -uo pipefail

source "$(dirname "$0")/simulator-steps.sh" || exit 1
defaults="${tries[*]} / $takes takes / $retakes_left s"               # As simulator-run.sh has them, checked below.
( within 1 sleep 3 ) 2> /dev/null
alarmed=$?                                                            # The real within, checked below.
tries=(1 2 4)                                                         # Short tries: 1.5 s outlasts the first.
stand_in=$(mktemp -d) || exit 1
mkdir "$stand_in/bin" || exit 1
# The stand-in: how long each call of a kind stalls, a line each, is in STAND_IN/KIND-stalls, then none. The app is a
# process of its own, and the run's launch another, which ends with it, as simctl's does, but can end before it, as when
# its alarm stops it; a file STAND_IN/unlisted makes launchd list no app however, and a status in STAND_IN/KIND-failures
# for a call of a kind, a line each, makes it fail with that status after its stall, doing nothing.
cat > "$stand_in/bin/xcrun" << 'STAND_IN'
#!/usr/bin/env bash
kind=$2
echo "$kind" >> "$STAND_IN/calls"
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
  shutdown)
    pkill -P "$launched"
    kill "$app" "$launched" 2> /dev/null
    exit 0
    ;;
esac
STAND_IN
chmod +x "$stand_in/bin/xcrun" || exit 1
export STAND_IN=$stand_in PATH="$stand_in/bin:$PATH"

device=11111111-2222-3333-4444-555555555555
bundle=com.example.app
# simulator-run.sh's use, which installs the app again, wiping what it kept: no step is to call it.
use() {
  echo use >> "$stand_in/calls"
}

problems=0
app=
# Says whether ACTUAL is EXPECTED, or with has, has it in it, for the check DESCRIPTION.
check() {
  local description=$1 actual=$2 how=$3 expected=$4
  if [[ $how == is && $actual == "$expected" || $how == has && $actual == *"$expected"* ]]; then
    echo "ok: $description"
  else
    echo "FAILED: $description"
    problems=1
  fi
}
# A fresh case: the app running, and its launch, as run's is, a shell with simctl's stand-in in it; nothing stalling,
# and nothing failed. The simulators rebooted are kept from case to case.
fresh() {
  pkill -P "$launched" 2> /dev/null
  kill "$app" "$launched" 2> /dev/null
  rm -f "$stand_in"/*-stalls "$stand_in"/*-failures "$stand_in/unlisted" "$stand_in/calls" "$stand_in/limits" \
    "$stand_in/late" "$stand_in/durations" "$stand_in/run-options"
  touch "$stand_in/calls"
  sleep 600 &
  app=$!
  within 600 sleep 600 > /dev/null 2>&1 &
  launched=$!
  echo "$app" > "$stand_in/app"
  echo "$launched" > "$stand_in/launched"
  failed=0
  slow=
}
# The app and its launch, both ended, as by the app ending by itself, after SECONDS.
briefly() {
  pkill -P "$launched" 2> /dev/null
  kill "$app" "$launched" 2> /dev/null
  sleep "$1" &
  app=$!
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
  perl -e 'alarm shift; exec @ARGV or exit 127' "$seconds" "$@"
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
# COMMAND with simulator-run.sh's own tries, for a check whose stand-in stalls as long as a slow simulator.
slowly() {
  local tries=(30 60 120)
  "$@"
}

check "the steps' own tries and time for retakes" "$defaults" is "30 60 120 / 3 takes / 600 s"
check "within: a command that outlasts its seconds is stopped with SIGALRM's 142" "$alarmed" is 142

fresh
running quick > /dev/null
check "running: an app launchd lists is running" "$?" is 0
check "running: launchd is asked once" "$(calls spawn)" is 1

fresh
echo 1.5 > "$stand_in/spawn-stalls"
running stalled > "$stand_in/out"
check "running: launchd answering only on the second try still finds the app running" "$?" is 0
check "running: launchd is asked twice" "$(calls spawn)" is 2
check "running: the stalled try is warned of" "$(cat "$stand_in/out")" has "gave no list of jobs (it ended with 142 after"
check "running: the stalled try is a slow step" "$slow" has "stalled: launchd gave no list of jobs"

fresh
printf '%s\n' 1.5 2.5 4.5 > "$stand_in/spawn-stalls"
running stuck > /dev/null
check "running: launchd never answering is unknown, not ended" "$?" is 2
check "running: launchd is asked three times" "$(calls spawn)" is 3

fresh
touch "$stand_in/unlisted"
running unlisted > /dev/null
check "running: an app launchd doesn't list has ended" "$?" is 1

fresh
printf '%s\n' 1.5 2.5 3 > "$stand_in/spawn-stalls"
briefly 2
running ended-since > /dev/null
check "running: an app launchd lists no more only after a timed-out try, its launch ended since, has ended" "$?" is 1

fresh
briefly 2
echo 6 > "$stand_in/spawn-stalls"
slowly running ended-during-slow-answer > /dev/null
check "running: an app launchd lists no more in a slow first answer, its launch ended since, has ended" "$? $(calls spawn)" is "1 1"

fresh
printf '%s\n' 1.5 > "$stand_in/spawn-stalls"
touch "$stand_in/unlisted"
running unlisted-late > /dev/null
check "running: an app launchd lists no more after a timed-out try, its launch still going, has ended" "$?" is 1

fresh
stop "$app" "$launched"
running gone > /dev/null
check "running: an app whose launch has ended has ended" "$?" is 1
check "running: launchd isn't asked then" "$(calls spawn)" is 0

fresh
end_app quick $(( SECONDS + 600 )) > /dev/null
check "end_app: an app simctl ends is ended here" "$?" is 0
check "end_app: simctl is asked once" "$(calls terminate)" is 1
check "end_app: nothing fails" "$failed" is 0

fresh
echo 1.5 > "$stand_in/terminate-stalls"
end_app stalled $(( SECONDS + 600 )) > "$stand_in/out"
check "end_app: simctl ending the app late is no failure" "$?" is 0
check "end_app: the stalled try is warned of" "$(cat "$stand_in/out")" has "did not end the app (it ended with 142 after"
check "end_app: nothing fails, though it stalled" "$failed" is 0
check "end_app: the simulator isn't rebooted" "$(calls shutdown)" is 0

fresh
stop "$app" "$launched"
end_app gone $(( SECONDS + 600 )) > /dev/null
check "end_app: an app whose launch had ended by itself is left, and how it ended counts" "$?" is 1
check "end_app: simctl isn't asked then" "$(calls terminate)" is 0

fresh
briefly 2
echo 3 > "$stand_in/terminate-failures"
end_app ending $(( SECONDS + 600 )) > /dev/null
check "end_app: an app whose launch ends soon after simctl finds nothing to end ended by itself, and how it ended counts" "$?" is 1
check "end_app: simctl is asked once then" "$(calls terminate)" is 1

fresh
briefly 2.5
echo 1.5 > "$stand_in/terminate-stalls"
printf '%s\n' "" 3 > "$stand_in/terminate-failures"
end_app ending-after-timeout $(( SECONDS + 600 )) > /dev/null
check "end_app: an app whose launch ends after a try timed out, then one failed, may have been ended here" "$? $(calls terminate)" is "0 2"

fresh
echo 1 > "$stand_in/terminate-failures"
end_app failing $(( SECONDS + 600 )) > "$stand_in/out"
check "end_app: simctl failing to end the app, which goes on, is tried again and ends it" "$? $(calls terminate)" is "0 2"
check "end_app: the failed try is warned of, with how long simctl took, not the wait" "$(grep -cE 'did not end the app \(it ended with 1 after [01] s of 1\)' "$stand_in/out")" is 1

fresh
echo 1 > "$stand_in/terminate-failures"
( sleep 0.5; pkill -P "$launched"; kill "$launched" ) > /dev/null 2>&1 &
end_app overstayed-while-waiting $(( SECONDS + 1 )) > /dev/null
check "end_app: a launch gone past its deadline while simctl's failure is waited out, no try timed out, ended by itself" "$?" is 1

fresh
stop "$app" "$launched"
end_app overstayed-ended "$SECONDS" > /dev/null
check "end_app: an app simctl finds gone, its launch gone by its deadline, ended by itself, its launch's alarm though it was" "$?" is 1

fresh
stop "$launched"
end_app overstayed "$SECONDS" > /dev/null
check "end_app: an app whose launch its alarm stopped is still ended, the launch's status saying how" "$?" is 2
check "end_app: simctl is asked to end it" "$(calls terminate)" is 1
( sleep 3; kill -9 "$app" ) > /dev/null 2>&1 &
wait "$app" 2> /dev/null
check "end_app: the app is ended by simctl's stand-in, not left running" "$?" is 143

fresh
polled=0
until child=$(pgrep -P "$launched") || (( polled >= 10 )); do
  sleep 0.5
  (( polled += 1 ))
done
printf '%s\n' 9 9 9 > "$stand_in/terminate-stalls"
end_app stuck $(( SECONDS + 600 )) > "$stand_in/out"
check "end_app: a stuck simulator's app goes unheeded" "$?" is 0
check "end_app: simctl is asked three times" "$(calls terminate)" is 3
check "end_app: a stuck simulator is shut down and booted again" "$(calls shutdown) $(calls boot) $(calls bootstatus)" is "1 1 1"
check "end_app: each step of the reboot is given its time" "$(grep -E ' (shutdown|boot|bootstatus)$' "$stand_in/limits" | tr '\n' ,)" is \
  "120 shutdown,120 boot,300 bootstatus,"
check "end_app: the app isn't installed again, which would wipe what it kept, such as the run's session" "$(calls use)" is 0
sleep 0.5
check "end_app: the run's launch is stopped" "$(kill -0 "$launched" 2> /dev/null && echo running)" is ""
check "end_app: and what it ran" "$([[ -n $child ]] && ! kill -0 "$child" 2> /dev/null && echo stopped)" is stopped
check "end_app: nothing fails on the first stuck simulator" "$failed" is 0
check "end_app: the reboot is a slow step" "$slow" has "stuck: the simulator rebooted as stuck"
check "end_app: the reboot is warned of" "$(cat "$stand_in/out")" has "could not be ended after its screenshot: its simulator is stuck, so it is to be rebooted"

fresh
printf '%s\n' 9 9 9 > "$stand_in/terminate-stalls"
late=1
end_app stuck-again $(( SECONDS + 600 )) > /dev/null
check "end_app: a simulator stuck again after its reboot fails" "$failed" is 1
check "end_app: and its run isn't taken again" "$late" is 0
check "end_app: it isn't rebooted again" "$(calls shutdown)" is 0

fresh
device=77777777-8888-9999-0000-111111111111
printf '%s\n' 9 9 9 > "$stand_in/terminate-stalls"
echo 1 > "$stand_in/shutdown-failures"
late=1
end_app stuck-for-good $(( SECONDS + 600 )) > "$stand_in/out"
check "end_app: a stuck simulator that doesn't shut down fails, and isn't booted" "$failed $(calls boot)" is "1 0"
check "end_app: and its run isn't taken again" "$late" is 0
check "end_app: the shutdown that failed is told of" "$(cat "$stand_in/out")" has "could not be shut down"
check "end_app: and listed as no reboot" "$slow" has "stuck-for-good: the simulator stuck, and not shut down to reboot it"
check "end_app: not as a reboot" "$slow" is "${slow/rebooted as stuck/}"

fresh
device=88888888-9999-0000-1111-222222222222
printf '%s\n' 9 9 9 > "$stand_in/terminate-stalls"
echo 4 > "$stand_in/bootstatus-failures"
late=1
end_app stuck-unbooted $(( SECONDS + 600 )) > "$stand_in/out"
check "end_app: a stuck simulator that doesn't boot again isn't taken again on" "$late" is 0
check "end_app: a stuck simulator that doesn't boot again fails" "$failed $(calls shutdown) $(calls boot)" is "1 1 1"
check "end_app: and is listed as not booted again" "$slow" has "stuck-unbooted: the simulator stuck, and not booted again"

fresh
device=99999999-0000-1111-2222-333333333333
printf '%s\n' 9 9 9 > "$stand_in/terminate-stalls"
echo 9 > "$stand_in/boot-stalls"
late=1
end_app stuck-boot-stalled $(( SECONDS + 600 )) > "$stand_in/out"
check "end_app: a stuck simulator that doesn't boot again in its time fails, not waited for, and isn't taken again on" \
  "$failed $late $(calls bootstatus)" is "1 0 0"
check "end_app: and says so" "$(cat "$stand_in/out")" has "could not be booted again"

fresh
device=66666666-7777-8888-9999-000000000000
stop "$launched"
printf '%s\n' 9 9 9 > "$stand_in/terminate-stalls"
late=1
end_app overstayed-stuck "$SECONDS" > /dev/null
check "end_app: a stuck simulator is rebooted though the launch's alarm stopped it, which its status says" "$? $(calls shutdown) $(calls bootstatus) $failed" is "2 1 1 0"
check "end_app: a run whose simulator was rebooted is still taken again" "$late" is 1

# The runs take takes: as simulator-run.sh's run, but each only logs which take of the run it is, and records a
# session; is late as
# STAND_IN/late says for each, a line each, then not, and takes the seconds STAND_IN/durations says, or none: the
# stand-in's own work can take a second more, as a second ticks over.
out=$stand_in/runs
mkdir -p "$out/telemetry" || exit 1
run() {
  echo run >> "$stand_in/calls"
  echo "$*" >> "$stand_in/run-options"
  echo "take $(calls run) of $1" > "$out/$1.log"
  late=$(sed -n "$(calls run)p" "$stand_in/late" 2> /dev/null)
  late=${late:-0}
  # 1 is a screenshot that timed out, with its error and a session; 2 an app not seen up in time, with neither.
  [[ $late != 2 ]] && { echo "session of take $(calls run)" > "$out/telemetry/$1.log"; } 2> /dev/null
  [[ $late == 1 ]] && { echo "error of take $(calls run)" > "$out/$1.err"; } 2> /dev/null
  [[ $late == 2 ]] && late=1
  local duration
  duration=$(sed -n "$(calls run)p" "$stand_in/durations" 2> /dev/null)
  SECONDS=$(( SECONDS + ${duration:-0} ))
}

fresh
retakes_left=600
take quick-still 300 13 --seconds=360 > "$stand_in/out"
check "take: a run the simulator was quick enough for is taken once, and nothing fails" "$(calls run) $failed" is "1 0"
check "take: it is run as asked" "$(cat "$stand_in/run-options")" is "quick-still 300 13 --seconds=360"
check "take: no time is spent on taking it again" "$retakes_left" is 600

fresh
retakes_left=600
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
check "take: and is a slow step" "$slow" has "slow-still: taken again, the simulator too slow for its still on take 1"
check "take: the time the second take took is spent of the time left for that, the first's not" \
  "$(( retakes_left == 560 || retakes_left == 559 ))" is 1

fresh
retakes_left=600
echo 2 > "$stand_in/late"
take unseen-still 300 13 > "$stand_in/out"
check "take: a run whose app wasn't seen up in time, with no screenshot error or session, is taken again" "$(calls run) $failed" is "2 0"

fresh
retakes_left=600
echo 1 > "$stand_in/late"
touch "$out/telemetry/unkept-session.log"
chmod a-w "$out/telemetry"
take unkept-session 300 13 > "$stand_in/out" 2>&1
chmod u+w "$out/telemetry"
check "take: a run whose session can't be kept isn't taken again, and fails" "$(calls run) $failed" is "1 1"
check "take: and says so" "$(cat "$stand_in/out")" has "could not be kept to take it again"

fresh
retakes_left=600
printf '%s\n' 1 1 1 > "$stand_in/late"
take stuck-still 200 13 > "$stand_in/out"
check "take: a run the simulator was too slow for in each of its takes fails" "$(calls run) $failed" is "3 1"
check "take: and says so" "$(cat "$stand_in/out")" has "::error::stuck-still had no still in its 3 takes"
check "take: each time it is taken again is warned of" "$(grep -c '::warning::stuck-still is taken again' "$stand_in/out")" is 2
check "take: and is a slow step" "$slow" is $'stuck-still: taken again, the simulator too slow for its still on take 1
stuck-still: taken again, the simulator too slow for its still on take 2\n'
check "take: each take's log is kept" "$(cat "$out/stuck-still-take1.log") / $(cat "$out/stuck-still-take2.log")" is \
  "take 1 of stuck-still / take 2 of stuck-still"

fresh
retakes_left=300
echo 1 > "$stand_in/late"
take just-in-time-still 300 13 > /dev/null
check "take: a run with just its limit left is taken again" "$(calls run) $failed" is "2 0"

fresh
retakes_left=200
echo 1 > "$stand_in/late"
take late-still 300 13 > "$stand_in/out"
check "take: a run with no time left to take it again fails, not taken again" "$(calls run) $failed" is "1 1"
check "take: and says so" "$(cat "$stand_in/out")" has "no time is left to take it again"
check "take: its log stays the run's" "$(cat "$out/late-still.log")" is "take 1 of late-still"

fresh
retakes_left=600
echo 1 > "$stand_in/late"
chmod a-w "$out"
take unkept-still 300 13 > "$stand_in/out" 2>&1
chmod u+w "$out"
check "take: a run whose log can't be kept isn't taken again, and fails" "$(calls run) $failed" is "1 1"
check "take: and says so" "$(cat "$stand_in/out")" has "could not be kept to take it again"

fresh
retakes_left=600
printf '%s\n' 1 1 1 > "$stand_in/late"
printf '%s\n' 0 450 > "$stand_in/durations"
take overrun-still 300 13 > "$stand_in/out"
check "take: a retake that overran leaves too little time for another, which fails" "$(calls run) $failed" is "2 1"
check "take: the overrun is spent" "$(( retakes_left == 150 || retakes_left == 149 ))" is 1

fresh
took "a quick step" 3 10
took "a slow step" 12 10
check "slow_steps: a slow step is listed, a quick one not" "$(slow_steps)" is $'Slow steps:\n  a slow step: 12 s'
slow=
check "slow_steps: none, when none were slow" "$(slow_steps)" is "Slow steps: none"

pkill -P "$launched" 2> /dev/null
kill "$app" "$launched" 2> /dev/null
rm -rf "$stand_in"
exit "$problems"
