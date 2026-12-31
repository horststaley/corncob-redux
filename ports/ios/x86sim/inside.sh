#!/usr/bin/env bash
# What x86sim.sh runs in its container, as a user with no way to more: makes the simulators once, and runs
# simulator-run.sh on them, on copies that go with the container.
#
#   inside.sh missing              the iOS builds they need that aren't here
#   inside.sh fetch                downloads those from Apple
#   inside.sh make                 makes the simulators, each started once to its home screen and kept as a saved state
#   inside.sh run [PART...]        runs these of the parts that simulator-run.sh --parts lists, or all, on the app in APP_ZIP
set -uo pipefail

here=$(cd "$(dirname "$0")" && pwd) || exit 1
runner=$here/../simulator-run.sh
work=${WORK:-/sim/work}
machine=${MACHINE:-}                                                  # A folder in place of the container's /, for checks.sh.

# Each role's simulator: a model that GitHub's Macs have for it, and the iOS build x86Sim runs it on, 27.2, of which the
# iPhone Duo has one of its own.
devices=$(cat "$here/devices.tsv") || exit 1

# The runs, each line a job on a simulator of its own, its parts in order: the first alone, as its flights are timed, then
# the rest at the same time, but those of one lane one after another.
jobs="\
alone	flights	iphone:flights iphone:shaky
one	hands	iphone:walking iphone:landing iphone:session iphone:pages
two	menus	iphone:menus iphone:slides iphone:crash iphone:controls
three	sending	iphone:home iphone:missions iphone:records iphone:sending
four	duo	duo
five	ipad	ipad
five	small	small"

say() { echo "== $*"; }
die() { echo "$*" >&2; exit "${code:-1}"; }

model_of() { awk -F '\t' -v role="$1" '$1 == role { print $2 }' <<< "$devices"; }

missing() {
  local build
  for build in $(cut -f 3 <<< "$devices" | sort -u); do
    compgen -G "$X86SIM_DATA/runtimes/*-$build-arm64/RuntimeRoot" > /dev/null || echo "$build"
  done
}

fetch() {
  local build
  for build in $(missing); do
    say "downloading iOS build $build from Apple"
    x86sim runtime fetch "$build" || return 1
  done
}

make() {
  local role model build new
  [[ -z $(missing) ]] || die "These iOS builds aren't here: $(missing)"
  # What simulators that aren't here left in the iOS builds, where those were copied.
  x86sim device prune || die "x86Sim could not look through its simulators"
  while IFS=$'\t' read -r -u 3 role model build; do
    new=new-$role
    x86sim device delete "$new" --stop > /dev/null 2>&1
    if [[ -f $X86SIM_DATA/var/saved/corncob-$role/saved.json && $(cat "$X86SIM_DATA/var/saved/corncob-$role.model" 2> /dev/null) == "$model $build" ]]; then
      say "the $model is made already"
      continue
    fi
    say "making the $model"
    x86sim device create --model "$model" "$new" &&
      x86sim aot --device "$new" update &&
      x86sim gpu "$new" set nvidia &&
      x86sim start "$new" --wait 600 &&
      x86sim --phone "$new" wait home 900 &&
      x86sim stop "$new" &&
      x86sim saved save "$new" "corncob-$role" --replace &&
      x86sim device delete "$new" &&
      echo "$model $build" > "$X86SIM_DATA/var/saved/corncob-$role.model" || die "The $model could not be made"
  done 3<<< "$devices"
}

# The processors' time so far: all of it and what was busy of it, in hundredths of a second, how many processors there are,
# and what this container used, in millionths.
processors() {
  awk '/^cpu / { for (i = 2; i <= 9; ++i) all += $i; busy = all - $5 - $6 }
    /^cpu[0-9]/ { ++count }
    /^usage_usec / { own = $2 }
    END { printf "%d %d %d %d\n", all, busy, count, own }' "$machine/proc/stat" "$machine/sys/fs/cgroup/cpu.stat" 2> /dev/null
}

