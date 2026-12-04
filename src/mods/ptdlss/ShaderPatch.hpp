#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace ptdlss::shader_patch {
// The engine's path tracer adds the emission of a surface a bounce ray hits to the path, twice, on top of the light
// that surface belongs to, which the tracer already samples directly (a bulb's glass and the bulb). Those rare,
// very bright samples are the white dots Ray Reconstruction keeps on glossy surfaces. The patch drops that
// emission: the path tracing shaders' bytecode is disassembled with the redistributable DirectX Shader Compiler
// (reframework/dxc), the multiplications that weight the emission are set to 0, and the result is assembled and
// signed again. RE Village's older tracer adds the emission once and does not match.
// dev/ptdlss/tools/emission_rule.py is the same rule in Python; notes/re7-pathtracer.md tells why.

// Whether a compute shader uses inline ray tracing (feature flag in its container): only those can be the tracer.
bool uses_ray_queries(const void* bytecode, size_t size);

// The patched shader, or nothing when this shader has no emission site (not the tracer) or patching failed.
// Results are cached under reframework/ptdlss/shaders<rule version> by the shader's id. Slow the first time: call it off the
// render threads.
std::optional<std::vector<uint8_t>> patch(const void* bytecode, size_t size, uint64_t id);

// The rule itself on disassembly text; true when it found exactly one site and changed it. For tests.
bool drop_bounce_emission(std::string& disassembly);
} // namespace ptdlss::shader_patch
