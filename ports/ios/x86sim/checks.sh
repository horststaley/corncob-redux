#!/usr/bin/env bash
# Checks this folder's scripts with no simulator, container or GitHub: on stand-ins for x86sim, podman and gh that note
# what they are asked. Needs bash, git, jq, unzip, zip, and python3 with Pillow.
#
# The groups of checks run at the same time; one can be run alone.
#
#   ports/ios/x86sim/checks.sh [GROUP]
set -uo pipefail
export LC_ALL=C

groups=(mac_tools simulators hinge watch runs stuck unsent receiver making host)
if (( $# == 0 )); then
  logs=$(mktemp -d) || exit 1
  problems=0 running=()
  for group in "${groups[@]}"; do
    "$0" "$group" > "$logs/$group" 2>&1 &
    running+=($!)
  done
  for (( i = 0; i < ${#groups[@]}; ++i )); do
    wait "${running[i]}" || problems=1
    cat "$logs/${groups[i]}"
  done
  rm -rf "${logs:?}"
  exit "$problems"
fi
[[ " ${groups[*]} " == *" $1 "* ]] || { echo "There is no group $1: they are ${groups[*]}" >&2; exit 1; }

here=$(cd "$(dirname "$0")" && pwd) || exit 1
ios=$(dirname "$here")
made=$(mktemp -d) || exit 1
trap 'rm -rf "${made:?}"' EXIT
problems=0
# Says whether ACTUAL is EXPECTED, or with has, has it in it, or with lacks, hasn't, for the check DESCRIPTION.
check() {
  local description=$1 actual=$2 how=$3 expected=$4
  if [[ $how == is && $actual == "$expected" || $how == has && $actual == *"$expected"* || $how == lacks && $actual != *"$expected"* ]]; then
    echo "ok: $description"
  else
    echo "FAILED: $description: $actual"
    problems=1
  fi
}

mkdir -p "$made/bin" "$made/tools"
export MADE=$made
asked() { cat "$made/asked" 2> /dev/null; }
fresh() { rm -f "$made/asked"; }

# x86Sim, whose screenshot is of the size in MADE/size, or of the app's icon, blank while the process in MADE/blank runs.
# Its iPhone Duo's screen in use, the angle in MADE/shown, is the one that goes with its hinge's in MADE/angle, but later
# where MADE/slow is. The inner one is blank until backboardd has been restarted as often as MADE/dark says.
cat > "$made/bin/x86sim" << 'STAND_IN'
#!/usr/bin/env python3
import json, os, pathlib, sys
made = pathlib.Path(os.environ["MADE"])
arguments = sys.argv[1:]
with open(made / "asked", "a") as asked:
    print("x86sim", *arguments, file=asked)
if "screenshot" in arguments:
    from PIL import Image, ImageDraw
    size = (made / "size").read_text() if (made / "size").exists() else "1206 2622"
    dark = False
    if arguments[1].endswith("-duo"):
        inner = (made / "shown").exists() and float((made / "shown").read_text()) > 85
        size = "2853 2007" if inner else "1398 2034"
        dark = inner and (made / "dark").exists()
        if (made / "late").exists():
            (made / "late").rename(made / "shown")
    picture = Image.new("RGB", tuple(map(int, size.split())))
    if not dark:
        across = Image.linear_gradient("L").resize(picture.size)
        picture = Image.merge("RGB", (across, across.rotate(180), Image.linear_gradient("L").rotate(90).resize(picture.size)))
    if "--target" in arguments:
        # Blank, its glass is as the wallpaper behind it, blue here.
        picture = Image.new("RGB", (90, 90), (60, 120, 240))
        if not (made / "blank").exists() or not pathlib.Path("/proc", (made / "blank").read_text()).exists():
            ImageDraw.Draw(picture).rectangle((30, 40, 60, 55), (240, 180, 40))
    picture.save(arguments[arguments.index("screenshot") + 1], format="PNG")
# A launch that the phone doesn't answer: of any app where MADE/hung is, and of the game alone where MADE/unanswered is.
if "launch" in arguments and ((made / "hung").exists() or (made / "unanswered").exists() and "com.apple.Preferences" not in arguments):
    app = next(word for word in arguments if word.startswith("com.") or word == "a.game")
    print(f"x86sim launch: FrontBoard did not answer in 30 s; {app} is not running (x86sim logs {app})", file=sys.stderr)
    (made / "launched").touch()
    sys.exit(1)
if "get_app_container" in arguments:
    print(made / "data")
if arguments[2:4] == ["wait", "home"] and (made / "homeless").exists():
    sys.exit(1)
if arguments[:2] == ["saved", "save"]:
    saved = pathlib.Path(os.environ["X86SIM_DATA"], "var/saved", arguments[3])
    saved.mkdir(exist_ok=True)
    (saved / "saved.json").touch()
if arguments[-1:] == ["ps"]:
    print("some processes" if (made / "started").exists() else f"x86sim: {arguments[1]} is not running (no launchd_sim of it)")
    sys.exit()
if arguments[-2:-1] == ["ps"]:
    label = arguments[-1]
    print("   PID  HOSTPID   PPID   RSS MB   PSS MB  CPU%   ST    UP s  NAME (LABEL)")
    # Of a number that no process can have.
    print(f"     7  9999999      1     10.0      5.0     0    S      10  Another (com.apple.Another.{label})")
    print(f"     8  {(made / label).read_text().strip()}      1     10.0      5.0     0    S      10  One ({label})")
if arguments[:1] == ["recover"] and "backboardd" in arguments and (made / "dark").exists():
    times = int((made / "dark").read_text()) - 1
    (made / "dark").write_text(str(times)) if times else (made / "dark").unlink()
if arguments[:1] == ["start"]:
    if (made / "refuses").exists():
        print("no room: load 44.5, a boot needs it under 24.0")
        sys.exit(1)
    print("booting (pid 1)")
    if "X86SIM_CACHE" in os.environ:
        pathlib.Path(os.environ["X86SIM_CACHE"], f"launcher-boot-device-a64-{arguments[1]}.log").write_text("SpringBoard is up\n")
if arguments == ["mcp"]:
    for line in sys.stdin:
        message = json.loads(line)
        if message.get("method") == "tools/call":
            angle = made / "angle"
            shown = made / "shown"
            wanted = message["params"]["arguments"]
            before = float(angle.read_text()) if angle.exists() else 0
            after = before if (made / "stuck").exists() else float(wanted["angle"])
            angle.write_text(str(after))
            if not shown.exists():
                shown.write_text(str(before))
            if (before > 85) != (after > 85):
                (made / "late" if (made / "slow").exists() else shown).write_text(str(after))
            if not wanted["phone"].endswith("-duo"):
                print(json.dumps({"id": message["id"], "result": {"isError": True}}), flush=True)
                continue
            # What it says of the screen goes by the hinge alone.
            screen = "inner" if after > 85 else "outer"
            print(json.dumps({"id": message["id"], "result": {"structuredContent": {"screen": screen}}}), flush=True)
        elif "id" in message:
            print(json.dumps({"id": message["id"], "result": {}}), flush=True)
sys.exit(int((made / "ends").read_text()) if (made / "ends").exists() else 0)
STAND_IN
chmod +x "$made/bin/x86sim"
PATH=$made/bin:$PATH

# The stand-ins for the Mac's tools.
mac_tools() {
  local PATH=$here/bin:$PATH picture=$made/tools/picture.png

  python3 -c 'import sys; from PIL import Image; p = Image.new("RGB", (4, 6)); p.putpixel((3, 0), (255, 0, 0)); p.save(sys.argv[1])' "$picture"
  check "sips: a picture's size" "$(sips -g pixelWidth -g pixelHeight "$picture" | awk '/pixelWidth/ {w = $2} /pixelHeight/ {h = $2} END {print w, h}')" is "4 6"
  sips --rotate 270 "$picture" > /dev/null
  check "sips: a turn of 270 degrees is clockwise, so the right edge is then the top" \
    "$(python3 -c 'import sys; from PIL import Image; p = Image.open(sys.argv[1]); print(p.size, p.getpixel((0, 0)))' "$picture")" is "(6, 4) (255, 0, 0)"
  sips -s format bmp -z 32 32 "$picture" --out "$made/tools/small.bmp"
  check "sips: a small copy is a BMP that simulator-steps.sh counts the colours of" \
    "$(source "$ios/simulator-steps.sh"; (( $(python3 -I -c "$count_colours" "$made/tools/small.bmp") > 1 )) && file -b "$made/tools/small.bmp" | cut -d, -f 1-2)" is "PC bitmap, Windows 3.x format"
  sips --flip horizontal "$picture" 2> /dev/null
  check "sips: anything else is refused" "$?" is 64

  python3 -c 'import plistlib, sys; plistlib.dump({"CFBundleIdentifier": "a.game", "CorncobSessionReceiver": ""}, open(sys.argv[1], "wb"), fmt=plistlib.FMT_BINARY)' "$made/tools/Info.plist"
  plutil -replace CorncobSessionReceiver -string "http://127.0.0.1:1" "$made/tools/Info.plist"
  plutil -insert NSAppTransportSecurity -json '{"NSAllowsArbitraryLoads": true}' "$made/tools/Info.plist"
  check "plutil: a key is read, set and added" "$(plutil -extract CFBundleIdentifier raw "$made/tools/Info.plist") $(python3 -c 'import plistlib, sys; p = plistlib.load(open(sys.argv[1], "rb")); print(p["CorncobSessionReceiver"], p["NSAppTransportSecurity"])' "$made/tools/Info.plist")" \
    is "a.game http://127.0.0.1:1 {'NSAllowsArbitraryLoads': True}"
  plutil -extract Nothing raw "$made/tools/Info.plist" 2> /dev/null
  check "plutil: a key that isn't there fails" "$?" is 1
  plutil -lint "$made/tools/Info.plist" 2> /dev/null
  check "plutil: anything else is refused" "$?" is 64
  mkdir "$made/tools/a.app" && ditto "$made/tools/a.app" "$made/tools/b.app" && ditto "$made/tools/a.app" "$made/tools/b.app" 2> /dev/null
  check "ditto: a folder is copied, but never into one that is there" "$? $(ls "$made/tools/b.app")" is "64 "
}

# simctl's stand-in, and devicehubctl's finger.
simulators() {
  local PATH=$here/bin:$PATH on=device-a64-run-duo places

  fresh
  xcrun simctl boot $on > "$made/boot.log"
  xcrun simctl bootstatus $on -b
  xcrun simctl install $on an.app
  xcrun simctl get_app_container $on a.game data > /dev/null
  xcrun simctl spawn $on launchctl list
  xcrun simctl launch --console-pty --terminate-running-process $on a.game --seconds=8
  xcrun simctl launch $on com.apple.springboard
  xcrun simctl terminate $on a.game
  xcrun simctl shutdown $on
  check "simctl: each command is x86Sim's own" "$(asked | sed 's|/[^ ]*\.png|A.png|')" is "x86sim --phone $on ps
x86sim start run-duo --wait 590
x86sim --phone $on wait home 590
x86sim --phone $on install an.app
x86sim --phone $on screenshot A.png --target Corncob --populated=60
x86sim --phone $on get_app_container a.game data
x86sim --phone $on spawn launchctl list
x86sim --phone $on launch --console-pty --terminate-running-process a.game --seconds=8
x86sim --phone $on home
x86sim --phone $on terminate a.game
x86sim stop run-duo"
  fresh
  local refused='' command
  for command in "simctl erase $on" "simctl io $on recordVideo a.mov" "simctl io $on screenshot --display=2 a.png" "simctl io $on screenshot --type=png a.png" \
      "simctl boot F852F897-E237-4900-A00E-504F5C61EED1" "simctl list -j" "xcodebuild"; do
    # shellcheck disable=SC2086 # Its words.
    xcrun $command 2> /dev/null
    refused+="$? "
  done
  check "simctl: anything else is refused, and x86Sim not asked" "$refused$(asked)" is "64 64 64 64 64 64 64 "
  fresh
  BOOT_WAIT=2400 BOOT_LOG=$made/boots.log xcrun simctl boot $on
  check "simctl: what x86Sim says of a boot is kept, and it waits as long as it is told" "$? $(cat "$made/boots.log") $(asked | tail -n 1)" is "0 booting (pid 1) x86sim start run-duo --wait 2400"
  # An app's icon that stays blank until one of the two that are ended is, or for good.
  local label culprit ended
  for culprit in com.apple.PosterBoard com.apple.iconservices.iconservicesagent none; do
    for label in com.apple.PosterBoard com.apple.iconservices.iconservicesagent none; do
      sleep 300 & echo $! > "$made/$label"
      disown
    done
    tr -d '\n' < "$made/$culprit" > "$made/blank"
    BOOT_LOG=$made/logs-boot.log ICON_WAIT=0 xcrun simctl install $on an.app 2> "$made/said"
    ended="$? $(grep -c '^::warning::' "$made/said") $(grep -c '^::error::' "$made/said")"
    for label in com.apple.PosterBoard com.apple.iconservices.iconservicesagent none; do
      kill "$(cat "$made/$label")" 2> /dev/null && ended+=" kept" || ended+=" ended"
    done
    case $culprit in
      *PosterBoard) check "simctl: an icon that stays blank has PosterBoard ended, which is said" "$ended" is "0 1 0 ended kept kept" ;;
      *agent) check "simctl: and then the icons' own process" "$ended" is "0 2 0 ended ended kept" ;;
      none) check "simctl: an install whose icon is blank after that fails, and the icon's picture is kept" "$ended $(find "$made" -name logs-icon.png -printf '%f')" is "1 2 1 ended ended kept logs-icon.png" ;;
    esac
  done
  rm "$made/blank"
  touch "$made/homeless"
  xcrun simctl bootstatus $on -b
  check "simctl: one that never comes is" "$?" is 1
  rm "$made/homeless"
  touch "$made/started"
  fresh
  xcrun simctl boot $on 2> /dev/null
  check "simctl: a simulator that runs isn't booted again" "$? $(asked | grep -c start)" is "149 0"
  rm "$made/started"
  echo 3 > "$made/ends"
  xcrun simctl terminate $on a.game
  check "simctl: x86Sim's own exit status is passed on" "$?" is 3
  rm "$made/ends"

  # The finger: where the menus' Options is, by simulator-steps.sh, comes out there on the glass of an iPhone held
  # landscape right, whichever way up the screenshot is.
  source "$ios/simulator-steps.sh"
  local screen="screen: 874x402 points at 3x, safe area insets top 0 left 62 bottom 20 right 62, landscape right, size" size
  for size in "2622 1206" "1206 2622"; do
    echo "$size" > "$made/size"
    fresh
    # shellcheck disable=SC2046,SC2086
    places=$(python3 -I -c "$touch_places" "$screen" $size $(python3 -I -c "$menu_places" "$screen"))
    # shellcheck disable=SC2086
    set -- $places
    devicehubctl device-a64-run-hands touch "$1" "$2" && devicehubctl device-a64-run-hands drag "$3" "$4" "$5" "$6"
    check "devicehubctl: the finger goes where it is meant, by a screenshot of $size" "$(asked | grep -v screenshot)" is "x86sim --phone device-a64-run-hands tap 232 872
x86sim --phone device-a64-run-hands swipe 232 872 747 872 500"
  done

}

# The iPhone Duo's hinge, and the screenshots of its two screens.
hinge() {
  local PATH=$here/bin:$PATH on=device-a64-duo

  devicehubctl $on hinge 180
  check "devicehubctl: the hinge is opened, and the inner screen is then in use" "$? $(cat "$made/angle")" is "0 180.0"
  xcrun simctl io $on screenshot --display=3 "$made/inner.png"
  check "simctl: a screenshot is taken of the inner screen" "$?" is 0
  xcrun simctl io $on screenshot --display=primary "$made/outer.png" 2> /dev/null
  check "simctl: but none of the outer one, not in use" "$? $(find "$made" -name outer.png)" is "1 "
  touch "$made/slow"
  fresh
  devicehubctl $on hinge 0
  check "devicehubctl: a shut phone's outer screen is waited for" "$? $(cat "$made/shown") $(asked | grep -c mcp)" is "0 0.0 1"
  rm "$made/slow"
  xcrun simctl io $on screenshot --display=primary "$made/outer.png"
  check "simctl: a screenshot of the outer screen leaves the phone shut" "$? $(cat "$made/angle") $(find "$made" -name outer.png -printf '%f')" is "0 0.0 outer.png"
  xcrun simctl io $on screenshot --display=3 "$made/other.png" 2> /dev/null
  check "simctl: and there is none of the inner one then" "$? $(find "$made" -name other.png)" is "1 "
  local -x HINGE_WAIT=1
  echo 1 > "$made/dark"
  devicehubctl $on hinge 180 2> "$made/said"
  check "devicehubctl: an inner screen that stays blank fails, whatever x86Sim says" "$? $(cat "$made/said")" is "1 The hinge was moved to 180.0 degrees, but the screen in use, of 2853x2007, is blank"
  rm "$made/dark"
  devicehubctl $on hinge 0
  touch "$made/stuck"
  devicehubctl $on hinge 180 2> "$made/said"
  check "devicehubctl: a hinge that doesn't move fails" "$? $(cat "$made/said")" is "1 The hinge was moved to 180.0 degrees, but the screen in use, of 1398x2034, is not the one for that"
  rm "$made/stuck"
  devicehubctl device-a64-run-hands hinge 180 2> /dev/null
  check "devicehubctl: so does one that isn't there" "$?" is 1
}

# watch.py, on counters that change while it looks.
watch() {
  local machine=$made/machine group=$made/machine/sys/fs/cgroup counted watching
  mkdir -p "$group" "$machine/proc/pressure" "$made/runs"
  touch "$made/runs/flight-cpu.log" "$made/watched.csv"
  # As a log that is renamed between being listed and being looked at.
  ln -s gone "$made/runs/renamed.log"
  count() { # processors' seconds, the cap's ms, the disk's ms for all of it, the machine's hundredths; each file whole at once
    printf 'usage_usec %d\nthrottled_usec %d\n' $(( $1 * 1000000 )) $(( $2 * 1000 )) > "$made/new" && mv "$made/new" "$group/cpu.stat"
    printf 'some avg10=0.00 total=%d\nfull avg10=0.00 total=%d\n' $(( $3 * 2000 )) $(( $3 * 1000 )) > "$made/new" && mv "$made/new" "$group/io.pressure"
    echo "cpu $4 0 0 $(( 2400 - $4 )) 0 0 0 0 0 0" > "$made/new" && mv "$made/new" "$machine/proc/stat"
  }
  lines() { # Waits until the record has more than so many.
    for (( i = 0; i < 300; ++i )); do (( $(wc -l 2> /dev/null < "$made/watched.csv") > $1 )) && return; sleep 0.1; done
  }
  count 10 0 0 0
  MACHINE=$machine "$here/watch.py" record "$made/watched.csv" "$made/runs" &
  watching=$!
  # It has looked once by the time its first line, the columns' names, is there.
  lines 0
  count 13 250 400 800
  lines 3
  kill "$watching"
  # Over all its lines, each for as long as it was, however late a busy machine made it.
  counted=$(python3 -I -c 'import csv, sys
rows = list(csv.DictReader(open(sys.argv[1])))
print(rows[0]["run"], *(round(sum(float(row[name] or -1) * (1 if name == "held_back_ms" else 1 + float(row["late_ms"]) / 1000) for row in rows)) for name in sys.argv[2:]))' \
    "$made/watched.csv" cpus held_back_ms io_some_% io_full_% machine_cpus)
  check "watch: what grew in a second is told by its run" "$counted" is "flight-cpu 3 250 80 40 8"
  check "watch: what there is no telling of is left out" "$(python3 -I -c 'import csv, sys; print(list(csv.DictReader(open(sys.argv[1])))[0]["memory_full_%"] or "none")' "$made/watched.csv")" is none
}

# What the runs in the container are checked with: a copy of the scripts whose simulator-run.sh is a stand-in with the same
# parts, and inside, which runs them.
container() {
  tree=$made/tree/ports/ios machine=$made/container
  mkdir -p "$tree" "$machine/proc/self" "$machine/sys/class/net/lo" "$machine/sys/fs/cgroup" "$machine/proc/pressure" "$made/cache" "$made/app/Corncob.app"
  cp -r "$here" "$tree/"
  { echo '#!/usr/bin/env bash'; sed -n '/^roles=/,/^fi$/p' "$ios/simulator-run.sh"; } > "$tree/simulator-run.sh"
  # It notes when it began and ended; it fails, ends early or leaves a part out as MADE/runs-PART says.
  cat >> "$tree/simulator-run.sh" << 'STAND_IN'
mkdir -p "$2/telemetry"
IFS=$'\t' read -r role udid model <<< "$SIMULATORS"
echo "$role on $udid, $model${IPHONE_PARTS:+: $IPHONE_PARTS}" >> "$MADE/runs"
parts=$role
[[ $role != iphone ]] || parts=$(printf 'iphone:%s ' $IPHONE_PARTS)
name=${udid#device-a64-run-}
echo "begun $name" >> "$MADE/order"
# While the flights are made, 8 of 24 processors are busy for ten seconds, 3 of them with the container's own work.
if [[ $name == flights ]]; then
  sed -i -E 's/^cpu .*/cpu 5000 1000 1000 90000 70000 500 500 0 0 0/' "$MACHINE/proc/stat"
  printf 'usage_usec 40000000\nthrottled_usec 0\n' > "$MACHINE/sys/fs/cgroup/cpu.stat"
fi
# Those after the flights wait until as many as MADE/together says have begun, which only comes if they are made at once.
for (( waited = 0; waited < 200; ++waited )); do
  [[ $name != flights ]] && (( $(grep -c '^begun [^f]' "$MADE/order") < $(cat "$MADE/together" 2> /dev/null || echo 0) )) || break
  sleep 0.1
done
sleep 0.3
if [[ $name == flights ]]; then
  # A flight of 3 s with a freeze of 1.5 s after its first second, and its log, the newest while it is recorded.
  printf '# shown\nframe,start_s,total_ms\n0,0.0,900\n1,0.9,200\n2,1.1,16\n3,2.6,16\n' > "$2/flight-gpu-frame-times.log"
  touch "$2/flight-gpu.log"
  sleep 0.5
fi
if [[ $name == "$(cat "$MADE/launches" 2> /dev/null)" ]]; then
  x86sim --phone "$udid" launch --console-pty a.game > "$2/first.log" 2>&1 || { echo "::error::Sending sessions: the run first ended with $?"; failed=1; }
  # What an app says as it begins, before a launch of its that isn't answered.
  [[ ! -e $MADE/began ]] || { echo "the app began" | cat - "$2/first.log" > "$2/new" && mv "$2/new" "$2/first.log"; }
  # The steps that would follow, each of which would wait: a child's too.
  [[ -z ${failed:-} ]] || sleep "$(cat "$MADE/goes-on")" || exit
fi
echo "ended $name" >> "$MADE/order"
echo "$name" | tee "$2/warm-up-$role.log" "$2/telemetry/$name.log" > "$2/$name.png"
status=${failed:-0}
for part in $parts; do
  case $(cat "$MADE/part-$part" 2> /dev/null) in
    fails) echo "::error::$part went wrong"; status=1 ;;
    unmade) continue ;;
  esac
  echo "$part" >> "$2/parts.txt"
done
exit "$status"
STAND_IN
  chmod +x "$tree/simulator-run.sh"
  touch "$made/app/Corncob.app/Info.plist"
  (cd "$made/app" && zip -qr Corncob-simulator.zip Corncob.app && zip -q "$made/app.zip" Corncob-simulator.zip)
  printf 'Cap%s:\t0000000000000000\n' Inh Prm Eff Bnd Amb > "$machine/proc/self/status"
  printf 'NoNewPrivs:\t1\n' >> "$machine/proc/self/status"
  inside() {
    rm -f "$made/runs" "$made/order"
    { echo "cpu 0 0 0 80000 64000 0 0 0 0 0"; printf 'cpu%d 0 0 0 0 0 0 0 0 0 0\n' {0..23}; } > "$machine/proc/stat"
    printf 'usage_usec 10000000\nthrottled_usec 0\n' > "$machine/sys/fs/cgroup/cpu.stat"
    printf 'some avg10=0.00 avg60=0.00 avg300=0.00 total=0\nfull avg10=0.00 avg60=0.00 avg300=0.00 total=0\n' |
      tee "$machine"/sys/fs/cgroup/{cpu,io,memory}.pressure "$machine"/proc/pressure/{cpu,io,memory} > /dev/null
    fresh
    MACHINE=$machine WORK=$made/work APP_ZIP=$made/app.zip X86SIM_DATA=$made/data X86SIM_CACHE=$made/cache WATCH_EVERY=0.1 "$tree/x86sim/inside.sh" run "$@" > "$made/said" 2>&1
  }
}

# The runs in the container.
runs() {
  local tree machine
  container

  echo 5 > "$made/together"
  inside
  check "inside: every part passes" "$? $(cat "$made/work/out/status.txt") $(tail -n 1 "$made/work/out/results.txt" | cut -d ' ' -f 1)" is "0 0 Passed"
  rm "$made/together"
  check "inside: each part is made once, by its role's simulator" "$(sort "$made/runs")" is "duo on device-a64-run-duo, iPhone Duo
ipad on device-a64-run-ipad, iPad Pro 11-inch (M5) (16GB)
iphone on device-a64-run-flights, iPhone 18 Pro: flights shaky
iphone on device-a64-run-hands, iPhone 18 Pro: walking landing session pages
iphone on device-a64-run-menus, iPhone 18 Pro: menus slides crash controls
iphone on device-a64-run-sending, iPhone 18 Pro: home missions records sending
small on device-a64-run-small, iPhone 17e"
  check "inside: the timed flights are alone" "$(head -n 2 "$made/order" | tr '\n' ' ')" is "begun flights ended flights "
  check "inside: how busy the machine's other work was meanwhile is in the results" "$(grep '^flights: ' "$made/work/out/results.txt")" has " s, beside other work on 5.0 of the machine's 24 processors"
  check "inside: where that can't be told, they say so" "$(grep '^duo: ' "$made/work/out/results.txt")" has " s, how busy the machine was could not be told"
  check "inside: others are made at the same time" "$(sed -n '3,7p' "$made/order" | grep -c begun)" is 5
  check "inside: what they leave is in one folder, with files of the same name kept apart" "$(cd "$made/work/out/simulator" && find . -type f | sort | tr '\n' ' ')" \
    is "./duo.png ./flight-gpu-frame-times.log ./flight-gpu.log ./flights.png ./hands.png ./ipad.png ./menus.png ./sending.png ./small.png ./telemetry/duo.log ./telemetry/flights.log ./telemetry/hands.log ./telemetry/ipad.log ./telemetry/menus.log ./telemetry/sending.log ./telemetry/small.log ./warm-up-duo.log ./warm-up-ipad.log ./warm-up-iphone-hands.log ./warm-up-iphone-menus.log ./warm-up-iphone-sending.log ./warm-up-iphone.log ./warm-up-small.log "
  check "inside: every simulator is deleted" "$(asked | grep -c 'device delete run-.* --stop')" is 7

  check "inside: the timed flights' freezes are in the results, beside what they had of the machine" "$(grep '^| flight-gpu ' "$made/work/out/results.txt")" has "| flight-gpu | 1 | 1.5 | 1.5 | 0 | 0 / 0 | 0 / 0 | 0 / 0 |"
  check "inside: which say that they measure no speed" "$(cat "$made/work/out/results.txt")" has "no measure of the app's: GitHub's Macs give that."
  check "inside: nothing goes on recording" "$(pgrep -fc "$tree/x86sim/watch.py")" is 0
  check "inside: each boot's own log is kept" "$(cat "$made/work/out/logs/duo-boot.log")" is "booting (pid 1)
SpringBoard is up"
  touch "$made/refuses"
  inside small
  check "inside: a phone that x86Sim doesn't start fails, and the results say why" "$? $(ls "$made/runs" 2> /dev/null) $(sed -E 's/ in [0-9]+ s:/ in N s:/' "$made/work/out/results.txt")" \
    has "1  small.log:::error::x86Sim did not start the iPhone 17e in N s: no room: load 44.5, a boot needs it under 24.0"
  rm "$made/refuses"

  inside duo crash
  check "inside: parts can be made alone, and the results say so" "$? $(sort "$made/runs" | tr '\n' ';') $(grep -c '^Only some' "$made/work/out/results.txt")" \
    is "0 duo on device-a64-run-duo, iPhone Duo;iphone on device-a64-run-menus, iPhone 18 Pro: crash; 1"
  # An iPhone Duo whose inner screen iOS leaves blank until backboardd has been restarted, or for good.
  local -x HINGE_WAIT=1
  echo 1 > "$made/dark"
  inside duo
  check "inside: a Duo whose inner screen stays blank has backboardd restarted before its run, shut, and the results say so" \
    "$? $(grep -c '^duo.log:::warning::The iPhone Duo could not be unfolded' "$made/work/out/results.txt") $(asked | grep -c 'recover run-duo --service backboardd --wait 120') $(cat "$made/shown") $(cat "$made/runs")" \
    is "0 1 1 0.0 duo on device-a64-run-duo, iPhone Duo"
  echo 9 > "$made/dark"
  inside duo
  check "inside: one that stays so with that done twice fails, and has no run" \
    "$? $(grep -c '^duo.log:::warning::' "$made/work/out/results.txt") $(grep -c '^duo.log:::error::The iPhone Duo could not be unfolded' "$made/work/out/results.txt") $(ls "$made/runs" 2> /dev/null)" is "1 2 1 "
  rm "$made/dark"
  printf '#!/bin/sh\ncase "$*" in */results.txt) cat; exit 1 ;; esac\nexec %s "$@"\n' "$(type -P tee)" > "$made/bin/tee"
  chmod +x "$made/bin/tee"
  inside small
  check "inside: results that can't be kept fail runs that passed" "$? $(cat "$made/work/out/status.txt") $(tail -n 2 "$made/said" | sed 's/ in .*//' | tr '\n' ';')" is "1 1 Passed;== The results could not be kept;"
  rm "$made/bin/tee"
  inside iphone
  check "inside: iphone is all of the iPhone's parts" "$? $(grep -c '^iphone' "$made/runs") $(grep -vc '^iphone' "$made/runs")" is "0 4 0"
  inside '.*'
  check "inside: a part's name is no pattern" "$? $(ls "$made/runs" 2> /dev/null)" is "2 "
  inside nonsense
  check "inside: a part there isn't is refused" "$? $(cat "$made/said" "$made/runs" 2> /dev/null | head -n 1)" is "2 There is no part nonsense. They are:"

  echo fails > "$made/part-ipad"
  inside
  check "inside: a part that fails fails the whole, the others made all the same" "$? $(cat "$made/work/out/status.txt") $(wc -l < "$made/runs") $(tail -n 1 "$made/work/out/results.txt" | cut -d ' ' -f 1)" is "1 1 7 FAILED"
  check "inside: its error is in the results" "$(cat "$made/work/out/results.txt")" has "ipad.log:::error::ipad went wrong"
  rm "$made/part-ipad"
  echo unmade > "$made/part-iphone:home"
  inside
  check "inside: a part never made fails, though nothing else did, and is named" "$? $(grep -A 1 '^== Parts asked for' "$made/said" | tail -n 1)" is "1 iphone:home"
  rm "$made/part-iphone:home"
  sed -i 's/ iphone:crash//' "$tree/x86sim/inside.sh"
  inside
  check "inside: a part that no job has fails, before anything is run" "$? $(ls "$made/runs" 2> /dev/null)" is "1 "
  cp "$here/inside.sh" "$tree/x86sim/"
  mkdir "$machine/sys/class/net/tap0"
  inside
  check "inside: a container with a network is refused" "$? $(cat "$made/said")" is "1 The container has a network, which a run is not to have."
  rmdir "$machine/sys/class/net/tap0"
  sed -i '/^CapBnd/s/0$/1/' "$machine/proc/self/status"
  inside
  check "inside: so is one with a capability left" "$? $(cat "$made/said")" is "1 The container leaves its user a way to more than it needs."
}

# The runs in the container on a phone that stops answering launches.
stuck() {
  local tree machine
  container

  # A phone that answers no launch, in the job sending, whose run would go on for a minute.
  local results=$made/work/out/results.txt logs=$made/work/out/logs
  echo sending > "$made/launches"
  # A time of its own, by which the step that waits is told from anything else that does.
  echo "60.$$" > "$made/goes-on"
  touch "$made/hung"
  SECONDS=0
  inside home sending
  check "inside: a job whose phone stopped answering is ended early, and fails" \
    "$? $(grep -c 'begun' "$made/order") $(grep -c 'ended' "$made/order") $(( SECONDS < 40 )) $(grep '^sending: ' "$results")" has "1 1 0 1 sending: FAILED, with 75 in "
  check "inside: its error says that it was the phone, and how to run it again" "$(grep 'sending.log:::error::The phone' "$results" | sed -E 's/ [0-9]+ s / N s /')" \
    is "sending.log:::error::The phone stopped answering launches, iOS's own Settings' too, so the job was ended N s after it began. To run it again: x86sim.sh run COMMIT --only home --only sending"
  check "inside: what the phone said is kept" "$(grep -c 'FrontBoard did not answer' "$logs/sending-stuck.txt") $(ls "$logs" | grep -c '^sending-\(stuck.png\|stuck-log.gz\|after.log\)$')" is "2 3"
  check "inside: x86Sim is asked what became of that phone before it is deleted" "$(asked | grep -E '(recover|device delete) run-sending ' | head -n 2)" is "x86sim recover run-sending --wait 120
x86sim device delete run-sending --stop"
  check "inside: nothing of the ended job goes on" "$(pgrep -fc "$tree/simulator-run.sh|^sleep 60\.$$\$")" is 0
  echo 3 > "$made/goes-on"
  mv "$made/hung" "$made/unanswered"
  inside sending
  check "inside: a launch of the game that isn't answered, on a phone that answers others, is asked about once, and the job goes on" \
    "$? $(grep -c 'ended' "$made/order") $(asked | grep -c 'launch com.apple.Preferences') $(grep -c '::The phone stopped' "$results")" is "1 1 1 0"
  mv "$made/unanswered" "$made/hung"
  touch "$made/began"
  inside sending
  check "inside: an app that began isn't asked about, whatever the phone does then" "$? $(grep -c 'ended' "$made/order") $(asked | grep -c 'launch com.apple.Preferences')" is "1 1 0"
  rm "$made"/{hung,began,launches}
}

# simulator-send.sh itself, on a phone that answers no launch from the first on: what it expects to have been sent must not
# pass for what was.
unsent() {
  local PATH=$here/bin:$PATH out=$made/sending status
  mkdir -p "$made/Corncob.app" "$made/data/Documents/telemetry"
  python3 -c 'import plistlib, sys; plistlib.dump({"CFBundleIdentifier": "com.corncobredux.game", "CorncobSessionReceiver": ""}, open(sys.argv[1], "wb"))' "$made/Corncob.app/Info.plist"
  # Its waits pass at once from the first launch on, when the receiver is up.
  printf '#!/bin/sh\n[ ! -e "$MADE/launched" ] || set -- 0.01\nexec /bin/sleep "$@"\n' > "$made/bin/sleep"
  chmod +x "$made/bin/sleep"
  echo "2622 1206" > "$made/size"
  touch "$made/hung"
  "$ios/simulator-send.sh" device-a64-unsent "$made/Corncob.app" "$out" > "$made/said" 2>&1
  status=$?
  check "sending: with no launch answered it fails, and never says that sessions were sent" "$status $(grep -c 'each was sent once' "$made/said")" is "1 0"
  check "sending: the receiver was sent nothing" "$(cat "$out/requests.txt")$(ls "$out/kept")" is ""
  check "sending: every run of the app is an error of its own" \
    "$(grep -oE '^::error::Sending sessions: the run [a-z-]+ (ended with 1|never showed its screen)' "$made/said" | cut -d ' ' -f 5 | tr '\n' ' ')" \
    is "first second failing again crash send-off log-off last left crash-back left-send-off left-log-off after-off left-failing after-failing menu "
  check "sending: so is each thing that should have been sent" "$(grep -c 'the receiver should have been sent' "$made/said")" is "$(grep -cE '^ *expect .*"\$[a-z_]+ (200|503)"' "$ios/simulator-send.sh")"
}

# The stand-in receiver, on a disk that takes 5 s to have anything safely.
receiver() {
  local began standing
  printf 'import os, time\nos.fsync = lambda descriptor: time.sleep(5)\n' > "$made/tools/sitecustomize.py"
  PYTHONPATH=$made/tools python3 "$ios/stand-in-receiver.py" "$made/kept" "$made/requests" "$made/failing" "$made/port" 2> /dev/null &
  standing=$!
  until [[ -f $made/port ]]; do sleep 0.1; kill -0 "$standing" 2> /dev/null || break; done
  began=$SECONDS
  check "receiver: a session is kept and answered at once, however slow the disk" "$(python3 - "$(cat "$made/port")" << 'ASKS'
import http.client, sys
connection = http.client.HTTPConnection("127.0.0.1", int(sys.argv[1]), timeout=30)
connection.request("POST", "/session", b"0.000 session format=1 began=2026-12-28T02:02:23Z\n", {"X-Corncob-Session": "session-20261228-020223"})
print(connection.getresponse().status)
ASKS
) $(ls "$made/kept" | wc -l) $(( SECONDS - began < 4 ))" is "200 1 1"
  kill "$standing"
}

# What setup has done in the container: enter.sh, and inside.sh's missing, fetch and make.
making() {
  local saved=$made/data/var/saved
  printf '#!/bin/sh\necho "ip $*" >> "$MADE/asked"\n[ "$1" != -6 ] || cat "$MADE/route" 2> /dev/null\n[ "$*" != "$(cat "$MADE/route-fails" 2> /dev/null)" ]\n' > "$made/bin/ip"
  printf '#!/bin/sh\necho "setpriv $*" >> "$MADE/asked"\n' > "$made/bin/setpriv"
  chmod +x "$made/bin/ip" "$made/bin/setpriv"
  fresh
  "$here/enter.sh" a command
  check "enter: the private networks are closed, and root given up, before the command" "$? $(asked)" is "0 ip route add blackhole 10.0.0.0/8
ip route add blackhole 172.16.0.0/12
ip route add blackhole 192.168.0.0/16
ip route add blackhole 100.64.0.0/10
ip route add blackhole 169.254.0.0/16
ip route add blackhole 10.0.2.3/32
ip -6 route show default
setpriv --reuid sim --regid sim --init-groups --inh-caps=-all --bounding-set=-all --no-new-privs a command"
  fresh
  echo "route add blackhole 100.64.0.0/10" > "$made/route-fails"
  "$here/enter.sh" a command
  check "enter: with one that can't be closed, nothing is run" "$(( $? != 0 )) $(asked | grep -c setpriv)" is "1 0"
  rm "$made/route-fails"
  fresh
  echo "default via fe80::1" > "$made/route"
  "$here/enter.sh" a command 2> /dev/null
  check "enter: nor with a way out by IPv6" "$? $(asked | grep -c setpriv)" is "1 0"

  within_it() { HOME=$made/home WORK=$made/work X86SIM_DATA=$made/data X86SIM_CACHE=$made/cache "$here/inside.sh" "$@" > "$made/said" 2>&1; }
  mkdir -p "$made/cache" "$saved" "$made/data/runtimes/ios-27.2-24B8117-arm64/RuntimeRoot"
  within_it missing
  check "inside: the iOS builds that aren't here are named" "$? $(cat "$made/said")" is "0 24B91016s"
  fresh
  within_it make
  check "inside: no simulator is made without its build" "$? $(cat "$made/said")$(asked)" is "1 These iOS builds aren't here: 24B91016s"
  within_it fetch
  check "inside: those alone are downloaded" "$? $(asked)" is "0 x86sim runtime fetch 24B91016s"
  mkdir -p "$made/data/runtimes/ios-27.2-24B91016s-arm64/RuntimeRoot"
  # One is made already.
  mkdir "$saved/corncob-ipad" && touch "$saved/corncob-ipad/saved.json"
  awk -F '\t' '$1 == "ipad" { print $2, $3 }' "$here/devices.tsv" > "$saved/corncob-ipad.model"
  fresh
  within_it make
  check "inside: each simulator that isn't there yet is made, and kept as it is at its home screen" \
    "$? $(asked | grep -oE '(wait home|saved save).*' | tr '\n' ';') $(ls "$saved" | tr '\n' ' ')" \
    is "0 wait home 900;saved save new-iphone corncob-iphone --replace;wait home 900;saved save new-duo corncob-duo --replace;wait home 900;saved save new-small corncob-small --replace; corncob-duo corncob-duo.model corncob-ipad corncob-ipad.model corncob-iphone corncob-iphone.model corncob-small corncob-small.model "
  touch "$made/homeless"
  rm "$saved/corncob-duo.model"
  fresh
  within_it make
  check "inside: one that never gets there fails, and isn't kept" "$? $(tail -n 1 "$made/said") $(asked | grep -c 'saved save') $(ls "$saved" | grep -c 'duo\.model')" is "1 The iPhone Duo could not be made 0 0"
  rm "$made/homeless"
}

# x86sim.sh, with podman and gh stood in for, on a repository of its own.
host() {
  local machine=$made/machine repository=$made/repository commit tree
  mkdir -p "$machine"/{proc,dev,sys/class/drm,usr/share/{containers,vulkan/icd.d,glvnd/egl_vendor.d}} "$repository/ports/ios" "$repository/tools/session-receiver"
  touch "$machine"/dev/nvidia{0,ctl,-uvm,-modeset} "$machine/usr/share/vulkan/icd.d/nvidia_icd.json" "$machine/usr/share/glvnd/egl_vendor.d/10_nvidia.json"
  echo '{"defaultAction": "SCMP_ACT_ERRNO", "syscalls": [{"names": ["read", "getrlimit", "prlimit64", "setrlimit"], "action": "SCMP_ACT_ALLOW", "args": []}]}' \
    > "$machine/usr/share/containers/seccomp.json"
  room() { # GiB of free memory, and how many of 24 processors have nothing to do
    echo "MemAvailable: $(( $1 * 1048576 )) kB" > "$machine/proc/meminfo"
    { echo "cpu 1 2 3 4 5 6 7 8 0 0"; printf 'cpu%d 0 0 0 0 0 0 0 0 0 0\n' {0..23}; } > "$machine/proc/stat"
    echo "$2" > "$made/free"
  }
  # The ten seconds over which those are looked at pass at once.
  cat > "$made/bin/sleep" << 'STAND_IN'
#!/usr/bin/env bash
[[ $1 == 10 ]] || exec /bin/sleep "$@"
awk -v free="$(cat "$MADE/free")" '$1 == "cpu" { $5 += free * 900; $6 += free * 100; $2 += (24 - free) * 1000 } 1' "$MACHINE/proc/stat" > "$MADE/stat" &&
  mv "$MADE/stat" "$MACHINE/proc/stat"
STAND_IN
  room 60 6
  cp -r "$here" "$repository/ports/ios/"
  cp "$ios/simulator-run.sh" "$repository/ports/ios/"
  touch "$repository/tools/session-receiver/session_receiver.py"
  git -C "$repository" init --quiet
  git -C "$repository" add .
  git -C "$repository" -c user.name=checks -c user.email=checks@example.com commit --quiet --message checks
  commit=$(git -C "$repository" rev-parse HEAD)
  tree=$(git -C "$repository" rev-parse 'HEAD^{tree}')
  printf '#!/bin/sh\n' > "$made/bin/ldconfig"
  # Its volumes and the container are files; what is run in the container is MADE/in-container.
  cat > "$made/bin/podman" << 'STAND_IN'
#!/usr/bin/env bash
echo "podman $*" >> "$MADE/asked"
volumes=$MADE/volumes container=$MADE/running
mkdir -p "$volumes"
case "$1 $2" in
  "volume exists") [[ -f $volumes/$3 ]] ;;
  "volume create") touch "$volumes/$3" ;;
  "volume rm") rm "$volumes/$3" ;;
  "image exists") [[ -f $MADE/image ]] ;;
  "image rm") rm -f "$MADE/image" ;;
  # What the image has in places of its own: the folder x86Sim is moved to, and the command that starts it.
  "build "*) sed -nE 's|.*mv squashfs-root (\w+) .*|/opt/\1|p; s|.*> (/usr/\S+) .*|\1|p' "${@: -1}/Containerfile" > "$MADE/image" ;;
  "info "*) echo "$MADE" ;;
  "ps "*) [[ ! -f $MADE/podman-fails ]] || exit 125; cat "$MADE/using" 2> /dev/null; exit 0 ;;
  "container exists") [[ ! -f $MADE/podman-fails ]] || exit 125; [[ -f $container ]] ;;
  "rm "*)
    # What runs in it ends with it.
    [[ ! -s $container ]] || kill -KILL -- "-$(cat "$container")" 2> /dev/null
    rm -f "$container"
    ;;
  "run "*)
    [[ ! -f $container ]] || exit 125
    filter=$(grep -oE 'seccomp=[^ ]+' <<< "$*") && cp "${filter#*=}" "$MADE/filter.json"
    # A mount hides what the image has at its place: that may be only the empty /sim, made for one.
    for (( i = 1; i < $#; ++i )); do
      [[ ${!i} == --volume ]] || continue
      j=$(( i + 1 ))
      place=${!j#*:}
      # The scripts it is given, by the last line of one.
      [[ $place != /repository:* ]] || tail -n 1 "${!j%%:*}/ports/ios/simulator-run.sh" > "$MADE/scripts"
      for held in $(cat "$MADE/image"); do
        [[ $held/ != "${place%%:*}"/* && ${place%%:*}/ != "$held"/* ]] || { echo "${!j} covers the image's $held" >&2; exit 98; }
      done
    done
    [[ " $* " != *" --detach "* ]] || touch "$container"
    ;;
  "exec "*)
    shift 2
    if [[ $1 == sh && $3 == *tar* ]]; then
      bash -c "${3//\/sim\/work/$MADE/work}"
    else
      setsid -w bash -c 'echo "$$" > "$0"; exec bash "$@"' "$container" "$MADE/in-container" "$@"
    fi
    ;;
  *) exit 99 ;;
esac
STAND_IN
  # What GitHub has: MADE/github holds the answer to each thing asked, by a word in it.
  cat > "$made/bin/gh" << 'STAND_IN'
#!/usr/bin/env bash
echo "gh $*" >> "$MADE/asked"
case "$*" in
  *commits/*) cat "$MADE/github/commit" ;;
  *artifacts/*/zip*) cat "$MADE/github/zip" ;;
  *actions/artifacts*) cat "$MADE/github/artifact" ;;
  *runs/*/artifacts*) cut -d ' ' -f 1 "$MADE/github/artifact" ;;
  *'.path, '*) cat "$MADE/github/run" ;;
  *head_sha) cat "$MADE/github/commit" ;;
  *runs?*) echo "The iOS workflow, pull_request: queued" ;;
  *) exit 99 ;;
esac
STAND_IN
  printf '#!/bin/sh\necho Avail\ncat "$MADE/disk"\n' > "$made/bin/df"
  echo 195 > "$made/disk"
  chmod +x "$made"/bin/*
  built() { # TREE
    mkdir -p "$made/github"
    echo "$1" > "$made/source-tree.txt"
    rm -f "$made/github/zip"
    (cd "$made" && zip -qj - app/Corncob-simulator.zip source-tree.txt > github/zip)
    echo "$commit" > "$made/github/commit"
    echo "77 5 $commit" > "$made/github/artifact"
    printf '.github/workflows/ios.yml\tfalse\n' > "$made/github/run"
  }
  built "$tree"
  passes='mkdir -p "$MADE/work/out" && cd "$MADE/work/out" && echo still > a.png && echo 0 > status.txt'
  echo "$passes" > "$made/in-container"
  host_does() {
    rm -rf "${made:?}/work" "$made/results"
    fresh
    MACHINE=$machine CORNCOB_SIMULATORS_HOME=$made/home "$repository/ports/ios/x86sim/x86sim.sh" "$@" > "$made/said" 2>&1 < /dev/null
  }
  left() { [[ ! -f $made/running ]] && ! compgen -G "$made/home/work.*" > /dev/null && echo nothing; }

  mkdir "$made/few"
  local tool
  for tool in bash dirname realpath git; do ln -s "$(type -P "$tool")" "$made/few/"; done
  PATH=$made/few CORNCOB_SIMULATORS_HOME=$made/home "$repository/ports/ios/x86sim/x86sim.sh" remove > "$made/said" 2>&1
  check "without podman it says that it needs it" "$? $(cat "$made/said")" is "1 This needs podman, which isn't installed."
  host_does run "$commit"
  check "run: with no simulators made, it says how to make them" "$? $(tail -n 1 "$made/said")" is "1 The simulators that $commit wants aren't made here. Run x86sim.sh setup, of a checkout whose devices.tsv is that commit's"
  touch "$made/volumes/others"
  echo a-container > "$made/using"
  host_does setup --copy-from others
  check "setup: a volume in use isn't copied" "$? $(tail -n 1 "$made/said") $(left)" is "1 A container is using others, or podman could not tell: run this again once it has ended. nothing"
  rm "$made/using"
  check "setup: the image's own places are known here, for its mounts to be held against" "$(tr '\n' ' ' < "$made/image")" is "/opt/x86sim /usr/local/bin/x86sim "
  touch "$made/podman-fails"
  host_does setup --copy-from others
  check "setup: nor is one that podman can't tell of" "$? $(grep -c '^A container is using others' "$made/said")" is "1 1"
  check "stop: a container that podman can't tell of is said to be left" "$(tail -n 1 "$made/said")" has "it may still be running"
  host_does run master
  check "stop: which ends it with 1, whatever else went wrong" "$? $(tail -n 1 "$made/said")" has "1 The container corncob-simulators could not be removed"
  rm "$made/podman-fails"
  # The copying itself, on folders in place of the two volumes.
  mkdir -p "$made"/from/{data/{runtimes/a-build,var/saved},cache/{jc-a-build,other}} "$made/sim"
  touch "$made/from/data/runtimes/a-build/system" "$made/from/cache/jc-a-build/code"
  cat > "$made/in-container" << 'STAND_IN'
[[ $1 == sh ]] || exit 0
script=${3//\/from/$MADE/from}
PATH=$MADE/meanwhile:$PATH sh -euc "${script//\/sim/$MADE/sim}"
STAND_IN
  mkdir "$made/meanwhile"
  printf '#!/bin/sh\n/bin/cp "$@"; sleep 0.1; touch "$MADE/from/data/runtimes/a-build/system"\n' > "$made/meanwhile/cp"
  chmod +x "$made/meanwhile/cp"
  host_does setup --copy-from others
  check "setup: nor is one kept that changed meanwhile" "$? $(tail -n 1 "$made/said") $(cat "$made/home/volume") $(left)" is "1 The iOS builds could not be copied whole, or changed meanwhile: run this again. copying nothing"
  rm "$made/meanwhile/cp"
  printf '#!/bin/sh\nexit 1\n' > "$made/meanwhile/find"
  chmod +x "$made/meanwhile/find"
  host_does setup --copy-from others
  check "setup: nor one whose changes could not be looked for" "$? $(cat "$made/home/volume")" is "1 copying"
  rm "$made/meanwhile/find"
  host_does setup --copy-from others
  local copied=$?
  check "setup: the iOS builds and their translated code alone are copied" "$(cd "$made/sim" && find . -type f | sort | tr '\n' ' ')" is "./began ./cache/jc-a-build/code ./data/runtimes/a-build/system "
  check "setup: a copy that was cut short is begun again, and then the simulators are made" "$copied $(cut -d ' ' -f 1 "$made/home/volume") $(asked | grep -c 'volume rm corncob-simulators$') $(left)" is "0 ready 1 nothing"
  check "setup: the volume copied from is only read, and mounted once" "$(asked | grep -o -- '--volume others[^ ]*')" is "--volume others:/from:ro"
  check "setup: with a copy, no container has a network" "$(asked | grep '^podman run' | grep -vc -- '--network none')" is 0
  mv "$made/volumes/corncob-simulators" "$made/kept" && mv "$made/home/volume" "$made/kept-state"
  setsid -w env MACHINE="$machine" CORNCOB_SIMULATORS_HOME="$made/home" "$repository/ports/ios/x86sim/x86sim.sh" setup > "$made/said" 2>&1 < /dev/null
  check "setup: with no copy, nothing is downloaded of Apple's unless a person says so" "$? $(tail -n 1 "$made/said") $(ls "$made/volumes")" is "1 A person has to run this, at a terminal. others"
  # One made before, that has not all the builds.
  touch "$made/volumes/corncob-simulators" && echo here > "$made/home/volume"
  echo '[[ $2 != missing ]] || echo 24B8117' > "$made/in-container"
  host_does setup --copy-from others
  check "setup: where a volume without all builds is there already, it says so and downloads none" "$? $(tail -n 1 "$made/said") $(asked | grep -c 'inside.sh fetch')" \
    is "1 There is a volume corncob-simulators already, without the iOS builds 24B8117. Run x86sim.sh remove first to have all copied from others, or setup alone to download those. 0"
  echo 'exit 4' > "$made/in-container"
  host_does setup
  check "setup: what fails in the container ends it with 1, not with a status that means something else" "$? $(left)" is "1 nothing"
  rm "$made/volumes/corncob-simulators" "$made/home/volume"
  echo 'exit 0' > "$made/in-container"
  # A terminal of its own, on which a person says yes.
  fresh
  MACHINE=$machine CORNCOB_SIMULATORS_HOME=$made/home script --quiet --return --command "'$repository/ports/ios/x86sim/x86sim.sh' setup" /dev/null <<< yes > "$made/said" 2>&1
  check "setup: once one does, the container is told to fetch iOS, and then to make the simulators" "$? $(cut -d ' ' -f 1 "$made/home/volume") $(asked | grep -oE 'inside.sh [a-z]+' | tr '\n' ' ')$(left)" is "0 ready inside.sh fetch inside.sh make nothing"
  # Room is waited for by a look at podman's disk, among others, which podman info tells of.
  check "setup: it waits for room before the image and each container" "$(asked | grep -oE '^podman (info|build|run)' | uniq | cut -d ' ' -f 2 | tr '\n' ' ')$(asked | grep -c '^podman run')" is "info build info run info run 2"
  check "setup: the download alone has a network, and enter.sh for its first process" "$(asked | grep '^podman run' | grep -v -- '--network none' | grep -oE -- '--(network|cap-add|entrypoint) [^ ]+' | tr '\n' ' ')" \
    is "--network slirp4netns:allow_host_loopback=false,enable_ipv6=false --cap-add NET_ADMIN,SETUID,SETGID,SETPCAP --entrypoint /opt/corncob/enter.sh "
  rm "$made/volumes/corncob-simulators"
  mv "$made/kept" "$made/volumes/corncob-simulators" && mv "$made/kept-state" "$made/home/volume"

  echo "$passes" > "$made/in-container"
  host_does run "$commit" --out "$made/results"
  check "run: runs that pass end with 0, their files in the folder asked for" "$? $(cat "$made/results/a.png") $(left)" is "0 still nothing"
  check "run: the results name the commit and the run that built its app" "$(cat "$made/results/run.txt")" has "Commit $commit, its app from https://github.com/horststaley/corncob-redux/actions/runs/5"
  local started
  started=$(asked | grep '^podman run')
  check "run: the container has no network, capability or way to one" "$started" has "--network none --cap-drop all --security-opt no-new-privileges "
  check "run: none is added" "$started" lacks "--cap-add"
  # What the filter answers to calls, by every rule that fits each: a core limit, 4, is asked for as ever, but never set.
  local answers='import json, sys
filter = json.load(open(sys.argv[1]))
fits = {"SCMP_CMP_EQ": int.__eq__, "SCMP_CMP_NE": int.__ne__}
for name, *given in ("prlimit64", 0, 4, 0), ("prlimit64", 0, 4, 9), ("prlimit64", 0, 7, 9), ("setrlimit", 4, 9), ("setrlimit", 7, 9), ("getrlimit", 4, 9), ("personality", 262144), ("personality", 1):
    rules = [rule for rule in filter["syscalls"] if name in rule["names"] and all(fits[one["op"]](given[one["index"]], one["value"]) for one in rule["args"])]
    print(*[rule["action"][9:] + str(rule.get("errnoRet", "")) for rule in rules] or ["none"], end=" ")'
  check "run: what crashes is not dumped: the core limit of 1 can't be changed, and any other can" "$(grep -o -- '--ulimit [^ ]*' <<< "$started") $(python3 -I -c "$answers" "$made/filter.json")" \
    is "--ulimit core=1:1 ALLOW ERRNO0 ALLOW ERRNO0 ALLOW ALLOW ALLOW none "
  check "run: it is of the user sim, with caps on processors and memory" "$started" has "--user sim --cpus 12 --cpu-shares 128 --memory 24g --memory-swap 24g"
  check "run: nothing of the machine's can be written from it" "$(grep -oE -- '--volume [^ ]+' <<< "$started" | grep -vE ':ro$')" is "--volume corncob-simulators:/sim:O"
  check "run: another's volume is never named" "$(asked)" lacks others
  host_does run --run 5 --only duo --out "$made/results"
  check "run: a run of the workflow's can be named, and parts" "$? $(asked | grep -o 'inside.sh run.*')" is "0 inside.sh run duo"

  echo 'echo "There is no part nonsense." >&2; exit 2' > "$made/in-container"
  host_does run "$commit" --only nonsense --out "$made/results"
  check "run: a part there isn't ends with 2, and says so" "$? $(tail -n 1 "$made/said") $(left)$(ls "$made/results")" is "2 There is no part nonsense. nothing"
  echo "$passes" > "$made/in-container"
  host_does run "$commit" --out "$repository"
  check "run: a folder with files in it is refused" "$?" is 2
  echo 'mkdir -p "$MADE/work/out"; echo still > "$MADE/work/out/a.png"' > "$made/in-container"
  host_does run "$commit" --out "$made/results"
  check "run: runs that end with 0 but never said they passed fail" "$? $(left)" is "1 nothing"
  echo "$passes; exit 1" > "$made/in-container"
  host_does run "$commit" --out "$made/results"
  check "run: runs that fail end with 1, their files kept" "$? $(cat "$made/results/a.png") $(left)" is "1 still nothing"
  # Not host_does, whose own shell would get the signal.
  begins() { # OUT
    MACHINE=$machine CORNCOB_SIMULATORS_HOME=$made/home "$repository/ports/ios/x86sim/x86sim.sh" run "$commit" --out "$made/$1" > "$made/said-$1" 2>&1 < /dev/null &
  }
  # One that goes on for half a minute, once it is under way in the container.
  goes_on() {
    echo 'mkdir -p "$MADE/work/jobs"; echo flying > "$MADE/work/jobs/a.log"; touch "$MADE/begun"; sleep 30' > "$made/in-container"
    rm -rf "${made:?}"/{work,results,begun}
    begins results
    local waited
    for (( waited = 0; waited < 100; ++waited )); do [[ -f $made/begun ]] && break; sleep 0.1; done
  }
  local running second
  goes_on
  running=$!
  kill -TERM "$running"
  wait "$running"
  check "run: one that is stopped leaves nothing running, and what it had" "$? $(cat "$made/results/jobs/a.log") $(left)" is "143 flying nothing"
  goes_on
  running=$!
  echo "$passes" > "$made/in-container"
  begins second
  second=$!
  sleep 1
  check "run: a second one waits for the first" "$(cat "$made/said-second") $(ls "$made/second" 2> /dev/null)" is "== waiting for another of these to end "
  kill -TERM "$running"
  wait "$running"
  wait "$second"
  check "run: the second then passes" "$? $(left)" is "0 nothing"
  # Another that waited, for a folder that is filled meanwhile.
  exec 8> "$made/home/lock"
  flock 8
  mkdir "$made/shared"
  begins shared 8>&-
  second=$!
  sleep 1
  touch "$made/shared/results.txt"
  exec 8>&-
  wait "$second"
  check "run: a folder that another filled while this waited is refused" "$? $(ls "$made/shared")" is "2 results.txt"

  room 39 6
  mv "$made/volumes/corncob-simulators" "$made/kept"
  # Its wait is for an hour: the first look is enough here.
  fresh
  MACHINE=$machine CORNCOB_SIMULATORS_HOME=$made/home timeout 6 "$repository/ports/ios/x86sim/x86sim.sh" setup --copy-from others > "$made/said" 2>&1 < /dev/null
  check "setup: it waits for room before it starts any container" "$(grep '^== waiting, up to 60 minutes' "$made/said") $(asked | grep -cE '^podman (run|build|volume create)')" \
    is "== waiting, up to 60 minutes: 39 GiB of memory are free, of the 40 wanted: 24 for this and 16 for the rest 0"
  mv "$made/kept" "$made/volumes/corncob-simulators"
  host_does run "$commit" --wait 0 --out "$made/results"
  check "run: too little memory ends with 4, and nothing begun" "$? $(tail -n 1 "$made/said") $(asked | grep -c '^podman run')" is "4 There was no room in 0 minutes: 39 GiB of memory are free, of the 40 wanted: 24 for this and 16 for the rest. 0"
  room 60 5
  host_does run "$commit" --wait 0 --out "$made/results"
  check "run: so does a busy machine" "$? $(tail -n 1 "$made/said")" is "4 There was no room in 0 minutes: 5 of the machine's processors are free, of the 6 wanted."
  rm "$machine/proc/stat"
  host_does run "$commit" --wait 0 --out "$made/results"
  check "run: processors that can't be looked at are not taken for free" "$? $(tail -n 1 "$made/said")" is "1 This machine's free memory, processors or disk could not be read."
  room 60 6
  echo 39 > "$made/disk"
  host_does run "$commit" --wait 0 --out "$made/results"
  check "run: and a full disk" "$? $(tail -n 1 "$made/said")" is "4 There was no room in 0 minutes: 39 GiB of podman's disk are free, of the 40 wanted."
  echo > "$made/disk"
  host_does run "$commit" --wait 0 --out "$made/results"
  check "run: a disk that can't be read is not taken for room" "$? $(tail -n 1 "$made/said") $(asked | grep -c '^podman run')" is "1 This machine's free memory, processors or disk could not be read. 0"
  echo 195 > "$made/disk"

  : > "$made/github/artifact"
  host_does run "$commit"
  check "run: no app of the commit ends with 3, and says how its build is doing" "$? $(cat "$made/said")" has "3 The iOS workflow, pull_request: queued
GitHub has no simulator app of $commit: it isn't built yet"
  built 0123456789012345678901234567890123456789
  host_does run "$commit"
  check "run: an app built of other files is refused" "$? $(cat "$made/said") $(asked | grep -c '^podman run')" has "3 Run 5 built its app of other files than $commit's"
  built "$tree"
  printf '.github/workflows/ios.yml\ttrue\n' > "$made/github/run"
  host_does run "$commit"
  check "run: so is a fork's" "$? $(cat "$made/said")" is "3 Run 5 is not one of this repository's own iOS workflow."
  printf '.github/workflows/other.yml\tfalse\n' > "$made/github/run"
  host_does run --run 5
  check "run: and another workflow's" "$?" is 3
  echo 0123456789012345678901234567890123456789 > "$made/github/commit"
  host_does run --run 5
  check "run: one of a commit whose files can't be had ends with 3" "$? $(tail -n 1 "$made/said")" is "3 The files of 0123456789012345678901234567890123456789 could not be fetched, so no app can be held against them."
  echo "$commit" > "$made/github/commit"
  host_does run master
  check "run: a branch's name is no commit" "$?" is 2
  host_does run "$commit" --only
  check "run: an option without its value is refused" "$?" is 2

  # Commits after it, which GitHub has no app of: by what each changes, whether that one's app will do.
  built "$tree"
  local first=$commit after
  after() { # MESSAGE, with the change made in the repository's folder
    git -C "$repository" add . && git -C "$repository" -c user.name=checks -c user.email=checks@example.com commit --quiet --message "$1"
    after=$(git -C "$repository" rev-parse HEAD)
    echo "$after" > "$made/github/commit"
    host_does run "$after" --out "$made/results"
  }
  echo passes >> "$repository/ports/ios/README.md"
  echo '#' >> "$repository/ports/ios/simulator-run.sh"
  after scripts
  check "run: with no app of its own, an earlier commit's will do where only the tests and documents differ" "$? $(cat "$made/results/run.txt")" \
    is "0 Commit $after, with the app of $first, from https://github.com/horststaley/corncob-redux/actions/runs/5
That is the same app but for its build number and id, as nothing it is built from differs between the two, only:
  ports/ios/README.md
  ports/ios/simulator-run.sh
Parts: all"
  check "run: the scripts are then the commit's own" "$(asked | grep -c 'artifacts/77/zip') $(cat "$made/scripts")" is "1 #"
  built_of() { built "$(git -C "$repository" rev-parse "$1^{tree}")"; echo "$after" > "$made/github/commit"; }
  built_of "$after"
  printf '88 6 %s\n77 5 %s\n' "$after" "$first" > "$made/github/artifact"
  host_does run "$after" --out "$made/results"
  check "run: its own is taken where there is one" "$? $(asked | grep -o 'artifacts/[0-9]*/zip') $(head -n 1 "$made/results/run.txt")" is "0 artifacts/88/zip Commit $after, its app from https://github.com/horststaley/corncob-redux/actions/runs/6"
  built 0123456789012345678901234567890123456789
  echo "$after" > "$made/github/commit"
  host_does run "$after"
  check "run: an earlier one's, built of other files than that commit's, is refused" "$? $(asked | grep -c '^podman run') $(cat "$made/said")" has "3 0 == not the app of ${first:0:10}: Run 5 built its app of other files"
  built "$tree"
  local change refused=''
  for change in src/game.cpp .github/workflows/ios.yml ports/ios/CMakeLists.txt ports/ios/src/app.mm ports/ios/new-script.sh docs/picture.png assets/README.md 'docs/a "name".md'; do
    git -C "$repository" checkout --quiet --detach "$first"
    mkdir -p "$(dirname "$repository/$change")" && echo changed > "$repository/$change"
    after "$change"
    refused+="$? "
  done
  check "run: not where anything else differs, or a path it doesn't know" "$refused$(asked | grep -c '/zip')" is "3 3 3 3 3 3 3 3 0"
  # A source that moves to the documents is gone from the app.
  git -C "$repository" checkout --quiet --detach "$first"
  mkdir -p "$repository/src" "$repository/docs" && seq 50 > "$repository/src/text.md"
  after source
  built_of "$after"
  sed -i "s/ [0-9a-f]*$/ $after/" "$made/github/artifact"
  git -C "$repository" mv src/text.md docs/text.md
  after moved
  check "run: nor where one of the sources became a document" "$?" is 3
  # One that is no earlier commit of its own.
  local aside=$after
  git -C "$repository" checkout --quiet --detach "$first"
  echo more >> "$repository/ports/ios/README.md"
  after beside
  # Built of that commit's own files, so that only its place refuses it.
  built_of "$aside"
  sed -i "s/ [0-9a-f]*$/ $aside/" "$made/github/artifact"
  host_does run "$after"
  check "run: nor the app of a commit on another branch" "$?" is 3
  # The list itself, held against what the app is built by.
  local cmake=$ios/../../CMakeLists.txt
  check "run: nothing that the app is built by names a file that is taken not to be in it" \
    "$(grep -hvE '^ *(#|add_test\()' "$cmake" "$ios/../../cmake"/* "$ios"/{CMakeLists.txt,Info.plist.in} |
      grep -E 'x86sim/|simulator-(run|send|steps)|stand-in-receiver|read-telemetry\.py|session-receiver/|\.md\b')$([[ -s $cmake ]] || echo "no CMakeLists.txt")" is ""

  host_does remove
  check "remove: its own volume and image alone are deleted" "$? $(ls "$made/volumes") $(asked | grep -E ' (rm|remove|prune)' | sort -u | tr '\n' ';')" is "0 others podman image rm --ignore localhost/corncob-simulators;podman rm --force --time 5 --ignore corncob-simulators;podman volume rm corncob-simulators;"
}

"$1"
exit "$problems"
