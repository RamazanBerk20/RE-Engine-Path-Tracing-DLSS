# RE Engine Path Tracing & DLSS

A fork of [praydog/REFramework](https://github.com/praydog/REFramework) that adds path tracing, DLSS Super
Resolution, Ray Reconstruction, Frame Generation and Reflex to RE7, RE2 (2019), RE3 (2020), RE Village and
RE4 (2023). Resident Evil Requiem already ships these and is out of scope.

## Working defaults

- UI work: load the `minimalist-ui` skill and follow it; it wins over other design skills unless told otherwise.
  The mod's own menu is ImGui inside REFramework, where this means: few controls per section, plain labels,
  everything advanced behind an "Advanced" node.
- Delegation: load and follow the `fable-orchestration` skill before spawning sub-agents, and pass an explicit
  `model:` on every spawn.

## Repository

- `upstream` remote is praydog/REFramework (`master`, plus `pd-upscaler` which was merged in as the upscaling
  base). `origin` is the private fork; work happens on `main`.
- `AGENTS.md` and `tests/TESTING.md` are upstream's contribution rules for bug-fix PRs to REFramework. They
  are worth following for anything sent upstream; they are not the rules for this fork's feature work.
- One DLL (`dinput8.dll`) serves every game. Never branch on compile-time game macros; use
  `sdk::GameIdentity::get()` at runtime.

## Where things are

- `src/mods/PathTracingDLSS.{hpp,cpp}`: the mod. All user settings live under the single
  "Path Tracing & DLSS" header of the REFramework menu; nothing of ours goes in another menu.
- `src/mods/ptdlss/`: its building blocks (command list hook, Streamline wrapper, post effects).
- `shared/sdk/Renderer.{hpp,cpp}`: engine render layers, targets and render commands.
- `scripts/build-linux.sh`: build with MSVC under Wine. `scripts/game.sh`: deploy, run, stop, read the log.

## Rules of the mod

- Features do not depend on each other unless NVIDIA requires it (Frame Generation needs Reflex). One exception,
  by the owner's choice: Path Tracing forces Ray Reconstruction on, because it is too noisy to look at without.
- The HUD is never upscaled, jittered or ghosted: upscaling runs on the scene before the engine draws its GUI,
  and Frame Generation gets the HUD-less image.
- Mod settings override the game's own settings. A game effect that cannot work with upscaling or path
  tracing is turned off and replaced by the mod's own version under the mod's header.
- Every option applies immediately, without a restart.
- Credit: JoHien's "Graphics Enhancement" scripts (Nexus) are the reference for which engine settings exist.

## Testing

Games are installed in `~/.local/share/Steam/steamapps/common` and run through Proton (proton-cachyos).
A change is done when it was seen working in the running game, on every game it touches: check
`re2_framework_log.txt` in the game folder and a screenshot. Developer builds read
`reframework/ptdlss_cmd.txt` (same `key=value` format as `re2_fw_config.txt`) while the game runs, so
options can be changed without the menu.
