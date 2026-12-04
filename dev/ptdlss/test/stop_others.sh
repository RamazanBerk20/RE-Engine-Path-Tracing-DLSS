#!/bin/bash
# stop_others.sh <game>: closes every game except the one named, so only one is ever running.
cd "$(dirname "$0")/../../.." || exit 1
for g in re2 re3 re4 re7 re8; do [ "$g" = "${1:-}" ] || scripts/game.sh stop "$g"; done
