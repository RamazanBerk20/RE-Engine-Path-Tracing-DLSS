#include <atomic>

#include <spdlog/spdlog.h>

#include <utility/FunctionHook.hpp>
#include <utility/Module.hpp>
#include <utility/Scan.hpp>

#include <sdk/Application.hpp>
#include <sdk/SceneManager.hpp>

#include "NativeStage.hpp"

namespace ptdlss::native_stage {
namespace {
// via::render::command::DirectXExtention::ExtentionType
enum class ExtensionType : uint32_t {
    CommandBufferSplitBarrierBegin = 0,
    CommandBufferSplitBarrierEnd = 1,
    DLSSEvaluateSuperSampling = 2,
};

std::unique_ptr<FunctionHook> g_set_dlss_hook{};
std::unique_ptr<FunctionHook> g_emit_extension_hook{};
OnEvaluate g_on_evaluate{};
std::atomic<bool> g_enabled{};
std::atomic<bool> g_before_post_effects{true};
std::atomic<sdk::renderer::layer::Scene*> g_main_scene{};

// via::render::layer::Scene::setDLSS, called every frame with what the camera's RenderOutput asks for
// (always "off" on PC, because the backend reports DLSS as unavailable).
void set_dlss_hook(sdk::renderer::layer::Scene* scene, bool use, bool before_post_effects) {
    // Only the main view: mirrors, scopes and menu model viewers have scene layers of their own.
    if (g_enabled && scene->get_camera() == sdk::get_primary_camera()) {
        g_main_scene = scene;
        use = true;
        before_post_effects = g_before_post_effects;
    } else if (g_main_scene == scene) {
        g_main_scene = nullptr;
    }

    g_set_dlss_hook->get_original<decltype(set_dlss_hook)>()(scene, use, before_post_effects);
}

// via::render::RenderContext: records a DirectXExtention command.
void emit_extension_hook(sdk::renderer::RenderContext* context, ExtensionType type, const Inputs* inputs) {
    const auto scene = g_main_scene.load();

    if (type == ExtensionType::DLSSEvaluateSuperSampling && inputs != nullptr && scene != nullptr && g_enabled) {
        // The backend ignores the engine's own command, so it is simply not recorded.
        g_on_evaluate(context, scene, *inputs);
        return;
    }

    g_emit_extension_hook->get_original<decltype(emit_extension_hook)>()(context, type, inputs);
}

std::optional<uintptr_t> find_function(const char* name, const char* pattern) {
    const auto game = utility::get_executable();
    const auto match = utility::scan(game, pattern);

    if (!match) {
        spdlog::info("[NativeStage] {} not found", name);
        return std::nullopt;
    }

    const auto start = utility::find_function_start(*match);

    if (!start) {
        spdlog::error("[NativeStage] Found {} at {:x} but not the start of its function", name, *match);
        return std::nullopt;
    }

    spdlog::info("[NativeStage] {} @ {:x}", name, *start);
    return start;
}
} // namespace

bool install(OnEvaluate on_evaluate) {
    if (g_set_dlss_hook != nullptr) {
        return true;
    }

    // mov [rcx+468h], dl ; mov [rcx+469h], r8b  (UseDLSS, DLSSBeforePostEffect of the scene layer)
    const auto set_dlss = find_function("Scene::setDLSS", "88 91 68 04 00 00 44 88 81 69 04 00 00");
    // mov edx, 1Dh ; mov rbx, rcx ; lea r8d, [rdx+33h] ; call alloc  (command type 1Dh, 50h bytes)
    const auto emit_extension = find_function("RenderContext::emitDirectXExtention", "BA 1D 00 00 00 48 8B D9 44 8D 42 33 E8");

    if (!set_dlss || !emit_extension) {
        return false;
    }

    g_on_evaluate = std::move(on_evaluate);
    g_emit_extension_hook = std::make_unique<FunctionHook>(*emit_extension, &emit_extension_hook);
    g_set_dlss_hook = std::make_unique<FunctionHook>(*set_dlss, &set_dlss_hook);

    if (!g_emit_extension_hook->create() || !g_set_dlss_hook->create()) {
        spdlog::error("[NativeStage] Failed to hook the engine's DLSS stage");
        g_set_dlss_hook.reset();
        g_emit_extension_hook.reset();
        return false;
    }

    return true;
}

void set_enabled(bool enabled, bool before_post_effects) {
    g_before_post_effects = before_post_effects;
    g_enabled = enabled;
}
} // namespace ptdlss::native_stage
