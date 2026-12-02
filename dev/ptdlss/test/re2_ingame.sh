#!/bin/bash
# Deploys, starts RE2, and continues the last save. Leaves the game in gameplay with the REFramework menu closed.
cd "/home/ramazan/Belgeler/AI/Code/RE Engine Path Tracing & DLSS" || exit 1
"$(dirname "$0")/stop_others.sh" re2
S=/tmp/claude-1000/-home-ramazan--claude-spares-spare-dkLz4e/681b44ef-f929-43f1-b066-aa149c8b07d8/scratchpad
scripts/game.sh stop re2; scripts/game.sh deploy re2 >/dev/null || exit 1
scripts/game.sh run re2 && scripts/game.sh wait re2 "Game data initialization thread finished|Exception occurred" 120 || exit 1
sleep 25
W=$(xdotool search --name "RESIDENT EVIL 2" | head -1); xdotool windowactivate "$W" 2>/dev/null; sleep 1
"$S/key.sh" Insert Return; sleep 4
"$S/key.sh" space; sleep 3
"$S/key.sh" space; sleep 16
