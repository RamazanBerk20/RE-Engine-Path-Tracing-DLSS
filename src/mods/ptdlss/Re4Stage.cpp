#include <atomic>

#include <spdlog/spdlog.h>

#include <utility/FunctionHook.hpp>

#include <sdk/Application.hpp>
#include <sdk/RETypeDB.hpp>
#include <sdk/SceneManager.hpp>

#include "Stage.hpp"

// Resident Evil 4's engine build has an upscaling manager with FSR 1 and FSR 2. FSR 2 is implemented as
// compute passes in the engine's own shader system and runs at the very start of the post effect chain: the
// engine renders at the quality's resolution, jitters the camera, and everything after it works on the
// display size image. A DLSS entry exists in the manager's list but has no code behind it, so DLSS takes the
// place of FSR 2's passes while the engine stays in FSR 2 mode.
namespace ptdlss {
namespace {
// Offsets into via::render::layer::Scene of this engine build (RE4 only).
constexpr size_t COLOR_VIEWS = 0x228;   // SRV*[2], render size, the scene is in one of them
constexpr size_t OUTPUT_VIEWS = 0x2D0;  // UAV*[2], display size
constexpr size_t MOTION_VIEW = 0x3A0;
constexpr size_t DEPTH_VIEW = 0x518;
constexpr size_t JITTER = 0x478;        // float x, y: this frame's image offset, see execute_hook
constexpr size_t UPSCALE_STATE = 0x490; // int, 0x16 while the temporal upscaler is ready to run
constexpr size_t RESET = 0x4A5;         // bool
constexpr size_t RENDER_RECT = 0x185C;  // float left, top, right, bottom
constexpr int32_t UPSCALE_READY = 0x16;
// Offset into the FSR 2 upscaler object.
constexpr size_t UPSCALER_RESET = 0x30;

// via.render.UpscalingInterface.UpscalingAlgorithm
enum class Algorithm : uint32_t { None = 0, DLSS = 1, DLAA = 2, FSR1 = 3, FSR2 = 4 };

std::unique_ptr<FunctionHook> g_execute_hook{};
OnEvaluate g_on_evaluate{};
std::atomic<bool> g_enabled{};
std::atomic<float> g_scale{1.0f};
uint32_t g_display_size_frames{};

// FSR 2's per-frame evaluation. `index` says which of the two ping-pong images holds the scene and is flipped
// when the display size image has been written to the other.
uint64_t execute_hook(void* upscaler, sdk::renderer::layer::Scene* scene, sdk::renderer::RenderContext* context, uint32_t* index) {
    const auto original = g_execute_hook->get_original<decltype(execute_hook)>();
    const auto at = [&](size_t offset) { return (void*)((uintptr_t)scene + offset); };

    if (!g_enabled || *(int32_t*)at(UPSCALE_STATE) != UPSCALE_READY || scene->get_camera() != sdk::get_primary_camera()) {
        return original(upscaler, scene, context, index);
    }

    const auto state = scene->get_target_state("PostMainTarget");
    const auto rtv = state != nullptr ? state->get_rtv(0) : nullptr;
    const auto known = rtv != nullptr ? rtv->get_texture_d3d12().get() : nullptr;
    const auto view = [&](size_t offset) { return texture_of_view(*(void**)at(offset), known); };
    const auto rect = (float*)at(RENDER_RECT);
    const auto jitter = (float*)at(JITTER);
    auto& upscaler_reset = *(bool*)((uintptr_t)upscaler + UPSCALER_RESET);

    StageInputs inputs{};
    inputs.color = view(COLOR_VIEWS + (*index & 1) * sizeof(void*));
    inputs.output = view(OUTPUT_VIEWS + ((*index ^ 1) & 1) * sizeof(void*));
    inputs.motion = view(MOTION_VIEW);
    inputs.depth = view(DEPTH_VIEW);
    inputs.width = (uint32_t)(rect[2] - rect[0]);
    inputs.height = (uint32_t)(rect[3] - rect[1]);
    inputs.reset = *(bool*)at(RESET) || upscaler_reset;
    // The velocity target is in clip space units: 2 is the whole image, y up.
    inputs.motion_scale = {(float)inputs.width * 0.5f, (float)inputs.height * -0.5f};
    // Measured: the picture holds still only with the motion taken as jittered and the offset at half the value
    // the engine keeps (at two render scales); otherwise it shakes by a fraction of a pixel every frame.
    inputs.jitter = Vector2f{jitter[0] * 0.5f, jitter[1] * 0.5f};
    inputs.motion_jittered = true;

    if (inputs.color == nullptr || inputs.output == nullptr || inputs.motion == nullptr || inputs.depth == nullptr) {
        static bool logged{};

        if (!std::exchange(logged, true)) {
            spdlog::error("[Stage] RE4: could not resolve the upscaler's textures (color {:x} output {:x} motion {:x} depth {:x})", (uintptr_t)inputs.color,
                (uintptr_t)inputs.output, (uintptr_t)inputs.motion, (uintptr_t)inputs.depth);
        }

        return original(upscaler, scene, context, index);
    }

    // The frame or so the engine still renders at display size after the stage comes on goes to FSR 2: DLSS shown
    // it makes a feature for display size that Streamline remakes a frame later, which froze the game (see
    // PathTracingDLSS::on_stage_evaluate). A size that never comes down gets DLSS after a second or so.
    if (g_scale > 0.9f || inputs.width < inputs.output->get_desc()->width) {
        g_display_size_frames = 0;
    } else if (++g_display_size_frames < 60) {
        return original(upscaler, scene, context, index);
    }

    // Before its passes the original switches the engine's scene constants to the display size, which
    // everything after the upscale depends on. With its own readiness check failing it does only that.
    auto& upscale_state = *(int32_t*)at(UPSCALE_STATE);
    upscale_state = 0;
    original(upscaler, scene, context, index);
    upscale_state = UPSCALE_READY;

    g_on_evaluate(context, scene, inputs);
    upscaler_reset = false;
    *index ^= 1;
    return 1;
}

class Re4Stage : public Stage {
public:
    void update(bool enabled, float scale) override {
        static const auto type = sdk::find_type_definition("via.render.UpscalingInterface");
        static const auto method = [](const char* name) { return type != nullptr ? type->get_method(name) : nullptr; };
        static const auto get_algorithm = method("getUpscalingAlgorithm");
        static const auto set_algorithm = method("setUpscalingAlgorithm");
        static const auto get_quality = method("get_UpscalingQuality");
        static const auto set_quality = method("set_UpscalingQuality");
        static const auto get_enabled = method("get_EnableUpscaling");
        static const auto set_enabled = method("set_EnableUpscaling");

        if (get_algorithm == nullptr || set_algorithm == nullptr || get_quality == nullptr || set_quality == nullptr || get_enabled == nullptr || set_enabled == nullptr) {
            return;
        }

        const auto context = sdk::get_thread_context(); // the methods are static

        g_enabled = enabled;
        g_scale = scale;

        if (enabled) {
            // The engine's FSR 2 quality levels: 0 is display size, then 0.667, 0.588, 0.5 and 0.333.
            const auto quality = scale > 0.9f ? 0u : scale > 0.62f ? 1u : scale > 0.54f ? 2u : scale > 0.4f ? 3u : 4u;
            const Settings current{get_algorithm->call<uint32_t>(context), get_quality->call<uint32_t>(context), get_enabled->call<bool>(context)};

            if (!m_game_settings) {
                m_game_settings = current;
            }

            if (current.algorithm != (uint32_t)Algorithm::FSR2) {
                set_algorithm->call<void*>(context, (uint32_t)Algorithm::FSR2);
            }

            if (current.quality != quality) {
                set_quality->call<void*>(context, quality);
            }

            if (!current.enabled) {
                set_enabled->call<void*>(context, true);
            }
        } else if (m_game_settings) {
            set_algorithm->call<void*>(context, m_game_settings->algorithm);
            set_quality->call<void*>(context, m_game_settings->quality);
            set_enabled->call<void*>(context, m_game_settings->enabled);
            m_game_settings.reset();
        }
    }

    bool post_effects_after() const override { return true; }
    bool uses_game_upscaler() const override { return true; }
    bool engine_jitters() const override { return true; }

private:
    struct Settings {
        uint32_t algorithm;
        uint32_t quality;
        bool enabled;
    };

    std::optional<Settings> m_game_settings{}; // the game's own choice, put back when the stage is turned off
};
} // namespace

std::unique_ptr<Stage> create_re4_stage(OnEvaluate on_evaluate) {
    const auto execute = find_function("FSR2 execute",
        "40 55 41 54 41 55 41 57 48 8D 6C 24 E8 48 81 EC 18 01 00 00 48 8B 05 ? ? ? ? 48 33 C4 48 89 45 D0 4C 8B EA 4C 89 4C 24 48");

    if (!execute) {
        return nullptr;
    }

    g_on_evaluate = std::move(on_evaluate);
    g_execute_hook = std::make_unique<FunctionHook>(*execute, &execute_hook);

    if (!g_execute_hook->create()) {
        spdlog::error("[Stage] Failed to hook RE4's FSR 2 pass");
        return nullptr;
    }

    return std::make_unique<Re4Stage>();
}
} // namespace ptdlss
