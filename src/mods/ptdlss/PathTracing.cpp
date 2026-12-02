#include <spdlog/spdlog.h>

#include <sdk/SceneManager.hpp>
#include <sdk/REContext.hpp>
#include <sdk/ManagedObject.hpp>
#include <sdk/RETypeDefinition.hpp>
#include <sdk/REComponent.hpp>

#include "PathTracing.hpp"

namespace ptdlss {
namespace {
// The value of an enum member. Looked up by name: the numbering differs between engine versions.
std::optional<int32_t> enum_value(const char* type_name, std::string_view member) {
    const auto type = sdk::find_type_definition(type_name);

    if (type == nullptr) {
        return std::nullopt;
    }

    for (const auto field : type->get_fields()) {
        const auto flags = field->get_flags();
        const auto constant = (uint16_t)via::clr::FieldFlag::Static | (uint16_t)via::clr::FieldFlag::Literal;

        if ((flags & constant) != constant || field->get_name() != member) {
            continue;
        }

        const auto data = field->get_data_raw(nullptr, true);

        switch (type->get_valuetype_size()) {
        case 1: return *(int8_t*)data;
        case 2: return *(int16_t*)data;
        case 4: return *(int32_t*)data;
        default: return std::nullopt;
        }
    }

    return std::nullopt;
}

struct Engine {
    sdk::RETypeDefinition* type{sdk::find_type_definition("via.render.ExperimentalRayTrace")};
    sdk::RETypeDefinition* renderer{sdk::find_type_definition("via.render.Renderer")};
    std::optional<int32_t> pure{enum_value("via.render.ExperimentalRayTrace.Raytracing", "PurePathTracing")};
    sdk::REMethodDefinition* get_enabled{method("get_Enabled")};
    sdk::REMethodDefinition* set_enabled{method("set_Enabled")};
    sdk::REMethodDefinition* get_mode{method("get_RaytracingMode")};
    sdk::REMethodDefinition* set_mode{method("set_RaytracingMode")};
    sdk::REMethodDefinition* set_bounce{method("setBounce")};
    sdk::REMethodDefinition* set_samples{method("setSpp")};
    sdk::REMethodDefinition* get_shadows{renderer != nullptr ? renderer->get_method("get_DynamicShadowEnable") : nullptr};
    sdk::REMethodDefinition* set_shadows{renderer != nullptr ? renderer->get_method("set_DynamicShadowEnable") : nullptr};

    sdk::REMethodDefinition* method(const char* name) const { return type != nullptr ? type->get_method(name) : nullptr; }
    bool usable() const { return pure.has_value() && get_enabled != nullptr && set_enabled != nullptr && get_mode != nullptr && set_mode != nullptr; }
};

// The main camera's game object, or null outside of gameplay scenes (the same test REFramework used).
REGameObject* main_camera_object() {
    const auto camera = sdk::get_primary_camera();
    const auto object = camera != nullptr ? camera->get_game_object() : nullptr;

    if (object == nullptr || object->get_transform() == nullptr) {
        return nullptr;
    }

    const auto name = object->get_name();
    return name.starts_with("Main") || name.starts_with("main") || name.contains("DefaultCamera") ? object : nullptr;
}
} // namespace

void PathTracing::update(const PathTracingSettings& settings) {
    static const Engine engine{};
    m_available = engine.usable();

    if (!m_available) {
        return;
    }

    const auto object = main_camera_object();
    auto component = object != nullptr ? (sdk::ManagedObject*)object->get_transform()->find<REComponent>(engine.type->get_type()) : nullptr;
    const auto context = sdk::get_thread_context();

    // The camera changed (a new scene): what we remembered belongs to an object that is gone.
    if (m_component.get() != nullptr && component != m_component.get()) {
        m_component.reset();
        m_created = false;
        m_game_mode.reset();
    }

    if (!settings.enabled || object == nullptr) {
        restore();
        return;
    }

    if (component == nullptr) {
        // The game's own ray tracing is off: the camera has no ray tracer yet.
        component = sdk::call_object_func_easy<sdk::ManagedObject*>(object, "createComponent(System.Type)", engine.type->get_runtime_type());

        if (component == nullptr) {
            return;
        }

        spdlog::info("[PathTracing] Created the camera's ray tracer");
        m_component = component;
        m_created = true;
    } else if (m_component.get() == nullptr) {
        m_component = component;
        m_game_enabled = engine.get_enabled->call<bool>(context, component);
        m_game_mode = engine.get_mode->call<int32_t>(context, component);
        spdlog::info("[PathTracing] On (the game had ray tracing {} in mode {})", m_game_enabled ? "on" : "off", *m_game_mode);
    }

    // Every frame: the games change these themselves from one area to the next.
    engine.set_enabled->call<void>(context, component, true);
    engine.set_mode->call<void>(context, component, *engine.pure);

    if (engine.set_bounce != nullptr) {
        engine.set_bounce->call<void>(context, component, settings.bounces);
    }

    if (engine.set_samples != nullptr) {
        engine.set_samples->call<void>(context, component, settings.samples);
    }

    // Shadows are traced now; the shadow maps would only cost time.
    if (engine.get_shadows != nullptr && engine.set_shadows != nullptr && engine.get_shadows->call<bool>(context)) {
        engine.set_shadows->call<void>(context, false);
        m_shadows_disabled = true;
    }
}

void PathTracing::restore() {
    static const Engine engine{};
    const auto context = sdk::get_thread_context();

    if (const auto component = m_component.get(); component != nullptr) {
        if (m_created) {
            engine.set_enabled->call<void>(context, component, false);
        } else if (m_game_mode) {
            engine.set_mode->call<void>(context, component, *m_game_mode);
            engine.set_enabled->call<void>(context, component, m_game_enabled);
        }

        spdlog::info("[PathTracing] Off");
        m_component.reset();
        m_created = false;
        m_game_mode.reset();
    }

    if (std::exchange(m_shadows_disabled, false) && engine.set_shadows != nullptr) {
        engine.set_shadows->call<void>(context, true);
    }
}
} // namespace ptdlss
