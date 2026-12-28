#!/usr/bin/env bash
# Runs the iOS app's simulator tests, simulator-run.sh, on a Linux machine with an NVIDIA card, in x86Sim, in place of the
# iOS workflow's "ios / simulator runs" job. README.md, "On a Linux machine", tells how, and what to know first.
#
#   ports/ios/x86sim/x86sim.sh setup [--copy-from VOLUME]
#       makes the simulators, once: with Apple's iOS downloaded, which it asks a person about first, or copied from a podman
#       volume that holds x86Sim's data and cache folders, which is only read
#   ports/ios/x86sim/x86sim.sh run COMMIT|--run ID [--only PART]... [--out DIRECTORY] [--wait MINUTES]
#       tests the app that GitHub built of COMMIT, or in the workflow's run ID, by that commit's own scripts. With no app of
#       COMMIT, it takes one of an earlier commit from which it differs in nothing that goes into the app, and says so. PART
#       is iphone, duo, ipad or small, or one of the iPhone's parts, as simulator-run.sh --parts lists them. DIRECTORY, a
#       new or empty one, gets the logs, stills and results
#   ports/ios/x86sim/x86sim.sh remove
#       deletes the simulators, Apple's iOS and the container's image, but no results
#
# Ends with 0 if every run asked for passed, 1 if not, 2 if asked for something it doesn't know, 3 if GitHub has no app of
# that commit's files, and 4 if the machine had no room in time.
set -Eeuo pipefail
# What fails unforeseen ends this with 1, not with a status of its own, which could be one of the above.
trap 'exit 1' ERR

REPO=horststaley/corncob-redux
NAME=corncob-simulators                                               # The container, its image and its volume.
CPUS=12
MEMORY=24                                                             # GiB the container may use.
SPARE=16                                                              # GiB of memory left for the machine's other work.

here=$(dirname "$(realpath "$0")")
root=$(git -C "$here" rev-parse --show-toplevel)
machine=${MACHINE:-}                                                  # A folder in place of the machine's /, for checks.sh.
home=${CORNCOB_SIMULATORS_HOME:-${XDG_DATA_HOME:-$HOME/.local/share}/$NAME}

usage() { sed -n 's/^#   \(ports.*\)/\1/p' "$0"; }
say() { echo "== $*" >&2; }
die() { echo "$*" >&2; exit "${code:-1}"; }

# podman leaves a process behind, which is not to hold the lock.
podman() { command podman "$@" 9>&-; }

# Ends the container, whatever ended this. What an interrupted run has left so far is kept.
running=
stop() {
  trap - EXIT
  [[ -z $running ]] || out=$running collect || true
  podman rm --force --time 5 --ignore "$NAME" > /dev/null 2>&1 || true
  [[ -z ${work:-} ]] || rm -rf "${work:?}"
  # podman says 1 of one that isn't there, and more of what it can't tell.
  local there=0
  podman container exists "$NAME" || there=$?
  (( there == 1 )) || code=1 die "The container $NAME could not be removed, or podman could not tell: it may still be running."
}

# One command at a time, as a run takes all the room it may have: another waits for this one.
begin() {
  local tool
  for tool in podman git gh jq flock tar unzip; do
    # As a file: podman is a function here too.
    type -P "$tool" > /dev/null || die "This needs $tool, which isn't installed."
  done
  mkdir -p "$home"
  exec 9> "$home/lock"
  flock --nonblock 9 || { say "waiting for another of these to end"; flock 9; }
  trap stop EXIT
  trap 'exit 130' INT
  trap 'exit 143' TERM HUP
  # Left by one that was killed, as this one has the lock.
  podman rm --force --time 5 --ignore "$NAME" > /dev/null
  rm -rf "${home:?}"/work.*
  work=$(mktemp -d "$home/work.XXXXXX")
}

free_disk() { df --output=avail --block-size=1G "$(podman info --format '{{.Store.GraphRoot}}')" | tail -n 1 | tr -d ' '; }

# How many of the machine's processors had nothing to do, over ten seconds. Its load average tells less: it lags, and counts
# what waits for the disk.
free_processors() {
  { cat "$machine/proc/stat" && sleep 10 && cat "$machine/proc/stat"; } | awk '
    /^cpu / { sign = seen++ ? 1 : -1; for (i = 2; i <= 9; ++i) all += sign * $i; idle += sign * ($5 + $6) }
    /^cpu[0-9]/ { ++lines }
    END { if (seen != 2 || all <= 0 || !lines) exit 1; printf "%d\n", idle / all * lines / 2 }'
}

