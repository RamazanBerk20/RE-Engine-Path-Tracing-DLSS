#!/bin/bash
# hud_fg.sh <game>: with the game in gameplay, aims (so the game draws its crosshair and ammo counter), pans the
# camera and takes screenshots with Frame Generation on, then the same with it off for comparison.
# Leaves <game>_hud_on<n>.png and <game>_hud_off<n>.png in $PTDLSS_OUT. About half of the "on" shots are generated frames.
cd "$(dirname "$0")/../../.." || exit 1
S=${PTDLSS_OUT:-/tmp/ptdlss-shots}; mkdir -p "$S"
g=$1; G="$(scripts/game.sh dir "$g")"
. dev/ptdlss/test/focus.sh
run() { # run <on|off> <count>
    game_focused || exit 3
    xdotool mousedown 3; sleep 1.5
    # a held button stops registering after about 2 s, so it is pressed again every half second
    ( for i in $(seq 1 $(( $2 * 60 ))); do [ $(( i % 10 )) = 1 ] && { game_focused || { xdotool mouseup 3; exit 3; }; }; xdotool mousemove_relative -- 6 0; [ $(( i % 25 )) = 0 ] && xdotool mouseup 3 mousedown 3; sleep 0.02; done ) &
    sleep 0.5
    for n in $(seq 1 "$2"); do spectacle -b -n -f -o "$S/${g}_hud_$1$n.png" 2>/dev/null; done
    wait; xdotool mouseup 3; sleep 1
}
printf 'PathTracingDLSS_SuperResolution=true\nPathTracingDLSS_SuperResolutionQuality=2\nPathTracingDLSS_FrameGeneration=true\nPathTracingDLSS_FrameGenerationMultiplier=1\n' > "$G/reframework/ptdlss_cmd.txt"; sleep 10
run on 6
printf 'PathTracingDLSS_FrameGeneration=false\n' > "$G/reframework/ptdlss_cmd.txt"; sleep 8
run off 2
printf 'PathTracingDLSS_SuperResolution=false\n' > "$G/reframework/ptdlss_cmd.txt"; sleep 3
grep -E "interpolation state|Frame Generation mode" "$G/re2_framework_log.txt" | sed 's/^.*\[REFramework\] //' | cut -c1-160 | tail -3
echo "tag errors: $(grep -c 'not set for frame' "$G/re2_framework_log.txt")"
