#!/usr/bin/env bash
# Checks mac-jobs.sh's decisions, and that it knows every file of the ports the desktop build compiles.
set -euo pipefail
cd "$(dirname "$0")/../.."

failures=0
# expect DECISION EVENT [FILE...]
expect() {
  local wanted=$1 event=$2 got
  shift 2
  got=$( (( $# == 0 )) || printf '%s\n' "$@")
  got=$(.github/scripts/mac-jobs.sh "$event" <<< "$got" 2> /dev/null) || got="exit $?"
  if [[ $got == "$wanted" ]]; then
    echo "ok: $wanted for $event ${*:-with no files}"
  else
    echo "::error::mac-jobs.sh said \"$got\", not \"$wanted\", for $event ${*:-with no files}"
    failures=$((failures + 1))
  fi
}

# iPhone only.
expect skip pull_request ports/ios/src/app.mm ports/ios/README.md ports/ios/simulator-run.sh .github/workflows/ios.yml
# iPhone files that the desktop tests compile.
expect light pull_request ports/ios/src/app.mm ports/ios/src/tilt.c
expect light pull_request ports/ios/include/libcxx_compat.h
# Nintendo 64 only.
expect skip pull_request ports/n64/src/main.c ports/n64/Makefile
# The game's own sources, alone or beside a port's.
expect light pull_request src/game/session.cpp
expect light pull_request ports/n64/Makefile src/game/session.cpp
# Documents only: the workflow's paths start no run for these, and beside a port's files they add nothing.
expect skip pull_request docs/capture.md README.md
expect skip pull_request docs/capture.md ports/n64/README.md
# Anything not known to be harmless.
expect light pull_request .github/workflows/build.yml
expect light pull_request assets/new.txt
expect light pull_request ports/new/README.md
expect light pull_request '"docs/\303\251.md"'
expect light pull_request
# Every other event.
expect full push docs/capture.md
expect full workflow_dispatch

# A ports file that a shared one includes, whichever way it names it, is shared too, so the desktop build must name it. Any
# ports file of the included name counts, which needs none of the compiler's include paths.
shared=$(grep -rhoE 'ports/[A-Za-z0-9_./-]+' CMakeLists.txt cmake src tests tools | sort -u)
ports=$(find ports -type f)
while IFS= read -r file; do
  [[ -f $file ]] || continue
  while IFS= read -r included; do
    while IFS= read -r path; do
      if [[ ${path##*/} == "${included##*/}" ]] && ! grep -qxF -e "$path" <<< "$shared"; then
        echo "::error::$file includes $included, which may be $path, but the desktop build doesn't name that, so mac-jobs.sh would skip the Mac jobs for it"
        failures=$((failures + 1))
      fi
    done <<< "$ports"
  done < <(sed -nE 's/^[[:space:]]*#[[:space:]]*include[[:space:]]*["<]([^">]+)[">].*/\1/p' "$file")
done <<< "$shared"

(( failures == 0 )) || exit 1
echo "Every check passed."
