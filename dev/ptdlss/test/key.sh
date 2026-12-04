#!/bin/bash
# key.sh <key> [hold seconds] ...: press keys in the focused game window, held long enough for the game to poll them.
# Stops without pressing anything once the game no longer has focus (focus.sh).
. "$(dirname "$0")/focus.sh"
while [ $# -gt 0 ]; do
  game_focused || exit 3
  k=$1; shift
  h=0.15
  if [[ "${1:-}" =~ ^[0-9.]+$ ]]; then h=$1; shift; fi
  xdotool keydown "$k"; sleep "$h"; xdotool keyup "$k"; sleep 0.4
done
