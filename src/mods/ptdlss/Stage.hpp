#pragma once

#include <functional>
#include <memory>
#include <optional>

#include <sdk/Renderer.hpp>

namespace ptdlss {
// What a game's upscale stage hands over each frame, at the point of the frame where the upscaled image is needed.
struct StageInputs {
    sdk::renderer::Texture* color{};    // render size, the scene before the engine's own upscale
    sdk::renderer::Texture* output{};   // display size; the same texture as color when rendering at display size
    sdk::renderer::Texture* depth{};
    sdk::renderer::Texture* motion{};
    sdk::renderer::Texture* exposure{}; // optional, 1x1
    uint32_t width{};                   // render size
    uint32_t height{};
    bool reset{};                       // history is invalid (camera cut)
    // Multiply the motion texture by this to get render pixels, previous position minus current, y down.
    Vector2f motion_scale{1.0f, 1.0f};
    // This frame's image offset in render pixels when the engine jitters the camera itself. Otherwise the mod does.
    std::optional<Vector2f> jitter{};
    bool motion_jittered{};             // the motion texture includes the change of jitter
};

using OnEvaluate = std::function<void(sdk::renderer::RenderContext* context, sdk::renderer::layer::Scene* scene, const StageInputs& inputs)>;

// The place in one engine build where DLSS takes over from the engine's own upscaling.
class Stage {
public:
    virtual ~Stage() = default;

    // Once per frame on the game's main thread. `scale` is render size / display size. When not enabled the
    // engine gets its own settings back.
    virtual void update(bool enabled, float scale) = 0;

    // The main scene's post effect chain is about to be recorded. False skips it for this frame, which leaves the
    // previous frame's image on screen.
    virtual bool on_pre_post_effects(sdk::renderer::layer::Scene* scene, sdk::renderer::RenderContext* context) { return true; }

    // True when post effects (depth of field, motion blur) run after the stage, on the upscaled image.
    virtual bool post_effects_after() const = 0;

    // True when the engine's depth of field cannot be used with this stage, and the mod's own has to take its place.
    virtual bool replaces_depth_of_field(bool path_tracing) const { return false; }

    // True when the stage needs the game's own anti-aliasing and upscaler options for itself. Otherwise they
    // are simply switched off while DLSS runs (see GameSettings).
    virtual bool uses_game_upscaler() const { return false; }

    // True when the engine jitters the camera itself in this mode and reports the offset in StageInputs.
    virtual bool engine_jitters() const { return false; }
};

// The stage for the running game, or null when its engine build is not supported.
std::unique_ptr<Stage> create_stage(OnEvaluate on_evaluate);

std::unique_ptr<Stage> create_native_stage(OnEvaluate on_evaluate); // RE2, RE3, RE7
std::unique_ptr<Stage> create_re4_stage(OnEvaluate on_evaluate);
std::unique_ptr<Stage> create_re8_stage(OnEvaluate on_evaluate);

// Shared by the stages.
// `at_start`: the pattern is the function's first bytes (needed for leaf functions, which have no unwind data to
// find their start from).
std::optional<uintptr_t> find_function(const char* name, const char* pattern, bool at_start = false);
// The texture behind one of the engine's view objects (SRV/UAV). `known` is any texture, to recognise the type.
sdk::renderer::Texture* texture_of_view(void* view, sdk::renderer::Texture* known);
// A value of via.render.RenderConfig, by its type database accessor names.
::REManagedObject* get_render_config();
} // namespace ptdlss
