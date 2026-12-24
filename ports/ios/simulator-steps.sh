# The steps of simulator-run.sh that a slow simulator can stall, each timed: a check the simulator doesn't answer in
# time is asked again, with longer, before it counts as unanswered, and a simulator that never ends the app is
# rebooted, and a run the simulator is too slow for the still of is taken again. Steps that took long are kept for
# slow_steps, which lists them. Sourced by simulator-run.sh, and by simulator-steps-checks.sh, which tries them on a
# simctl that stalls.
#
# They use simulator-run.sh's device, bundle, out and failed, and its run, which takes a run of the app.

tries=(30 60 120)                                                     # The seconds each try at a check is given.
launched=                                                             # The run's simctl launch, ending with the app.
late=0                                                                # 1 if the simulator was too slow for the run's still.
slow=                                                                 # The slow steps, a line each.
rebooted=                                                             # The UDIDs of stuck simulators a reboot was tried on.
takes=3                                                               # The times a run with a still may be taken.
retakes_left=600                                                      # The seconds left for runs taken again, at most.

# COMMAND, stopped by SIGALRM, 142, after SECONDS; 127 if it can't be run.
within() {
  perl -e 'alarm shift; exec @ARGV or exit 127' "$@"
}

# Keeps STEP, which took SECONDS, for the slow steps, if that is THRESHOLD or more.
took() {
  (( $2 < $3 )) || slow+="$1: $2 s"$'\n'
}

# Whether the app is running on the device, for the run NAME: 1 if its launch has ended, or the simulator's launchd
# lists no such job; 0 if launchd lists it; 2 if launchd never answers, each try given longer than the last. The list
# is read whole before it is searched: grep -q would stop reading at the match, and launchctl, still writing, would die
# of SIGPIPE and fail the pipeline.
running() {
  local name=$1 seconds began jobs status
  kill -0 "$launched" 2> /dev/null || return 1
  for seconds in "${tries[@]}"; do
    began=$SECONDS
    jobs=$(within "$seconds" xcrun simctl spawn "$device" launchctl list 2> /dev/null)
    status=$?
    took "$name: launchd's list of jobs" $(( SECONDS - began )) 10
    if (( status == 0 )); then
      grep -qF "UIKitApplication:$bundle[" <<< "$jobs"
      return
    fi
    echo "::warning::$name: the simulator's launchd gave no list of jobs (it ended with $status after $(( SECONDS - began )) s of $seconds)"
    slow+="$name: launchd gave no list of jobs, after $(( SECONDS - began )) s"$'\n'
  done
  return 2
}

