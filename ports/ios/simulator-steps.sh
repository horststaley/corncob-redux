# The steps of simulator-run.sh that a slow simulator can stall, each timed: a check the simulator doesn't answer in time
# is asked again, with longer, before it counts as unanswered, and a simulator that never ends the app is rebooted. Steps
# that took long are kept for slow_steps, which lists them. Sourced by simulator-run.sh, and by
# simulator-steps-checks.sh, which tries them on a simctl that stalls.
#
# They use simulator-run.sh's device, bundle and failed, and its use, which boots the device and installs the app.

tries=(30 60 120)                                                             # The seconds each try at a check is given.
launched=                                                                     # The run's simctl launch, which ends when the app does.
slow=                                                                         # The slow steps, a line each.
rebooted=                                                                     # The UDIDs of the simulators rebooted as stuck.

# COMMAND, stopped by SIGALRM, 142, after SECONDS; 127 if it can't be run.
within() {
  perl -e 'alarm shift; exec @ARGV or exit 127' "$@"
}

# Keeps STEP, which took SECONDS, for the slow steps, if that is THRESHOLD or more.
took() {
  (( $2 < $3 )) || slow+="$1: $2 s"$'\n'
}

# Whether the app is running on the device, for the run NAME: 1 if its launch has ended, or the simulator's launchd
# lists no such job; 0 if launchd lists it, or lists none only after a try that timed out, the launch having ended since,
# as the app may have by its own --seconds; 2 if launchd never answers, each try given longer than the last. The list is
# read whole before it is searched: grep -q would stop reading at the match, and launchctl, still writing, would die of
# SIGPIPE and fail the pipeline.
running() {
  local name=$1 seconds began jobs status tried=0
  kill -0 "$launched" 2> /dev/null || return 1
  for seconds in "${tries[@]}"; do
    began=$SECONDS
    jobs=$(within "$seconds" xcrun simctl spawn "$device" launchctl list 2> /dev/null)
    status=$?
    took "$name: launchd's list of jobs" $(( SECONDS - began )) 10
    if (( status == 0 )); then
      grep -qF "UIKitApplication:$bundle[" <<< "$jobs" && return 0
      (( tried )) && ! kill -0 "$launched" 2> /dev/null || return 1
      echo "::warning::$name: launchd listed the app no more, but only after its launch had ended, later than the screenshot"
      return 0
    fi
    tried=1
    echo "::warning::$name: the simulator's launchd listed no jobs within $seconds s (it ended with $status)"
    slow+="$name: launchd listed no jobs within $seconds s"$'\n'
  done
  return 2
}

# Ends the app, after the screenshot of the run NAME, whose launch is stopped at DEADLINE, in SECONDS: 0 once it has
# ended here, or may have, so that how it ended goes unheeded; 1 if it had ended by itself, its launch ended before the
# deadline or simctl finding nothing to end at its first try, so that how it ended counts. A simulator that doesn't end
# it, each try given longer than the last, is stuck: its launch is stopped, and it is rebooted, once; a simulator stuck
# again after that fails.
end_app() {
  local name=$1 deadline=$2 seconds began status tried=0
  ! kill -0 "$launched" 2> /dev/null && (( SECONDS < deadline - 1 )) && return 1
  for seconds in "${tries[@]}"; do
    began=$SECONDS
    within "$seconds" xcrun simctl terminate "$device" "$bundle" 2> /dev/null
    status=$?
    took "$name: ending the app" $(( SECONDS - began )) 10
    (( status == 0 )) && return 0
    # Nothing to end: the app ended by itself, unless an earlier try that timed out ended it after all.
    (( status != 142 )) && return $(( tried ? 0 : 1 ))
    tried=1
    echo "::warning::$name: simctl did not end the app within $seconds s"
    slow+="$name: the app not ended within $seconds s"$'\n'
  done
  pkill -P "$launched" 2> /dev/null
  kill "$launched" 2> /dev/null
  if [[ $rebooted == *" $device"* ]]; then
    echo "::error::$name could not be ended after its screenshot, though its simulator had been rebooted once for that"
    failed=1
    return 0
  fi
  rebooted+=" $device"
  echo "::warning::$name could not be ended after its screenshot: its simulator is stuck, so it is rebooted"
  began=$SECONDS
  within 120 xcrun simctl shutdown "$device" 2> /dev/null
  use "$device" || { echo "::error::The stuck simulator could not be booted again, or the app installed on it"; failed=1; }
  slow+="$name: the simulator rebooted as stuck, in $(( SECONDS - began )) s"$'\n'
  return 0
}

# Lists the slow steps.
slow_steps() {
  if [[ -z $slow ]]; then
    echo "Slow steps: none"
  else
    echo "Slow steps:"
    printf '%s' "$slow" | sed 's/^/  /'
  fi
}
