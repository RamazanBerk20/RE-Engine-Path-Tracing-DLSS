#!/bin/bash
# Deploys, starts RE Village, and continues the last save. Leaves the game in gameplay with the REFramework menu closed.
T=$(cd "$(dirname "$0")" && pwd); S=${PTDLSS_OUT:-/tmp/ptdlss-shots}; mkdir -p "$S"
cd "$(dirname "$0")/../../.." || exit 1
"$T/stop_others.sh" re8
scripts/game.sh stop re8; scripts/game.sh deploy re8 >/dev/null || exit 1
scripts/game.sh run re8 && scripts/game.sh wait re8 "Game data initialization thread finished|Exception occurred" 180 || exit 1
sleep 35
W=$(xdotool search --name "Resident Evil Village" | head -1); xdotool windowactivate "$W" 2>/dev/null; sleep 1
"$T/key.sh" Insert Return; sleep 5
"$T/key.sh" f; sleep 3
"$T/key.sh" Up f; sleep 32
"$T/key.sh" f; sleep 9
