# The steps of simulator-run.sh that a slow simulator can stall, each with a time of its own: making a device ready, a
# step of which is tried again if it isn't answered; a run of the app, from its launch to its end, and its screenshot; a
# check the simulator doesn't answer in time, asked again, with longer, before it counts as unanswered; and a simulator
# that never ends the app, rebooted, its hinge put back. A run lost to a slow launch, screenshot or simulator is taken
# again, as is a shaky hand's flight that a pause kept from being measured. Steps that took long are kept for slow_steps,
# which lists them. Sourced by simulator-run.sh, by simulator-send.sh, and by simulator-steps-checks.sh, which tries them on
# a simctl that stalls.
#
# They use simulator-run.sh's app, device, bundle, documents, out, display, crashing and failed.

tries=(30 60 120)                                                     # The seconds each try at a check is given.
launch_limit=240                                                      # The seconds a launch may take to begin the app.
first_frame_limit=60                                                  # The seconds more for an app begun by then to show itself.
tap_waits=(3 20 60)                                                   # The seconds from a page's showing to a tap on it, from a tap
                                                                      # that did nothing to the next, and a page has to show.
linger_limit=30                                                       # The seconds a launch may go on once its app has ended.
launched=                                                             # The run's simctl launch, ending with the app.
ran=                                                                  # The seconds the run took, from its launch to its end.
stopped=0                                                             # 1 if the script stopped the run's launch.
late=0                                                                # 1 if the run was lost, to a slow simulator or a pause.
lost_to=                                                              # What it was lost to: the slow step, and its time, or the pause.
slow=                                                                 # The slow steps, a line each.
rebooted=                                                             # The UDIDs of stuck simulators a reboot was tried on.
hinged=                                                               # The degrees hinge last put the device's hinge at, if it has.
unhinged=0                                                            # 1 once a reboot's hinge couldn't be put back, until it moves again.
out_of_time=0                                                         # 1 once a run failed for want of time for lost takes.
takes=3                                                               # The times a run may be taken.
lost_left=1200                                                        # The seconds that takes lost, and taken again, may still cost.
sessions=0                                                            # How many sessions the last take recorded; the last is kept.
shaky=                                                                # raw or steadied while the run is that flight of the shaky hand.
shaky_seconds=42                                                      # The seconds it is flown.
shaky_stretches=('near centre' 'rolling into a bank')                 # What the app measures of it, as its shaky_windows names them.

# COMMAND, killed after SECONDS with all it started, with 142 then; 127 if it can't be run. The time is kept outside
# COMMAND: simctl launch passes a signal it gets on to the app, and ends with 0 once that has killed the app.
within() {
  perl -e 'my $seconds = shift; defined(my $pid = fork) or exit 127; if (!$pid) { setpgrp; exec @ARGV or exit 127 }
    $SIG{ALRM} = sub { kill KILL => -$pid; waitpid $pid, 0; exit 142 }; alarm $seconds; waitpid $pid, 0; alarm 0;
    exit($? & 127 ? 128 + ($? & 127) : $? >> 8)' "$@"
}

# Keeps STEP, which took SECONDS, for the slow steps, if that is THRESHOLD or more.
took() {
  (( $2 < $3 )) || slow+="$1: $2 s"$'\n'
}

# COMMAND, a step in making a device ready, WHAT, given SECONDS, and as long once more if it hasn't answered by then: all
# of a device's runs are lost with it. One that fails in its time has answered, and isn't tried again. It prints what
# COMMAND does; its time, and what goes wrong, go to stderr, so that the caller can keep the rest.
ready() {
  local what=$1 seconds=$2 began=$SECONDS status
  shift 2
  within "$seconds" "$@"
  status=$?
  if (( status == 142 )); then
    echo "::warning::$what had not ended in $seconds s: it is tried again" >&2
    within "$seconds" "$@"
    status=$?
  fi
  echo "$what: $(( SECONDS - began )) s" >&2
  (( status == 0 )) && return
  echo "::error::$what failed, with $status after $(( SECONDS - began )) s, each try given $seconds s" >&2
  return 1
}

# Boots the device with this UDID, called NAME, if it is not already, and installs the app on it.
use() {
  device=$1
  hinged=
  unhinged=0
  within 600 xcrun simctl boot "$device" 2> /dev/null
  (( $? != 142 )) || echo "::warning::Booting $2: simctl boot had not answered in 600 s"
  ready "Booting $2" 600 xcrun simctl bootstatus "$device" -b > /dev/null || return 1
  ready "Installing the app on $2" 600 xcrun simctl install "$device" "$app" > /dev/null || return 1
  documents=$(ready "Finding the app's folder on $2" 300 xcrun simctl get_app_container "$device" "$bundle" data) || return 1
  documents+=/Documents
  mkdir -p "$documents" || { echo "::error::The app's folder on $2 could not be made"; return 1; }
  # Sessions left by an earlier install are no run's here.
  rm -rf "$documents/telemetry"
}

