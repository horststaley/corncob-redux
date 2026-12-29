#!/usr/bin/env bash
# GEN-262: how often the app stands still in the simulator, and where. Two builds are launched in turn on one small iPhone,
# as simulator-run.sh's controls-small-paused is, for MINUTES. A session's record gets a line a second at least, so one that
# has had none for 5 s has stopped: its process is sampled then, before it is ended.
#
#   ports/ios/freeze-hunt.sh HEAD/Corncob.app MASTER/Corncob.app OUTPUT_DIRECTORY MINUTES
#
# The Mac is kept about as slow as the one the freeze was seen on, whose flight took 31 ms a frame: processes that only
# count are added beside the app while frames are quicker than that, and taken away while they are slower.
set -uo pipefail

head_app=${1:?the build of the pull request}
master_app=${2:?the build of master}
out=${3:?the folder for what is found}
minutes=${4:?how long to go on}
here=$(dirname "$0")
mkdir -p "$out/runs" "$out/freezes" || exit 1
failed=0
app=
bundle=
documents=
source "$here/simulator-steps.sh" || exit 1

silent_limit=5                                                                 # The seconds without a line that make a freeze.
watched=15                                                                     # The seconds an app is watched, once up.
frames_wanted=31                                                               # Milliseconds.
burners=()                                                                     # The processes that only count.
options=(--theatre=white_sands --renderer=gpu --throttle-up=8 --simulate-tilt=wave --press=escape@8 --seconds=1200 --no-sound --no-music)

burn() {
  perl -e '1 while 1' &
  burners+=($!)
}

