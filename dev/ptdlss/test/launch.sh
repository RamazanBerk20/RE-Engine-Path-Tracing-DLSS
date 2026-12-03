#!/bin/bash
# launch.sh <game> [seconds]: closes the other games, deploys, starts the game and waits for its title screen
# with the REFramework menu closed. Close it again with scripts/game.sh stop <game>.
cd "$(dirname "$0")/../../.." || exit 1
T=$(cd "$(dirname "$0")" && pwd)
"$T/stop_others.sh" "$1"
scripts/game.sh stop "$1"; scripts/game.sh deploy "$1" >/dev/null || exit 1
scripts/game.sh run "$1" && scripts/game.sh wait "$1" "Game data initialization thread finished|Exception occurred" 240 || exit 1
sleep "${2:-30}"
case "$1" in re2) N="RESIDENT EVIL 2" ;; re3) N="RESIDENT EVIL 3" ;; re4) N="Resident Evil 4" ;; re7) N="RESIDENT EVIL 7" ;; re8) N="Resident Evil Village" ;; esac
W=$(xdotool search --name "$N" | head -1); xdotool windowactivate "$W" 2>/dev/null; sleep 1
"$T/key.sh" Insert
