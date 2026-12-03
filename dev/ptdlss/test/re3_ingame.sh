#!/bin/bash
# Deploys, starts RE3, and continues the last save. Leaves the game in gameplay with the REFramework menu closed.
T=$(cd "$(dirname "$0")" && pwd)
"$T/launch.sh" re3 30 || exit 1
"$T/key.sh" Return; sleep 4
"$T/key.sh" space; sleep 3
"$T/key.sh" space; sleep 22
