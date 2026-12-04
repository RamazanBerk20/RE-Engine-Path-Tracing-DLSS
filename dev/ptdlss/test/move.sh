#!/bin/bash
# move.sh <keys> <seconds> [dx steps]: holds the keys (space separated, e.g. "s d") for the given time, then turns
# the camera by dx mouse units per step for `steps` steps. Only while the game has focus (focus.sh).
. "$(dirname "$0")/focus.sh"
game_focused || exit 3
for k in $1; do xdotool keydown "$k"; done
sleep "$2"
for k in $1; do xdotool keyup "$k"; done
[ -n "${3:-}" ] || exit 0
for i in $(seq 1 "$4"); do
    if [ $((i % 10)) = 1 ]; then game_focused || exit 3; fi
    xdotool mousemove_relative -- "$3" 0
    sleep 0.01
done
