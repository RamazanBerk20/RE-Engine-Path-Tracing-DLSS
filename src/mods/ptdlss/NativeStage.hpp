#pragma once

#include <functional>

#include <sdk/Renderer.hpp>

// RE2, RE3 and RE7 (ray tracing builds) still contain Capcom's own DLSS render stage: the scene layer
// renders at a lower resolution, converts motion vectors and exposure for DLSS, and records a
// "DLSSEvaluateSuperSampling" render command whose output the rest of the frame (post effects, GUI) uses.
// Only the Direct3D 12 backend that would run that command was left out of the PC build. This turns the
// stage back on and hands its inputs to us, so DLSS runs exactly where the engine was built to run it.
namespace ptdlss::native_stage {
// What the engine passes to its DLSS command.
struct Inputs {
    uint8_t reset;    // history is invalid (camera cut)
    uint32_t unknown;
    uint32_t width;   // render size
    uint32_t height;
    sdk::renderer::Texture* color;    // render size, HDR
    sdk::renderer::Texture* output;   // display size
    sdk::renderer::Texture* depth;
    sdk::renderer::Texture* motion;   // R16G16_FLOAT, already converted for DLSS
    sdk::renderer::Texture* exposure; // 1x1
};

// Called while the engine records its frame, at the point the upscaled image is needed.
using OnEvaluate = std::function<void(sdk::renderer::RenderContext* context, sdk::renderer::layer::Scene* scene, const Inputs& inputs)>;

// Finds and hooks the stage. False when this game's engine does not have it.
bool install(OnEvaluate on_evaluate);

// before_post_effects: DLSS replaces TAA and post effects run at display resolution (what DLSS expects).
// Otherwise it runs after them, on the finished image.
void set_enabled(bool enabled, bool before_post_effects);
} // namespace ptdlss::native_stage