# The iPhone Duo's hinge swept to DEGREES by devicehubctl, within two minutes, or two more if a slow simulator doesn't do it,
# and three seconds for the other screen to come on.
hinge() {
  within 120 "$DEVICEHUBCTL" "$device" hinge "$1" || within 120 "$DEVICEHUBCTL" "$device" hinge "$1" || return 1
  hinged=$1
  unhinged=0
  sleep 3
}

# Whether the app is running on the device, for the run NAME: 1 if its launch has ended, or the simulator's launchd
# lists no such job; 0 if launchd lists it; 2 if launchd never answers, each try given longer than the last. The list
# is read whole before it is searched: grep -q would stop reading at the match, and launchctl, still writing, would die
# of SIGPIPE and fail the pipeline.
running() {
  local name=$1 seconds began jobs status
  kill -0 "$launched" 2> /dev/null || return 1
  for seconds in "${tries[@]}"; do
    began=$SECONDS
    jobs=$(within "$seconds" xcrun simctl spawn "$device" launchctl list 2> /dev/null)
    status=$?
    took "$name: launchd's list of jobs" $(( SECONDS - began )) 10
    if (( status == 0 )); then
      grep -qF "UIKitApplication:$bundle[" <<< "$jobs"
      return
    fi
    echo "::warning::$name: the simulator's launchd gave no list of jobs (it ended with $status after $(( SECONDS - began )) s of $seconds)"
    slow+="$name: launchd gave no list of jobs, after $(( SECONDS - began )) s"$'\n'
  done
  return 2
}

# Whether the run's launch ends within SECONDS, as it does with the app.
gone_within() {
  local began=$SECONDS
  while kill -0 "$launched" 2> /dev/null; do
    (( SECONDS - began < $1 )) || return 1
    sleep 1
  done
}

# Stops the run's launch, with a signal it can't pass on to the app.
stop_launch() {
  stopped=1
  pkill -KILL -P "$launched" 2> /dev/null
  kill -KILL "$launched" 2> /dev/null
}

# The path of the app's process, as a pattern: the simulator's apps are processes of the Mac's.
app_path() {
  echo "/$device/.*/Corncob\\.app/Corncob"
}

# Whether the app's process is running, as the Mac says at once.
app_runs() {
  pgrep -f "$(app_path)" > /dev/null
}

# Ends the app at once, by the Mac, where simctl has not, or may not have.
kill_app() {
  pkill -KILL -f "$(app_path)"
}

# Ends the app of the run NAME, or, with UNBEGUN 1, its launch, which hasn't begun the app. 0 once it has ended here, or
# may have, so that how it ended goes unheeded; 1 if it ended by itself, so that how it ended counts: it or its launch had
# ended before simctl was asked, or simctl, failing to end it, found either gone, or gone soon after, no try having
# timed out. A simulator that doesn't end it, each try given longer than the last, is stuck: its launch is stopped, and it
# is rebooted, once, each step of that timed; a simulator stuck again after that, or one that doesn't shut down or boot
# again, fails, and its run isn't taken again. The app, and what it has kept, such as the run's session, stay on the
# simulator through the reboot. An iPhone Duo comes up folded, so its hinge is put back where the runs under way have it.
# Where that can't be done, it fails, here alone: unhinged says so, and take begins no more of those runs.
end_app() {
  local name=$1 unbegun=${2:-0} asked=$SECONDS seconds began status spent timed_out=0
  kill -0 "$launched" 2> /dev/null && { (( unbegun )) || app_runs; } || return 1
  for seconds in "${tries[@]}"; do
    began=$SECONDS
    within "$seconds" xcrun simctl terminate "$device" "$bundle" 2> /dev/null
    status=$?
    spent=$(( SECONDS - began ))
    took "$name: ending the app" "$spent" 10
    (( status == 0 )) && return 0
    # simctl found nothing to end, as the launch's end soon shows, or the app's, where its launch goes on; or it failed.
    if (( status != 142 )) && { gone_within 5 || { (( !unbegun )) && ! app_runs; }; }; then
      return $(( timed_out ? 0 : 1 ))
    fi
    # The simulator answers, so it isn't stuck: it had no app to end yet. Its launch is stopped, but is given linger_limit
    # more to end first, as only its last line may tell of an app that has begun since and ended without a word. One
    # begun since that still runs is ended before the next run.
    if (( status != 142 && unbegun )); then
      gone_within "$linger_limit" && return $(( timed_out ? 0 : 1 ))
      stop_launch
      app_runs && return 0
      # One that has begun since and is gone again ended by itself.
      begun "$out/$name.log" && return 1
      return 0
    fi
    (( status == 142 )) && timed_out=1
    echo "::warning::$name: simctl did not end the app (it ended with $status after $spent s of $seconds)"
    slow+="$name: the app not ended, after $spent s"$'\n'
  done
  stop_launch
  if [[ $rebooted == *" $device"* ]]; then
    echo "::error::$name could not be ended in $(( SECONDS - asked )) s, though a reboot of its simulator had been tried once for that"
    failed=1
    late=0
    return 0
  fi
  rebooted+=" $device"
  echo "::warning::$name could not be ended in $(( SECONDS - asked )) s: its simulator is stuck, so it is to be rebooted"
  began=$SECONDS
  if ! within 120 xcrun simctl shutdown "$device" 2> /dev/null; then
    echo "::error::The simulator stuck on $name could not be shut down to reboot it, in $(( SECONDS - began )) s"
    failed=1
    late=0
    slow+="$name: the simulator stuck, and not shut down to reboot it"$'\n'
  elif ! within 120 xcrun simctl boot "$device" 2> /dev/null ||
      ! within 600 xcrun simctl bootstatus "$device" -b > /dev/null 2>&1; then
    echo "::error::The simulator stuck on $name could not be booted again, in $(( SECONDS - began )) s"
    failed=1
    late=0
    slow+="$name: the simulator stuck, and not booted again"$'\n'
  else
    slow+="$name: the simulator rebooted as stuck, in $(( SECONDS - began )) s"$'\n'
    [[ -n $hinged ]] || return 0
    began=$SECONDS
    if hinge "$hinged"; then
      echo "$name: the rebooted simulator's hinge put back at $hinged degrees in $(( SECONDS - began )) s"
      took "$name: the hinge put back after the reboot" $(( SECONDS - began )) 10
    else
      echo "::error::The simulator stuck on $name was rebooted, but its hinge could not be put back at $hinged degrees, in two tries of 120 s, so the rest of the runs at that angle are not made"
      unhinged=1
      failed=1
      late=0
    fi
  fi
  return 0
}

