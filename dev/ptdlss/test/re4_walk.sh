#!/bin/bash
# re4_walk.sh <name> [lua file to run first]: restarts RE4, continues the save, steps onto the path and walks it
# for 12 seconds while the mod records every frame. Leaves <name>.raw in $PTDLSS_OUT and closes the game.
cd "$(dirname "$0")/../../.." || exit 1
T=$(cd "$(dirname "$0")" && pwd); S=${PTDLSS_OUT:-/tmp/ptdlss-shots}; mkdir -p "$S"
G="$(scripts/game.sh dir re4)"
. "$T/focus.sh"
"$T/re4_ingame.sh" || exit 1
printf 'PathTracingDLSS_SuperResolution=false\nPathTracingDLSS_RayReconstruction=false\nPathTracingDLSS_PathTracing=false\nPathTracingDLSS_FrameGeneration=false\n' > "$G/reframework/ptdlss_cmd.txt"; sleep 3
if [ -n "${2:-}" ]; then cp "$2" "$G/reframework/walk_setup.lua"; printf 'PathTracingDLSS_RunLua=walk_setup.lua\n' > "$G/reframework/ptdlss_cmd.txt"; sleep 3; fi
game_focused || exit 3
xdotool keydown a; sleep 0.7; xdotool keyup a; sleep 0.3
rm -f "$G/reframework/data/frames.raw" "$G/reframework/frames.raw"
printf 'PathTracingDLSS_RecordFrames=1500\n' > "$G/reframework/ptdlss_cmd.txt"; sleep 1
# A key simply held down stops registering after a few seconds here, so it is pressed again and again.
end=$(( $(date +%s) + 12 )); while [ "$(date +%s)" -lt $end ]; do game_focused || break; xdotool keydown w; sleep 0.5; xdotool keyup w; done
sleep 6
F=$(find "$G/reframework" -name frames.raw | head -1)
[ -n "$F" ] && cp "$F" "$S/$1.raw" && ls -la "$S/$1.raw"
grep "FrameRecorder" "$G/re2_framework_log.txt" | tail -1 | cut -c40-200
scripts/game.sh stop re4
