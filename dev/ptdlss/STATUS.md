# Where the work stands (2026-12-03, evening)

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
- Path Tracing turns Ray Reconstruction on with it (menu says so under Ray Reconstruction): RE7, RE2, RE3, RE4,
  RE Village show no flicker with a still camera (`test/flicker.py`).
- RE7: the Path Tracing switch works (the tracer restarted, and never drew, whenever its mode was written, even
  unchanged); the picture fills the screen when the game starts with DLSS (`ptdlss/NativeStage.cpp`).
- Depth of field: the mod's own (`ptdlss/shaders/dof.hlsl`) replaces the engine's where that cannot work: RE2/RE3/RE7
  with DLSS (the engine's covers only a render-size corner) and RE Village with Path Tracing (flickering discs).
  Seen in RE7's menu and RE Village's main menu; RE2/RE3 have no depth of field in their saves.
- Strength sliders (Game Effects > Strength, 0-2, 1 = the game's): motion blur, film grain, lens distortion and
  chromatic aberration seen working in RE7; RE3 lists six (no lens flare there).
- RE Village: no white frame when Super Resolution comes on (14 of 14 switches recorded; the engine's first frame
  without its upscale target is skipped, the game's own FSR flashes the same way); main menu no longer zoomed with
  the ultrawide fix; the REFramework menu draws a cursor; the menu pointer lines up in all four combinations of
  the ultrawide fix at startup and switched while running.
- RE4: no more fast slight shake with DLSS. Its motion vectors include the jitter and its jitter value is twice
  the offset (`ptdlss/Re4Stage.cpp`); flicker with Super Resolution went from 48% of the picture to 3%, with Path
  Tracing from 39% to 1% (`test/shake.py`, `test/flicker.py`).
- RE2/RE3 inventory backdrop covers the screen at 16:10 (RE3's stopped 4% short on the right).
- Turning Path Tracing on no longer freezes RE7 for good (seen by the owner on a clean install, reproduced here
  once in two switches). Not a shader compile: the engine compiles nothing when the tracer's mode changes (every
  pipeline creation was logged), and the GPU sat idle while all threads waited on a fence. Ray Reconstruction was
  made at display size on the first frames, while the engine still rendered there, and Streamline remade it
  smaller three frames later. Those frames now keep the engine's image (`PathTracingDLSS::on_stage_evaluate`);
  the feature is made once. 10 switches in a row each in RE7 (`test/toggle_pt.sh`), no black frame recorded;
  6 each in RE2, RE3 and RE Village with that build. RE4's display size frame is not in place, so it still froze
  in round 6; its own fix sends that frame to FSR 2 (`ptdlss/Re4Stage.cpp`, uncommitted): 10 of 10 switches,
  1 feature, no recreation. One dimmer frame right after the switch is the path tracer's first frame (owner: fine).
  With the final build (RE4 fix and RE Village firefly pass): 10 of 10 switches each in RE2, RE3, RE4 and RE7,
  1 feature, no recreation, no crash; RE Village 4 of 4.
  NVIDIA's "[vkrt] Analysis" thread spinning at 100% of one core during the owner's freeze is the driver's,
  not a compile of the game's.
- RE Village with Path Tracing and Super Resolution below DLAA: no more glowing squares that flash for a frame
  ("rain drops on the lens", the owner's video; on a wine bottle in Mia's house, every 128 frames). A firefly of
  the tracer went through the game's bloom, which runs before DLSS there, and its lens dirt. The mod takes such
  pixels out before the post effects and puts them back for Ray Reconstruction (`shaders/firefly.hlsl`,
  `shaders/restore.hlsl`), so brightness stays (98-99% in every part of the picture; the rest is bloom that came
  off the fireflies). Recorded with a still camera (`test/spots.py`): 7-8 spots in 500 frames without, 0 in 1460
  frames with; `PathTracingDLSS_DevKeepFireflies=true` turns the pass off for comparisons. Clamping alone, without
  putting the light back, took up to 85% of the walls' light: the tracer lights a room by rare bright samples.
  DLAA had no spots before either (Ray Reconstruction runs before the bloom there).
- JoHien's Graphics Enhancement scripts run alongside in RE2 and RE7 (owner's setup). The only setting both
  write is RE2's motion blur (RenderConfig MotionBlurEnable). With Path Tracing off they cost a lot, with it on
  nothing measurable, which is why the owner saw more fps with Path Tracing on (still camera, 1280x800 render):
  RE7 100 fps off / 124 on; off with his RT quality and roughness at STANDARD instead of HIGHEST 117, with 2048
  shadows instead of 4096 118, with small object culling 104. RE2 112 off / 115 on, 145 off at STANDARD; RE2
  reads 2048 back when his script sets 4096. Not drawing shadow maps gains only 2%: the 4096 cost is in the
  passes that read them, which path tracing replaces. Path Tracing on at STANDARD: unchanged.
- 2026-12-04: release build clean-installed in all five games (mod files, configs, logs, `shader.cache2`/
  `shader.cache`, `vkd3d-proton.cache*`, `~/.cache/nvidia/GLCache` removed; natives/, .pak and Fluffy files left)
  and not started since, for the owner's test from scratch. The game scripts press keys in the focused window:
  only while the owner is away from the PC.

## Open
- RE4 objects popping in and out: NOT fixed, on the owner's decision. Cause: the engine's CS_InstancingCompaction
  compute shader races on newer NVIDIA drivers under Proton (vkd3d-proton issue 3287, fixed there 2026-11-20,
  commit 3f8006a). Proton builds from late November 2026 carry it; proton-cachyos 11.0-20261015 does not.
  An in-mod workaround through VKD3D_SHADER_QUIRKS was written and removed again on request (git history:
  `b5b262e6`, removed in `f3614734`); it was never confirmed by eye.
- RE4 shadow flicker: part of the pop-in above (the owner's observation), not a separate problem.
- RE7: ghosting over the opening video cutscene, reported by the owner. Not reproduced: reaching it means a new
  game, which overwrites the autosave.
- RE4 Frame Generation still gets the motion vectors as unjittered (Super Resolution now does not); not checked
  whether generated frames wobble.
- Motion blur needed no replacement (whole picture with DLSS in RE7). In RE Village bloom and motion blur run
  before DLSS, at render size; no flicker seen with Path Tracing.

## Testing
- `dev/ptdlss/test/<game>_ingame.sh`: deploy, start, continue the last save (they close every other game first).
  `features.sh <game>` steps through every feature and leaves screenshots in `$PTDLSS_OUT`.
- Options while the game runs: `key=value` lines in `<game>/reframework/ptdlss_cmd.txt`.
  Dev extras: `PathTracingDLSS_RunLua=<file>`, `PathTracingDLSS_RecordFrames=<n>` (512x288 raw frames, see
  `pops.py`, `flicker.py`, `shake.py` and `spots.py`), `PathTracingDLSS_DevGuideView=<1..16>`, `PathTracingDLSS_DevLogGui=true`,
  `PathTracingDLSS_RunLua=<file in reframework/>` (`lua/camset.lua`, `lua/typedump.lua`, `lua/fps.lua` logs the
  frame rate, `lua/rtshadows.lua`), `PathTracingDLSS_ResetScripts=true` (reloads other mods' scripts after their
  settings file was edited), and every `Graphics_*` option.
- Tests change the saved settings (REFramework saves on exit, command file values included): copy the game's
  config to `config-backup/` first and back afterwards.
- After changing a shader: `scripts/compile-shaders.sh`.
- Release build (no developer tools, what users get):
  `BUILD_DIR="$PWD/cmake-build-release" BUILD_TYPE=Release DEVELOPER_MODE=OFF scripts/build-linux.sh`.
- A frozen game: `winedbg --command "bt all" <pid>` with the game's Proton (`files/bin/wine`, WINEPREFIX set to
  its `compatdata/<appid>/pfx`) prints every thread's stack.
- Always close the game afterwards: `scripts/game.sh stop <game>`.

## RE7 texture pack
`dev/re7-texture-pack/convert.py` rebuilds a pack with old texture headers (version 10) for the current game
(version 35, streaming pairs). `test_archives.py` lets the game load a loose-file mod for a test without a mod
manager, using copy-on-write copies of the archives.
