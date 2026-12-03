#pragma once

namespace ptdlss {
// Resident Evil 4 under Proton with an NVIDIA card: objects (rocks, wood, bushes) pop in and out of existence.
// The engine's compute shader that compacts its instance lists has a race that newer NVIDIA drivers expose.
// vkd3d-proton works around it since 2026-11-20 (issue 3287) by putting barriers around the shader's shared
// memory. Builds older than that have the same workaround but do not apply it to this game on their own:
// they take it from a file named in the VKD3D_SHADER_QUIRKS environment variable. This writes that file and
// sets the variable for the game process.
//
// Called from DllMain, long before the game creates its Direct3D device. Does nothing on Windows, in other
// games, or when the user has set the variable themselves.
void install_proton_shader_quirks();
} // namespace ptdlss
