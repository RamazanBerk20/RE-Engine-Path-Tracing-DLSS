#pragma once

#include <d3d12.h>

#include <sl.h>
#include <sl_dlss.h>

// NVIDIA Streamline: the one SDK behind DLSS Super Resolution, Ray Reconstruction, Frame Generation and Reflex.
namespace ptdlss::streamline {
// Loads sl.interposer.dll from reframework/streamline and initialises it. False when the files are missing
// or Streamline refuses to start; the reason is in the log.
bool init();

// Gives Streamline the game's device. Must be called once before any feature is used.
bool attach(ID3D12Device* device);

bool is_attached();
bool is_supported(sl::Feature feature);

// One viewport: the game's main view.
inline const sl::ViewportHandle VIEWPORT{0};

// Starts a new Streamline frame and returns its token. Call once per game frame, before rendering.
sl::FrameToken* begin_frame();
} // namespace ptdlss::streamline
