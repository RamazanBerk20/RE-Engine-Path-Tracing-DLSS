#pragma once

#include <d3d12.h>

namespace ptdlss::shader_swap {
// Hooks pipeline creation on the game's device (its own vtable, under Streamline's proxy) and remembers the game's
// ray tracing compute pipelines. Once the mod's path tracing is switched on, they are patched in the background
// (ShaderPatch.hpp: the white dots) and, while path tracing runs, the patched pipelines are bound in their place
// (substitute, called by CmdListHook); the game's own ray tracing keeps its shaders. Developer builds also write
// every compute shader to reframework/shaders/<id>.dxil and build pipelines from reframework/shaders/replace/<id>.dxil.
void install(ID3D12Device* device);

// Called every frame with whether the mod's path tracing runs.
void set_path_tracing(bool active);

// The pipeline to bind instead of `pipeline` (itself when there is none).
ID3D12PipelineState* substitute(ID3D12PipelineState* pipeline);
} // namespace ptdlss::shader_swap
