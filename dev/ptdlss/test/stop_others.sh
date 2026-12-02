#!/bin/bash
# stop_others.sh <game>: closes every game except the one named, so only one is ever running.
cd "/home/ramazan/Belgeler/AI/Code/RE Engine Path Tracing & DLSS" || exit 1
for g in re2 re3 re4 re7 re8; do [ "$g" = "${1:-}" ] || scripts/game.sh stop "$g"; done
