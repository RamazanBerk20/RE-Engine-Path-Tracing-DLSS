#!/bin/bash
# boot_time.sh <game> [seconds]: starts the game and prints, second by second, how bright the screen is, so the
# length of the black screen at boot can be read off. Leaves the game running.
cd "$(dirname "$0")/../../.." || exit 1
T=$(cd "$(dirname "$0")" && pwd); S=${PTDLSS_OUT:-/tmp/ptdlss-shots}; mkdir -p "$S"
"$T/stop_others.sh" "$1"; scripts/game.sh stop "$1"; scripts/game.sh deploy "$1" >/dev/null || exit 1
scripts/game.sh run "$1"; t0=$(date +%s.%N)
for _ in $(seq 1 "${2:-70}"); do
    spectacle -b -n -f -o "$S/boot.png" 2>/dev/null
    python3 -I -c "
import subprocess,sys,time
o=subprocess.run(['magick',sys.argv[1],'-crop','2560x1300+0+150','-resize','32x16!','-colorspace','Gray','-depth','8','gray:-'],capture_output=True).stdout
print('%5.1fs brightness %5.1f' % (time.time()-float(sys.argv[2]), sum(o)/max(len(o),1)))" "$S/boot.png" "$t0"
    sleep 0.6
done
