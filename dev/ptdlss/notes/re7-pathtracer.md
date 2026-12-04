# RE7's path tracer in the command stream (2026-12-04)

From `PathTracingDLSS_TraceCommands=60` (dev build, `CmdListHook::trace`) in the boathouse, 1280x800 render,
Path Tracing on against the game's hybrid ray tracing (mode 6) and PathSpaceFilter (mode 3).

- No `DispatchRays` and no PIX event names: rays are traced inline (RayQuery) in compute shaders, passes are unnamed.
- Pure path tracing (mode 2) is ONE compute dispatch per frame, 160x200 groups (8x4 threads, the whole render size).
  It is the only pipeline state that runs only in this mode. It writes the scene's HDR colour target directly
  (1280x800 R11G11B10_FLOAT, RENDER_TARGET -> UNORDERED_ACCESS around the dispatch), reads the G-buffer, and updates
  a 32x80x32 R32_UINT 3D texture. There is no separate diffuse or specular buffer and no denoising pass after it:
  what Ray Reconstruction gets is the tracer's raw output (plus transparents and fog drawn afterwards). That is why
  `FilterResult`, `UseNewDenoiser` and `RayTracingResRatio` change nothing in this mode.
- Before it on the same list: sky/atmosphere look-up tables (128x128, 256x256), small light dispatches, 32x32 passes.
- PathSpaceFilter (mode 3) replaces it with several passes: a 160x200 trace, 160x100 passes, two 16384x1 passes
  (a world-space hash grid of surfels, `SurfelSize`) and indirect draws. Later bounces read that radiance cache.
- RE2/RE3/RE7 motion vectors are in render pixels (NativeStage `motion_scale` 1); RE Village and RE4 use clip
  space. A shader reading the motion texture must use the scale DLSS gets (`mvecScale`).

## Patching the tracer (2026-12-04)

- Pipelines: RE7 loads its ~1250 compute pipelines from an `ID3D12PipelineLibrary` (`LoadComputePipeline`), a few
  through `CreateComputePipelineState`. `ptdlss/ShaderSwap.cpp` hooks both (dev builds also dump) on the game's own device
  vtable, before Streamline wraps the device, dumps each shader to `reframework/shaders/<fnv64>.dxil` and logs
  `pipeline <ptr> compute shader <id>`. Match the pointer with `PathTracingDLSS_TraceCommands`.
- RE7's pure path tracer with 2 samples and 2 bounces is `a5c35aa039947a36` (43180 bytes, SM 6.x DXIL, inline
  RayQuery, NumThreads 8,4,1). Sample count and bounce count are compile-time: every Spp/Bounce choice is its own
  shader. Reflection survives: cbuffers `RayTraceSettings` (only `RT_IBLBoost` is read; the other fields stay 0 in
  this mode, the ERT properties do not reach them), `SceneInfo`, `EnvironmentInfo` (cb2), `LightInfo`; Sobol /
  scramble / rank tables, bindless materials, BVH, `Result` (u0) which the tracer ADDS its average to.
- Round trip: `dxc -dumpbin` (Windows SDK 10.0.26100, under Wine) -> edit -> `dev/ptdlss/tools/dxilasm.cpp`
  (IDxcAssembler + IDxcValidator, signs) -> `reframework/shaders/replace/<id>.dxil`. Unmodified it renders and
  measures the same as the original. New IR values must be named (`%ptdlss_x`); unnamed ones are numbered.
- Structure: sample loop `%208` (2 iterations, sum `%205..%207`, `* 0.5`); per sample, light before the bounce loop
  P = `%1246..%1248` (direct at the first surface), bounce loop `%1252` (throughput `%1264..`, path light
  `%1267..` -> `%3618..%3620` = Q, bounces left `%1270` starting at 2).
- Channel for a value from the mod: `via.render.Renderer::setUserGlobalParamSlot(31, Float4)` reaches
  `EnvironmentInfo.userGlobalParams[31]` (cb2 row 35); all 32 slots are 0 in RE7 (`lua/ugp.lua`).
- Result: clamping each sample's P + Q (luminance, scene units, the HDR image is not pre-exposed) at 100 or 10
  takes 16% of the light and leaves the dots; at 1 the dots go with 36% of the light. The dots are ordinary
  glossy samples of the bulb (half of them direct light), not outliers: a clamp anywhere cannot separate them from
  the highlight. A fix would be better light sampling on glossy surfaces (MIS) inside this shader.

## The shipped fix: patching the tracer at run time (2026-12-04)

- `ShaderSwap` remembers every compute pipeline whose shader uses ray queries (SFI0 flag). The first time the mod's
  Path Tracing comes on, a background thread runs each through `ShaderPatch::patch` (redistributable dxc in
  `reframework/dxc`: disassemble, rule, assemble, validate/sign), builds the patched pipeline, and
  `CmdListHook`'s `SetPipelineState` swaps it in while Path Tracing is on. Cache: `reframework/ptdlss/shaders<N>/`
  `<fnv64>.dxil` or `.none`; N is `RULE_VERSION`, bump it whenever the rule changes.
- The rule (`drop_bounce_emission`, Python twin `tools/emission_rule.py`): the emission at a bounce hit is a phi that
  is 0 on its first edge. Shape A (RE7, RE2, RE3): three `fmul %emission, %throughput` in a row, each product used
  at least twice (added to the path sum and again; with 1 bounce the second use is a phi) -> emission 0. Shape B
  (RE4, newer compiler): the two adds are folded into `fmul %emission, 2.0` then `fmul .., %throughput`, three times
  -> the 2.0 becomes 0. Exactly one A site or exactly three B sites, else the shader is left alone.
- Tracers (pure path tracing, 2 samples / 2 bounces): RE7 `a5c35aa039947a36`, RE2 and RE3 `bd84c63d35648ae4`
  (same shader), RE4 `3c99a384da7f1c3a`, RE Village `82333b79177771f6`. Every sample/bounce choice is its own
  shader; with 0 bounces there is nothing to patch. Dev log `[ShaderSwap] path tracing runs <id>` names the one in
  use (first time each runs while Path Tracing is on). Counts: RE7 97 patched / 15 not, RE2 97/15, RE3 97/37,
  RE4 106/30. Other ray tracing shaders also match, harmlessly: only the tracer runs while the mod's PT is on.
- RE Village's tracer (2021) adds `emission * throughput` once, straight into the path sum (`%2210..%2212` ->
  `%2213..`): no double count, no match. Zeroing it by hand changed the light by 1-5% and showed no dots in Mia's
  house; it is not patched.
- Finding a game's tracer: `PathTracingDLSS_TraceCommands=40` and look for the dispatch the size of the render in
  8x4 groups (RE Village 1706x960 -> 214x240), then its pipeline in the `ShaderSwap` log lines.
