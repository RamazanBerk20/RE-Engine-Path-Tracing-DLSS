#include <atomic>

#include <spdlog/spdlog.h>

#include <utility/FunctionHook.hpp>

#include <sdk/Application.hpp>
#include <sdk/SceneManager.hpp>

#include "Stage.hpp"

// Resident Evil Village's engine build has no DLSS stage, but it has FSR 1: with FSR on, the PostEffect layer
// upscales the HDR image from render size to display size before the tone mapping pass, which then runs at
// display size together with lens distortion, chromatic aberration and film grain. DLSS takes the place of
// that FSR pass. Depth of field, motion blur and bloom run earlier, at render size.
namespace ptdlss {
namespace {
// Offsets into via::render::layer::Scene of this engine build (TDB 69/71, RE Village only).
constexpr size_t HDR_TARGETS = 0xC8;       // TargetState*[2], the post chain ping-pongs between them
constexpr size_t EARLY_UPSCALE_UAV = 0x190; // where the upscale goes when it runs before the tone mapping pass
constexpr size_t SIZE_RECT = 0x1428;       // float left, top, right, bottom: the render size

std::unique_ptr<FunctionHook> g_upscale_hook{};
std::unique_ptr<FunctionHook> g_scale_hook{};
OnEvaluate g_on_evaluate{};
std::atomic<bool> g_enabled{};
std::atomic<float> g_scale{1.0f};
std::atomic<bool> g_native_size{}; // rendering at display size (DLAA)

sdk::renderer::Texture* texture_of_state(sdk::renderer::TargetState* state) {
    const auto rtv = state != nullptr ? state->get_rtv(0) : nullptr;
    return rtv != nullptr ? rtv->get_texture_d3d12().get() : nullptr;
}

// Records the final step from render size to display size. False when there is nothing to scale.
bool upscale_hook(sdk::renderer::layer::Scene* scene, sdk::renderer::RenderContext* context, bool before_tone_mapping, uint32_t hdr_index) {
    // shortcut: the engine's FSR passes are still recorded and then overwritten, which costs a fraction of a
    // millisecond; skip the original once the bindings it sets up for the tone mapping pass are replicated here.
    const auto scaled = g_upscale_hook->get_original<decltype(upscale_hook)>()(scene, context, before_tone_mapping, hdr_index);

#ifdef DEVELOPER
    // The first frames after the stage comes on or goes off.
    static uint32_t burst{};
    static bool was_enabled{};
    static bool was_scaled{};

    if (scene->get_camera() == sdk::get_primary_camera()) {
        if (std::exchange(was_enabled, g_enabled.load()) != g_enabled || std::exchange(was_scaled, scaled) != scaled) {
            burst = 10;
        }

        if (burst > 0) {
            --burst;
            const auto r = (float*)((uintptr_t)scene + SIZE_RECT);
            const auto hdr = texture_of_state(*(sdk::renderer::TargetState**)((uintptr_t)scene + HDR_TARGETS + (hdr_index & 1) * sizeof(void*)));
            const auto post = texture_of_state(scene->get_target_state("PostMainTarget"));
            spdlog::info("[Stage] upscale: enabled {} scaled {} before tone mapping {} hdr index {} target {} rect {}x{} hdr texture {}x{} display {}x{}", g_enabled.load(), scaled, before_tone_mapping, hdr_index, *(void**)((uintptr_t)scene + EARLY_UPSCALE_UAV),
                r[2] - r[0], r[3] - r[1], hdr != nullptr ? hdr->get_desc()->width : 0, hdr != nullptr ? hdr->get_desc()->height : 0,
                post != nullptr ? post->get_desc()->width : 0, post != nullptr ? post->get_desc()->height : 0);
        }
    }
#endif

    if (!g_enabled || g_native_size || scene->get_camera() != sdk::get_primary_camera()) {
        return scaled;
    }

    const auto at = [&](size_t offset) { return *(void**)((uintptr_t)scene + offset); };
    const auto display = texture_of_state(scene->get_target_state("PostMainTarget"));
    const auto rect = (float*)((uintptr_t)scene + SIZE_RECT);

    StageInputs inputs{};
    inputs.color = texture_of_state(*(sdk::renderer::TargetState**)((uintptr_t)scene + HDR_TARGETS + (hdr_index & 1) * sizeof(void*)));
    inputs.depth = scene->get_depth_stencil();
    inputs.motion = texture_of_state(scene->get_motion_vectors_state());
    inputs.width = (uint32_t)(rect[2] - rect[0]);
    inputs.height = (uint32_t)(rect[3] - rect[1]);
    // The velocity target is in clip space units: 2 is the whole image, y up.
    inputs.motion_scale = {(float)inputs.width * 0.5f, (float)inputs.height * -0.5f};

    if (!scaled) {
        return scaled; // display size is handled before the post effects, see on_pre_post_effects
    } else if (before_tone_mapping) {
        inputs.output = texture_of_view(at(EARLY_UPSCALE_UAV), display);
    } else {
        inputs.output = display;
    }

    if (inputs.color != nullptr && inputs.output != nullptr && inputs.depth != nullptr && inputs.motion != nullptr) {
        g_on_evaluate(context, scene, inputs);
    }

    return scaled;
}

// The render scale of an FSR quality level (via.render.FFX.UpscaleType).
float scale_hook(uint32_t upscale_type) {
    if (g_enabled && upscale_type != 0) {
        return g_scale;
    }

    return g_scale_hook->get_original<decltype(scale_hook)>()(upscale_type);
}

class Re8Stage : public Stage {
public:
    void update(bool enabled, float scale) override {
        static const auto config_t = sdk::find_type_definition("via.render.RenderConfig");
        static const auto get_upscale = config_t != nullptr ? config_t->get_method("get_UpscaleType") : nullptr;
        static const auto set_upscale = config_t != nullptr ? config_t->get_method("set_UpscaleType") : nullptr;
        static const auto get_aa = config_t != nullptr ? config_t->get_method("get_AntiAliasing") : nullptr;
        static const auto set_aa = config_t != nullptr ? config_t->get_method("set_AntiAliasing") : nullptr;
        const auto config = get_render_config();

        if (config == nullptr || get_upscale == nullptr || set_upscale == nullptr || get_aa == nullptr || set_aa == nullptr) {
            return;
        }

        static const auto get_rate = config_t != nullptr ? config_t->get_method("get_ImageQualityRate") : nullptr;
        static const auto set_rate = config_t != nullptr ? config_t->get_method("set_ImageQualityRate") : nullptr;

        if (get_rate == nullptr || set_rate == nullptr) {
            return;
        }

        constexpr uint32_t AA_NONE = 4; // via.render.RenderConfig.AntiAliasingType: no TAA resolve, no engine jitter, no FXAA
        const auto context = sdk::get_thread_context();

        // At display size the engine's FSR path produces a wrongly exposed image, so FSR is off there and DLSS
        // runs in place before the post effects instead (on_pre_post_effects).
        const auto native_size = scale > 0.99f;

        // Otherwise any FSR quality level will do, scale_hook decides the scale. The engine only resizes its
        // render targets when the level changes though, so a new scale switches to the other of two levels.
        if (g_scale.exchange(scale) != scale) {
            m_fsr_level = m_fsr_level == 1 ? 2 : 1;
        }

        const auto wanted_upscale = native_size ? 0u : m_fsr_level;
        g_native_size = native_size;
        g_enabled = enabled;

        if (enabled) {
            const Settings current{get_upscale->call<uint32_t>(context, config), get_aa->call<uint32_t>(context, config), get_rate->call<float>(context, config)};

            if (!m_game_settings) {
                m_game_settings = current;
            }

            if (current.upscale != wanted_upscale) {
                set_upscale->call<void*>(context, config, wanted_upscale);
            }

            if (current.anti_aliasing != AA_NONE) {
                set_aa->call<void*>(context, config, AA_NONE);
            }

            // With FSR off the render scale is the game's "image quality" setting.
            if (native_size && current.image_quality != 1.0f) {
                set_rate->call<void*>(context, config, 1.0f);
            }
        } else if (m_game_settings) {
            set_upscale->call<void*>(context, config, m_game_settings->upscale);
            set_aa->call<void*>(context, config, m_game_settings->anti_aliasing);
            set_rate->call<void*>(context, config, m_game_settings->image_quality);
            m_game_settings.reset();
        }
    }

