#pragma once

#include <d3d12.h>

#include <sl.h>
#include <sl_dlss.h>
#include <sl_dlss_g.h>
#include <sl_reflex.h>
#include <sl_pcl.h>

// NVIDIA Streamline: the one SDK behind DLSS Super Resolution, Ray Reconstruction, Frame Generation and Reflex.
namespace ptdlss::streamline {
// Called from DllMain: hooks what has to be in place before the game creates its device and swapchain.
void install_early_hooks();

// Loads sl.interposer.dll from reframework/streamline and initialises it. False when the files are missing
// or Streamline refuses to start; the reason is in the log.
bool init();

// Gives Streamline the game's device. Both happen on their own when the game creates its device.
bool attach(ID3D12Device* device);

bool is_attached();
bool is_supported(sl::Feature feature);

// The game's main view for upscaling. Frame Generation has a view of its own because it is given the engine's
// raw motion vectors, whose scale (part of a view's per-frame constants) can differ from what the upscaler gets.
inline const sl::ViewportHandle VIEWPORT{0};
inline const sl::ViewportHandle FRAME_GENERATION_VIEWPORT{1};

// Starts a new Streamline frame: the Reflex sleep, then the "simulation started" latency marker.
// Call once per game frame on the main thread, right before the game reads input.
void begin_frame();
// The frame begun last. Null until Streamline is attached.
sl::FrameToken* frame();
// A latency marker for the current frame.
void set_marker(sl::PCLMarker marker);
// Says that a frame's data for Frame Generation is complete. The game's Present calls are matched to these in
// order: the engine presents frame N on one thread while already working on frame N+1 on others, so "the latest
// frame" would be the wrong one.
void queue_present_frame(sl::FrameToken* frame);

// Reflex. Takes effect immediately; call from the main thread.
void set_reflex(sl::ReflexMode mode);
bool is_reflex_available();

struct FrameGeneration {
    bool enabled{};
    bool dynamic{};                // let the driver pick the multiplier to reach the display's refresh rate
    uint32_t generated_frames{1};  // per rendered frame: 1 = 2x ... 5 = 6x
};

// Applied at the game's next Present call.
void set_frame_generation(const FrameGeneration& request);

struct FrameGenerationInfo {
    uint32_t max_generated_frames{}; // 0 until the first Present with Frame Generation loaded
    bool dynamic_supported{};
    uint32_t status{};               // sl::DLSSGStatus bits, 0 = fine
};

FrameGenerationInfo frame_generation_info();
} // namespace ptdlss::streamline