# Ends the app, after the screenshot of the run NAME, whose launch its alarm stops at DEADLINE, in SECONDS. 0 once it
# has ended here, or may have, so that how it ended goes unheeded; 1 if it ended by itself, so that how it ended counts:
# its launch ended a second or more before the deadline, before simctl was asked, or simctl, failing to end it, found its
# launch gone, or gone within 5 s, no try having timed out (past the deadline, only a simctl error while the app still
# ran, its launch stopped by its alarm, would make that wrong); 2 if its launch was gone past the deadline, which its
# alarm may have stopped with the app still running, and simctl then ended the app, or the simulator was stuck, so that
# the launch's status says which: SIGALRM's 142 if its alarm did. A simulator that doesn't end it, each try
# given longer than the last, is stuck: its launch is stopped, and it is rebooted, once, each step of that timed; a
# simulator stuck again after that, or one that doesn't shut down or boot again, fails, and its run isn't taken again.
# The app, and what it has kept, such as the run's session, stay on the simulator through the reboot.
end_app() {
  local name=$1 deadline=$2 seconds began status spent waited gone=0 timed_out=0
  if ! kill -0 "$launched" 2> /dev/null; then
    (( SECONDS < deadline - 1 )) && return 1
    gone=1
  fi
  for seconds in "${tries[@]}"; do
    began=$SECONDS
    within "$seconds" xcrun simctl terminate "$device" "$bundle" 2> /dev/null
    status=$?
    spent=$(( SECONDS - began ))
    took "$name: ending the app" "$spent" 10
    (( status == 0 )) && return $(( gone ? 2 : 0 ))
    if (( status != 142 )); then
      # simctl found nothing to end, as the launch's end soon shows, or failed, the launch going on.
      waited=0
      while (( waited < 5 )) && kill -0 "$launched" 2> /dev/null; do
        sleep 1
        (( waited += 1 ))
      done
      if ! kill -0 "$launched" 2> /dev/null; then
        return $(( timed_out ? 0 : 1 ))
      fi
    fi
    (( status == 142 )) && timed_out=1
    echo "::warning::$name: simctl did not end the app (it ended with $status after $spent s of $seconds)"
    slow+="$name: the app not ended, after $spent s"$'\n'
  done
  pkill -P "$launched" 2> /dev/null
  kill "$launched" 2> /dev/null
  if [[ $rebooted == *" $device"* ]]; then
    echo "::error::$name could not be ended after its screenshot, though a reboot of its simulator had been tried once for that"
    failed=1
    late=0
    return $(( gone ? 2 : 0 ))
  fi
  rebooted+=" $device"
  echo "::warning::$name could not be ended after its screenshot: its simulator is stuck, so it is to be rebooted"
  began=$SECONDS
  if ! within 120 xcrun simctl shutdown "$device" 2> /dev/null; then
    echo "::error::The stuck simulator could not be shut down to reboot it"
    failed=1
    late=0
    slow+="$name: the simulator stuck, and not shut down to reboot it"$'\n'
  elif ! within 120 xcrun simctl boot "$device" 2> /dev/null ||
      ! within 300 xcrun simctl bootstatus "$device" -b > /dev/null 2>&1; then
    echo "::error::The stuck simulator could not be booted again"
    failed=1
    late=0
    slow+="$name: the simulator stuck, and not booted again"$'\n'
  else
    slow+="$name: the simulator rebooted as stuck, in $(( SECONDS - began )) s"$'\n'
  fi
  return $(( gone ? 2 : 0 ))
}

# The run with a still NAME, LIMIT and SHOT as run takes them, with its options, taken again while the simulator is too
# slow for its still, its app still running then: up to its takes, each begun only while its LIMIT is left of the
# seconds for them all, which each spends as it takes them, so that a job slow simulators already bring near an hour
# keeps to its 90 minutes. Ending a stuck app can take one past its LIMIT, as it can any run. Each time is a warning, a
# slow step, and keeps a log, screenshot error and session of its own; a run whose takes or seconds have run out, or
# whose take's files can't be kept, fails.
take() {
  local name=$1 limit=$2 time=1 began
  run "$@"
  while (( late )); do
    if (( time >= takes )); then
      echo "::error::$name had no still in its $takes takes: the simulator was too slow for each"
      failed=1
      return
    fi
    if (( limit > retakes_left )); then
      echo "::error::$name had no still, the simulator too slow for it, and no time is left to take it again"
      failed=1
      return
    fi
    if ! mv "$out/$name.log" "$out/$name-take$time.log" ||
        { [[ -f $out/$name.err ]] && ! mv "$out/$name.err" "$out/$name-take$time.err"; } ||
        { [[ -f $out/telemetry/$name.log ]] && ! mv "$out/telemetry/$name.log" "$out/telemetry/$name-take$time.log"; }; then
      echo "::error::$name had no still, and its log, screenshot error or session could not be kept to take it again"
      failed=1
      return
    fi
    echo "::warning::$name is taken again: the simulator was too slow for its still on take $time, logged as $name-take$time.log"
    slow+="$name: taken again, the simulator too slow for its still on take $time"$'\n'
    (( time += 1 ))
    began=$SECONDS
    run "$@"
    (( retakes_left -= SECONDS - began ))
  done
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