    bool on_pre_post_effects(sdk::renderer::layer::Scene* scene, sdk::renderer::RenderContext* context) override {
        const auto rect = (float*)((uintptr_t)scene + SIZE_RECT);

        if (!g_enabled) {
            return true;
        }

        if (!g_native_size) {
            // The first frame below display size has no upscale target yet, and the engine's tone mapping then
            // shows a white frame (the game's own FSR does it too). That frame keeps the previous image instead.
            const auto display = texture_of_state(scene->get_target_state("PostMainTarget"));
            const auto missing = *(void**)((uintptr_t)scene + EARLY_UPSCALE_UAV) == nullptr && display != nullptr &&
                                 rect[2] - rect[0] < (float)display->get_desc()->width;

            // At most two frames, in case the engine only makes it while drawing them.
            m_skipped = missing ? m_skipped + 1 : 0;
            return m_skipped == 0 || m_skipped > 2;
        }

        StageInputs inputs{};
        inputs.color = texture_of_state(scene->get_hdr_target());
        inputs.output = inputs.color; // in place
        inputs.depth = scene->get_depth_stencil();
        inputs.motion = texture_of_state(scene->get_motion_vectors_state());
        inputs.width = (uint32_t)(rect[2] - rect[0]);
        inputs.height = (uint32_t)(rect[3] - rect[1]);
        inputs.motion_scale = {(float)inputs.width * 0.5f, (float)inputs.height * -0.5f};

        // Not while the engine is still switching to display size.
        const auto display = texture_of_state(scene->get_target_state("PostMainTarget"));

        if (inputs.color != nullptr && inputs.depth != nullptr && inputs.motion != nullptr && display != nullptr &&
            display->get_desc()->width == inputs.width && display->get_desc()->height == inputs.height &&
            inputs.color->get_desc()->width == inputs.width && inputs.color->get_desc()->height == inputs.height) {
            g_on_evaluate(context, scene, inputs);
        }

        return true;
    }

