#!/bin/bash
# Deploys, starts RE4, and continues the last save. Leaves the game in gameplay with the REFramework menu closed.
T=$(cd "$(dirname "$0")" && pwd)
"$T/launch.sh" re4 45 || exit 1
"$T/key.sh" space; sleep 5
"$T/key.sh" space; sleep 4
"$T/key.sh" space; sleep 30
