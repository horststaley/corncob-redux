#!/usr/bin/env bash
# Decides which of the build workflow's Mac jobs run, from the event and, for a pull request, the files it changes, one
# to a line on standard input. Prints one word, and on standard error why:
#
#   full    macos-arm64 Debug and Release, and the Metal renderer's captures
#   light   macos-arm64 Release alone, a pull request's set while it is in review
#   skip    none: no file the pull request changes reaches a Mac build
#
#   git diff --name-only --no-renames BASE HEAD > changed.txt
#   .github/scripts/mac-jobs.sh pull_request < changed.txt
#
# A file counts as reaching the Mac builds unless it is listed here as one that doesn't. mac-jobs-checks.sh tests this.
set -euo pipefail

if [[ ${1:?the event} != pull_request ]]; then
  echo "this is not a pull request's run" >&2
  echo full
  exit 0
fi

cd "$(dirname "$0")/../.."
# The ports' own files that the desktop build and its tests name, such as the iPhone's tilt, which every platform tests.
shared=$(grep -rhoE 'ports/[A-Za-z0-9_./-]+' CMakeLists.txt cmake src tests tools)

files=0
while IFS= read -r file; do
  [[ -n $file ]] || continue
  files=$((files + 1))
  case $file in
    docs/* | README.md | style-guide.md | .github/CODEOWNERS | .github/workflows/ios.yml | .github/workflows/android.yml) continue ;;
    ports/ios/* | ports/android/* | ports/n64/*) grep -qxF -e "$file" <<< "$shared" || continue ;;
  esac
  echo "the change reaches the Mac builds with $file" >&2
  echo light
  exit 0
done
if (( files == 0 )); then
  echo "no changed files were listed, so the change may reach the Mac builds" >&2
  echo light
  exit 0
fi
echo "no changed file reaches the Mac builds" >&2
echo skip
