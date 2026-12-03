# FSR 1 upscale hook points in RE2, RE3, RE7 (TDB 70) compared with RE Village

Static analysis only (rizin + Ghidra headless on the raw exes, 2026-12-03). Nothing was run in a game.
[read] = seen in disassembly/decompilation at the given VA. [inferred] = concluded, not proven.
All VAs use image base 0x140000000. File offset = VA - 0x140000c00 for .text in all four exes.

## Summary

- `Upscale` exists in all three and is **byte-for-byte the same function** in RE2, RE3 and RE7 (instruction
  streams identical apart from absolute addresses; the 210 scene-field accesses in the decompilation are the same
  sequence). Same signature as RE Village: `bool Upscale(Scene*, RenderContext*, bool beforeToneMapping, uint32 hdrIndex)`.
- One common start pattern, unique in each exe.
- Offsets differ from RE Village but are identical across RE2/RE3/RE7: HDR pair **0xD0**, render rect **0x1718**,
  and there is **no** equivalent of 0x190.
- **Structural break**: these builds have no "upscale before tone mapping" path. FSR always runs *after* tone mapping
  and always writes to PostMainUAV (scene+0x168). The PostEffect layer calls `Upscale` only twice (RE Village: three
  times); the missing call is exactly RE Village's `Upscale(scene, ctx, true, idx)` before the tone mapping pass.

## 1. The function

| Game | VA | File offset |
|---|---|---|
| re2.exe | 0x14285b710 | 0x285ab10 |
| re3.exe | 0x142caf590 | 0x2cae990 |
| re7.exe | 0x142cfee20 | 0x2cfe220 |
| re8.exe (reference) | 0x1449b0810 | 0x49afc10 |

Found via xrefs to the strings `CheckerboardRenderingFastWithIDBuffer`, `CopyDepthScaler`, `CASScaling` (RE Village's
`Upscale` references them, re8 0x1449b09dd / 0x1449b1c0c / 0x1449b1c17) and the .pdata entry enclosing them [read].
In RE2/3/7 the function additionally references `FSR_HDR10_FP16`, `RCAS_FP16`, `InputTexture`, `OutputTexture`:
FSR EASU and RCAS are **inlined** in it, whereas RE Village calls helpers 0x1449ac940 (EASU) and 0x1449acbb0 (RCAS)
[read]. Not a problem for a hook on `Upscale` itself.

Pattern (matches exactly once in re2.exe, re3.exe, re7.exe; 0 times in re8.exe; verified by raw-file search):

```
40 55 56 57 41 54 41 55 41 57 48 8D AC 24 ? ? ? ? 48 81 EC ? ? 00 00 0F 29 BC 24 ? ? 00 00 48 8B 05 ? ? ? ? 48 33 C4 48 89 45 ? 80 B9 ? ? 00 00 00 41 0F B6 F0 45 8B F9 4C 8B E2 44 89 7C 24 34 4C 8B E9
```

Parameters [read, re2 prologue]: `0x14285b746 movzx esi, r8b` (bool beforeToneMapping), `0x14285b74a mov r15d, r9d`
(uint32 hdrIndex, later used as `[r13+r15*8+0x2c8]`), `0x14285b74d mov r12, rdx` (RenderContext),
`0x14285b755 mov r13, rcx` (Scene). Return value: `al`, e.g. `0x14285d397 movzx eax, bl ... 0x14285d3ce ret`,
`0x14285b7c9 xor al, al`. Same as RE Village. Ghidra prints `void`; the asm shows the bool return.

Callers (call rel32 search) [read]:

| Game | Call A (checkerboard path) | Call C (after tone mapping, beforeToneMapping = 0) | Caller function |
|---|---|---|---|
| re2 | 0x14287a52e | 0x14287a9c8 | 0x142879b10 |
| re3 | 0x142cce3ae | 0x142cce848 | 0x142ccd990 |
| re7 | 0x142d1dd9e | 0x142d1e238 | 0x142d1d380 |
| re8 | 0x1449ccd85 | 0x1449cd287 (plus call B 0x1449ccdee) | 0x1449cc390 |

The caller functions are also instruction-identical across RE2/RE3/RE7 [read].

