#!/bin/bash
# toggle_pt.sh <game> [rounds]: turns Path Tracing off and on through the dev command file and stops at the
# first freeze (REFramework logs "Last chance" when no frame was presented for ten seconds).
cd "$(dirname "$0")/../../.." || exit 1
G="$(scripts/game.sh dir "$1")"; L="$G/re2_framework_log.txt"
stalls() { grep -c "Last chance encountered for hooking" "$L"; }
base=$(stalls)
for n in $(seq 1 "${2:-10}"); do
    printf 'PathTracingDLSS_PathTracing=false\n' > "$G/reframework/ptdlss_cmd.txt"; sleep 4
    printf 'PathTracingDLSS_PathTracing=true\n' > "$G/reframework/ptdlss_cmd.txt"; sleep 13
    if [ "$(stalls)" != "$base" ]; then echo "round $n: FROZEN"; exit 1; fi
    echo "round $n: ok ($(grep -c 'recreating DLSSDContext' "$L") recreations so far)"
done
