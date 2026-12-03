#!/bin/bash
# Deploys, starts RE7, and continues the last save. Leaves the game in gameplay with the REFramework menu closed.
T=$(cd "$(dirname "$0")" && pwd)
"$T/launch.sh" re7 45 || exit 1
"$T/key.sh" Return; sleep 5
"$T/key.sh" Return; sleep 6
"$T/key.sh" f; sleep 4
"$T/key.sh" f; sleep 35