## 2. Scene offsets

| Meaning | RE Village | RE2 / RE3 / RE7 | Proof |
|---|---|---|---|
| HDR target pair `TargetState*[2]` | 0xC8 | **0xD0** | see below |
| SRVs of that pair (`InputTexture`/`SrcImage` of the upscale) | 0x288 | 0x2C8 | re2 0x14285ce1a `mov rbx, [r13+r15*8+0x2c8]` -> "InputTexture" |
| Early upscale output UAV | 0x190 | **does not exist** | no `+0x190`/`+0x188` access anywhere in the RE2 function [read] |
| Final output UAV (PostMainUAV) | 0x160 | 0x168 | below |
| Render-size rect (l, t, r, b floats) | 0x1428 | **0x1718** | below |
| Display rect | 0x1448 | 0x1738 | below |
| FSR on (gates EASU) | 0x1500 (int), 0x168 != 0 | 0x17F0 (int), 0x170 != 0 | re2 0x14285ccec `cmp dword [r13+0x17f0], 0`, 0x14285ccfa `cmp qword [r13+0x170], 0` |
| Checkerboard on / flags | 0x13F1 / 0x1464 | 0x16E1 / 0x1754 | re2 0x14285b73f, 0x14285b762 |
| Image quality scale | 0x1420, 0x141C | 0x1710, 0x170C | re2 0x14285b776, 0x14285b7b1 |
| Dormant DLSS flags | (none) | 0x468, 0x469 | re2 0x14285b8a5, 0x14285b8e0 |

All three games identical [read]: the functions are instruction-identical, and spot checks at the same relative
offsets in re3/re7 show the same operands.

HDR pair, in the PostEffect caller (rsi = scene, the same register passed as rcx to `Upscale`) [read]:
- re2 0x14287a772 `mov rdx, qword [rsi+rax*8+0xd0]` then `call 0x142a36020` (set render target; rax = `(hdrIndex-1)&1`)
- re2 0x14287a9fa `mov rdx, qword [rsi+0xd0]` + 0x14287aa1b `mov rbx, qword [rsi+0x2d0]` (copy back after call C returns false and idx != 0)
- re3 0x142cce5f2 / 0x142cce87a / 0x142cce89b, re7 0x142d1dfe2 / 0x142d1e26a / 0x142d1e28b: same instructions
- RE Village counterparts: re8 0x1449cd062 `mov rdx, [rsi+rax*8+0xc8]`, 0x1449cd2b9 `[rsi+0xc8]`, 0x1449cd2da `[rsi+0x290]`

PostMainUAV: re2 0x14285c522 `mov rbx, [r13+0x168]` bound under the name "PostMainUAV" (string 0x1459a4dd0); RE Village
0x1449b1573 `mov rbx, [r13+0x160]` -> "PostMainUAV". The FSR output in RE2/3/7: RCAS 0x14285cfed and CAS 0x14285d18a both
`mov rbx, [r13+0x168]` -> "OutputImage". re3 0x142cb03a2, re7 0x142cffc32 `mov rbx, [r13+0x168]`.

Render rect: the small "upscale ratio" function right after the scale getter computes render size / display size.
- re8 0x1449ad200: `0x1449ad224 subss xmm2, [rcx+0x1428]` (0x1430-0x1428) / (0x1450-0x1448)
- re2 0x142856b00: `0x142856b3d subss xmm2, [rcx+0x1718]` (0x1720-0x1718) / (0x1740-0x1738), gated on `[rcx+0x468]` or `[rcx+0x17f0]`
- re3 0x142caa9bd, re7 0x142cfa24d: `subss xmm2, dword [rcx+0x1718]`. Function bytes identical in all three.
Pattern for that function (1 match each): `80 B9 68 04 00 00 00 75 ? 83 B9 F0 17 00 00 00 75 ? F2 0F 10 05 ? ? ? ? 48 8B C2 F2 0F 11 02 C3 F3 0F 10 91 20 17 00 00`.

## 3. When it returns false, and who passes what

