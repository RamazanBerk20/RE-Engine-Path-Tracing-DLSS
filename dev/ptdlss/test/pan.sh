#!/bin/bash
# pan.sh <name> [dx per step]: rotate the camera with the mouse for ~3 s and take a screenshot in the middle of it
S=/tmp/claude-1000/-home-ramazan--claude-spares-spare-dkLz4e/681b44ef-f929-43f1-b066-aa149c8b07d8/scratchpad
dx=${2:-12}
( for i in $(seq 1 150); do xdotool mousemove_relative -- $dx 0; sleep 0.02; done ) &
sleep 1.5
spectacle -b -n -f -o "$S/$1.png" 2>/dev/null
wait
magick "$S/$1.png" -resize 50% "$S/$1_s.png"
