#!/usr/bin/env bash
# Captures views with every modern look on, as GPU mode starts, with the CPU renderer and the GPU renderer: OpenGL on
# Linux, Metal on macOS. The metal-looks and gpu-every-look jobs run it at the same views, for metal-beside-gl to compare.
#
#   .github/scripts/every-look.sh CAPTURE_TOOL LABEL OUTPUT_DIRECTORY    writes VIEW-cpu.png and VIEW-gpu.png
#   .github/scripts/every-look.sh --flags                                prints the looks' flags
#   .github/scripts/every-look.sh --views                                prints the views' names, one to a line
set -uo pipefail

every='--haze --sun-lighting --smooth-edges --glow --aircraft-shadows --building-shadows --living-people --runway-detail --sharp-instruments
  --chase-hud --clouds --time-of-day-skies --prop-vapour --dust-smoke --ground-texture'
if [[ ${1:-} == --flags ]]; then
  echo $every
  exit 0
fi
clear='--world=white_sands --flight --hold --seed=7'
night='--world=other_worlds/midnight --flight --hold --seed=7'
# gpu-looks's stills of the replacement models, and GEN-49's landing at the moments the iOS simulator's stills hold, at
# the game's own field of view, which the app draws with, rather than the capture tool's.
views=(
  "tower|$clear --eye=-6900,-280,110 --at=-7209,160,165 --fov=70"
  "aircraft|$clear --pilot=-7700,-80,40 --attitude=180,0,0 --external --eye=-7655,-125,52 --at=-7700,-80,40 --fov=60"
  "aircraft-chase|--world=white_sands --flight --chase --advance=1 --seed=7"
  "runway-end|$clear --eye=-5560,-80,25 --at=-5900,-80,0 --fov=60"
  "low-pass|$clear --pilot=-6300,-80,15 --attitude=180,0,0 --external --eye=-6230,-150,22 --at=-6300,-60,0"
  "tower-night|$night --eye=-6900,-280,110 --at=-7209,160,165 --fov=70"
  "runway-end-night|$night --eye=-5560,-80,25 --at=-5900,-80,0 --fov=60"
  "landing-0|--scene=white-sands-landing --fov=94"
  "landing-12|--scene=white-sands-landing --advance=12 --fov=94"
  "landing-24|--scene=white-sands-landing --advance=24 --fov=94"
)
if [[ ${1:-} == --views ]]; then
  printf '%s\n' "${views[@]%%|*}"
  exit 0
fi
capture=${1:?the capture tool}
label=${2:?a label for the log}
out=${3:?the folder for the captures}
mkdir -p "$out" || exit 1

failed=0
for view in "${views[@]}"; do
  name=${view%%|*}
  arguments=${view#*|}
  for renderer in cpu gpu; do
    echo "$label $name $renderer"
    $capture $arguments $every --size=1920x1080 --renderer=$renderer --output="$out/$name-$renderer.png" > "$out/$name-$renderer.txt" || failed=1
  done
done
exit "$failed"
