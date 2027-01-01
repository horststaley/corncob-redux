#!/usr/bin/env bash
# Checks that loop/fetch-sources.sh has each source CMakeLists.txt downloads, at the version named there: a workspace has no
# network to download another with.
set -euo pipefail
cd "$(dirname "$0")/.."

wrong=0
mapfile -t names < <(grep -oP '^\s*FetchContent_Declare\(\K\w+' CMakeLists.txt)
((${#names[@]})) || { echo "::error::CMakeLists.txt declares no source that this script can read" >&2; exit 1; }
for name in "${names[@]}"; do
  version=$(sed -n "/FetchContent_Declare($name\$/,/)/p" CMakeLists.txt | grep -oE 'SHA256=[0-9a-f]{64}|GIT_TAG +[^ )]+' || true)
  # fetch-sources.sh writes a tag as CMakeLists.txt does, and has a checksum alone, on its source's line.
  case $version in
    SHA256=*) pinned=$(grep -cE "^archive $name .* ${version#SHA256=}\$" loop/fetch-sources.sh || true) ;;
    GIT_TAG*) pinned=$(grep -cF "echo '$version' > \"\$folder/$name.version\"" loop/fetch-sources.sh || true) ;;
    *) pinned=0 ;;
  esac
  if ((pinned == 1)); then
    echo "$name: $version"
  else
    echo "::error::CMakeLists.txt takes $name at ${version:-an unknown version}, and loop/fetch-sources.sh doesn't: update it, or V3 Studio's workspaces can't build the game" >&2
    wrong=1
  fi
done
exit "$wrong"
