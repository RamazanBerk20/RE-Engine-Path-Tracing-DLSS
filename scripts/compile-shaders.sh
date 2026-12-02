#!/bin/bash
# Compiles src/mods/ptdlss/shaders/*.hlsl into the .inc headers next to them (which are checked in, so an
# ordinary build needs no shader compiler). Run after changing a shader.
# Uses fxc.exe from the Windows SDK of msvc-wine.
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
MSVC_ROOT=${MSVC_ROOT:-/opt/msvc}
FXC=$(find "$MSVC_ROOT/Windows Kits/10/bin" -path '*/x64/fxc.exe' | sort | tail -1)
[ -n "$FXC" ] || { echo "error: fxc.exe not found under $MSVC_ROOT" >&2; exit 1; }

cd "$ROOT/src/mods/ptdlss/shaders"
for shader in *.hlsl; do
    name=${shader%.hlsl}
     WINEDEBUG=-all wine "$FXC" /nologo /T cs_5_0 /E main /O3 /Vn "g_${name}_shader" /Fh "$name.inc" "$shader" 2>/dev/null | grep -v "^compilation header save succeeded" || true
    [ -s "$name.inc" ] || { echo "error: $shader did not compile" >&2; exit 1; }
    sed -i 's/\r$//' "$name.inc"
    echo "compiled $shader"
done
