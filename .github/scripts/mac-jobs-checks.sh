#!/usr/bin/env bash
# Checks mac-jobs.sh's decisions, and that it knows every file of the ports the desktop build compiles.
set -euo pipefail
shopt -s inherit_errexit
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
# Android only, but for what the desktop tests compile.
expect skip pull_request ports/android/src/app.cpp ports/android/build-apk.sh ports/android/README.md .github/workflows/android.yml
expect light pull_request ports/android/src/app.cpp ports/android/src/gamepad.cpp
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

# A ports file that a shared one includes is shared too, so the desktop build must name it. Prints each include, in the
# folder it runs in, of one that it doesn't name.
unnamed_includes() {
  local shared ports file includes included path
  shared=$(grep -rhoE 'ports/[A-Za-z0-9_./-]+' CMakeLists.txt cmake src tests tools | sort -u)
  ports=$(find ports -type f)
  while IFS= read -r file; do
    [[ -f $file ]] || continue
    includes=$(sed -nE 's/^[[:space:]]*#[[:space:]]*include[[:space:]]*(["<][^">]+)[">].*/\1/p' "$file")
    while IFS= read -r included; do
      while IFS= read -r path; do
        if [[ ${path##*/} == "${included##*[/<\"]}" ]] && ! grep -qxF -e "$path" <<< "$shared" &&
          may_be "$included" "$path" "$shared"; then
          echo "$file includes ${included:1}, which may be $path"
        fi
      done <<< "$ports"
    done <<< "$includes"
  done <<< "$shared"
}

# may_be INCLUDED PATH SHARED: whether INCLUDED, which starts with its quote or bracket, may be the ports file PATH of the
# same name. In quotes, it always may. In angle brackets, it may be a standard header that a port has its own version of,
# so it counts only if it leads to PATH from a folder that may be on the desktop build's include path: the repository's
# root, src, or a ports folder, which the build must name to have it there.
may_be() {
  local folder
  [[ $1 == '<'* ]] || return 0
  while IFS= read -r folder; do
    [[ ! $folder/${1:1} -ef $2 ]] || return 0
  done <<< ".
src
$3"
  return 1
}

# expect_include PATH LINE: in a made-up repository, LINE in a shared file is reported as an include of PATH, or not at
# all if PATH is empty.
expect_include() {
  local got wanted=${1:+"ports/one/src/shared.c includes X, which may be $1"}
  printf '%s\n' "$2" > "$made_up/ports/one/src/shared.c"
  got=$(cd "$made_up" && unnamed_includes | sed -E 's/ includes [^,]+,/ includes X,/')
  if [[ $got == "$wanted" ]]; then
    echo "ok: ${1:-nothing} reported for $2"
  else
    echo "::error::the check of includes said \"$got\", not \"$wanted\", for $2"
    failures=$((failures + 1))
  fi
}

made_up=$(mktemp -d)
trap 'rm -r "$made_up"' EXIT
mkdir -p "$made_up"/{cmake,src,tests,tools,ports/one/src,ports/one/include,ports/two/include}
touch "$made_up"/ports/one/{src/named.h,src/unnamed.h,include/on_path.h} "$made_up/ports/two/include/mutex"
echo 'ports/one/src/shared.c ports/one/src/named.h ports/one/include' > "$made_up/CMakeLists.txt"
expect_include '' '#include "named.h"'
expect_include ports/one/src/unnamed.h '#include "unnamed.h"'
expect_include ports/one/include/on_path.h '#include "../include/on_path.h"'
expect_include ports/one/include/on_path.h '#include <on_path.h>'
expect_include ports/one/src/unnamed.h '#include <ports/one/src/unnamed.h>'
expect_include ports/one/src/unnamed.h '#include <../ports/one/src/unnamed.h>'
# A standard header, though another port has its own of that name.
expect_include '' '#include <mutex>'

found=$(unnamed_includes)
while IFS= read -r unnamed; do
  [[ -n $unnamed ]] || continue
  echo "::error::$unnamed, but the desktop build doesn't name that, so mac-jobs.sh would skip the Mac jobs for it"
  failures=$((failures + 1))
done <<< "$found"

(( failures == 0 )) || exit 1
echo "Every check passed."
