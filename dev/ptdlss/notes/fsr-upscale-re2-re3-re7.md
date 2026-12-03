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
