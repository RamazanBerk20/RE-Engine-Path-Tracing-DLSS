# Where the work stands (2026-12-02, stopped for a shutdown)

## Done and seen working in the running game
- DLSS Super Resolution: RE2, RE3, RE7, RE Village, RE4 (all quality modes, live switching).
- Sharpness (own pass after DLSS): RE2.
- Frame Generation 2x/4x/Auto and Reflex: RE2, RE Village. The GUI-less image is tagged, so the GUI stays out of
  the interpolation (checked with the REFramework menu over a moving scene in RE2).
- Path Tracing (pure, raster shadows off, samples and bounces): RE Village, RE2 (also starting the game with it on).
- Ray Reconstruction: RE Village and RE2, with and without path tracing.

## Written and compiling, NOT yet run in a game
- The final menu (`on_draw_ui`), the Model option (CNN / Transformer), `ptdlss/GameSettings` (Game Effects
  combos; interlaced/checkerboard, game anti-aliasing and FSR switched off while DLSS runs).
  First thing to check: RE2 with DLSS on and the game's anti-aliasing forced to NONE still looks right, and each
  Game Effects combo really changes the effect (the games may re-apply their own values from scripts).

## Not started
- Frame Generation on RE3, RE7, RE4. Path Tracing and Ray Reconstruction on RE3, RE7, RE4 (check the G-buffer
  decode there with `PathTracingDLSS_DevGuideView=14` and `16`: no red, right halves of round objects red).
- Motion blur and depth of field with DLSS on: look at them in each game. In RE Village they run before the
  upscale. Write own versions only where they turn out broken.
- Ultrawide / 16:10: RE2 inventory background not reaching the edges, RE Village menu mouse offset
  (`src/mods/Graphics.cpp`: `do_ultrawide_fix`, `fix_ui_element`).
- RE4 boot delay with many saves: analysis in `notes/re4boot/`. Plan: cache the modular exponentiation
  (`143b167d0`, pattern in the notes) after measuring that it dominates. Never touch the save files.
- RE4 pop-in and shadow flicker: analysis in `notes/re4pop/`. Plan: keep streaming texture expiration off
  (`StreamingManager.setExpirationEnable(false)` every frame), then test the shadow candidates one at a time.
- Final pass over all five games, HUD checks, credits for JoHien in the menu's About text, install notes.

## Testing
- `dev/ptdlss/test/re2_ingame.sh`, `re8_ingame.sh`: deploy, start, continue the last save. They close every other
  game first. Close the game when a test is done: `scripts/game.sh stop <game>`.
- Options while the game runs: write `key=value` lines to `<game>/reframework/ptdlss_cmd.txt`.
- `dev/ptdlss/lua/`: dump scripts, run with `PathTracingDLSS_RunLua=<file>` after copying into `<game>/reframework/`.
- After changing a shader: `scripts/compile-shaders.sh`.
