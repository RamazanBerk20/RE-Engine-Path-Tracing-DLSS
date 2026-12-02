#!/bin/bash
# pan2.sh <name> <dx> <crop>: pan right then back left; screenshot (cropped at full res) during the pan right
S=/tmp/claude-1000/-home-ramazan--claude-spares-spare-dkLz4e/681b44ef-f929-43f1-b066-aa149c8b07d8/scratchpad
dx=$2
( for i in $(seq 1 70); do xdotool mousemove_relative -- $dx 0; sleep 0.016; done; sleep 0.3; for i in $(seq 1 70); do xdotool mousemove_relative -- -$dx 0; sleep 0.016; done ) &
sleep 0.75
spectacle -b -n -f -o "$S/$1.png" 2>/dev/null
wait
magick "$S/$1.png" -crop "$3" +repage "$S/$1_c.png"
