#!/bin/bash
# Dev helper for testing the mod under Steam/Proton on Linux.
#   scripts/game.sh deploy <game>     copy the build + runtime DLLs into the game folder, add the dinput8 override
#   scripts/game.sh run <game>        start the game through Steam
#   scripts/game.sh stop <game>       close the game
#   scripts/game.sh log <game> [n]    last n lines of the REFramework log (default 60)
#   scripts/game.sh wait <game> <regex> [seconds]   block until the log matches (default 180 s); exit 1 on timeout
#   scripts/game.sh dir <game>        print the game folder
# <game> is one of: re2 re3 re4 re7 re8
set -u
ROOT=$(cd "$(dirname "$0")/.." && pwd)
STEAM="$HOME/.local/share/Steam"

case "${2:-}" in
  re2) APPID=883710;  EXE=re2.exe ;;
  re3) APPID=952060;  EXE=re3.exe ;;
  re4) APPID=2050650; EXE=re4.exe ;;
  re7) APPID=418370;  EXE=re7.exe ;;
  re8) APPID=1196590; EXE=re8.exe ;;
  *) sed -n '2,9p' "$0"; exit 2 ;;
esac
INSTALLDIR=$(sed -n 's/.*"installdir"[[:space:]]*"\(.*\)"/\1/p' "$STEAM/steamapps/appmanifest_$APPID.acf")
GAME="$STEAM/steamapps/common/$INSTALLDIR"
PFX="$STEAM/steamapps/compatdata/$APPID/pfx"
LOG="$GAME/re2_framework_log.txt"
pid() { pgrep -u "$(id -u)" -f "\\\\${EXE}( |\$)" | head -1; }

case "$1" in
  dir) echo "$GAME" ;;
  deploy)
    [ -z "$(pid)" ] || { echo "error: $EXE is running" >&2; exit 1; }
    cp -f "$ROOT/build/bin/REFramework/dinput8.dll" "$GAME/" || exit 1
    # Streamline and the DLSS models (scripts/fetch-streamline.sh); only copied when changed.
    mkdir -p "$GAME/reframework/streamline"
    cp -u "$ROOT"/dependencies/streamline/bin/*.dll "$GAME/reframework/streamline/" || exit 1
    # The DirectX Shader Compiler (redistributable, from the Windows SDK), to patch the path tracing shaders.
    mkdir -p "$GAME/reframework/dxc"
    cp -u "${MSVC_ROOT:-/opt/msvc}/Windows Kits/10/Redist/D3D/x64/"{dxcompiler,dxil}.dll "$GAME/reframework/dxc/" || exit 1
    # Wine loads its builtin dinput8 unless told otherwise.
    if ! grep -q '^"\*\?dinput8"="native' "$PFX/user.reg"; then
      python3 -I - "$PFX/user.reg" <<'EOF'
import sys, time
path = sys.argv[1]
text = open(path, encoding="utf-8", errors="surrogateescape").read()
section, line = "[Software\\\\Wine\\\\DllOverrides]", '"dinput8"="native,builtin"'
if section in text:
    i = text.index("\n", text.index(section)) + 1
    if text[i:].startswith("#time="):
        i = text.index("\n", i) + 1
    text = text[:i] + line + "\n" + text[i:]
else:
    text += f"\n{section} {int(time.time())}\n{line}\n"
open(path, "w", encoding="utf-8", errors="surrogateescape").write(text)
EOF
      echo "added dinput8 override to $PFX/user.reg"
    fi
    echo "deployed to $GAME" ;;
  run)
    [ -z "$(pid)" ] || { echo "already running"; exit 0; }
    rm -f "$LOG"
    (timeout 20 steam "steam://rungameid/$APPID" >/dev/null 2>&1 &) ;;
  stop)
    p=$(pid); [ -n "$p" ] || exit 0
    kill "$p" 2>/dev/null
    for _ in $(seq 1 20); do [ -z "$(pid)" ] && exit 0; sleep 1; done
    kill -9 "$(pid)" 2>/dev/null ;;
  log) tail -n "${3:-60}" "$LOG" ;;
  wait)
    for _ in $(seq 1 "${4:-180}"); do
      grep -qE "$3" "$LOG" 2>/dev/null && exit 0
      sleep 1
    done
    echo "timeout waiting for /$3/" >&2; exit 1 ;;
  *) sed -n '2,9p' "$0"; exit 2 ;;
esac