Return logic is the same as RE Village [read, re2 VAs; re8 in brackets]:
- false at once when the scale is 1.0 (`[scene+0x1710] == 1.0` and the FSR scale (or `[scene+0x170c]` when the config's
  upscale type is 0) == 1.0) and checkerboard is not active: 0x14285b7c9 `xor al, al` [re8 0x1449b08c8].
- false when the `systems/shader/system.sdf` resource at scene+0x1780 is not loaded: 0x14285b89f [re8 0x1449b099d].
- false when a pipeline lookup fails: 0x14285cc1d -> 0x14285d380 `xor bl, bl`.
- false in the `CopyDepthScaler` case (checkerboard, scale 1.0) when hdrIndex != 0: 0x14285d376 `cmp r15d, 0` / `jnz` -> `xor bl, bl` [re8 0x1449b214b].
- otherwise true, including FSR (0x14285d07c `mov bl, 1` after the RCAS dispatch), CAS scaling, and the plain
  `CopyImageWithDepth` pass.
- **RE2/3/7 only**: if `[scene+0x468]` (dormant DLSS on) it calls the DLSS stage 0x142855a20 (or, with `[scene+0x469]`,
  copies scene+0x140 -> scene+0x298 via 0x142a33e60) and returns true (0x14285b93c / 0x14285b92a `mov al, 1`), skipping FSR.
  The port must keep `setDLSS` off.

Callers [read]:
- Call A (re2 0x14287a52e) is gated by config flag bit 9 (`0x14287a40c bt eax, 9`), `[scene+0x16e1]` (checkerboard),
  `[scene+0x1758] == 0` and `!0x14284b100(config)`. It passes beforeToneMapping = 1 when post effects are off, or when
  the tone mapping component is on, three other post components are off and the scale is 1.0. If it runs, call C is
  skipped. RE Village call A has the same gating. [inferred] It only matters with checkerboard rendering, not with FSR.
- Call C (re2 0x14287a9c8) always passes `xor r8d, r8d` (beforeToneMapping = 0), after the tone mapping component's draw
  (0x1429fd550 / 0x1429e2450) and three further post components (0x1429f7450, 0x1429f7d10, 0x1429ffdb0).
- RE Village call B (re8 0x1449ccdee, beforeToneMapping = 1) is gated on the tone mapping component being enabled and
  `RenderConfig upscale type != 0` (0x1449ccdd5 `cmp dword [rax+0x10], 0`), and sets the "upscaled" flag so call C is
  skipped. **RE2/3/7 have no such call**.

**Answer: with the game's FSR option on, RE2/RE3/RE7 do NOT upscale before tone mapping.** The engine's FSR runs in
call C, after tone mapping, at render size, reading the HDR-pair SRV `[scene+0x2c8+idx*8]` and writing PostMainUAV
(scene+0x168) [read]. [inferred] At that point the HDR pair holds the tone-mapped image (and the output of the three
post components that follow), so a DLSS put in this hook gets tone-mapped color, not scene-linear HDR.

## 4. What breaks a straight port of Re8Stage.cpp

1. Start pattern: use the pattern above.
2. `HDR_TARGETS` 0xC8 -> 0xD0; `SIZE_RECT` 0x1428 -> 0x1718.
3. `EARLY_UPSCALE_UAV` (0x190) has no equivalent, and `before_tone_mapping` is never true when FSR runs. The
   `else if (before_tone_mapping)` branch is dead; the output is always PostMainTarget. The output texture is fine
   as written (`get_target_state("PostMainTarget")`, `[scene+0x168]` is its UAV) [inferred that the name resolves the same].
4. The input color is post tone mapping (see 3). Lens distortion / chromatic aberration / film grain etc. in RE Village
   ran after the upscale at display size; here the tone mapping pass and the following post components run before it,
   at render size, so they sit in the DLSS input [inferred]. To feed DLSS pre-tone-mapping HDR the hook would have to
   move (for example to the tone mapping component draw at re2 0x1429fd550) and the engine's tone mapping would then
   have to run at display size, which these builds have no code path for [inferred].
5. The `[scene+0x468]` DLSS branch inside `Upscale` must stay off, or FSR never runs (if the mod's dormant-DLSS
   stage turns it on via `Scene::setDLSS`, the two stages cannot be active together) [read for the branch, inferred for the interaction].