# Waits up to MINUTES until the machine has room for a run, with its other work's share left. Prints why it waits.
await_room() {
  local minutes=$1 why='' last='' memory processors disk
  local until=$(( SECONDS + minutes * 60 ))
  while :; do
    memory=$(awk '/^MemAvailable:/ { print int($2 / 1048576) }' "$machine/proc/meminfo")
    processors=$(free_processors) || processors=
    disk=$(free_disk) || disk=
    [[ $memory =~ ^[0-9]+$ && $processors =~ ^[0-9]+$ && $disk =~ ^[0-9]+$ ]] || die "This machine's free memory, processors or disk could not be read."
    if (( memory < MEMORY + SPARE )); then
      why="$memory GiB of memory are free, of the $(( MEMORY + SPARE )) wanted: $MEMORY for this and $SPARE for the rest"
    elif (( disk < 40 )); then
      why="$disk GiB of podman's disk are free, of the 40 wanted"
    elif (( processors < CPUS / 2 )); then
      # Half of what a run may use, as it gives way to the machine's other work.
      why="$processors of the machine's processors are free, of the $(( CPUS / 2 )) wanted"
    else
      return 0
    fi
    (( SECONDS < until )) || code=4 die "There was no room in $minutes minutes: $why."
    # Said again only when it is something else that is short.
    [[ ${why//[0-9.]/} == "${last//[0-9.]/}" ]] || say "waiting, up to $minutes minutes: $why"
    last=$why
    sleep 5
  done
}

# podman's own filter, and personality(ADDR_NO_RANDOMIZE): without that each simulated process keeps its own copy of the
# translated code, and memory runs out.
filter() {
  # What crashes is not to be dumped, 700 MB at a time: the core limit stays at the 1 that contain gives, at which the kernel
  # hands no dump to a program such as systemd-coredump. The simulated launchd sets it to 0, at which it does, so setting it
  # is answered as if it had been done.
  jq '.syscalls[].names -= ["prlimit64", "setrlimit"] | .syscalls += [
      {names: ["personality"], action: "SCMP_ACT_ALLOW", args: [{index: 0, value: 262144, op: "SCMP_CMP_EQ"}]},
      {names: ["prlimit64"], action: "SCMP_ACT_ALLOW", args: [{index: 1, value: 4, op: "SCMP_CMP_NE"}]},
      {names: ["prlimit64"], action: "SCMP_ACT_ALLOW", args: [{index: 1, value: 4, op: "SCMP_CMP_EQ"}, {index: 2, value: 0, op: "SCMP_CMP_EQ"}]},
      {names: ["prlimit64"], action: "SCMP_ACT_ERRNO", errnoRet: 0, args: [{index: 1, value: 4, op: "SCMP_CMP_EQ"}, {index: 2, value: 0, op: "SCMP_CMP_NE"}]},
      {names: ["setrlimit"], action: "SCMP_ACT_ALLOW", args: [{index: 0, value: 4, op: "SCMP_CMP_NE"}]},
      {names: ["setrlimit"], action: "SCMP_ACT_ERRNO", errnoRet: 0, args: [{index: 0, value: 4, op: "SCMP_CMP_EQ"}]}]' \
    "$machine/usr/share/containers/seccomp.json" > "$work/seccomp.json"
}

# The NVIDIA card's devices, and its driver's libraries, which have to be of the kernel's version.
graphics_card() {
  local node name path
  card=(--volume "$work/nv:/opt/nv:ro" --env LD_LIBRARY_PATH=/opt/nv --env VK_ICD_FILENAMES=/opt/nv/nvidia_icd.json
    --env __EGL_VENDOR_LIBRARY_FILENAMES=/opt/nv/10_nvidia.json)
  for node in /dev/nvidia0 /dev/nvidiactl /dev/nvidia-uvm /dev/nvidia-modeset; do
    [[ -e $machine$node ]] || die "This needs an NVIDIA graphics card, and $node isn't here."
    card+=(--device "$node")
  done
  for node in "$machine"/sys/class/drm/card? "$machine"/sys/class/drm/renderD*; do
    [[ $(basename "$(readlink -f "$node/device/driver")") != nvidia ]] || card+=(--device "/dev/dri/$(basename "$node")")
  done
  mkdir "$work/nv"
  while read -r name path; do
    cp --dereference "$path" "$work/nv/$name"
  done < <(ldconfig -p | sed -nE 's/^\s*(\S*nvidia\S*) \(libc6,x86-64.*=> (.*)$/\1 \2/p' | sort -u -k 1,1)
  cp --dereference "$machine"/usr/share/{vulkan/icd.d/nvidia_icd.json,glvnd/egl_vendor.d/10_nvidia.json} "$work/nv/"
}

# Starts the container for up to MINUTES, idle, with no network, no capabilities and no way to get any; podman's options
# after that. Commands are then run in it, all of which end with it.
contain() {
  local minutes=$1
  shift
  podman run --detach --rm --init --name "$NAME" --ulimit core=1:1 --timeout $(( minutes * 60 )) \
    --network none --cap-drop all --security-opt no-new-privileges --security-opt "seccomp=$work/seccomp.json" --user sim \
    --cpus "$CPUS" --cpu-shares 128 --memory "${MEMORY}g" --memory-swap "${MEMORY}g" --pids-limit 16000 --shm-size 8g \
    "$@" --entrypoint sleep "localhost/$NAME" infinity > /dev/null
}

# In the background, so that a signal ends this at once, and the container with it; and without the lock, which the shell
# that waits for podman would hold too.
within() {
  podman exec "$NAME" "$@" < /dev/null 9>&- &
  wait $!
}

# What the simulators are made by, to tell whether those in the volume are the ones that DEVICES, a devices.tsv, asks for.
made_by() { cat "$here/Containerfile" "$1" | sha256sum | cut -d ' ' -f 1; }

# Whether no container that runs has VOLUME.
idle() {
  local using
  using=$(podman ps --quiet --filter "volume=$1") && [[ -z $using ]]
}

# Copies the iOS builds, and what x86Sim translated of them, from the volume FROM: no simulator, nor what is on one. It is
# only read, and nothing in it may have changed meanwhile.
copy() {
  local from=$1
  podman volume exists "$from" || die "There is no volume $from."
  idle "$from" || die "A container is using $from, or podman could not tell: run this again once it has ended."
  say "copying the iOS builds from $from"
  echo copying > "$home/volume"
  podman volume create "$NAME" > /dev/null
  await_room 60
  contain 60 --volume "$from:/from:ro" --volume "$NAME:/sim"
  # shellcheck disable=SC2016 # The container's shell expands these.
  within sh -euc '
    mkdir -p /sim/data /sim/cache
    touch /sim/began
    cd /from
    set -- data/runtimes
    # The code translated of each build is in a folder of its own.
    for folder in cache/jc-*; do [ ! -d "$folder" ] || set -- "$@" "$folder"; done
    for folder; do cp -a "$folder" "/sim/${folder%/*}/"; done
    # Apart from the test of it, so that a find that fails fails the copy.
    changed=$(find "$@" -newercc /sim/began -print -quit)
    [ -z "$changed" ]' ||
    die "The iOS builds could not be copied whole, or changed meanwhile: run this again."
  podman rm --force --time 5 "$NAME" > /dev/null
  echo here > "$home/volume"
}

# Has iOS builds BUILDS downloaded from Apple, if a person at the terminal says so, by the only container with a network.
download() {
  local answer
  echo "This downloads iOS from Apple, for its simulators: builds ${1//$'\n'/ }."
  echo "Apple's terms allow its simulators and systems only on Apple's own computers. Whether to use them on this one is for"
  echo "whoever sets it up to decide."
  read -r -p "Is that you, and do you want to go on? Type yes: " answer 2> /dev/tty < /dev/tty ||
    die "A person has to run this, at a terminal."
  [[ $answer == yes ]] || die "Nothing was downloaded."
  podman volume exists "$NAME" || podman volume create "$NAME" > /dev/null
  echo here > "$home/volume"
  # Again before each container, as the one before, or the answer, can have taken long.
  await_room 60
  podman run --rm --init --name "$NAME" --timeout 14400 \
    --network slirp4netns:allow_host_loopback=false,enable_ipv6=false --dns 1.1.1.1 \
    --cap-drop all --cap-add NET_ADMIN,SETUID,SETGID,SETPCAP --security-opt "seccomp=$work/seccomp.json" \
    --cpus "$CPUS" --cpu-shares 128 --memory "${MEMORY}g" --memory-swap "${MEMORY}g" --pids-limit 4000 \
    --volume "$NAME:/sim" --volume "$here:/opt/corncob:ro" --entrypoint /opt/corncob/enter.sh "localhost/$NAME" \
    /opt/corncob/inside.sh fetch < /dev/null 9>&- &
  wait $!
}

setup() {
  local from='' missing free state had=1
  if (( $# )); then
    [[ $# == 2 && $1 == --copy-from ]] || { usage >&2; exit 2; }
    from=$2
  fi
  begin
  state=$(cat "$home/volume" 2> /dev/null) || true
  if podman volume exists "$NAME"; then
    [[ -n $state ]] || die "There is a volume $NAME that this didn't make."
    # A copy that was cut short.
    [[ $state != copying ]] || podman volume rm "$NAME" > /dev/null
  fi
  if ! podman volume exists "$NAME"; then
    free=$(free_disk)
    (( free >= 110 )) || code=4 die "This needs 110 GiB of podman's disk to be free, and $free are."
  fi
  await_room 60
  say "making the container's image"
  podman build --quiet --tag "localhost/$NAME" "$here" > /dev/null
  filter
  podman volume exists "$NAME" || had=0
  [[ -z $from ]] || (( had )) || copy "$from"
  missing=$(cut -f 3 "$here/devices.tsv" | sort -u)
  if podman volume exists "$NAME"; then
    await_room 60
    contain 10 --volume "$NAME:/sim" --volume "$here:/opt/corncob:ro"
    missing=$(podman exec "$NAME" /opt/corncob/inside.sh missing)
    podman rm --force --time 5 "$NAME" > /dev/null
  fi
  [[ -z $missing || -z $from ]] || (( ! had )) ||
    die "There is a volume $NAME already, without the iOS builds ${missing//$'\n'/ }. Run x86sim.sh remove first to have all copied from $from, or setup alone to download those."
  [[ -z $missing ]] || download "$missing"
  # Not ready while they are being made.
  echo here > "$home/volume"
  await_room 60
  graphics_card
  contain 180 "${card[@]}" --volume "$NAME:/sim" --volume "$here:/opt/corncob:ro"
  within /opt/corncob/inside.sh make
  echo "ready $(made_by "$here/devices.tsv")" > "$home/volume"
  say "ready"
}

# The files that differ between the commits or trees A and B, if none of them goes into the app; fails if any may, or if git
# can't tell. Any that isn't named here may: add none that the app is built from or by, such as the workflow.
outside_app() {
  local changed file
  # Without renames, a file moved out of the sources is one of theirs that has gone.
  changed=$(git -C "$root" diff-tree -r --no-renames --ignore-submodules=none --name-only "$1" "$2") || return
  while IFS= read -r file; do
    case $file in
      '') ;;
      ports/ios/x86sim/* | ports/ios/simulator-run.sh | ports/ios/simulator-send.sh | ports/ios/simulator-steps.sh) ;;
      ports/ios/simulator-steps-checks.sh | ports/ios/stand-in-receiver.py | ports/ios/read-telemetry.py) ;;
      tools/session-receiver/* | ports/ios/README.md | README.md | style-guide.md | docs/*.md) ;;
      *) return 1 ;;
    esac
  done <<< "$changed"
  echo "$changed"
}

# Downloads the app FOUND, which the run RUN of the iOS workflow built of the commit OF, or says why it can't be had.
download_app() {
  local found=$1 run=$2 of=$3 path fork built
  # From this repository's own iOS workflow: a fork's run, or another workflow, can name an artifact anything.
  IFS=$'\t' read -r path fork < <(gh api "repos/$REPO/actions/runs/$run" --jq '[.path, (.head_repository.id != .repository.id)] | @tsv')
  [[ $path == .github/workflows/ios.yml && $fork == false ]] || { echo "Run $run is not one of this repository's own iOS workflow."; return 1; }
  gh api "repos/$REPO/actions/artifacts/$found/zip" > "$work/app.zip" || { echo "Run $run's app could not be downloaded."; return 1; }
  # What GitHub builds for a pull request is its last commit merged with master, which is that very commit only while it
  # has all of master's. The build keeps the id of the files it was made from.
  built=$(unzip -p "$work/app.zip" source-tree.txt 2> /dev/null) || { echo "Run $run is from before the app was kept with what it was built from."; return 1; }
  [[ $built == "$(git -C "$root" rev-parse "$of^{tree}")" ]] || { echo "Run $run built its app of other files than $of's, as a pull request's run does once master has moved on.
Merge master, or have that commit itself built: gh workflow run ios.yml --ref BRANCH"; return 1; }
}

# Sets commit, or checks it, by the run of the iOS workflow that built its app, which it downloads. Where there is none of
# it, the newest app will do of a commit before it, on its branch or master's, that differs in nothing of the app's: that is
# then app_commit, and app_same what does differ.
find_app() {
  local ours apps='' found of why='' reason
  if [[ -n $run ]]; then
    commit=$(gh api "repos/$REPO/actions/runs/$run" --jq .head_sha) || code=3 die "GitHub has no run $run."
    found=$(gh api "repos/$REPO/actions/runs/$run/artifacts?name=corncob-redux-ios-simulator" \
      --jq '.artifacts[] | select(.expired | not) | .id' | sort --numeric-sort | tail -n 1)
    [[ -z $found ]] || apps="$found $run $commit"
  else
    [[ $commit =~ ^[0-9a-f]{7,40}$ ]] || { code=2 die "Name a commit by its id, 7 to 40 letters and digits, not $commit."; }
    # GitHub knows a commit by its beginning too, and has to have it, or it has no app of it.
    ours=$commit
    commit=$(gh api "repos/$REPO/commits/$commit" --jq .sha) || code=3 die "GitHub has no commit $ours."
    [[ $commit == "$ours"* ]] || code=2 die "$ours is the name of something else on GitHub. Give the commit's whole id."
    apps=$(gh api --paginate "repos/$REPO/actions/artifacts?name=corncob-redux-ios-simulator&per_page=100" \
      --jq '.artifacts[] | select(.expired | not) | "\(.id) \(.workflow_run.id) \(.workflow_run.head_sha)"' | sort --numeric-sort --reverse)
  fi
  git -C "$root" cat-file -e "$commit^{commit}" 2> /dev/null || git -C "$root" -c gc.auto=0 -c maintenance.auto=false fetch --quiet origin "$commit" ||
    code=3 die "The files of $commit could not be fetched, so no app can be held against them."
  # The commit's own first.
  app_commit=$commit app_same=
  while read -r found run of; do
    [[ $of == "$commit" ]] || continue
    ! why=$(download_app "$found" "$run" "$of") || return 0
  done <<< "$apps"
  while read -r found run of; do
    [[ -n $of && $of != "$commit" ]] && git -C "$root" merge-base --is-ancestor "$of" "$commit" 2> /dev/null &&
      app_same=$(outside_app "$of" "$commit") || continue
    if reason=$(download_app "$found" "$run" "$of"); then
      app_commit=$of
      return
    fi
    say "not the app of ${of:0:10}: $reason"
  done <<< "$apps"
  [[ -z $why ]] || code=3 die "$why"
  gh api "repos/$REPO/actions/runs?head_sha=$commit&per_page=20" \
    --jq '.workflow_runs[] | select(.path == ".github/workflows/ios.yml") | "The iOS workflow, \(.event): \(.status) \(.conclusion // "") \(.html_url)"' >&2 || true
  code=3 die "GitHub has no simulator app of $commit: it isn't built yet, or was over 7 days ago. Nor has it one of a commit before
it, as far as this clone's history goes, that differs in nothing the app is built from. To have it built:
gh workflow run ios.yml --ref BRANCH, on a branch whose last commit it is."
}

# Copies what the runs have left so far out of the container: plain files alone.
collect() {
  # shellcheck disable=SC2016 # The container's shell expands these.
  podman exec "$NAME" sh -c 'cd /sim/work && find out $([ -f out/status.txt ] || echo jobs) -type f -print0 |
    tar --create --null --files-from - --transform "s|^out/||"' 2> /dev/null |
    tar --extract --directory "$out" --no-same-owner --no-same-permissions
}

run() {
  local commit='' run='' app_commit='' app_same='' only=() out='' minutes=60 status=0 began
  while (( $# )); do
    case $1 in
      --run | --only | --out | --wait) (( $# >= 2 )) || { usage >&2; exit 2; } ;;&
      --run) run=$2; shift 2 ;;
      --only) only+=("$2"); shift 2 ;;
      --out) out=$2; shift 2 ;;
      --wait) minutes=$2; shift 2 ;;
      -*) usage >&2; exit 2 ;;
      *) [[ -z $commit ]] || { usage >&2; exit 2; }; commit=$1; shift ;;
    esac
  done
  [[ -n $commit && -z $run || -z $commit && $run =~ ^[0-9]+$ ]] && [[ $minutes =~ ^[0-9]+$ ]] || { usage >&2; exit 2; }
  begin
  # Only now, as another of these that had to end first may have filled it.
  if [[ -n $out ]]; then
    mkdir -p "$out"
    [[ -z $(ls -A "$out") ]] || code=2 die "$out has files in it already: give an empty or new folder."
  fi
  find_app
  git -C "$root" cat-file -e "$commit:ports/ios/x86sim/devices.tsv" 2> /dev/null || code=3 die "$commit is from before its scripts ran in x86Sim."
  mkdir "$work/repository"
  git -C "$root" archive "$commit" -- ports/ios tools/session-receiver | tar --extract --directory "$work/repository"
  chmod -R a+rX "$work/repository" "$work/app.zip"
  podman volume exists "$NAME" && podman image exists "localhost/$NAME" &&
    [[ $(cat "$home/volume" 2> /dev/null) == "ready $(made_by "$work/repository/ports/ios/x86sim/devices.tsv")" ]] ||
    die "The simulators that $commit wants aren't made here. Run x86sim.sh setup, of a checkout whose devices.tsv is that commit's"
  out=${out:-$home/results/$(date -u +%Y%m%d-%H%M%S)-${commit:0:10}}
  mkdir -p "$out"
  await_room "$minutes"
  filter
  graphics_card
  {
    if [[ $app_commit == "$commit" ]]; then
      echo "Commit $commit, its app from https://github.com/$REPO/actions/runs/$run"
    else
      echo "Commit $commit, with the app of $app_commit, from https://github.com/$REPO/actions/runs/$run"
      echo "That is the same app but for its build number and id, as nothing it is built from differs between the two, only:"
      sed 's/^/  /' <<< "${app_same:-no file at all}"
    fi
    echo "Parts: ${only[*]:-all}"
  } | tee "$out/run.txt" >&2
  began=$SECONDS
  # Over a layer that goes with the container, so that nothing a run does stays in the volume.
  contain 130 "${card[@]}" --volume "$NAME:/sim:O" --volume "$work/repository:/repository:ro" --volume "$work/app.zip:/app.zip:ro" \
    --env APP_ZIP=/app.zip
  running=$out
  within timeout --kill-after=10 7200 /repository/ports/ios/x86sim/inside.sh run ${only[@]+"${only[@]}"} || status=$?
  # A part it doesn't know, which it says: nothing was run, so nothing is left.
  (( status != 2 )) || { running=; rm "$out/run.txt"; exit 2; }
  collect || { say "What the runs left could not all be copied"; status=1; }
  running=
  # 0 is not taken from the command's end alone: the runs' own last file has to say it.
  [[ $(cat "$out/status.txt" 2> /dev/null) == 0 ]] || (( status )) || status=1
  say "$( (( status == 0 )) && echo Passed || echo FAILED) in $(( (SECONDS - began) / 60 )) min $(( (SECONDS - began) % 60 )) s: $out"
  (( status == 0 )) || exit 1
}

remove() {
  (( $# == 0 )) || { usage >&2; exit 2; }
  begin
  # Its own alone, and only while nothing else uses it.
  ! podman volume exists "$NAME" || podman volume rm "$NAME" > /dev/null
  podman image rm --ignore "localhost/$NAME" > /dev/null
  rm -f "$home/volume"
  say "removed. The results stay in $home/results until you delete them."
}

command=${1:-}
(( $# == 0 )) || shift
case $command in
  setup | run | remove) "$command" "$@" ;;
  *) usage >&2; exit 2 ;;
esac
