#!/bin/bash
# shot.sh <name> [crop WxH+X+Y]: screenshot to scratchpad as <name>.png plus a half-size <name>_s.png
T=$(cd "$(dirname "$0")" && pwd); S=${PTDLSS_OUT:-/tmp/ptdlss-shots}; mkdir -p "$S"
spectacle -b -n -f -o "$S/$1.png" 2>/dev/null
if [ -n "${2:-}" ]; then magick "$S/$1.png" -crop "$2" +repage "$S/$1_s.png"; else magick "$S/$1.png" -resize 50% "$S/$1_s.png"; fi
