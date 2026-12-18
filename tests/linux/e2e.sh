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

echo "--- run: keys pressed on the virtual keyboard"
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

echo
# On GitHub Actions, also show the results on the run's page.
if [ -n "${GITHUB_ACTIONS:-}" ]; then
  if [ "$failures" -eq 0 ]; then echo "::notice title=Linux end-to-end test::${results}"
  else echo "::error title=Linux end-to-end test::${results}"; fi
fi
if [ "$failures" -eq 0 ]; then echo "all passed"; else echo "$failures failure(s)"; exit 1; fi
