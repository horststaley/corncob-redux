#!/usr/bin/env bash
# Tries the workspace image: run in it from the top of a fresh checkout, with no network and as a user that isn't root, it
# builds the game's Release and runs every test, flies the game on a virtual display, draws a picture with the capture tool
# and builds the three N64 ROMs. What it makes stays in build/, build-capture/ and ports/n64/.
#
#   podman run --rm --network none --userns keep-id --user "$(id -u):$(id -g)" -v "$PWD:/work" -w /work IMAGE \
#     loop/check-workspace.sh
set -euo pipefail

jobs=$(nproc)
step() { printf '\n== %s\n' "$*"; }

if ((EUID == 0)); then
  echo "Run this as a user that isn't root, as a workspace's is." >&2
  exit 1
fi
# The loopback interface and no other.
if [[ $(ls /sys/class/net) != lo ]]; then
  echo "Run this with no network." >&2
  exit 1
fi

step "Release"
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON -DBoost_USE_STATIC_LIBS=ON \
  -DCORNCOB_STATIC_RUNTIME=ON -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache
cmake --build build --parallel "$jobs"

step "The tests"
ctest --test-dir build --output-on-failure --no-tests=error --parallel "$jobs" --timeout 600 --output-junit tests.xml
# The GPU renderer's tests skip themselves where there is no OpenGL, which the image has.
if grep -q '<skipped' build/tests.xml; then
  echo "A test was skipped: see above." >&2
  exit 1
fi

step "The game on a virtual display"
xvfb-run -a -s '-screen 0 1280x720x24' build/corncob --save-dir build/saves --no-sound --no-music --scale 1 \
  --scene white-sands-landing --renderer gpu --frame-times build/frame-times.csv
python3 tools/check_frame_times.py build/frame-times.csv --renderer gpu --describes 'scene white-sands-landing' \
  --lasting 31 --timed scene geometry draw

step "A picture"
cmake -S . -B build-capture -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DBoost_USE_STATIC_LIBS=ON -DCORNCOB_STATIC_RUNTIME=ON \
  -DCORNCOB_BUILD_CAPTURE=ON -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache
cmake --build build-capture --parallel "$jobs" --target corncob_capture
build-capture/corncob_capture --world=white_sands --eye=-7220,6,2.5 --at=-7212.9,15.3,2.2 --advance=.1 --hold --fov=70 \
  --size=640x360 --renderer=gpu --output=build-capture/crew.png
python3 - build-capture/crew.png << 'EOF'
import sys
import numpy
from PIL import Image

picture = numpy.asarray(Image.open(sys.argv[1]).convert("RGB"))
colours = len(numpy.unique(picture.reshape(-1, 3), axis=0))
print(f"{picture.shape[1]}x{picture.shape[0]}, {colours} colours")
# The original look is flat colours, so few are right; one alone is a blank picture.
sys.exit(picture.shape != (360, 640, 3) or colours < 2)
EOF

step "The N64 ROMs"
make -C ports/n64 -j"$jobs" corncob.z64 corncob-benchmark.z64 corncob-stills.z64
ls -l ports/n64/*.z64
