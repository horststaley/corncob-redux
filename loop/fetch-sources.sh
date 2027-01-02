#!/usr/bin/env bash
# Puts the sources that CMakeLists.txt downloads into FOLDER, for offline.cmake to hand to the build, each beside
# NAME.version: the words, a line each, by which CMakeLists.txt names what it wants. A change there is made here too.
#
#   loop/fetch-sources.sh FOLDER
set -euo pipefail

# CMakeLists.txt takes GLFW's master, which was this commit on 2026-12-31.
GLFW_COMMIT=92dcf4ce74f2e2554a98fea09be7c705c17daa5a

folder=$1
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

mkdir -p "$folder/glfw"
git init --quiet "$work/glfw"
git -C "$work/glfw" fetch --quiet --depth 1 https://github.com/glfw/glfw.git "$GLFW_COMMIT"
git -C "$work/glfw" archive FETCH_HEAD | tar -x -C "$folder/glfw"
printf '%s\n' 'GIT_REPOSITORY https://github.com/glfw/glfw.git' 'GIT_TAG master' > "$folder/glfw.version"

# NAME REPOSITORY COMMIT SHA256
archive() {
  curl --fail --location --retry 3 --silent --show-error -o "$work/$1.tar.gz" "https://codeload.github.com/$2/tar.gz/$3"
  echo "$4  $work/$1.tar.gz" | sha256sum --check
  mkdir -p "$folder/$1"
  tar -xzf "$work/$1.tar.gz" -C "$folder/$1" --strip-components=1 --no-same-owner
  echo "SHA256=$4" > "$folder/$1.version"
}
archive miniaudio mackron/miniaudio f40cf03f80cdb7e741d43e53b7e706e8c1394bcf 412326cf55133404cbfb81ec8974b10149dc68732ce5bdeee8ba9cfc2695d646
archive nuked_opl3 nukeykt/Nuked-OPL3 765ec962e473aeb767e4cba74ffdc8f588ffbfe8 2fad908c3904d3ef51b55e0d6a8980c7142942e2d0baa7e99bf038cf0a41199d
