#!/bin/bash
# boots.sh <game> [seconds]: starts the game and says whether it got through its boot (REFramework reports the
# game's data as initialized) within the time. Closes the game again.
cd "$(dirname "$0")/../../.." || exit 1
T=$(cd "$(dirname "$0")" && pwd)
"$T/stop_others.sh" "$1"; scripts/game.sh stop "$1"; scripts/game.sh deploy "$1" >/dev/null || exit 1
t0=$(date +%s); scripts/game.sh run "$1"
if scripts/game.sh wait "$1" "Game data initialization thread finished" "${2:-100}" 2>/dev/null; then echo "BOOTED after $(( $(date +%s) - t0 )) s"; else echo "STUCK (no boot within ${2:-100} s)"; fi
scripts/game.sh stop "$1"
