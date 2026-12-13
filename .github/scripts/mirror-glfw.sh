#!/usr/bin/env bash
# Clones GLFW's master, which CMakeLists.txt fetches while configuring, into a local mirror, retrying if GitHub refuses,
# and has every later git command in the job fetch it from there.
set -euo pipefail

here="$(cd "$(dirname "$0")" && pwd)"
upstream=https://github.com/glfw/glfw.git
mirror="$RUNNER_TEMP/glfw.git"

"$here/retry.sh" bash -c 'rm -rf "$2" && git clone --quiet --bare --depth 1 --branch master "$1" "$2"' clone "$upstream" "$mirror"
echo "GLFW master is at $(git -C "$mirror" rev-parse HEAD)"

if command -v cygpath > /dev/null; then
  url="file:///$(cygpath -m "$mirror")"
else
  url="file://$mirror"
fi
{
  echo GIT_CONFIG_COUNT=1
  echo "GIT_CONFIG_KEY_0=url.$url.insteadOf"
  echo "GIT_CONFIG_VALUE_0=$upstream"
} >> "$GITHUB_ENV"
