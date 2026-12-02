# What was found in RE2 (re2.exe, TDB 70, image base 0x140000000) — reference for the other games

Tools in this folder (run with `python3 -I`):
- `xref.py <exe> <string|0xVA>...`  rip-relative code references to a string (ascii/utf16) or address
- `funcstart.py <exe> <0xVA>...`    start/end of the function containing an address (from .pdata)
- Ghidra headless decompile of single functions without auto-analysis:
    import once:  ghidra-analyzeHeadless <projdir> <projname> -import <exe> -noanalysis      (~3 min for 160 MB)
    decompile:    see `decomp.sh` (uses scripts/Decomp.java in ../ghidra/scripts; make your OWN project dir, a Ghidra
                  project can only be opened by one process at a time)
- `rizin -q -e scr.color=0 -e asm.bytes=true -e asm.lines=false -c "pd 40 @ 0x..." <exe>` for raw disassembly

## The engine's dormant DLSS stage (RE2/RE3/RE7 share it byte for byte)
- `via.render.RenderOutput` (camera component): UseDLSS @ +0x60 (byte), DLSSBeforePostEffect @ +0x61, DLSSQuality @ +0x64.
  TDB methods get/set_UseDLSS etc. exist. Type-db method "function" pointers are tiny accessor stubs, good for offsets.
- RenderOutput -> Scene layer sync, function 0x142852e10: `available = FUN_14284b6f0(device)`; `ro->UseDLSS &= available`;
  `Scene::setDLSS(scene, ro->UseDLSS, ro->DLSSBeforePostEffect)` (0x14285e4f0, pattern
  `88 91 68 04 00 00 44 88 81 69 04 00 00` = writes scene+0x468 / +0x469). In DLSS mode it also asks the device for
  per-quality render sizes (FUN_14284a490) and sets the scene's image quality (render scale) from them.
- 0x14284b6f0 is a dispatcher `if (g_d3d12_backend) jmp backend_fn`, and the D3D12 backend_fn is `xor al,al; ret`:
  the PC build reports DLSS as unavailable and has no NGX code at all.
- Scene layer DLSS stage, function 0x142855a20(scene, renderContext): takes pipeline states "DLSSVelocityTranslate" and
  "DLSSExposureTranslate" from `systems/shader/system.sdf`, dispatches them (velocity -> R16G16_FLOAT in render pixels,
  previous minus current, y down; exposure -> 1x1 R16_FLOAT), then records render command type 0x1D
  ("DirectXExtention", 0x50 bytes) through FUN_142a35090(context, extType=2 "DLSSEvaluateSuperSampling", desc):
    desc +0x00 u8 reset, +0x04 u32 ?, +0x08 u32 width, +0x0C u32 height (render size),
         +0x10 Texture* color in, +0x18 Texture* color out, +0x20 depth, +0x28 motion, +0x30 exposure
  Called from two places depending on scene+0x469: before post effects (output = display-size HDR buffer, post chain then
  runs at display size, "FilterSize") or after them (output = PostMainTarget).
- The mod forces the stage on by hooking Scene::setDLSS, hooks the command emitter, and runs DLSS itself at that point of
  the frame (it gets the engine's D3D12 command list by recording RenderContext::copy_texture commands and watching for
  those copies in an ID3D12GraphicsCommandList vtable hook). Render scale is set through
  via.render.RenderConfig.set_ImageQualityRate. The engine applies no camera jitter in this mode; the mod adds it to the
  SceneInfo / DepthDistortionSceneInfo / ZPrepassSceneInfo projection matrices (the three the engine's TAA jitters).
- Render layer tree (RE2): Output > Scene > [SubScene, PreZforCull, GBuffer, DeferredLighting, Solid, PrimitiveSort,
  ParticleLighting, StochasticTransparent, Transparent, PrePostEffect, PostEffect, Overlay, PrepareOutput], then
  OutputOverlay. With render scale < 1: Scene HDRTarget is render size, PostMainTarget stays display size, and the Overlay
  layer (GUI) draws onto PostMainTarget, i.e. the engine itself upscales at the end of the PostEffect layer.
- Renderer singleton pointer global: [0x149178c90]; +8 = device. Render command allocation: RenderContext::alloc(ctx, type, size).
