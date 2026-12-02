#!/bin/bash
# Deploys, starts RE Village, and continues the last save. Leaves the game in gameplay with the REFramework menu closed.
cd "/home/ramazan/Belgeler/AI/Code/RE Engine Path Tracing & DLSS" || exit 1
"$(dirname "$0")/stop_others.sh" re8
S=/tmp/claude-1000/-home-ramazan--claude-spares-spare-dkLz4e/681b44ef-f929-43f1-b066-aa149c8b07d8/scratchpad
scripts/game.sh stop re8; scripts/game.sh deploy re8 >/dev/null || exit 1
scripts/game.sh run re8 && scripts/game.sh wait re8 "Game data initialization thread finished|Exception occurred" 180 || exit 1
sleep 35
W=$(xdotool search --name "Resident Evil Village" | head -1); xdotool windowactivate "$W" 2>/dev/null; sleep 1
"$S/key.sh" Insert Return; sleep 5
"$S/key.sh" f; sleep 3
"$S/key.sh" Up f; sleep 32
"$S/key.sh" f; sleep 9
