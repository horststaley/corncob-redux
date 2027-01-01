#!/usr/bin/env bash
# Checks that loop/fetch-sources.sh has each source CMakeLists.txt downloads, at the version named there: a workspace has no
# network to download another with.
set -euo pipefail
cd "$(dirname "$0")/.."

sources=$(mktemp -d)
trap 'rm -rf "$sources"' EXIT
loop/fetch-sources.sh "$sources"

wrong=0
lists=$(sed 's/#.*//' CMakeLists.txt)
mapfile -t -d '' declarations < <(grep -Pzo '(?m)^[ \t]*FetchContent_Declare[ \t]*\([^)]*\)' <<< "$lists")
# One that is written in a way not read here, or none at all, must not pass for lack of a look.
if ((${#declarations[@]} == 0 || ${#declarations[@]} != $(grep -ci FetchContent_Declare <<< "$lists"))); then
  echo "::error::loop/check-sources.sh can't read every FetchContent_Declare in CMakeLists.txt" >&2
  exit 1
fi
for declaration in "${declarations[@]}"; do
  # Its words, one space apart, as loop/offline.cmake compares them.
  read -r -d '' -a words <<< "${declaration//[()]/ }" || true
  name=${words[1]}
  same=1
  if [[ -f $sources/$name.version ]]; then
    while IFS= read -r line; do
      [[ " ${words[*]} " == *" $line "* ]] || same=0
    done < "$sources/$name.version"
  else
    same=0
  fi
  if ((same)); then
    echo "$name is the one CMakeLists.txt names"
  else
    echo "::error::loop/fetch-sources.sh doesn't have $name as CMakeLists.txt names it, so V3 Studio's workspaces can't build the game: ${words[*]}" >&2
    wrong=1
  fi
done
exit "$wrong"
