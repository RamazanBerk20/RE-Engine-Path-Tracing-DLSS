#include <spdlog/spdlog.h>

#include <utility/Module.hpp>
#include <utility/Scan.hpp>

#include <sdk/GameIdentity.hpp>
#include <sdk/RETypeDB.hpp>

#include "Stage.hpp"

namespace ptdlss {
std::unique_ptr<Stage> create_stage(OnEvaluate on_evaluate) {
    const auto& game = sdk::GameIdentity::get();

    if (game.is_re4()) {
        return create_re4_stage(std::move(on_evaluate));
    }

    if (game.is_re8()) {
        return create_re8_stage(std::move(on_evaluate));
    }

    return create_native_stage(std::move(on_evaluate));
}

std::optional<uintptr_t> find_function(const char* name, const char* pattern, bool at_start) {
    const auto match = utility::scan(utility::get_executable(), pattern);

    if (!match) {
        spdlog::info("[Stage] {} not found", name);
        return std::nullopt;
    }

    const auto start = at_start ? match : utility::find_function_start(*match);

    if (!start) {
        spdlog::error("[Stage] Found {} at {:x} but not the start of its function", name, *match);
        return std::nullopt;
    }

    spdlog::info("[Stage] {} @ {:x}", name, *start);
    return start;
}

sdk::renderer::Texture* texture_of_view(void* view, sdk::renderer::Texture* known) {
    if (view == nullptr || known == nullptr) {
        return nullptr;
    }

    // Where a view keeps its texture differs per engine build and per kind of view; every texture shares one
    // vtable though, so the first pointer to an object with it is the one.
    const auto vtable = *(void**)known;

    for (size_t offset = 0x10; offset < 0x100; offset += sizeof(void*)) {
        const auto candidate = *(void***)((uintptr_t)view + offset);

        if (candidate != nullptr && !IsBadReadPtr(candidate, sizeof(void*)) && *candidate == vtable) {
            return (sdk::renderer::Texture*)candidate;
        }
    }

    return nullptr;
}

::REManagedObject* get_render_config() {
    static const auto renderer_t = sdk::find_type_definition("via.render.Renderer");
    static const auto get_config = renderer_t != nullptr ? renderer_t->get_method("get_RenderConfig") : nullptr;

    if (get_config == nullptr) {
        return nullptr;
    }

    return get_config->call<::REManagedObject*>(sdk::get_thread_context(), renderer_t->get_instance());
}
} // namespace ptdlss