# Notes that the run NAME is lost to a slow STEP, or a pause, to be taken again, unless it turns out to have failed by
# itself.
lose() {
  late=1
  lost_to=$2
  echo "::warning::$1 is lost to $2"
}

# The colours in the BMP that is its argument, counted as its pixels' red, green and blue.
count_colours='
import sys
data = open(sys.argv[1], "rb").read()
offset = int.from_bytes(data[10:14], "little")
width = int.from_bytes(data[18:22], "little", signed=True)
height = abs(int.from_bytes(data[22:26], "little", signed=True))
step = int.from_bytes(data[28:30], "little") // 8
stride = (width * step + 3) // 4 * 4
print(len({data[offset + y * stride + x * step:offset + y * stride + x * step + 3] for y in range(height) for x in range(width)}))
'
# A screenshot of the app on the screen, as NAME.png, turned upright, taken within SECONDS: the app is landscape, and
# the simulator, held landscape right, gives some devices' screens as they stand in portrait.
shoot() {
  local name=$1 seconds=$2
  (( seconds > 0 )) || seconds=1                                               # alarm 0 would be none.
  local began=$SECONDS status
  within "$seconds" xcrun simctl io "$device" screenshot ${display:+--display="$display"} "$out/$name.png" > /dev/null 2> "$out/$name.err"
  status=$?
  if (( status != 0 )); then
    rm -f "$out/$name.png"
    took "$name: its screenshot, which failed" $(( SECONDS - began )) 30
    # One the simulator was too slow for, the app still running, is taken again.
    if (( status == 142 )) && kill -0 "$launched" 2> /dev/null; then
      lose "$name" "its screenshot, not taken in $seconds s"
      return
    fi
    echo "::error::No screenshot of $name, after $(( SECONDS - began )) s: $(cat "$out/$name.err")"
    failed=1
    return
  fi
  rm -f "$out/$name.err"
  echo "$name: screenshot taken in $(( SECONDS - began )) s"
  took "$name: its screenshot" $(( SECONDS - began )) 30
  # The app's output can reach its log late, and the simulator can stall, so the shot can come after the app has ended,
  # and show the home screen. An app still running as soon as the shot is taken was on the screen for it.
  local state asked=$SECONDS
  running "$name"
  state=$?
  asked=$(( SECONDS - asked ))
  if (( state == 1 )); then
    echo "::error::$name had ended by its screenshot, which shows something else: it is removed"
    rm -f "${out:?}/${name:?}.png"
    failed=1
    return
  fi
  # A screen that shows nothing, or next to nothing, as a display not yet live does, has a colour or a few in a 32x32
  # thumbnail; the app's flight and walking have hundreds, and even the CPU renderer's plainest flight over 400.
  local colours
  colours=$(sips -s format bmp -z 32 32 "$out/$name.png" --out "$out/$name.thumbnail.bmp" > /dev/null &&
    python3 -I -c "$count_colours" "$out/$name.thumbnail.bmp")
  rm -f "$out/$name.thumbnail.bmp"
  if ! [[ $colours =~ ^[0-9]+$ ]] || (( colours < 100 )); then
    echo "::error::The screenshot of $name is of a blank screen, or one that could not be read: it is removed"
    failed=1
    rm -f "$out/$name.png"
    return
  fi
  local width height
  read -r width height < <(sips -g pixelWidth -g pixelHeight "$out/$name.png" | awk '/pixelWidth/ {w = $2} /pixelHeight/ {h = $2} END {print w, h}')
  # A screenshot that can't be read or turned upright is no still of the run: it goes.
  if ! [[ $width =~ ^[0-9]+$ && $height =~ ^[0-9]+$ ]]; then
    echo "::error::The screenshot of $name could not be read"
    failed=1
    rm -f "$out/$name.png"
    return
  fi
  if (( height > width )) && ! sips --rotate 270 "$out/$name.png" > /dev/null; then
    echo "::error::The screenshot of $name could not be turned"
    failed=1
    rm -f "$out/$name.png"
    return
  fi
  # Lost only now, so that a wrong screenshot fails, however slow the simulator is.
  if (( state != 0 )); then
    rm -f "${out:?}/${name:?}.png"
    lose "$name" "launchd, which did not say in $asked s whether the app was still running by its screenshot"
  fi
}

