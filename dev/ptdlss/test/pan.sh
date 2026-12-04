#!/bin/bash
# pan.sh <name> [dx per step]: rotate the camera with the mouse for ~3 s and take a screenshot in the middle of it
T=$(cd "$(dirname "$0")" && pwd); S=${PTDLSS_OUT:-/tmp/ptdlss-shots}; mkdir -p "$S"
. "$T/focus.sh"
game_focused || exit 3
dx=${2:-12}
( for i in $(seq 1 150); do [ $((i % 10)) = 1 ] && { game_focused || exit 3; }; xdotool mousemove_relative -- $dx 0; sleep 0.02; done ) &
sleep 1.5
spectacle -b -n -f -o "$S/$1.png" 2>/dev/null
wait
magick "$S/$1.png" -resize 50% "$S/$1_s.png"
