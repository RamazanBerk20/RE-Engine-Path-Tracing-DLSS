# RE Engine Path Tracing & DLSS

Path tracing, DLSS Super Resolution, Ray Reconstruction, Frame Generation and NVIDIA Reflex for Resident Evil 2,
Resident Evil 3, Resident Evil 4, Resident Evil 7 and Resident Evil Village.

The RE Engine ships a full path tracer inside these games that no menu turns on. This mod turns it on, adds DLSS
through NVIDIA Streamline, and fixes what breaks along the way. It is a fork of
[REFramework](https://github.com/praydog/REFramework) by [praydog](https://github.com/praydog): the hooks, the
engine SDK, the menu and the Lua scripting all come from REFramework, and everything REFramework does still works.

![Resident Evil 7, the boathouse, path traced](docs/screenshots/re7-boathouse.jpg)

| | |
|---|---|
| ![Resident Evil Village, path traced](docs/screenshots/re-village-house.jpg) | ![Resident Evil 4, path traced](docs/screenshots/re4-village.jpg) |
| ![Resident Evil 3, path traced](docs/screenshots/re3-save-room.jpg) | ![Resident Evil 2, path traced](docs/screenshots/re2-police-station.jpg) |

## Features

- **Path Tracing**: the engine's own path tracer, with 1, 2 or 4 samples per pixel and 0, 1, 2, 3 or 7
  bounces. Ray Reconstruction stays on with it. The mod patches the tracer so a lamp is counted once: without
  that, bounce rays that hit a bulb added its glow twice on top of its light, which showed up as flickering white
  dots on shiny surfaces and made rooms about 30% brighter than the game's own lighting.
- **DLSS Super Resolution**: Auto, DLAA, Quality, Balanced, Performance, Ultra Performance, with sharpness, and
  model and preset choices under Advanced.
- **DLSS Ray Reconstruction**: denoises the ray traced lighting and upscales in one step.
- **DLSS Frame Generation**: 2x to 6x, or Auto, which fills your display's refresh rate.
- **NVIDIA Reflex**: low latency mode, kept on while Frame Generation runs.
- **Game Effects**: motion blur, depth of field, bloom, lens flare, film grain, lens distortion and chromatic
  aberration, each on, off or as the game has it, with a strength slider. Where an effect cannot work with
  upscaling or path tracing, the mod draws its own (depth of field, for example).
- The game's HUD is never upscaled, jittered or smeared: upscaling runs before the game draws its HUD, and Frame
  Generation gets the picture without it.
- Every option applies immediately, without a restart.

## Requirements

- One of: Resident Evil 2, Resident Evil 3, Resident Evil 4, Resident Evil 7, Resident Evil Village (Steam, current
  version), running in DirectX 12.
- An NVIDIA RTX graphics card. Frame Generation needs an RTX 40 series card or newer; 3x and above need RTX 50.
- Linux with Proton, where all testing was done. Windows should work the same but has not been tested yet.

## Install

1. Download `RE-Engine-PT-DLSS-v<version>.zip` from [Releases](../../releases).
2. Extract everything into the game folder, so `dinput8.dll` sits next to the game's `.exe` and the `reframework`
   folder merges with any you already have. This replaces REFramework's `dinput8.dll`: do not install REFramework
   on top. Your REFramework Lua scripts keep working.
3. Linux/Proton only: add `WINEDLLOVERRIDES="dinput8=n,b" %command%` to the game's launch options in Steam.
4. Start the game, press **Insert**, and open **Path Tracing & DLSS**.

The first time Path Tracing comes on in a game, the mod patches the game's path tracing shaders in the background
(about 15 seconds; white dots can show until it finishes). The result is cached in `reframework/ptdlss`.

To uninstall, delete `dinput8.dll` and the `reframework` folder (or only `reframework/streamline`,
`reframework/dxc` and `reframework/ptdlss` if you keep other REFramework scripts).

## Known issues

- Resident Evil 4 on Linux: objects can pop in and out. This is a vkd3d-proton issue on newer NVIDIA drivers,
  fixed in Proton builds from late November 2026.
- Resident Evil Village keeps the engine's tracer as it is: it does not count lamps twice, and no white dots were
  found there. Please open an issue with a save or a screenshot if you see them.

## Building

The mod is built with MSVC. On Linux, with [msvc-wine](https://github.com/mstorsjo/msvc-wine) in `/opt/msvc`:

```bash
scripts/fetch-streamline.sh
BUILD_DIR="$PWD/cmake-build-release" BUILD_TYPE=Release DEVELOPER_MODE=OFF scripts/build-linux.sh
```

The DLL is `cmake-build-release/bin/REFramework/dinput8.dll`. `scripts/game.sh deploy <game>` copies it, the
Streamline DLLs and the shader compiler into a game folder. Notes on how the mod works are in `dev/ptdlss`.

## Credits

- [praydog](https://github.com/praydog) for [REFramework](https://github.com/praydog/REFramework), which this mod is
  built on, and its contributors ([cursey](https://github.com/cursey) and
  [many others](https://github.com/praydog/REFramework/graphs/contributors)).
- JoHien's Graphics Enhancement scripts (Nexus Mods), the reference for which engine settings exist.
- NVIDIA for Streamline, DLSS and Reflex; Microsoft for the DirectX Shader Compiler.

## License

MIT, as REFramework (see `LICENSE`). The NVIDIA and Microsoft files in the release are under their own licenses,
listed in `THIRD_PARTY_NOTICES.md`. Not affiliated with Capcom or NVIDIA.
