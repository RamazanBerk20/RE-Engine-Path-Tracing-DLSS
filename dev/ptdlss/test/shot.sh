#!/bin/bash
# shot.sh <name> [crop WxH+X+Y]: screenshot to scratchpad as <name>.png plus a half-size <name>_s.png
S=/tmp/claude-1000/-home-ramazan--claude-spares-spare-dkLz4e/681b44ef-f929-43f1-b066-aa149c8b07d8/scratchpad
spectacle -b -n -f -o "$S/$1.png" 2>/dev/null
if [ -n "${2:-}" ]; then magick "$S/$1.png" -crop "$2" +repage "$S/$1_s.png"; else magick "$S/$1.png" -resize 50% "$S/$1_s.png"; fi