6. Parameters, return value and the number of parameters are the same; the function is not inlined into its callers
   (two real call sites each).

## 5. Scale function

Same layout in all four [read]: `test ecx,ecx; jz; sub ecx,1; jz; sub ecx,1; jz; sub ecx,1; jz; cmp ecx,1; jnz`.

| upscaleType | scale |
|---|---|
| 0 | 1.0 |
| 1 | 0.7692308 (1/1.3) |
| 2 | 0.6666667 (1/1.5) |
| 3 | 0.5882353 (1/1.7) |
| 4 | 0.5 |
| other | 1.0 |

VAs: re2 0x142854200, re3 0x142ca8080, re7 0x142cf7910, re8 0x1449aaa40. The constants were read from .rdata in each exe.

## Not checked

- What the three post components between tone mapping and call C are (type hashes only; RE Village's equivalents
  are in the same position).
- Whether `get_target_state("PostMainTarget")` returns the target whose UAV is scene+0x168 in these builds.
- Behaviour at runtime (no game was started).

# Dormant DLSS stage: why the scaled path loses exposure and vignette (RE2 walk-through)

Static analysis, 2026-12-03, same tools. RE2 VAs. [read] / [inferred] as above.

## Short answer

The exposure/tone-mapping/kerare pass is **not skipped**. It runs, but its result is thrown away. With
scene+0x468 set and render size != display size, the post chain's final image ends up in the HDR pair at
`[hdrIndex]`. `Upscale` (0x14285b710, called after the post chain) then copies the **fixed** element 0 of the
pair (`scene+0x298`) to the display-size PostMain texture (`scene+0x140`) and ignores hdrIndex. When the post chain
made an odd number of ping-pong flips (the tone mapping draw is one flip), element 0 still holds the pass input,
i.e. the DLSS output before exposure, tone curve and vignette.

The in-place case works because at scale 1.0 `Upscale` returns false before it reaches the DLSS branch. The
PostEffect layer then does its own copy-back of `[hdrIndex]` into element 0 (re2 0x14287a9fa / 0x14287aa1b).

## Correction to the FSR section above

0x1429fd550 is the **LDRPostProcess** draw, not the ToneMapping draw. The component types were resolved from
their reflection registration blocks:
- `_DAT_1495d98c0` = via.render.ToneMapping
- `_DAT_1495d9940` = via.render.LDRPostProcess
- `_DAT_1495d98d8` = via.render.DepthOfField

## 1. The pass that applies exposure and kerare [read unless marked]

The ToneMapping component (TM) keeps its implementation at `component+0x30` ("impl" below).

**Property → impl field** (getters and setters found from the TM property registration, block 0x1439f4e66–0x143a0b813):

| Property | impl field | Notes |
|---|---|---|
| EV | +0x180 | stored as `pow(2, -EV)` (setter 0x1429e3fa0: `powf(2.0, -EV)`) |
| TonemapRange | +0x184 | |
| PreTonemapRange | +0x18C | |
| AutoExposure (enum) | +0x210 | `UseAutoExposure` = (+0x210 == 0) (getter 0x1429e2400) |
| ReferenceLuminance | +0x214 | |
| AutoExposureMaxEV / AutoExposureMinEV | +0x1D4 / +0x1D8 | |
| MaxWhitePoint / MinWhitePoint | +0x1CC / +0x1D0 | |
| Contrast, LinearSectionBegin, LinearSectionLength | +0x1E4, +0x1E8, +0x1EC | |
| SDRToe / HDRToe | +0x1F0 / +0x1F4 | |
| KerareBeginAngle | +0x1F8 | setter 0x1429e41a0 also stores `cos(angle * (1/180) * pi)` at +0x204 |
| KerareEndAngle | +0x1FC | setter 0x1429e41f0 also stores `cos(angle * pi/180)` at +0x208 |
| VignettingBrightness | +0x200 | setter 0x1429e4680 |
| Vignetting (mode) | +0x20C | |
| TemporalAA (mode) | +0x21C | |

The angle and brightness setters set the dirty flag impl+0x160.

