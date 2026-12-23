#!/usr/bin/env bash
# End-to-end test of touchi on Linux, without a real touchpad: fake_input
# creates a virtual touchpad and keyboard through uinput and plays touches on
# them, and touchi reads them like real devices. Needs root (for /dev/uinput
# and the input devices); the CI runs it with sudo.
#
#   sudo tests/linux/e2e.sh build
set -euo pipefail
build=${1:-build}
work=$(mktemp -d)
pids=()
cleanup() {
  for pid in "${pids[@]}"; do kill "$pid" 2>/dev/null || true; done
  rm -rf "$work"
}
trap cleanup EXIT
modprobe uinput 2>/dev/null || true

failures=0
results=""
expect() {  # expect <description> <actual> <op> <wanted>
  local line
  if [ "$2" "$3" "$4" ]; then line="ok    $1 ($2)"
  else line="FAIL  $1: got $2, wanted $3 $4"; failures=$((failures + 1)); fi
  echo "$line"
  results+="$line%0A"
}
count() { grep -c -- "$1" "$2" || true; }
# Adds up the values of one relative axis in a listen log: sum_rel <code> <file>
sum_rel() { awk -v c="$1" '$1 == "rel" && $2 == c { s += $3 } END { print s + 0 }' "$2"; }

# run_case <name> <settings> <listen args> <fake_input scenarios...>
# Runs touchi with the settings, plays the scenarios and keeps what its
# virtual devices sent in $work/<name>.keys.
run_case() {
  local name=$1 settings=$2 listen=$3; shift 3
  printf '%s\n' "$settings" > "$work/$name.ini"
  "$build/touchi" --config "$work/$name.ini" > "$work/$name.log" 2>&1 &
  local run=$!; pids+=("$run")
  sleep 1
  # shellcheck disable=SC2086
  "$build/fake_input" listen $listen > "$work/$name.keys" &
  local listener=$!; pids+=("$listener")
  sleep 0.5
  for scenario in "$@"; do "$build/fake_input" "$scenario"; done
  wait "$listener" || true
  kill -TERM "$run"; wait "$run" || true
  cat "$work/$name.log"
}

echo "--- live: the gesture engine on evdev input"
"$build/touchi" --live 12 --config "$work/live.ini" > "$work/live.log" 2>&1 &
live=$!; pids+=("$live")
sleep 1
"$build/fake_input" play > "$work/play.log"
wait "$live" || true
cat "$work/play.log" "$work/live.log"
expect "found the fake touchpad"         "$(count 'using fake touchpad' "$work/live.log")" -ge 1
expect "gestures: swipe, late palm, after typing" "$(count 'BEGIN' "$work/live.log")" -eq 3
expect "a palm flagged late is cancelled" "$(count 'CANCEL' "$work/live.log")" -eq 1
expect "the other two end normally"      "$(count ' END ' "$work/live.log")" -eq 2
expect "palms are recognised"            "$(count ') palm' "$work/live.log")" -ge 1
expect "typing is noticed"               "$(count '(typing' "$work/live.log")" -ge 1
expect "unplugging is noticed"           "$(count 'went away' "$work/live.log")" -ge 1
expect "finger speed is measured"        "$(count ' mm/s' "$work/live.log")" -ge 10

echo "--- run: volume keys, and undoing a palm"
"$build/touchi" --config "$work/run.ini" > "$work/run.log" 2>&1 &
run=$!; pids+=("$run")
sleep 1
"$build/fake_input" listen 7 > "$work/keys.log" &
listen=$!; pids+=("$listen")
sleep 0.5
"$build/fake_input" swipe
"$build/fake_input" latepalm
wait "$listen" || true
kill -TERM "$run"; wait "$run" || true
cat "$work/run.log"
up=$(count '^key 115 1$' "$work/keys.log")    # KEY_VOLUMEUP
down=$(count '^key 114 1$' "$work/keys.log")  # KEY_VOLUMEDOWN
expect "wrote the default settings"      "$(count '^\[right\]' "$work/run.ini")" -eq 1
expect "volume up: 40 mm swipe (12) + 20 mm before the palm (6)" "$up" -ge 16
expect "the palm's presses are undone"   "$down" -ge 5
expect "...and only the palm's"          "$down" -le 7
expect "every press is released"         "$(count '^key 115 0$' "$work/keys.log")" -eq "$up"
expect "no virtual mouse unless an edge scrolls" "$(count 'virtual mouse' "$work/run.log")" -eq 0

