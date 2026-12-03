# Where the work stands (2026-12-03)

## Seen working in the running game
- DLSS Super Resolution, all quality modes, sharpness: RE2, RE3, RE4, RE7, RE Village.
- Frame Generation (2x, Auto) and Reflex: RE2, RE3, RE4, RE7, RE Village.
- Path Tracing and Ray Reconstruction: RE2, RE3, RE4, RE7, RE Village (G-buffer decode checked in each;
  `re7_grid.png`).
- Image brightness is the same with DLSS off / DLAA / Quality / Performance / Ray Reconstruction in RE2, RE3, RE4,
  RE7 and RE Village. RE2/RE3/RE7 needed a fix for that (see `ptdlss/NativeStage.cpp`, `upscale_hook`).
- Menu: one "Path Tracing & DLSS" header, a node per feature, Advanced under Super Resolution, Game Effects.
- Game Effects combos write through to the engine's render config and restore (checked in RE2).
- RE4 boot: save decryption 20 s -> 0.5 s with 14 saves, output verified identical (`ptdlss/Re4SaveScan.cpp`).
- Ultrawide fix at 16:10: RE2 inventory backdrop fills the screen, RE Village menu cursor matches the pointer;
  RE3 and RE4 looked right as they were. RE7 with the fix on fills the screen, inventory in place.
- Game HUD under Frame Generation 2x while aiming and panning the camera (`test/hud_fg.sh`): ammo counters,
  reticles and RE4's weapon ring are sharp and in place in every screenshot in RE2, RE3, RE4 and RE Village
  (`re2_hud_ammo.png`, `re3_hud_strip.png`, `re4_hud_strip.png`, `re8_hud_strip.png`). A reticle missing from a
  shot means the aim button had let go, not a Frame Generation fault. RE7 has no HUD in its save; it shares
  RE2/RE3's code path.
- JoHien's credit is in the menu, under Game Effects.

## Open
- RE4 objects popping in and out: NOT fixed, on the owner's decision. Cause: the engine's CS_InstancingCompaction
  compute shader races on newer NVIDIA drivers under Proton (vkd3d-proton issue 3287, fixed there 2026-11-20,
  commit 3f8006a). Proton builds from late November 2026 carry it; proton-cachyos 11.0-20261015 does not.
  An in-mod workaround through VKD3D_SHADER_QUIRKS was written and removed again on request (git history:
  `b5b262e6`, removed in `f3614734`); it was never confirmed by eye.
- RE4 shadow flicker: part of the pop-in above (the owner's observation), not a separate problem.
- No replacement depth of field / motion blur was written: the games' own were not found broken. In RE Village
  they run before the upscale.

## Testing
- `dev/ptdlss/test/<game>_ingame.sh`: deploy, start, continue the last save (they close every other game first).
  `features.sh <game>` steps through every feature and leaves screenshots in `$PTDLSS_OUT`.
- Options while the game runs: `key=value` lines in `<game>/reframework/ptdlss_cmd.txt`.
  Dev extras: `PathTracingDLSS_RunLua=<file>`, `PathTracingDLSS_RecordFrames=<n>` (512x288 raw frames, see
  `pops.py` and `flicker.py`), `PathTracingDLSS_DevGuideView=<1..16>`, `PathTracingDLSS_DevLogGui=true`.
- After changing a shader: `scripts/compile-shaders.sh`.
- Always close the game afterwards: `scripts/game.sh stop <game>`.

## RE7 texture pack
`dev/re7-texture-pack/convert.py` rebuilds a pack with old texture headers (version 10) for the current game
(version 35, streaming pairs). `test_archives.py` lets the game load a loose-file mod for a test without a mod
manager, using copy-on-write copies of the archives.
