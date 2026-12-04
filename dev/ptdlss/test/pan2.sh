#!/bin/bash
# pan2.sh <name> <dx> <crop>: pan right then back left; screenshot (cropped at full res) during the pan right
T=$(cd "$(dirname "$0")" && pwd); S=${PTDLSS_OUT:-/tmp/ptdlss-shots}; mkdir -p "$S"
. "$T/focus.sh"
game_focused || exit 3
dx=$2
( for i in $(seq 1 70); do xdotool mousemove_relative -- $dx 0; sleep 0.016; done; sleep 0.3; for i in $(seq 1 70); do xdotool mousemove_relative -- -$dx 0; sleep 0.016; done ) &
sleep 0.75
spectacle -b -n -f -o "$S/$1.png" 2>/dev/null
wait
magick "$S/$1.png" -crop "$3" +repage "$S/$1_c.png"