# Where the menus' Options and a drag up their list are, x and y of each, as fractions of the screen as the app shows it,
# upright, from the line the app logs of it. The menus fill the screen, and what they have to tap is clear of its notch and
# of the buttons at its edges: 640 units wide in the middle, as high as the rest.
menu_places='
import re, sys
across, down, top, left, bottom, right = map(float, re.match(r"screen: (\d+)x(\d+) points .*? insets top (\d+) left (\d+) bottom (\d+) right (\d+)", sys.argv[1]).groups())
column = 1.3 * min(max((down - top - bottom) / 6, 44), 76)  # The buttons at each edge of an iPhone, as lay_out_menus has them.
left, right = left + column, right + column
scale = min((across - left - right) / 640, (down - top - bottom) / 400)
def place(x, y):
    """Where so many units across, and that part of the way down, is on the screen."""
    return ((left + (across - left - right - 640 * scale) / 2 + x * scale) / across,
            (top + (down - top - bottom) * y) / down)
print(" ".join(f"{part:.4f}" for at in ((160, 0.85), (160, 0.85), (160, 0.4)) for part in place(*at)))
'
# Where a finger works flight's controls, x and y of each as those of menu_places are, from the line the app logs of them: a
# drag of the rudder to the right, from its middle; a touch of the guns; a pull of the throttle down past idle, onto the
# brakes, from halfway up its track, as it may be dragged from anywhere on it; and a drag of it up six tenths of its way.
flight_places='
import re, sys
number = r"([\d.]+)"
place = " ".join([number] * 4)
across, down, *controls = map(float, re.match(rf"flight controls: of {number}x{number} points, throttle {place}, idle at {number}, full {number} above, "
                                              rf"rudder {place}, guns {place}", sys.argv[1]).groups())
left, _, width, _, idle, travel, rudder_left, rudder_top, rudder_width, rudder_height, guns_left, guns_top, guns, _ = controls
thumb = left + width / 2
middle = rudder_top + rudder_height / 2
places = [(rudder_left + rudder_width / 2, middle), (rudder_left + rudder_width * 0.85, middle), (guns_left + guns / 2, guns_top + guns / 2),
          (thumb, idle - travel / 2), (thumb, idle - travel / 2 + 70), (thumb, idle), (thumb, idle - travel * 0.6)]
print(" ".join(f"{x / across:.4f} {y / down:.4f}" for x, y in places))
'
# Where the app says something to tap is, x and y of its middle as those of menu_places are: the line it logs of all there is
# to tap, with --tell-taps, and the name in it. The program fails if that page has no such thing.
tapped_place='
import re, sys
line, name = sys.argv[1:]
across, down = map(float, re.match(r"to tap: on \w+ of (\d+)x(\d+) points", line).groups())
places = {named: (float(x) / across, float(y) / down) for named, x, y in (each.rsplit(" ", 2) for each in line.split("; ")[1:])}
print("{:.4f} {:.4f}".format(*places[name]) if name in places else sys.exit(1))
'
# Such places as devicehubctl is to be given them, to touch them on an iPhone that it has not turned itself: LINE, the
# screenshot, WIDTH by HEIGHT, and x and y of each. The glass is touched as the iPhone stands in portrait. Held landscape
# right, as the app says, its left edge is at the bottom, and held landscape left at the top. devicehubctl passes on the
# places of a screenshot taller than wide as they are, and takes one wider than tall for landscape left, whichever it is:
# it gives the glass (y, 1 - x) for (x, y), which is undone here.
touch_places='
import re, sys
right = re.search(r", landscape (right|left),", sys.argv[1]).group(1) == "right"
wide = int(sys.argv[2]) > int(sys.argv[3])
places = list(map(float, sys.argv[4:]))
if not places or len(places) % 2:
    sys.exit("no places")
