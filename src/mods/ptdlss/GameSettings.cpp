#include <utility>

#include <spdlog/spdlog.h>

#include "Stage.hpp"

#include <sdk/REContext.hpp>
#include <sdk/RETypeDefinition.hpp>
#include <sdk/SceneManager.hpp>
#include <sdk/ManagedObject.hpp>
#include <sdk/REComponent.hpp>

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

// How strong an effect is: a number on a post effect component of the camera, or on an object that component
// holds. An effect can have more than one.
struct Strength {
    GameSettings::Effect effect{};
    const char* component{};
    const char* holder{}; // the component's getter for the object with the number, or null for the component itself
    const char* getter{};
    const char* setter{};
};

using Effect = GameSettings::Effect;

constexpr std::array<Strength, 8> STRENGTHS{{
    {Effect::MotionBlur, "via.render.MotionBlur", nullptr, "get_ExposureFrame", "set_ExposureFrame"},
    {Effect::MotionBlur, "via.render.MotionBlur", nullptr, "get_ShutterAngle", "set_ShutterAngle"},
    {Effect::DepthOfField, "via.render.DepthOfField", nullptr, "get_BokehScale", "set_BokehScale"},
    {Effect::Bloom, "via.render.SoftBloom", nullptr, "get_OutputRatio", "set_OutputRatio"},
    {Effect::LensFlare, "via.render.LensFlare", nullptr, "get_OutputRatio", "set_OutputRatio"},
    {Effect::FilmGrain, "via.render.LDRPostProcess", "get_FilmGrain", "get_BlendRate", "set_BlendRate"},
    {Effect::LensDistortion, "via.render.LDRPostProcess", "get_LensDistortion", "get_DistortionCoef", "set_DistortionCoef"},
    {Effect::ChromaticAberration, "via.render.LDRPostProcess", "get_LensDistortion", "get_Refraction", "set_Refraction"},
}};

sdk::REMethodDefinition* method_of(::REManagedObject* object, const char* name) {
    const auto type = ((sdk::ManagedObject*)object)->get_type_definition();
    return type != nullptr ? type->get_method(name) : nullptr;
}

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

    auto depth_of_field = false;

    for (size_t i = 0; i < (size_t)Effect::Count; ++i) {
        m_available[i] = g_options[i].get != nullptr && g_options[i].set != nullptr;

        const auto choice = request.effects[i];
        auto value = choice == Choice::Game ? std::nullopt : std::optional{choice == Choice::On ? g_options[i].on : g_options[i].off};

        if (i == (size_t)Effect::DepthOfField && request.own_depth_of_field && m_available[i]) {
            // shortcut: "Game setting" is what the game had when the mod took the option over; a change in the
            // game's own menu after that is not seen. Read the game's saved options if that turns out to matter.
            const auto config = get_render_config();
            const auto game = m_game_values[i].value_or(config != nullptr ? (int32_t)g_options[i].get->call<bool>(sdk::get_thread_context(), config) : 0);
            depth_of_field = value.value_or(game) != g_options[i].off;
            value = g_options[i].off;
        }

        apply(i, value);
    }

    update_camera(request, depth_of_field);

    apply(RENDERING_METHOD, request.upscaling ? std::optional{g_options[RENDERING_METHOD].off} : std::nullopt);

    for (const auto index : {ANTI_ALIASING, UPSCALE_TYPE}) {
        apply(index, request.upscaling && request.replace_antialiasing ? std::optional{g_options[index].off} : std::nullopt);
    }
}
void GameSettings::update_camera(const Request& request, bool depth_of_field) {
    m_lens.reset();

    const auto camera = sdk::get_primary_camera();
    const auto object = camera != nullptr ? camera->get_game_object() : nullptr;
    const auto transform = object != nullptr ? object->get_transform() : nullptr;

    if (transform == nullptr) {
        return;
    }

    const auto context = sdk::get_thread_context();
    const auto component = [&](const char* name) -> ::REManagedObject* {
        const auto type = sdk::find_type_definition(name);
        return type != nullptr ? (::REManagedObject*)transform->find<REComponent>(type->get_type()) : nullptr;
    };

    for (size_t i = 0; i < STRENGTHS.size(); ++i) {
        const auto& strength = STRENGTHS[i];
        auto target = component(strength.component);

        if (target != nullptr && strength.holder != nullptr) {
            const auto holder = method_of(target, strength.holder);
            target = holder != nullptr ? holder->call<::REManagedObject*>(context, target) : nullptr;
        }

        const auto get = target != nullptr ? method_of(target, strength.getter) : nullptr;
        const auto set = target != nullptr ? method_of(target, strength.setter) : nullptr;

        if (get == nullptr || set == nullptr) {
            continue;
        }

        m_has_strength[(size_t)strength.effect] = true;

        auto& scaled = m_scaled[i];
        const auto current = get->call<float>(context, target);

        // Not what the mod wrote: the game set a new value of its own (or this is another camera).
        if (scaled.owner != target || current != scaled.written) {
            scaled.owner = target;
            scaled.game = current;
            scaled.written = current;
        }

        const auto wanted = scaled.game * request.strengths[(size_t)strength.effect];

        if (current != wanted) {
            set->call<void*>(context, target, wanted);
            scaled.written = get->call<float>(context, target);
        }
    }

    if (!depth_of_field) {
        return;
    }

    const auto dof = component("via.render.DepthOfField");
    const auto enabled = dof != nullptr ? method_of(dof, "get_Enabled") : nullptr;
    const auto focus = dof != nullptr ? method_of(dof, "get_FocusDistance") : nullptr;
    const auto f_number = dof != nullptr ? method_of(dof, "get_FNumber") : nullptr;
    const auto sensor = dof != nullptr ? method_of(dof, "get_SensorSize") : nullptr;

    if (enabled != nullptr && focus != nullptr && f_number != nullptr && sensor != nullptr && enabled->call<bool>(context, dof)) {
        m_lens = Lens{focus->call<float>(context, dof), f_number->call<float>(context, dof), sensor->call<float>(context, dof)};
    }
}
} // namespace ptdlss