rest() {
  local last=$(( ${#burners[@]} - 1 ))
  (( last >= 0 )) || return 0
  kill "${burners[$last]}" 2> /dev/null
  wait "${burners[$last]}" 2> /dev/null
  unset "burners[$last]"
}

finish() {
  while (( ${#burners[@]} )); do rest; done
  kill_app
}
trap finish EXIT

# The bundle, and the folder of the documents, of the build NAME.
choose() {
  bundle=com.corncobredux.hunt.$1
  if [[ $1 == head ]]; then documents=$head_documents; else documents=$master_documents; fi
}

record() {
  ls "$documents"/telemetry/session-*.log 2> /dev/null | tail -n 1
}

# The seconds since the record was last written to.
silent() {
  local file written
  file=$(record)
  [[ -n $file ]] && written=$(stat -f %m "$file" 2> /dev/null) || { echo 0; return; }
  echo $(( $(date +%s) - written ))
}

# What the stopped app of the run NAME is doing, and what the simulator is, in freezes/NAME.
look() {
  local folder=$out/freezes/$1 pid other
  mkdir -p "$folder"
  pid=$(pgrep -f "$(app_path)" | head -n 1)
  [[ -n $pid ]] || { echo "no process" > "$folder/none.txt"; return; }
  ps -o pid,stat,pcpu,time,comm -p "$pid" > "$folder/state.txt"
  within 60 sample "$pid" 3 -mayDie -file "$folder/app.txt" > "$folder/sample.err" 2>&1
  [[ -s $folder/app.txt ]] || within 60 sudo -n sample "$pid" 3 -mayDie -file "$folder/app.txt" >> "$folder/sample.err" 2>&1
  # The kernel's side of its threads too, and the processes it may be waiting for.
  within 90 sudo -n spindump "$pid" 3 -o "$folder/spindump.txt" > "$folder/spindump.err" 2>&1
  for other in MTLSimDriverHost backboardd SpringBoard; do
    pid=$(pgrep -f "$other" | head -n 1)
    [[ -z $pid ]] || within 60 sudo -n sample "$pid" 2 -mayDie -file "$folder/$other.txt" > /dev/null 2>&1
  done
  ps -A -o pcpu,stat,comm -r | head -n 25 > "$folder/busiest.txt"
  within 90 xcrun simctl io "$device" screenshot "$folder/screen.png" > /dev/null 2>&1
  # Whether it goes on by itself, given time.
  sleep 10
  echo "silent for $(silent) s after all this" >> "$folder/state.txt"
}

# From a record: the mean milliseconds of a flight's frame from 2.5 s on, the longest time without a line since the first
# frame, when its last line was, and whether the menu came.
measure='
import re, sys
frames = total = longest = last = 0
menu, before = "no", None
for line in open(sys.argv[1], errors="replace"):
    found = re.match(r"(\d+\.\d{3}) (.*)", line)
    if not found:
        continue
    last, text = float(found[1]), found[2]
    if before is not None:
        longest = max(longest, last - before)
    if before is not None or text.startswith("context scene="):
        before = last
    if text.startswith("context scene=menu:menu "):
        menu = "yes"
    second = re.match(r"frames n=(\d+) min=\S+ mean=([\d.]+) .*:flying:", text)
    if second and last > 3.5:
        frames += int(second[1])
        total += int(second[1]) * float(second[2])
print(f"{total / frames if frames else 0:.0f} {longest:.1f} {last:.1f} {menu}")
'

# One launch of the build WHICH as NAME, watched, and ended. With STOP 1 its process is stopped 6 s after it is up, to see
# that a freeze is noticed. Sets state (well, frozen, or lost if it was never up) and mean.
launch() {
  local name=$1 which=$2 stop=${3:-0} log=$out/runs/$1.log up_at file longest=- last=- menu=-
  choose "$which"
  state=well
  mean=0
  kill_app
  rm -f "${documents:?}"/telemetry/session-*.log
  xcrun simctl launch --console-pty --terminate-running-process "$device" "$bundle" "${options[@]}" > "$log" 2>&1 &
  launched=$!
  if up_within "$log" 120; then
    up_at=$SECONDS
    while kill -0 "$launched" 2> /dev/null; do
      if (( stop && SECONDS - up_at >= 6 )); then
        pkill -STOP -f "$(app_path)"
        stop=0
      fi
      if (( $(silent) >= silent_limit )); then
        state=frozen
        break
      fi
      # One that is quiet as its time ends is watched until it is known which it is.
      (( SECONDS - up_at < watched || ($(silent) >= 2 && SECONDS - up_at < watched + 20) )) || break
      sleep 1
    done
    [[ $state == frozen ]] || kill -0 "$launched" 2> /dev/null || state=ended
  else
    # One that began and never showed a frame may stand still too.
    state=lost
    ! app_runs || look "$name"
  fi
  file=$(record)
  # Kept as it was when the app was found stopped, and again once it has been looked at.
  [[ -z $file ]] || cp "$file" "$out/runs/$name.record"
  if [[ $state == frozen ]]; then
    echo "::warning::$name stands still, silent for $(silent) s"
    look "$name"
    cp "$file" "$out/freezes/$name/record.log"
  fi
  within 30 xcrun simctl terminate "$device" "$bundle" > /dev/null 2>&1
  kill_app
  gone_within 10 || stop_launch
  wait "$launched" 2> /dev/null
  [[ ! -s $out/runs/$name.record ]] || read -r mean longest last menu < <(python3 -I -c "$measure" "$out/runs/$name.record")
  printf '%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\n' "$name" "$which" "$state" "${#burners[@]}" "$mean" "$longest" "$last" "$menu" | tee -a "$out/launches.tsv"
}

# The small iPhone of simulator-run.sh's runs, an iPhone 17e, there already or made.
device=$(within 600 xcrun simctl list devices available -j | python3 -I -c '
import json, sys
print(next((d["udid"] for r, ds in sorted(json.load(sys.stdin)["devices"].items(), reverse=True) if "iOS" in r for d in ds if d["name"] == "iPhone 17e"), ""))')
[[ -n $device ]] || device=$(within 600 xcrun simctl create "iPhone 17e" com.apple.CoreSimulator.SimDeviceType.iPhone-17e) || { echo "::error::No iPhone 17e"; exit 1; }

# Both builds side by side, each under a name of its own, signed again for that.
for each in head master; do
  if [[ $each == head ]]; then app=$head_app; else app=$master_app; fi
  bundle=com.corncobredux.hunt.$each
  plutil -replace CFBundleIdentifier -string "$bundle" "$app/Info.plist" && codesign --force --sign - "$app" || exit 1
  use "$device" "iPhone 17e" || exit 1
  if [[ $each == head ]]; then head_documents=$documents; else master_documents=$documents; fi
done
printf 'launch\tbuild\tstate\tburners\tframe ms\tlongest silence s\tlast line s\tmenu came\n' | tee "$out/launches.tsv"

# The first launches on a device just booted are slow, and count for nothing; nor does the one that is stopped on purpose.
launch warm-up-head head
launch warm-up-master master
launch stopped-on-purpose head 1
[[ $state == frozen && -s $out/freezes/stopped-on-purpose/app.txt ]] || { echo "::error::A stopped app was not noticed, or not sampled"; exit 1; }

cores=$(sysctl -n hw.ncpu)
echo "$cores cores"
began=$SECONDS
round=0
while (( SECONDS - began < minutes * 60 )); do
  (( round += 1 ))
  # Each first in every other round.
  if (( round % 2 )); then order="head master"; else order="master head"; fi
  sum=0
  flown=0
  for each in $order; do
    launch "$(printf '%03d' "$round")-$each" "$each"
    (( mean == 0 )) || (( sum += mean, flown += 1 ))
  done
  (( flown )) || continue
  if (( sum / flown < frames_wanted - 4 && ${#burners[@]} < 3 * cores )); then burn; elif (( sum / flown > frames_wanted + 6 )); then rest; fi
done

{
  echo '### Freeze hunt'
  echo
  echo '| build | launches | froze | ended by itself | never up |'
  echo '|---|---|---|---|---|'
  for each in head master; do
    awk -F'\t' -v b="$each" '$1 ~ /^[0-9]/ && $2 == b {n++; s[$3]++} END {printf "| %s | %d | %d | %d | %d |\n", b, n, s["frozen"], s["ended"], s["lost"]}' "$out/launches.tsv"
  done
} | tee "$out/summary.md"
[[ -z ${GITHUB_STEP_SUMMARY:-} ]] || cat "$out/summary.md" >> "$GITHUB_STEP_SUMMARY"
