#!/bin/bash
# features.sh <game>: with the game in a 3D scene, steps through the mod's features and leaves screenshots
# (<game>_*.png and an overview <game>_grid.png, frame rates in <game>_fps.png) plus the log lines that matter.
cd "$(dirname "$0")/../../.." || exit 1
T=$(cd "$(dirname "$0")" && pwd); S=${PTDLSS_OUT:-/tmp/ptdlss-shots}; mkdir -p "$S"
g=$1; G="$(scripts/game.sh dir "$g")"
set_opts() { printf "$1" > "$G/reframework/ptdlss_cmd.txt"; sleep "${2:-6}"; }
shot() { spectacle -b -n -f -o "$S/${g}_$1.png" 2>/dev/null; magick "$S/${g}_$1.png" -resize 640x "$S/${g}_$1_s.png"; magick "$S/${g}_$1.png" -crop 700x30+0+0 +repage "$S/${g}_$1_f.png"; }
set_opts 'PathTracingDLSS_SuperResolution=false\nPathTracingDLSS_RayReconstruction=false\nPathTracingDLSS_FrameGeneration=false\nPathTracingDLSS_PathTracing=false\nPathTracingDLSS_SuperResolutionSharpness=0.3\nPathTracingDLSS_DevGuideView=0\n' 5; shot off
set_opts 'PathTracingDLSS_SuperResolution=true\nPathTracingDLSS_SuperResolutionQuality=2\n'; shot sr
set_opts 'PathTracingDLSS_FrameGeneration=true\nPathTracingDLSS_FrameGenerationMultiplier=1\n' 9; shot fg2
set_opts 'PathTracingDLSS_FrameGenerationMultiplier=0\n' 9; shot fgauto
set_opts 'PathTracingDLSS_FrameGeneration=false\nPathTracingDLSS_RayReconstruction=true\nPathTracingDLSS_DevGuideGain=4\nPathTracingDLSS_DevGuideView=14\n'; shot face
set_opts 'PathTracingDLSS_DevGuideView=16\n' 3; shot side
set_opts 'PathTracingDLSS_DevGuideView=10\n' 3; shot albedo
set_opts 'PathTracingDLSS_DevGuideView=0\n' 5; shot rr
set_opts 'PathTracingDLSS_PathTracing=true\nPathTracingDLSS_PathTracingBounces=2\nPathTracingDLSS_SuperResolutionQuality=4\n' 9; shot ptrr
set_opts 'PathTracingDLSS_RayReconstruction=false\n' 6; shot pt
set_opts 'PathTracingDLSS_PathTracing=false\nPathTracingDLSS_SuperResolution=false\nPathTracingDLSS_SuperResolutionQuality=2\n' 5; shot end
cd "$S" || exit 1
magick \( ${g}_off_s.png ${g}_sr_s.png ${g}_fg2_s.png ${g}_rr_s.png +append \) \( ${g}_face_s.png ${g}_side_s.png ${g}_albedo_s.png ${g}_ptrr_s.png +append \) -append ${g}_grid.png
magick ${g}_off_f.png ${g}_sr_f.png ${g}_fg2_f.png ${g}_fgauto_f.png ${g}_rr_f.png ${g}_ptrr_f.png ${g}_pt_f.png ${g}_end_f.png -append ${g}_fps.png
grep -E "\[(error|warning)\] \[Streamline\]|FrameGenInputs|Upscaler\]|PathTracing\]|ComputePass|Exception occurred|interpolation state|Frame Generation mode|Created the game" "$G/re2_framework_log.txt" | grep -vE "OTA|manifest|already created|ReflexSync|setDynamicMFG|setReflexTiming|slDLSSGGetState|sanitizeResourceExtent|cloneResource" | sed 's/^.*\[REFramework\] //' | cut -c1-200 | tail -16
echo "tag errors: $(grep -c 'not set for frame' "$G/re2_framework_log.txt")  xid: $(journalctl -k --since '-3 min' --no-pager 2>/dev/null | grep -c Xid)  log age: $(( $(date +%s) - $(stat -c %Y "$G/re2_framework_log.txt") ))s"