**PostEffect layer function** (0x142879b10), in order:
1. Early resolve 0x14285d3d0 (call 0x142879cae). With +0x468 and +0x469 set it calls the DLSS stage 0x142855a20,
   which writes `scene+0x298` (HDR pair element 0) (0x14285d428 / 0x14285d43b).
2. TM pre-pass `0x1429e2800 -> 0x1429e28b0(impl, ctx, &hdrIndex)`, CPU constants and the auto exposure:
   - Per-frame cbuffer at `[0x149178c48]+0xe58`: `[0..1] = impl+0x180, +0x184`; `[2..3]` = impl+0x188 / max;
     `[4]` = impl+0x190 (1 when auto exposure is off); `[6]` = blend; `[8]` = impl+0x1A0.
   - "TonemapParam" cbuffer `impl+0xB8`: Contrast, LinearSection, Toe and derived curve terms (in 0x1429e28b0).
   - Auto exposure cbuffer `impl+0xB0` (only when +0x210 == 0): `[0] = 1/whitePt`, `[1] = log(2)*k / log(...)`,
     `[2] = whitePt`, `[3]`, `[4..6] = impl+0x22C, +0x230, +0x228`, `[8..9] = min/max EV`.
   - "CameraKerare" cbuffer `impl+0xA8` (only when impl+0x160 is set; see 3).
   - Histogram / auto exposure compute in 0x1429e34d0: buffers "MultiZoneMetering", "HistogramUav/Srv" (impl+0x30/0x28),
     "WhitePtUav" (impl+0x40), cbuffer "HitogramAdjustment" (impl+0xB0); pipelines impl+0xF0/0xF8, then 0x100/0x108.
   - TAA is skipped because `setDLSS` (0x14285e4f0) forces TM.TemporalAA = 5 (old value saved at scene+0x474),
     and mode 5 gives `cStack_188 = 0` at 0x1429e28b0.
3. The draw that applies exposure, tone curve and vignette:
   - **ToneMapping draw** 0x1429e2450 → 0x1429e24d0(impl, ctx, &hdrIndex, rect), when LDRPostProcess is not active.
     It binds "HDRImage" = `scene+0x2C8[idx]`, flips `idx = (idx-1)&1`, renders to `scene+0xD0[idx]`.
     It binds "CameraKerare" = impl+0xA8, "HDRMapping" = `[0x149178cb0]+0x10`, "TonemapParam" = impl+0xB8.
   - Pipeline by vignette mode: modes 0/1 use impl+0x118 / 0x138 ("PostTonemapC4L…", C4L presumably cos^4 law
     [inferred]); mode 2 uses impl+0x110 / 0x130 ("PostTonemap…"). Pipeline names were read from 0x1429e46e0.
   - **LDRPostProcess draw** 0x1429fd550, when LDRPostProcess is active: binds the same three TM resources through
     0x1429e43a0, uses "LDRPostProcessWithTonemap[C4L][3Section][_HDRDisplay]" (pipeline selected by the vignette
     mode via 0x1429e23c0), reads `scene+0x2C8[idx]`, flips idx, writes `scene+0xD0[idx]`.
4. Further LDR components (Bleeding, Echo, RetroFilm, …) may flip idx again [inferred from their position in the
   caller; their draw functions were not read].
5. Call C: `Upscale(scene, ctx, 0, idx)` at 0x14287a9c8.

## 2. Why the result is lost when scaled, and the fix

`Upscale` 0x14285b710 [read]:
- 0x14285b776–0x14285b7cb: scale == 1.0 (and no checkerboard) → `xor al, al`, return **false** before any DLSS code.
  This is the in-place case. The caller's false branch copies `[idx]` back into element 0 (`[rsi+0xd0]`,
  `[rsi+0x2d0]`), so the post-chain result survives.
