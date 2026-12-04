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
# fxc under Wine can drop characters from the header it writes (a lost line at the end of the listing, a cut off
# array), depending on its content. So the bytes come from the binary output (/Fo) and only the listing comment
# from the header, in fxc's own layout.
TMP=$(mktemp -d); trap 'rm -rf -- "${TMP:?}"' EXIT
for shader in *.hlsl; do
    name=${shader%.hlsl}
    cp "$shader" "$TMP/"
    (cd "$TMP" && WINEDEBUG=-all wine "$FXC" /nologo /T cs_5_0 /E main /O3 /Vn "g_${name}_shader" /Fh "$name.h" /Fo "$name.cso" "$shader" 2>/dev/null |
        grep -v "^compilation header save succeeded\|^compilation object save succeeded" || true)
    [ -s "$TMP/$name.cso" ] || { echo "error: $shader did not compile" >&2; exit 1; }
    python3 -I - "$TMP/$name.h" "$TMP/$name.cso" "g_${name}_shader" "$name.inc" <<'PY'
import sys
header, binary, variable, out = sys.argv[1:]
listing = []
for line in open(header, encoding="latin-1").read().replace("\r", "").split("\n"):
    if "#endif" in line or line.startswith("const BYTE"):
        break
    listing.append(line)
data = open(binary, "rb").read()
rows = [", ".join("%3d" % b for b in data[i:i + 6]) for i in range(0, len(data), 6)]
array = "".join("    " + row + (", \n" if i < len(rows) - 1 else "\n") for i, row in enumerate(rows))
open(out, "w", encoding="latin-1", newline="\n").write("\n".join(listing) + "\n#endif\n\nconst " + "BYTE " + variable + "[] =\n{\n" + array + "};\n")
PY
    echo "compiled $shader"
done