echo "--- scroll: a slow 40 mm swipe up at 5 mm a notch"
run_case scroll $'[right]\naction = scroll\nstep_mm = 5' "6 mouse" slowswipe
wheel=$(sum_rel 8 "$work/scroll.keys")     # REL_WHEEL
hires=$(sum_rel 11 "$work/scroll.keys")    # REL_WHEEL_HI_RES
# 40 mm is 8 notches; rounding in the finger's path can leave the last one a hair short.
expect "the page follows the finger: about 8 notches down" "$wheel" -le -7
expect "...and no more"                  "$wheel" -ge -8
expect "smoothly, in high-resolution steps" "$hires" -le -950
expect "...adding up to 8 notches"        "$hires" -ge -960
expect "in more than whole notches"      "$(count '^rel 11 ' "$work/scroll.keys")" -gt 8

echo "--- scroll: the same swipe, quickly, glides on after the lift"
run_case flick $'[right]\naction = scroll\nstep_mm = 5' "6 mouse" swipe
flick=$(sum_rel 11 "$work/flick.keys")
expect "goes further than the finger did" "$flick" -lt -1000
expect "...but not forever"              "$flick" -gt -3000
expect "the legacy wheel keeps up"        "$(sum_rel 8 "$work/flick.keys")" -le -9

echo "--- apps: Alt held through the swipe, Tab for every 12 mm"
run_case apps $'[right]\naction = apps\nstep_mm = 12' "5" swipe
expect "Alt goes down once"              "$(count '^key 56 1$' "$work/apps.keys")" -eq 1
expect "Tab three times"                 "$(count '^key 15 1$' "$work/apps.keys")" -eq 3
expect "Alt comes back up"               "$(count '^key 56 0$' "$work/apps.keys")" -eq 1
expect "...after the last Tab"           "$(tail -n 1 "$work/apps.keys")" == "key 56 0"
expect "nothing else is pressed"         "$(grep -c '^key' "$work/apps.keys")" -eq 8

echo "--- apps: a palm cancels with Esc"
run_case appspalm $'[right]\naction = apps\nstep_mm = 6' "5" latepalm
expect "Esc before letting go"           "$(count '^key 1 1$' "$work/appspalm.keys")" -eq 1
expect "Alt comes back up"               "$(count '^key 56 0$' "$work/appspalm.keys")" -eq 1

echo "--- desktops: Ctrl+Alt+Right in GNOME"
XDG_CURRENT_DESKTOP=GNOME run_case desktops $'[right]\naction = desktops\nstep_mm = 25' "5" swipe
expect "Ctrl"                            "$(count '^key 29 1$' "$work/desktops.keys")" -eq 1
expect "Alt"                             "$(count '^key 56 1$' "$work/desktops.keys")" -eq 1
expect "Right, once for 40 mm"           "$(count '^key 106 1$' "$work/desktops.keys")" -eq 1

echo "--- toggle: gestures off from the command line"
"$build/touchi" --config "$work/run.ini" --disable
expect "the file says off"               "$(count '^enabled = false' "$work/run.ini")" -eq 1
"$build/touchi" --config "$work/run.ini" --toggle
expect "toggled back on"                 "$(count '^enabled = true' "$work/run.ini")" -eq 1

echo
# On GitHub Actions, also show the results on the run's page.
if [ -n "${GITHUB_ACTIONS:-}" ]; then
  if [ "$failures" -eq 0 ]; then echo "::notice title=Linux end-to-end test::${results}"
  else echo "::error title=Linux end-to-end test::${results}"; fi
fi
if [ "$failures" -eq 0 ]; then echo "all passed"; else echo "$failures failure(s)"; exit 1; fi
