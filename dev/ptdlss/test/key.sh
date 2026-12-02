#!/bin/bash
# key.sh <key> [hold seconds] ...: press keys in the focused game window, held long enough for the game to poll them
while [ $# -gt 0 ]; do
  k=$1; shift
  h=0.15
  if [[ "${1:-}" =~ ^[0-9.]+$ ]]; then h=$1; shift; fi
  xdotool keydown "$k"; sleep "$h"; xdotool keyup "$k"; sleep 0.4
done