# How busy the rest of the machine was since BEFORE, which processors printed.
beside() {
  echo "$1 $(processors)" | awk '
    NF == 8 && $4 && $8 && $7 && $5 > $1 { printf "beside other work on %.1f of the machine'"'"'s %d processors\n", $7 * (($6 - $2) - ($8 - $4) / 10000) / ($5 - $1), $7; told = 1 }
    END { if (!told) print "how busy the machine was could not be told" }'
}

# Starts NAME's phone, which waits its turn while the machine is as busy as x86Sim lets no phone start on: outside the time
# that simulator-steps.sh gives a boot, and for longer.
start_phone() {
  local name=$1 model=$2 began=$SECONDS
  if BOOT_WAIT=2400 xcrun simctl boot "device-a64-run-$name"; then
    echo "$model: started after $(( SECONDS - began )) s"
  else
    echo "::error::x86Sim did not start the $model in $(( SECONDS - began )) s: $(tail -n 1 "$BOOT_LOG")"
    return 1
  fi
}

# Opens the iPhone Duo NAME once and shuts it again, before anything is installed. On some freshly started, iOS never draws
# on the inner screen, and apps stay on the outer one; where it has once, it goes on to. A restart of backboardd, which has
# the screens, has mended the others. It takes with it what runs on the phone.
try_hinge() {
  local phone=device-a64-run-$1 try
  x86sim --phone "$phone" wait home 590 || { echo "::error::The iPhone Duo never came to its home screen"; return 1; }
  for try in 1 2 3; do
    devicehubctl "$phone" hinge 180 && devicehubctl "$phone" hinge 0 && return
    (( try < 3 )) || break
    echo "::warning::The iPhone Duo could not be unfolded and folded, so its backboardd is restarted"
    x86sim recover "run-$1" --service backboardd --wait 120
    devicehubctl "$phone" hinge 0
  done
  echo "::error::The iPhone Duo could not be unfolded and folded, though its backboardd was restarted twice"
  return 1
}

# What x86Sim's launch says, alone, where the phone itself didn't answer it: no app was begun, so this is no fault of one.
unanswered='^x86sim launch: FrontBoard did not answer in [0-9]+ s; [A-Za-z0-9.]+ is not running \(x86sim logs [A-Za-z0-9.]+\)$'

# The log, newer than the file SINCE, of a launch by the job NAME that the phone didn't answer: it has that and nothing else.
# An app that began, whatever became of it, is not looked into.
unanswered_launch() {
  local name=$1 since=$2 log
  [[ -d $work/jobs/$name ]] || return 1
  while IFS= read -r log; do
    [[ $(< "$log") =~ $unanswered ]] || continue
    echo "$log"
    return
  done < <(find "$work/jobs/$name" -name '*.log' -newer "$since" -exec grep -l '^x86sim launch: FrontBoard did not answer' {} +)
  return 1
}

# simulator-run.sh with these arguments for the job NAME, ended at once with 75 where its phone has stopped answering, as
# iOS's own Settings can't be launched either: none of its steps could pass any more, and each would wait for its time to be
# up.
watched() {
  local name=$1 since=$work/status/$1.since runs log said
  shift
  touch "$since"
  # In a session of its own, so that all it started can be ended.
  setsid "$runner" "$@" &
  runs=$!
  while kill -0 "$runs" 2> /dev/null; do
    if log=$(unanswered_launch "$name" "$since"); then
      # As old as that launch's last words, so that each is asked about once.
      touch -r "$log" "$since"
      said=$(timeout -k 5 150 x86sim --phone "device-a64-run-$name" launch com.apple.Preferences 2>&1 < /dev/null)
      printf '%s: %s\nThen Settings: %s\n' "$log" "$(< "$log")" "$said" >> "$work/logs/$name-stuck.txt"
      if [[ $said =~ $unanswered ]]; then
        pkill -KILL -s "$runs"
        wait "$runs" 2> /dev/null
        return 75
      fi
    fi
    sleep 1
  done
  wait "$runs"
}

# One job, NAME, of these PARTS, which are all of one role: its own copy of that role's simulator, and simulator-run.sh on it.
job() {
  local name=$1 role=${2%%:*} began=$SECONDS status=0 parts='' again before watching=
  before=$(processors)
  shift
  again=$(printf ' --only %s' "${@#iphone:}")
  [[ $role != iphone ]] || parts=${*#iphone:}
  local -x BOOT_LOG=$work/logs/$name-boot.log
  {
    # What the timed flights have of the machine, to tell what held them up where they froze.
    if [[ $name == flights ]]; then
      "$here/watch.py" record "$work/logs/flights-machine.csv" "$work/jobs/flights" "${WATCH_EVERY:-1}" 2> "$work/logs/flights-machine.err" &
      watching=$!
    fi
    # 75 is watched's alone.
    x86sim saved restore "corncob-$role" "run-$name" && x86sim gpu "run-$name" set nvidia && start_phone "$name" "$(model_of "$role")" &&
      { [[ $role != duo ]] || try_hinge "$name"; } || status=1
    (( status )) ||
      SIMULATORS="$role"$'\t'"device-a64-run-$name"$'\t'"$(model_of "$role")" IPHONE_PARTS=$parts DEVICEHUBCTL=devicehubctl \
        watched "$name" "$app" "$work/jobs/$name" || status=$?
    (( status != 75 )) ||
      echo "::error::The phone stopped answering launches, iOS's own Settings' too, so the job was ended $(( SECONDS - began )) s after it began. To run it again: x86sim.sh run COMMIT$again"
    if [[ -n $watching ]]; then
      kill "$watching" 2> /dev/null || echo "::warning::What the machine did during the flights was not all recorded: $(tail -n 1 "$work/logs/flights-machine.err")"
      wait "$watching" 2> /dev/null
      "$here/watch.py" tell "$work/logs/flights-machine.csv" "$work/jobs/flights" > "$work/logs/flights-machine.md" 2>> "$work/logs/flights-machine.err" ||
        echo "::warning::The flights could not be set beside what the machine did: $(tail -n 1 "$work/logs/flights-machine.err")"
    fi
    # x86Sim's own log of the phone's boot, after what it said as it was asked for it.
    cat "$X86SIM_CACHE"/launcher-boot-*"run-$name".log >> "$BOOT_LOG" 2>&1
    # What a phone that failed still had running tells why; of one that stopped answering, also what it was last asked, and
    # whether x86Sim can bring it back.
    if (( status )); then
      {
        timeout -k 5 60 x86sim --phone "run-$name" ps
        if (( status == 75 )); then
          timeout -k 5 60 x86sim --phone "run-$name" screenshot "$work/logs/$name-stuck.png"
          # What x86Sim asked of the phone, and what those who draw its home screen and start its apps said.
          tail -n 200 "$X86SIM_DATA/var/device-a64-run-$name"/data/var/log/*openurl*.log
          timeout -k 5 120 x86sim --phone "run-$name" spawn log show --last 15m --style compact --predicate \
            'process IN {"SpringBoard", "iconservicesagent", "runningboardd", "splashboardd"}' | gzip > "$work/logs/$name-stuck-log.gz"
          timeout -k 5 150 x86sim recover "run-$name" --wait 120
        fi
        x86sim limits
        free -m
      } >> "$work/logs/$name-after.log" 2>&1 < /dev/null
    fi
    x86sim device delete "run-$name" --stop
  } > "$work/logs/$name.log" 2>&1
  echo "$status" > "$work/status/$name"
  echo "$name: $( (( status == 0 )) && echo passed || echo "FAILED, with $status") in $(( (SECONDS - began) / 60 )) min $(( (SECONDS - began) % 60 )) s, $(beside "$before")" > "$work/status/$name.txt"
  say "$(< "$work/status/$name.txt")"
}

# Those of a job's parts, "$2", that are among the parts asked for, "$1".
chosen() {
  local part
  for part in $2; do
    [[ $'\n'$1$'\n' != *$'\n'"$part"$'\n'* ]] || printf '%s ' "$part"
  done
}

# The jobs' files, put into one folder, laid out as simulator-run.sh leaves it where it makes every part. A file that two
# jobs have, such as each one's warm-up, keeps the job's name too.
gather() {
  local name file to
  while IFS=$'\t' read -r _ name _; do
    [[ -d $work/jobs/$name ]] || continue
    while IFS= read -r file; do
      to=$work/out/simulator/$file
      [[ ! -e $to ]] || to=${to%.*}-$name.${file##*.}
      mkdir -p "$(dirname "$to")" && mv "$work/jobs/$name/$file" "$to" || return 1
    done < <(cd "$work/jobs/$name" && find . -type f ! -name parts.txt | sed 's|^\./||' | sort)
  done <<< "$jobs"
}

run() {
  local all asked part lane name parts began=$SECONDS failed=0 lanes made
  [[ $(grep -cE '^(Cap(Inh|Prm|Eff|Bnd|Amb):\s+0+|NoNewPrivs:\s+1)$' "$machine/proc/self/status") == 6 ]] ||
    die "The container leaves its user a way to more than it needs."
  [[ $(ls "$machine/sys/class/net") == lo ]] || die "The container has a network, which a run is not to have."
  all=$("$runner" --parts) || exit 1
  # Every part there is has to be in one job, whatever is run.
  [[ $(cut -f 3 <<< "$jobs" | tr ' ' '\n' | sort) == "$(sort <<< "$all")" ]] || die "The jobs here are not simulator-run.sh's parts."
  asked=$all
  if (( $# )); then
    asked=
    for name in "$@"; do
      # The iPhone's parts by their own names, or all of them as iphone.
      part=$(while IFS= read -r part; do
        [[ $part != "$name" && $part != "iphone:$name" && $part != "$name":* ]] || echo "$part"
      done <<< "$all")
      [[ -n $part ]] || code=2 die "There is no part $name. They are:"$'\n'"$all"
      asked+=$part$'\n'
    done
    asked=$(sort -u <<< "$asked" | sed '/^$/d')
  fi
  rm -rf "${work:?}"/{app,jobs,logs,status,out}
  mkdir -p "$work"/{app,jobs,status,out/simulator,out/logs} && ln -s out/logs "$work/logs" || exit 1
  # GitHub zips what the workflow keeps, in which the app is a zip already.
  unzip -q "${APP_ZIP:?}" Corncob-simulator.zip -d "$work/app" && unzip -q "$work/app/Corncob-simulator.zip" -d "$work/app" || exit 1
  app=$work/app/Corncob.app
  [[ -f $app/Info.plist ]] || die "There is no Corncob.app in what GitHub kept."
  PATH=$here/bin:$PATH
  export PATH

  mapfile -t lanes < <(cut -f 1 <<< "$jobs" | uniq)
  for lane in "${lanes[@]}"; do
    {
      while IFS=$'\t' read -r _ name parts; do
        parts=$(chosen "$asked" "$parts")
        # shellcheck disable=SC2086 # The parts, a word each.
        [[ -z $parts ]] || { say "$name: begun"; job "$name" $parts < /dev/null; }
      done < <(grep "^$lane"$'\t' <<< "$jobs")
    } &
    # The timed flights have the machine to themselves, as far as this run goes.
    [[ $lane != alone ]] || wait
  done
  wait

  # A job that never came to its end left no status, and a part that was never made is in no list.
  while IFS=$'\t' read -r _ name parts; do
    [[ -n $(chosen "$asked" "$parts") ]] || continue
    [[ $(cat "$work/status/$name" 2> /dev/null) == 0 ]] || failed=1
  done <<< "$jobs"
  made=$(cat "$work"/jobs/*/parts.txt 2> /dev/null | sort)
  if [[ $made != "$(sort <<< "$asked")" ]]; then
    say "Parts asked for that were not made:"
    comm -13 <(echo "$made") <(sort <<< "$asked")
    failed=1
  fi
  gather || { say "What the runs left could not all be gathered"; failed=1; }
  {
    grep -HE '^::(error|warning)::' "$work"/logs/*.log | sed "s|^$work/logs/||"
    echo
    cat "$work"/status/*.txt
    if [[ -s $work/logs/flights-machine.md ]]; then
      echo
      echo "The flights' speeds here follow what else the machine does, so they are no measure of the app's: GitHub's Macs give that."
      cat "$work/logs/flights-machine.md"
      echo
    fi
    echo "Parts made: $(tr '\n' ' ' <<< "$made")"
    [[ ! -r /sys/fs/cgroup/memory.peak ]] || echo "Memory used at most, files kept in memory too: $(( $(< /sys/fs/cgroup/memory.peak) / 1048576 )) MiB"
    [[ $asked == "$all" || $(sort <<< "$asked") == "$(sort <<< "$all")" ]] || echo "Only some of the parts were asked for."
    echo "$( (( failed )) && echo FAILED || echo Passed) in $(( (SECONDS - began) / 60 )) min $(( (SECONDS - began) % 60 )) s"
  } | tee "$work/out/results.txt" || { say "The results could not be kept"; failed=1; }
  # Closed by the last line alone, so that what was cut short can't pass for whole.
  echo "$failed" > "$work/out/status.txt"
  exit "$failed"
}

command=${1:-}
(( $# )) && shift
case $command in
  missing) missing ;;
  fetch | make) mkdir -p "$HOME" "$work" && "$command" ;;
  run) run "$@" ;;
  *) die "inside.sh: missing, fetch, make or run" ;;
esac
