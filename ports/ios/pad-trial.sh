#!/usr/bin/env bash
# GEN-262: which way of drawing the flight controls costs a frame the least, beside master. Each flight is 16 s with nothing
# touching the controls, launched in turn on one small iPhone, half the rounds with the Mac busy beside it.
#
#   ports/ios/pad-trial.sh TRIAL/Corncob.app MASTER/Corncob.app OUTPUT_DIRECTORY MINUTES
set -uo pipefail

trial_app=${1:?this branch\'s build}
master_app=${2:?the build of master}
out=${3:?the folder for the frame times}
minutes=${4:?how long to go on}
mkdir -p "$out/runs" || exit 1
failed=0
app=
bundle=
documents=
source "$(dirname "$0")/simulator-steps.sh" || exit 1
ways=(master old plain raster flat none off)                                  # off is --no-controls: no pad at all.
burners=()

finish() {
  (( ${#burners[@]} == 0 )) || kill "${burners[@]}" 2> /dev/null
  burners=()
  kill_app
}
trap finish EXIT

# The means of a flight's frames from 3 s on, once the throttle is open: in all, and what each part took.
measure='
import csv, sys
rows = [row for row in csv.DictReader(line for line in open(sys.argv[1]) if not line.startswith("#")) if float(row["start_s"]) >= 3]
names = ("total_ms", "swap_ms", "readback_ms", "wait_ms")
print(len(rows), *(f"{sum(float(row[name]) for row in rows) / max(len(rows), 1):.2f}" for name in names))
'

fly() {
  local name=$1 way=$2 log=$out/runs/$1.log frames=0 options
  options=(--theatre=white_sands --renderer=gpu --throttle-up=2 --simulate-tilt=wave --seconds=16 --frame-times=frames.csv --no-sound --no-music)
  [[ $way == off ]] && options+=(--no-controls)
  if [[ $way == master ]]; then
    bundle=com.corncobredux.hunt.master documents=$master_documents
  else
    bundle=com.corncobredux.hunt.trial documents=$trial_documents
  fi
  kill_app
  rm -f "${documents:?}/frames.csv"
  export SIMCTL_CHILD_PAD_TRIAL=$way
  within 120 xcrun simctl launch --console-pty --terminate-running-process "$device" "$bundle" "${options[@]}" > "$log" 2>&1
  kill_app
  [[ -s $documents/frames.csv ]] || { echo "::warning::$name left no frame times"; return; }
  cp "$documents/frames.csv" "$out/runs/$name.csv"
  printf '%s\t%s\t%s\t%s\n' "$name" "$way" "${#burners[@]}" "$(python3 -I -c "$measure" "$out/runs/$name.csv" | tr ' ' '\t')" | tee -a "$out/flights.tsv"
}

device=$(within 600 xcrun simctl list devices available -j | python3 -I -c '
import json, sys
print(next((d["udid"] for r, ds in sorted(json.load(sys.stdin)["devices"].items(), reverse=True) if "iOS" in r for d in ds if d["name"] == "iPhone 17e"), ""))')
[[ -n $device ]] || device=$(within 600 xcrun simctl create "iPhone 17e" com.apple.CoreSimulator.SimDeviceType.iPhone-17e) || { echo "::error::No iPhone 17e"; exit 1; }
for each in trial master; do
  if [[ $each == trial ]]; then app=$trial_app; else app=$master_app; fi
  bundle=com.corncobredux.hunt.$each
  plutil -replace CFBundleIdentifier -string "$bundle" "$app/Info.plist" && codesign --force --sign - "$app" || exit 1
  use "$device" "iPhone 17e" || exit 1
  if [[ $each == trial ]]; then trial_documents=$documents; else master_documents=$documents; fi
done
printf 'flight\tway\tburners\tframes\ttotal\tswap\treadback\twait\n' | tee "$out/flights.tsv"

# A launch of each first, which counts for nothing, with a picture of how each way looks.
for way in "${ways[@]}"; do
  ( sleep 12; within 60 xcrun simctl io "$device" screenshot "$out/look-$way.png" > /dev/null 2>&1 ) &
  looking=$!
  fly "warm-up-$way" "$way"
  wait "$looking"
done

began=$SECONDS
round=0
while (( SECONDS - began < minutes * 60 )); do
  # Two rounds with the Mac at rest, then two with it busy; each way goes first in its turn.
  if (( round % 4 == 2 )); then
    for (( i = 0; i < 6; ++i )); do perl -e '1 while 1' & burners+=($!); done
  elif (( round % 4 == 0 && ${#burners[@]} > 0 )); then
    kill "${burners[@]}" 2> /dev/null
    burners=()
  fi
  for (( i = 0; i < ${#ways[@]}; ++i )); do
    way=${ways[$(( (round + i) % ${#ways[@]} ))]}
    fly "$(printf '%03d' "$round")-$way" "$way"
  done
  (( round += 1 ))
done

python3 -I - "$out/flights.tsv" << 'TABLE' | tee "$out/summary.md"
import csv, statistics, sys
rows = [row for row in csv.DictReader(open(sys.argv[1]), delimiter="\t") if row["flight"][0].isdigit()]
print("### The flight controls, each way, beside master: medians over the flights, in ms a frame\n")
print("| way | Mac | flights | frame | swap | readback | wait |\n|---|---|---|---|---|---|---|")
for burners, called in (("0", "at rest"), ("6", "busy")):
    for way in dict.fromkeys(row["way"] for row in rows):
        some = [row for row in rows if row["way"] == way and row["burners"] == burners]
        if some:
            print(f"| {way} | {called} | {len(some)} | " + " | ".join(f"{statistics.median(float(row[part]) for row in some):.1f}" for part in ("total", "swap", "readback", "wait")) + " |")
TABLE
[[ -z ${GITHUB_STEP_SUMMARY:-} ]] || cat "$out/summary.md" >> "$GITHUB_STEP_SUMMARY"
