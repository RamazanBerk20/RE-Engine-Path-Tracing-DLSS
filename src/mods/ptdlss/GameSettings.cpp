#include <utility>

#include <spdlog/spdlog.h>

#include "Stage.hpp"

#include <sdk/REContext.hpp>
#include <sdk/RETypeDefinition.hpp>

#include "GameSettings.hpp"

namespace ptdlss {
namespace {
// One option of via.render.RenderConfig. Booleans and enums alike travel as integers.
struct Option {
    const char* getter{};
    const char* setter{};
    bool boolean{};
    int32_t off{};
    int32_t on{};
    sdk::REMethodDefinition* get{};
    sdk::REMethodDefinition* set{};
};

// The effects in the order of GameSettings::Effect, then the three modes that upscaling needs off.
// The spelling mistakes are the engine's.
std::array<Option, 10> g_options{{
    {"get_MotionBlurEnable", "set_MotionBlurEnable", true, 0, 1},
    {"get_DepthOfFiledEnable", "set_DepthOfFiledEnable", true, 0, 1},
    {"get_BloomEnable", "set_BloomEnable", true, 0, 1},
    {"get_LensFlareEnable", "set_LensFlareEnable", true, 0, 1},
    {"get_FilmGrainEnable", "set_FilmGrainEnable", true, 0, 1},
    {"getLensDistortionSetting", "setLensDistortionSetting", false, 2, 0}, // LensDistortionSetting: ON 0, OFF 2
    {"get_ChromaticAberration", "set_ChromaticAberration", true, 0, 1},
    {"getRenderingMethod", "setRenderingMethod", false, 0, 0},            // RenderingMethod::Normal
    {"get_AntiAliasing", "set_AntiAliasing", false, 4, 4},                 // AntiAliasingType::NONE
    {"get_UpscaleType", "set_UpscaleType", false, 0, 0},                   // no FidelityFX upscaling
}};

constexpr size_t RENDERING_METHOD = 7;
constexpr size_t ANTI_ALIASING = 8;
constexpr size_t UPSCALE_TYPE = 9;

bool g_resolved{};

void resolve() {
    if (std::exchange(g_resolved, true)) {
        return;
    }

    const auto config_t = sdk::find_type_definition("via.render.RenderConfig");

    for (auto& option : g_options) {
        option.get = config_t != nullptr ? config_t->get_method(option.getter) : nullptr;
        option.set = config_t != nullptr ? config_t->get_method(option.setter) : nullptr;
    }
}
} // namespace

void GameSettings::apply(size_t index, std::optional<int32_t> value) {
    const auto& option = g_options[index];
    const auto config = get_render_config();

    if (config == nullptr || option.get == nullptr || option.set == nullptr) {
        return;
    }

    auto& game_value = m_game_values[index];

    if (!value && !game_value) {
        return; // the game's own setting, untouched
    }

    const auto context = sdk::get_thread_context();
    const auto current = option.boolean ? (int32_t)option.get->call<bool>(context, config) : option.get->call<int32_t>(context, config);
    const auto wanted = value.value_or(game_value.value_or(current));

    if (value && !game_value) {
        game_value = current;
    } else if (!value) {
        game_value.reset();
    }

    if (current == wanted) {
        return;
    }

    if (option.boolean) {
        option.set->call<void*>(context, config, wanted != 0);
    } else {
        option.set->call<void*>(context, config, wanted);
    }
}

void GameSettings::update(const Request& request) {
    resolve();

    for (size_t i = 0; i < (size_t)Effect::Count; ++i) {
        m_available[i] = g_options[i].get != nullptr && g_options[i].set != nullptr;

        const auto choice = request.effects[i];
        apply(i, choice == Choice::Game ? std::nullopt : std::optional{choice == Choice::On ? g_options[i].on : g_options[i].off});
    }

    // These two switches belong to engine singletons, not to the render config. Their methods find the
    // singleton themselves and take no object.
    static const auto renderer_t = sdk::find_type_definition("via.render.Renderer");
    static const auto get_disable_lod = renderer_t != nullptr ? renderer_t->get_method("get_DisableLod") : nullptr;
    static const auto set_disable_lod = renderer_t != nullptr ? renderer_t->get_method("set_DisableLod") : nullptr;
    static const auto mesh_renderer_t = sdk::find_type_definition("via.render.MeshRenderer");
    static const auto get_instancing = mesh_renderer_t != nullptr ? mesh_renderer_t->get_method("get_UseInstancingDraw") : nullptr;
    static const auto set_instancing = mesh_renderer_t != nullptr ? mesh_renderer_t->get_method("set_UseInstancingDraw") : nullptr;
    const auto context = sdk::get_thread_context();

    m_has_full_detail = get_disable_lod != nullptr && set_disable_lod != nullptr;
    m_has_instanced_draw = get_instancing != nullptr && set_instancing != nullptr;

    if (m_has_full_detail && (request.full_detail_models || m_forced_full_detail)) {
        if (get_disable_lod->call<bool>(context) != request.full_detail_models) {
            set_disable_lod->call<void*>(context, request.full_detail_models);
        }

        m_forced_full_detail = request.full_detail_models;
    }

    if (m_has_instanced_draw && (request.no_instanced_draw || m_forced_no_instancing)) {
        if (get_instancing->call<bool>(context) == request.no_instanced_draw) {
            set_instancing->call<void*>(context, !request.no_instanced_draw);
            spdlog::info("[GameSettings] Instanced drawing {}", get_instancing->call<bool>(context) ? "on" : "off");
        }

        m_forced_no_instancing = request.no_instanced_draw;
    }

    apply(RENDERING_METHOD, request.upscaling ? std::optional{g_options[RENDERING_METHOD].off} : std::nullopt);

    for (const auto index : {ANTI_ALIASING, UPSCALE_TYPE}) {
        apply(index, request.upscaling && request.replace_antialiasing ? std::optional{g_options[index].off} : std::nullopt);
    }
}
} // namespace ptdlss