for x, y in zip(places[::2], places[1::2]):
    glass = (1 - y, x) if right else (y, 1 - x)
    print("{:.4f} {:.4f}".format(*((1 - glass[1], glass[0]) if wide else glass)), end=" ")
'
# Whether the app whose log is LOG is up, which it says once it has presented its first frame: maybe in the middle of what
# another of its threads says.
up() {
  grep -q 'presented: ' "$1" 2> /dev/null
}

# The screenshot that a finger goes by, kept as $name.png as the simulator saved it, not turned; its size as width and height;
# and as screen, what the app logs of its own.
look() {
  within 60 xcrun simctl io "$device" screenshot "$out/$name.png" > /dev/null 2>&1
  read -r width height < <(sips -g pixelWidth -g pixelHeight "$out/$name.png" | awk '/pixelWidth/ {w = $2} /pixelHeight/ {h = $2} END {print w, h}')
  screen=$(grep '^screen: ' "$log" | tail -n 1)
}

# Whether the app whose log is LOG says last that it shows PAGE with TARGET to tap, or PAGE alone where TARGET is empty.
shows() {
  local line
  line=$(grep '^to tap: ' "$1" 2> /dev/null | tail -n 1)
  [[ $line == "to tap: on $2 of "* ]] && { [[ -z $3 ]] || python3 -I -c "$tapped_place" "$line" "$3" > /dev/null; }
}