- 0x14285b8a5 `cmp byte [r13+0x468], 0` → DLSS branch, reached only when the scale != 1.0:
  - +0x469 set: 0x14285b8ff `mov r8, [r13+0x298]`, 0x14285b906 `mov rdx, [r13+0x140]`, `call 0x142a33e60`
    (copy, destination = rdx, source = r8 [inferred from the other calls of 0x142a33e60, e.g. "history =
    current" at the end of 0x1429e28b0]), then `mov al, 1`. **hdrIndex (r15d) is not used.**
  - +0x469 clear: `call 0x142855a20`, the DLSS stage itself, with color = `scene+0x218` (render-size scene color)
    and output = `scene+0x140`. The post chain's result is not used at all. This explains why +0x469 = 0 behaves
    the same.
- Upscale returns true, so the caller skips its copy-back (`if (!Upscale(...) && idx != 0)`, 0x14287a9c8 ff.).
- `scene+0x140` is a display-size R11G11B10_FLOAT texture (format 0x1A) created at 0x14285aa7b–0x14285ab35.
  Its views are 0x150, 0x160, and 0x168 (= PostMainUAV) [read]. [inferred] It is the PostMain texture that the GUI
  layer draws onto.
- 0x142a33e60 stores the two texture pointers into the recorded copy command at record time (`cmd+0x10 = r8`,
  `cmd+0x18 = rdx`) [read].

There is no scene flag that makes the engine copy `[idx]`; the code has no such branch [read].

**Fix (what to set from outside)** [inferred]: hook `Upscale` (pattern from the FSR section above). When
`scene[0x468] && scene[0x469] && (hdrIndex & 1)`, swap the qwords at `scene+0x298` and `scene+0x2A0` before calling
the original, and swap them back right after. In that branch the only thing using 0x298 is the copy, whose command
captures the pointer at record time. The DLSS stage call is unaffected (it ran earlier, in 0x14285d3d0).

Alternatives:
- Record the same copy yourself from `scene+0x298 + (hdrIndex&1)*8` to `scene+0x140` and return true.
- Return false and let the caller copy back. This would leave PostMain unfilled [inferred], so it is not recommended.

Keep +0x469 = 1. With 0 the post chain is bypassed by design of that path.

## 3. If you still want to reproduce it in a shader

The per-pixel formulas are in the shader binaries (pak), not in the exe; this analysis cannot give them. CPU side [read]:
- **Exposure:** impl+0x180 = `pow(2, -EV)` → cbuffer `[0x149178c48]+0xe58` element 0. With auto exposure (+0x210 == 0)
  the GPU-side histogram result (impl+0x40 "WhitePtUav") is combined in the shader. The DLSSExposureTranslate value
  (`scene+0x460` UAV / `scene+0x458`) is derived from the same data. [inferred] The leftover ~1.6x is the tone curve
  (TonemapParam: Contrast/LinearSection/Toe/WhitePoint) and TonemapRange, not exposure.
- **Kerare** (CameraKerare cbuffer, filled in 0x1429e28b0 when impl+0x160 is dirty):
  - `cb[0] = (Vignetting == 1) ? 1 / (cos(End°) - cos(Begin°)) : 0`
  - `cb[1] = (Vignetting == 1) ? -cos(Begin°) / (cos(End°) - cos(Begin°)) : 0`
  - `cb[2] = VignettingBrightness`
  - [inferred] The shader computes `t = saturate(cosθ * cb[0] + cb[1])`, θ being the per-pixel angle to the view
    axis (from the projection/FOV), and blends toward VignettingBrightness, with an extra cos^4 term in the "C4L"
    pipelines. Not verified.

## 4. What else the scaled path loses

Everything after the last write into element 0 of the HDR pair. Usually that is the final ToneMapping or
LDRPostProcess pass (tone curve, exposure, vignette, LUT/color correction) and any LDR effect after it.
- [inferred] The loss depends on flip parity: with an even number of flips after the DLSS output the image would be
  correct, so toggling LDR effects can change the symptom.
- Effects drawn into PostMain or later (GUI) are not affected.

## RE3 / RE7

Same code [read]:
- `Upscale` and the PostEffect caller are instruction-identical (see above). The DLSS copy is at re3 0x142caf77f /
  0x142caf786 and re7 0x142cff00f / 0x142cff016 (`[r13+0x298]`, `[r13+0x140]`).
- `setDLSS` matches the same 64-byte pattern: re3 0x142cb2370, re7 0x142d01c00.
- The KerareBeginAngle setter (same bytes, field +0x1F8/+0x204): re3 0x142e37e50, re7 0x142e87a40.
- The TM draw functions were not compared byte by byte in RE3/RE7.
