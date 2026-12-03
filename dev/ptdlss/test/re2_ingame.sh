#!/bin/bash
# Deploys, starts RE2, and continues the last save. Leaves the game in gameplay with the REFramework menu closed.
cd "/home/ramazan/Belgeler/AI/Code/RE Engine Path Tracing & DLSS" || exit 1
T=$(cd "$(dirname "$0")" && pwd); S=${PTDLSS_OUT:-/tmp/ptdlss-shots}; mkdir -p "$S"
"$T/stop_others.sh" re2
scripts/game.sh stop re2; scripts/game.sh deploy re2 >/dev/null || exit 1
scripts/game.sh run re2 && scripts/game.sh wait re2 "Game data initialization thread finished|Exception occurred" 120 || exit 1
sleep 25
W=$(xdotool search --name "RESIDENT EVIL 2" | head -1); xdotool windowactivate "$W" 2>/dev/null; sleep 1
"$T/key.sh" Insert Return; sleep 4
"$T/key.sh" space; sleep 3
"$T/key.sh" space; sleep 16