    bool post_effects_after() const override { return false; }
    // The engine's runs before the stage: on path tracing noise that Ray Reconstruction has not removed yet,
    // which it turns into flickering discs.
    bool replaces_depth_of_field(bool path_tracing) const override { return path_tracing; }
    bool uses_game_upscaler() const override { return true; }

private:
    struct Settings {
        uint32_t upscale;
        uint32_t anti_aliasing;
        float image_quality;
    };

    std::optional<Settings> m_game_settings{}; // the game's own choice, put back when the stage is turned off
    uint32_t m_fsr_level{1};
    uint32_t m_skipped{}; // frames in a row without an upscale target
};
} // namespace

std::unique_ptr<Stage> create_re8_stage(OnEvaluate on_evaluate) {
    const auto upscale = find_function("Scene upscale",
        "40 55 57 41 54 41 55 41 56 41 57 48 8D 6C 24 ? 48 81 EC ? ? 00 00 0F 29 BC 24 ? ? 00 00 48 8B 05 ? ? ? ? 48 33 C4 48 89 45 ? 45 33 F6 44 89 4C 24 34 45 0F B6 F8");
    // test ecx, ecx ; jz ; sub ecx, 1 ; jz ... movss xmm0, [0.5]
    const auto scale = find_function("FSR quality scale", "85 C9 74 38 83 E9 01 74 2A 83 E9 01 74 1C 83 E9 01 74 0E 83 F9 01 75 24 F3 0F 10 05", true);

    if (!upscale || !scale) {
        return nullptr;
    }

    g_on_evaluate = std::move(on_evaluate);
    g_upscale_hook = std::make_unique<FunctionHook>(*upscale, &upscale_hook);
    g_scale_hook = std::make_unique<FunctionHook>(*scale, &scale_hook);

    if (!g_upscale_hook->create() || !g_scale_hook->create()) {
        spdlog::error("[Stage] Failed to hook RE Village's upscale");
        return nullptr;
    }

    return std::make_unique<Re8Stage>();
}
} // namespace ptdlss