# A finger on the screen of the run NAME that goes from page to page: each STEP is PAGE:TARGET, the page to wait for, as the
# app names it with --tell-taps, and what to tap on it, or PAGE: for one only to be reached. A radio message that comes
# meanwhile is gone on from. Each has a minute to show. A tap that a slow simulator held for too long, or lost, leaves its
# page as it was: it is made again, twice at most, and said here. What it leaves is as finger's.
finger_through() {
  local name=$1 log=$out/$1.log screen width height step before='' again=0 waited
  shift
  until up "$log" && grep -q '^to tap: ' "$log"; do
    [[ -f $out/$name.over ]] && return
    sleep 1
  done
  look
  echo "$name: the screenshot is ${width}x$height, the app $(grep -o 'landscape [a-z]*' <<< "$screen"): $*"
  while (( $# )); do
    step=$1 waited=0
    until shows "$log" "${step%%:*}" "${step#*:}"; do
      [[ -f $out/$name.over ]] && return
      if shows "$log" radio NEXT; then
        tap radio:NEXT || return
      elif (( waited >= tap_waits[1] )) && [[ -n $before ]] && (( again < 2 )) && shows "$log" "${before%%:*}" "${before#*:}"; then
        echo "::warning::$name: the tap on $before did nothing, and is made again"
        (( again += 1 ))
        waited=0
        tap "$before" || return
      elif (( waited >= tap_waits[2] )); then
        echo "::warning::$name: $step didn't show in ${tap_waits[2]} s: the app last had $(grep '^to tap: ' "$log" | tail -n 1)"
        return
      fi
      sleep 1
      (( waited += 1 ))
    done
    if [[ -n ${step#*:} ]]; then
      tap "$step" || return
    fi
    before=$step again=0
    shift
  done
  [[ -f $out/$name.over ]] || touch "$out/$name.touched"
}

# Taps what the step PAGE:TARGET names, where the app of finger_through says it is, once the page has shown for longer than
# the second in which it may take a tap for one meant for the page before.
tap() {
  local place
  sleep "${tap_waits[0]}"
  [[ -f $out/$name.over ]] && return 1
  # shellcheck disable=SC2046
  place=$(python3 -I -c "$touch_places" "$screen" "$width" "$height" $(python3 -I -c "$tapped_place" "$(grep '^to tap: ' "$log" | tail -n 1)" "${1#*:}")) ||
    { echo "::warning::$name: no telling where to tap $1: the screenshot is ${width:-?}x${height:-?}, and the app says '$screen'"; return 1; }
  # shellcheck disable=SC2086
  within 60 "$DEVICEHUBCTL" "$device" touch $place || { echo "::warning::$name: devicehubctl could not tap $1"; return 1; }
}

# Whether the app whose log is LOG has begun, though it may have ended since: what comes after is its own doing. Its
# process says so, or the first line it logs, or the session it records, or simctl, which names its process once the
# launch is over.
begun() {
  app_runs || grep -Eq "^(screen: |$bundle: [0-9])" "$1" 2> /dev/null ||
    compgen -G "$documents/telemetry/session-*.log" > /dev/null
}

# Whether the app ended well, as the session it recorded says: it closed it, or crashed, if it was meant to.
ended_well() {
  tail -n 1 "$documents"/telemetry/session-*.log 2> /dev/null | grep -q ' end$' ||
    { (( crashing )) && grep -Eq '^[0-9.]+ crash signal=' "$documents"/telemetry/session-*.log 2> /dev/null; }
}

# Whether the app whose log is LOG is up within SECONDS, waited for no longer than its launch goes on.
up_within() {
  local began=$SECONDS
  until up "$1"; do
    (( SECONDS - began < $2 )) && kill -0 "$launched" 2> /dev/null || break
    sleep 1
  done
  up "$1"
}

# One run of the app: NAME, the seconds it may take once it is seen up, when to take a screenshot as NAME.png, in seconds
# from then (0 for none), then its options. simctl waits for the app to end, printing what it prints. The launch has a
# time of its own, launch_limit: a run whose app hasn't begun by then is lost to the simulator, while one that began, but
# shows nothing in first_frame_limit more, fails, as does one that ends without showing anything, but for a run without a
# screenshot whose session says it ended well. A run without a screenshot that overstays its seconds is ended here, and
# fails.
# A run with a screenshot is for that alone, taken within its seconds: a screenshot can take the simulator a minute or
# more, so the app is given --seconds to outlast it and every check and end of it after (its launch 300 s, its screenshot
# 300, launchd 210, its end 210 and a stuck simulator's shutdown 120, at the most), and is ended here then; one that
# ended by itself fails. So does any run that stopped on an error, or crashed, unless it was meant to: none of these is
# taken again, however slow the simulator was too.
# The session the run recorded, if it recorded one, is kept, named for it.
run() {
  local name=$1 limit=$2 shot=$3 option file
  shift 3
  echo "::group::$name: $*"
  # What an earlier run or take left, a session or a file it was asked for, must not pass for this one's, nor must an app
  # that a slow simulator began only once its launch had been given up on: that is ended first, as it may still write them.
  kill_app
  rm -f "${documents:?}"/telemetry/session-*.log || { echo "::error::$name: an earlier session could not be removed"; failed=1; }
  rm -f "${out:?}/telemetry/${name:?}.log"
  for option in "$@"; do
    [[ $option == --capture=* || $option == --frame-times=* ]] || continue
    file=${option#*=}
    rm -f "${documents:?}/${file:?}" || { echo "::error::$name: an earlier $file could not be removed"; failed=1; }
  done
  local log=$out/$name.log began=$SECONDS showed=0 stopping=0 unbegun=0
  late=0
  stopped=0
  xcrun simctl launch --console-pty --terminate-running-process "$device" "$bundle" "$@" > "$log" 2>&1 &
  launched=$!
  up_within "$log" "$launch_limit" || { begun "$log" && up_within "$log" "$first_frame_limit"; }
  local seen=$(( SECONDS - began ))
  if up "$log"; then
    showed=1
    echo "$name: seen up $seen s after its launch"
    took "$name: its launch" "$seen" 30
    if (( shot > 0 )); then
      local shown=$SECONDS shooting
      sleep "$shot"
      shooting=$(( SECONDS - began ))
      shoot "$name" $(( limit - (SECONDS - shown) ))
      echo "$name: shot from $shooting s to $(( SECONDS - began )) s after its launch"
    elif ! gone_within "$limit"; then
      if app_runs; then
        echo "::error::$name had not ended $limit s after it was up, its limit, so it is ended here (its launch took $seen s)"
        failed=1
      else
        echo "::warning::$name has ended, but its launch goes on $limit s after it was up, so that is stopped"
        slow+="$name: its launch still going, its app ended, $limit s after it was up"$'\n'
        stop_launch
        gone_within 5
      fi
    fi
  else
    echo "$name: not seen up $seen s after its launch"
    slow+="$name: not up $seen s after its launch"$'\n'
    if (( shot == 0 )) && ! { kill -0 "$launched" 2> /dev/null && app_runs; } && ended_well; then
      # A short run without a still can end well before a slow simulator has shown it, or while its launch goes on: what it
      # did is checked all the same.
      echo "$name: ended well, never seen up"
    elif ! kill -0 "$launched" 2> /dev/null; then
      echo "::error::$name ended $seen s after its launch, never having shown its screen"
      failed=1
    elif begun "$log"; then
      echo "::error::$name began, but had shown nothing $seen s after its launch, so it is ended here"
      failed=1
    else
      unbegun=1
      lose "$name" "its launch, which had not begun the app in $seen s"
    fi
  fi
  if (( shot > 0 )) || kill -0 "$launched" 2> /dev/null; then
    end_app "$name" "$unbegun" && stopping=1
  fi
  if ! gone_within "$linger_limit"; then
    echo "::warning::$name: its launch went on $linger_limit s after its app was ended, so it is stopped"
    stop_launch
  fi
  wait "$launched"
  local ended=$?
  ran=$(( SECONDS - began ))
  # A run without a still whose app began just after its launch was given up on, and ended well, isn't lost: what it did
  # is checked all the same.
  if (( late && shot == 0 )) && ended_well; then
    echo "$name: ended well, though its launch had been given up on"
    late=0
  fi
  # A run with a still gives the app --seconds to outlast it, and every check and end of it after, so an app that ended
  # by itself ended early, which fails, and is not taken again.
  # A launch that ended just after it was given up on, having begun no app, is lost all the same.
  if (( !stopping && (late || (showed && shot > 0)) )) && { (( !unbegun )) || begun "$log"; }; then
    echo "::error::$name ended by itself, $ran s after its launch, before it was to"
    failed=1
    late=0
  fi
  cat "$log"
  echo "::endgroup::"
  # An app that stopped on an error, still showing, may have been shot.
  if grep -q '^ERROR: ' "$log"; then
    echo "::error::$name stopped on an error: any screenshot of it is removed"
    rm -f "${out:?}/${name:?}.png"
    failed=1
    late=0
  fi
  # How a launch the script ended, or gave up on, ends is no matter.
  if (( ended != 0 && !stopping && !crashing && !stopped && !late )); then
    echo "::error::$name ended with $ended, $ran s after its launch"
    failed=1
  fi
  local session
  sessions=0
  for session in "$documents"/telemetry/session-*.log; do
    [[ -f $session ]] || continue
    (( sessions += 1 ))
    mv "$session" "$out/telemetry/$name.log" || { echo "::error::The session of $name could not be kept"; failed=1; late=0; }
  done
  # simctl may end with 0 though the app crashed or was killed, so its session, where it recorded one, is asked too: the
  # app closes it with a line that says end.
  if [[ -f $out/telemetry/$name.log ]] && (( !crashing )); then
    if grep -Eq '^[0-9.]+ crash signal=' "$out/telemetry/$name.log"; then
      echo "::error::$name crashed, as its session says"
      rm -f "${out:?}/${name:?}.png"
      failed=1
      late=0
    elif (( !stopping )) && ! tail -n 1 "$out/telemetry/$name.log" | grep -q ' end$'; then
      echo "::error::$name ended $ran s after its launch without closing its session, as when it is killed"
      failed=1
    elif (( stopping && shot > 0 )) && tail -n 1 "$out/telemetry/$name.log" | grep -q ' end$'; then
      # Ended here, it would have had no time to: it had ended as the simulator was slow to end it.
      echo "::error::$name ended by itself, as its session says, within $ran s of its launch"
      rm -f "${out:?}/${name:?}.png"
      failed=1
      late=0
    fi
  fi
}

# Whether the shaky hand's flight NAME, in its last take, was measured over STRETCH.
measured() {
  grep -q "^shaky hand, $2, $shaky: " "$out/$1.log" 2> /dev/null
}

# For awk: whether a session is of one flight and nothing else: in one context, an aircraft in flight, its game not
# paused, drawn by the GPU as asked; nothing happening to it, such as touching down; not closed as the flight went on,
# the app left for long or its recording turned off; each second in the air and 200 metres up, 656 feet, too high to have
# dipped below the 100 that the app's flying_clear wants in between.
only_flown='
$2 == "context" { ++contexts; if (!/ page=flight / || !/ player=flying / || !/ paused=0 / || !/ drawing=gpu$/) astray = 1 }
$2 == "event" || $2 == "left" || $2 == "telemetry" { astray = 1 }
$2 == "flight" { ++seconds; height = -1; for (i = 3; i <= NF; ++i) if ($i ~ /^alt=/) height = substr($i, 5) + 0; if (height < 656 || !/ ground=0 /) astray = 1 }
END { exit !(contexts == 1 && seconds && !astray) }
'

# Notes that the shaky hand's flight NAME is lost if a pause is all that kept it from being measured. The app says the
# same where it left the flight, or the aircraft came down in the paused stretch too, so its session must rule those
# out, and be its only one, as the app begins another where it was left for long or its recording was turned off and on;
# and that it flew to its end, but for 2 seconds, is told by the seconds it logs of its tilt as it flies, once each.
lose_paused() {
  local name=$1 stretch flown paused=
  for stretch in "${shaky_stretches[@]}"; do
    measured "$name" "$stretch" && continue
    grep -q "^shaky hand, $stretch: a pause, or time out of flight, fell in it" "$out/$name.log" || return
    paused+="${paused:+ and }$stretch"
  done
  flown=$(sed -n 's/^tilt at \([0-9]*\) s: .*/\1/p' "$out/$name.log" | tail -n 1)
  [[ -n $paused ]] && (( ${flown:-0} >= shaky_seconds - 2 )) || return
  (( sessions == 1 )) && awk "$only_flown" "$out/telemetry/$name.log" 2> /dev/null || return
  lose "$name" "a pause in its flight $paused"
}

# One take of the run NAME, as run takes it: a shaky hand's flight that went well otherwise is lost if it was paused.
take_once() {
  local before=$failed
  failed=0
  run "$@"
  [[ -z $shaky ]] || (( late || failed )) || lose_paused "$1"
  (( failed |= before ))
}

# The run NAME, as run takes it, taken again while it is lost: up to its takes, each begun only while
# there is time left for that, which each lost take and each one after it spends, so that they take a bounded time of the
# job's. The last can go past it, by a take. Once a run has failed for want of that time, no more are begun. Each time is
# a warning, a slow step, and keeps a log, screenshot error and session of its own; a run whose takes or time have run
# out, or whose take's files can't be kept, fails. None is begun while the hinge isn't where it was to be, which end_app
# has failed.
take() {
  local name=$1 time=1 began=$SECONDS
  if (( unhinged )); then
    ran=
    echo "$name is not run: the hinge could not be put back at $hinged degrees"
    return
  fi
  if (( out_of_time )); then
    ran=
    echo "::error::$name is not run: lost takes have used up their time"
    failed=1
    return
  fi
  take_once "$@"
  while (( late )); do
    (( lost_left -= SECONDS - began ))
    (( lost_left > 0 )) || out_of_time=1
    if (( time >= takes )); then
      echo "::error::$name was lost in each of its $takes takes, the last to $lost_to"
      failed=1
      return
    fi
    if (( lost_left <= 0 )); then
      echo "::error::$name was lost to $lost_to, and no time is left to take it again"
      failed=1
      return
    fi
    if ! mv "$out/$name.log" "$out/$name-take$time.log" ||
        { [[ -f $out/$name.err ]] && ! mv "$out/$name.err" "$out/$name-take$time.err"; } ||
        { [[ -f $out/telemetry/$name.log ]] && ! mv "$out/telemetry/$name.log" "$out/telemetry/$name-take$time.log"; }; then
      echo "::error::$name was lost to $lost_to, and its log, screenshot error or session could not be kept to take it again"
      failed=1
      return
    fi
    echo "::warning::$name is taken again: take $time, logged as $name-take$time.log, was lost to $lost_to"
    slow+="$name: taken again, take $time lost to $lost_to"$'\n'
    (( time += 1 ))
    began=$SECONDS
    take_once "$@"
  done
  (( time == 1 )) || (( lost_left -= SECONDS - began ))
}

# The shaky hand's flight, raw or steadied as FLOWN says, which must be measured over each of its stretches. It records its
# session whatever the simulator's setting, since lose_paused reads it.
fly_shaky() {
  local name=shaky-$1 stretch raw_tilt=
  shaky=$1
  [[ $shaky == raw ]] && raw_tilt=--raw-tilt
  take "$name" 150 0 --telemetry=on --theatre=white_sands --renderer=gpu --simulate-tilt=shaky ${raw_tilt:+"$raw_tilt"} \
    --seconds="$shaky_seconds" --no-sound --no-music
  for stretch in "${shaky_stretches[@]}"; do
    measured "$name" "$stretch" || { echo "::error::$name measured no flight $stretch"; failed=1; }
  done
  shaky=
}

# Whether the run NAME, in each of its takes, was on the screen that WHERE names, as its log last said: its still goes if
# not. An earlier take may have been lost before it said any.
on_screen() {
  local name=$1 where=$2 log
  for log in "$out/$name.log" "$out/$name"-take[0-9].log; do
    [[ -f $log ]] || continue
    [[ $log == "$out/$name.log" ]] || grep -Eq '^screen: |presented: ' "$log" || continue
    grep '^screen: ' "$log" | tail -n 1 | grep -qF "$where" && continue
    echo "::error::$name was not on the screen it was for, as $(basename "$log") says: its still is removed"
    rm -f "${out:?}/${name:?}.png"
    failed=1
    return
  done
}

# Whether the run NAME recorded no session in any of its takes, as --telemetry=off asks.
unrecorded() {
  local name=$1 log
  for log in "$out/telemetry/$name.log" "$out/telemetry/$name"-take[0-9].log; do
    [[ -f $log ]] || continue
    echo "::error::$name recorded a session with --telemetry=off, kept as $(basename "$log")"
    failed=1
    return
  done
}

# Keeps FILE, which the run NAME was to leave in the app's Documents, as KEPT.
fetch() {
  cp "$documents/$2" "$out/$3" 2> /dev/null || { echo "::error::$1 left no $2${ran:+, $ran s after its launch}"; failed=1; }
}

# Lists the slow steps.
slow_steps() {
  if [[ -z $slow ]]; then
    echo "Slow steps: none"
  else
    echo "Slow steps:"
    printf '%s' "$slow" | sed 's/^/  /'
  fi
}
