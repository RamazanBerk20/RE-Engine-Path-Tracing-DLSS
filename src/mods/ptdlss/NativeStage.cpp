#include <atomic>

#include <spdlog/spdlog.h>

#include <utility/FunctionHook.hpp>

#include <sdk/Application.hpp>
#include <sdk/SceneManager.hpp>

#include "Stage.hpp"

// RE2, RE3 and RE7 (ray tracing builds) still contain Capcom's own DLSS render stage: the scene layer
// renders at a lower resolution, converts motion vectors and exposure for DLSS, and records a
// "DLSSEvaluateSuperSampling" render command whose output the rest of the frame (post effects, GUI) uses.
// Only the Direct3D 12 backend that would run that command was left out of the PC build. This turns the
// stage back on and hands its inputs over, so DLSS runs exactly where the engine was built to run it.
namespace ptdlss {
namespace {
// via::render::command::DirectXExtention::ExtentionType
enum class ExtensionType : uint32_t {
    CommandBufferSplitBarrierBegin = 0,
    CommandBufferSplitBarrierEnd = 1,
    DLSSEvaluateSuperSampling = 2,
};

// What the engine passes to its DLSS command.
struct EngineInputs {
    uint8_t reset;
    uint32_t unknown;
    uint32_t width; // render size
    uint32_t height;
    sdk::renderer::Texture* color;    // render size, HDR
    sdk::renderer::Texture* output;   // display size
    sdk::renderer::Texture* depth;
    sdk::renderer::Texture* motion;   // R16G16_FLOAT: render pixels, previous minus current, y down
    sdk::renderer::Texture* exposure; // 1x1
};

std::unique_ptr<FunctionHook> g_set_dlss_hook{};
std::unique_ptr<FunctionHook> g_emit_extension_hook{};
OnEvaluate g_on_evaluate{};
std::atomic<bool> g_enabled{};
std::atomic<sdk::renderer::layer::Scene*> g_main_scene{};

// via::render::layer::Scene::setDLSS, called every frame with what the camera's RenderOutput asks for
// (always "off" on PC, because the backend reports DLSS as unavailable).
void set_dlss_hook(sdk::renderer::layer::Scene* scene, bool use, bool before_post_effects) {
    // Only the main view: mirrors, scopes and menu model viewers have scene layers of their own.
    if (g_enabled && scene->get_camera() == sdk::get_primary_camera()) {
        g_main_scene = scene;
        use = true;
        // DLSS replaces TAA and post effects then run at display resolution, on the upscaled image.
        before_post_effects = true;
    } else if (g_main_scene == scene) {
        g_main_scene = nullptr;
    }

    g_set_dlss_hook->get_original<decltype(set_dlss_hook)>()(scene, use, before_post_effects);
}

// via::render::RenderContext: records a DirectXExtention command.
void emit_extension_hook(sdk::renderer::RenderContext* context, ExtensionType type, const EngineInputs* engine) {
    const auto scene = g_main_scene.load();

    if (type == ExtensionType::DLSSEvaluateSuperSampling && engine != nullptr && scene != nullptr && g_enabled) {
        StageInputs inputs{};
        inputs.color = engine->color;
        inputs.output = engine->output;
        inputs.depth = engine->depth;
        inputs.motion = engine->motion;
        inputs.exposure = engine->exposure;
        inputs.width = engine->width;
        inputs.height = engine->height;
        inputs.reset = engine->reset != 0;

        // The backend ignores the engine's own command, so it is simply not recorded.
        g_on_evaluate(context, scene, inputs);
        return;
    }

    g_emit_extension_hook->get_original<decltype(emit_extension_hook)>()(context, type, engine);
}

class NativeStage : public Stage {
public:
    void update(bool enabled, float scale) override {
        g_enabled = enabled;

        // The stage takes its input resolution from the engine's ordinary render scale setting.
        static const auto config_t = sdk::find_type_definition("via.render.RenderConfig");
        static const auto get_rate = config_t != nullptr ? config_t->get_method("get_ImageQualityRate") : nullptr;
        static const auto set_rate = config_t != nullptr ? config_t->get_method("set_ImageQualityRate") : nullptr;
        const auto config = get_render_config();

        if (config == nullptr || get_rate == nullptr || set_rate == nullptr) {
            return;
        }

        const auto context = sdk::get_thread_context();
        const auto current = get_rate->call<float>(context, config);

        if (enabled) {
            if (!m_game_scale) {
                m_game_scale = current;
            }

            if (current != scale) {
                set_rate->call<void*>(context, config, scale);
            }
        } else if (m_game_scale) {
            set_rate->call<void*>(context, config, *m_game_scale);
            m_game_scale.reset();
        }
    }

    bool post_effects_after() const override { return true; }

private:
    std::optional<float> m_game_scale{}; // the game's own value, put back when the stage is turned off
};
} // namespace

std::unique_ptr<Stage> create_native_stage(OnEvaluate on_evaluate) {
    // mov [rcx+468h], dl ; mov [rcx+469h], r8b  (UseDLSS, DLSSBeforePostEffect of the scene layer)
    const auto set_dlss = find_function("Scene::setDLSS", "88 91 68 04 00 00 44 88 81 69 04 00 00");
    // mov edx, 1Dh ; mov rbx, rcx ; lea r8d, [rdx+33h] ; call alloc  (command type 1Dh, 50h bytes)
    const auto emit_extension = find_function("RenderContext::emitDirectXExtention", "BA 1D 00 00 00 48 8B D9 44 8D 42 33 E8");

    if (!set_dlss || !emit_extension) {
        return nullptr;
    }

    g_on_evaluate = std::move(on_evaluate);
    g_emit_extension_hook = std::make_unique<FunctionHook>(*emit_extension, &emit_extension_hook);
    g_set_dlss_hook = std::make_unique<FunctionHook>(*set_dlss, &set_dlss_hook);

    if (!g_emit_extension_hook->create() || !g_set_dlss_hook->create()) {
        spdlog::error("[Stage] Failed to hook the engine's DLSS stage");
        return nullptr;
    }

    return std::make_unique<NativeStage>();
}
} // namespace ptdlss
