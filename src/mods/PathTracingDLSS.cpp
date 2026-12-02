#include <filesystem>

#include <spdlog/spdlog.h>

#include <sdk/Renderer.hpp>
#include <sdk/REType.hpp>
#include <sdk/RETypeDefinition.hpp>
#include <sdk/RETypeDB.hpp>

#include <utility/FunctionHook.hpp>

#include "REFramework.hpp"
#include "ScriptRunner.hpp"
#include "PathTracingDLSS.hpp"

std::shared_ptr<PathTracingDLSS>& PathTracingDLSS::get() {
    static auto instance = std::make_shared<PathTracingDLSS>();
    return instance;
}

void PathTracingDLSS::on_config_load(const utility::Config& cfg) {
    for (IModValue& option : m_options) {
        option.config_load(cfg);
    }
}

void PathTracingDLSS::on_config_save(utility::Config& cfg) {
    for (IModValue& option : m_options) {
        option.config_save(cfg);
    }
}

void PathTracingDLSS::on_draw_ui() {
    if (!ImGui::CollapsingHeader("Path Tracing & DLSS")) {
        return;
    }

#ifdef DEVELOPER
    if (ImGui::TreeNode("Developer")) {
        if (ImGui::Button("Dump render layers to log")) {
            dump_render_layers();
        }

        ImGui::TreePop();
    }
#endif
}

void PathTracingDLSS::on_pre_application_entry(void* entry, const char* name, size_t hash) {
    if (hash == "BeginRendering"_fnv) {
        poll_command_file();
    }
}

void PathTracingDLSS::poll_command_file() {
#ifdef DEVELOPER
    const auto now = std::chrono::steady_clock::now();

    if (now - m_last_command_poll < std::chrono::milliseconds{500}) {
        return;
    }

    m_last_command_poll = now;

    // Same key=value format as the main config file, so any option can be set while the game runs.
    const auto path = REFramework::get_persistent_dir("reframework") / "ptdlss_cmd.txt";
    std::error_code ec{};

    if (!std::filesystem::exists(path, ec)) {
        return;
    }

    utility::Config commands{path.string()};
    std::filesystem::remove(path, ec);

    for (IModValue& option : m_options) {
        option.config_load(commands);
    }

    if (commands.get<bool>("PathTracingDLSS_DumpRenderLayers").value_or(false)) {
        dump_render_layers();
    }

    if (const auto needle = commands.get("PathTracingDLSS_FindInTypeDB"); needle.has_value()) {
        find_in_type_db(*needle);
    }

    // A Lua file next to the command file, for poking at the engine while the game runs.
    if (const auto script = commands.get("PathTracingDLSS_RunLua"); script.has_value()) {
        ScriptRunner::get()->with_main_state([&](auto& state) {
            if (state != nullptr) {
                state->run_script((REFramework::get_persistent_dir("reframework") / *script).string());
            }
        });
    }

    // experiment: RE2 only, hardcoded addresses, to see what the engine's own DLSS stage does when forced on
    if (const auto force = commands.get<bool>("PathTracingDLSS_Re2Native"); force.has_value() && sdk::GameIdentity::get().is_re2()) {
        static std::unique_ptr<FunctionHook> set_dlss_hook{};
        static std::unique_ptr<FunctionHook> emit_ext_hook{};
        static bool forced{};
        static bool before_post{};
        static int log_budget{};

        forced = *force;
        before_post = commands.get<bool>("PathTracingDLSS_Re2NativeBefore").value_or(true);
        log_budget = 3;

        if (set_dlss_hook == nullptr) {
            using SetDlss = void (*)(void*, bool, bool);
            set_dlss_hook = std::make_unique<FunctionHook>(0x14285e4f0, (SetDlss)[](void* scene, bool use, bool before) {
                set_dlss_hook->get_original<void(void*, bool, bool)>()(scene, forced ? true : use, forced ? before_post : before);
            });
            set_dlss_hook->create();

            using EmitExt = void (*)(void*, uint32_t, uint64_t*);
            emit_ext_hook = std::make_unique<FunctionHook>(0x142a35090, (EmitExt)[](void* ctx, uint32_t type, uint64_t* desc) {
                if (log_budget > 0 && desc != nullptr) {
                    --log_budget;
                    spdlog::info("[ext] type {} flag {:x} value {:x} size {}x{}", type, (uint8_t)desc[0], (uint32_t)(desc[0] >> 32), (uint32_t)desc[1], (uint32_t)(desc[1] >> 32));

                    for (auto i = 2; i < 7; ++i) {
                        const auto res = (sdk::renderer::Texture*)desc[i];

                        if (res == nullptr || IsBadReadPtr(res, 0x100)) {
                            spdlog::info("[ext]  res{} {:x} unreadable", i, (uintptr_t)res);
                            continue;
                        }

                        const auto tex_desc = res->get_desc();
                        spdlog::info("[ext]  res{} {:x} vtable {:x} as texture: {}x{} fmt {}", i, (uintptr_t)res, *(uintptr_t*)res - 0x140000000, tex_desc->width,
                            tex_desc->height, tex_desc->format);
                    }
                }

                emit_ext_hook->get_original<void(void*, uint32_t, uint64_t*)>()(ctx, type, desc);
            });
            emit_ext_hook->create();
        }
    }

    spdlog::info("[PathTracingDLSS] Ran command file");
#endif
}

void PathTracingDLSS::dump_render_layers() {
    // Reflection properties are read blind here, so every pointer is checked before it is followed.
    const auto readable = [](const void* ptr, size_t size) { return ptr != nullptr && !IsBadReadPtr(ptr, size); };

    const auto describe_state = [&](sdk::renderer::TargetState* state) -> std::string {
        if (!readable(state, 0x60)) {
            return " [unreadable]";
        }

        const auto rtvs = state->get_rtvs_ptr();
        const auto count = state->get_rtv_count();

        if (count > 8 || (count > 0 && !readable(rtvs, count * sizeof(void*)))) {
            return " [not a target state]";
        }

        std::string out{};

        for (uint32_t i = 0; i < count; ++i) {
            const auto rtv = state->get_rtv(i);
            const auto tex = readable(rtv.get(), 0x100) ? rtv->get_texture_d3d12().get() : nullptr;

            if (!readable(tex, 0x100)) {
                out += " [null]";
                continue;
            }

            const auto desc = tex->get_desc();
            const auto container = tex->get_d3d12_resource_container();
            out += std::format(" [{}x{} fmt {} tex {:x} res {:x}]", desc->width, desc->height, desc->format, (uintptr_t)tex,
                (uintptr_t)(readable(container, 0x40) ? container->get_native_resource() : nullptr));
        }

        return out;
    };

    const auto walk = [&](this const auto& self, sdk::renderer::RenderLayer* layer, int depth) -> void {
        const auto indent = std::string(depth * 2, ' ');
        const auto tdef = layer->get_type_definition();

        spdlog::info("[layers] {}{} @ {:x} priority {:x}", indent, tdef != nullptr ? tdef->get_full_name() : "?", (uintptr_t)layer, layer->m_priority);

        if (tdef != nullptr && tdef->get_full_name() == "via.render.layer.Scene") {
            for (const auto name : {"get_Size", "get_PostSize", "get_FilterSize"}) {
                if (const auto method = tdef->get_method(name); method != nullptr) {
                    float size[4]{};
                    method->call<void*>(&size, sdk::get_thread_context(), layer);
                    spdlog::info("[layers] {}  {} = {}x{}", indent, name, size[0], size[1]);
                }
            }

            std::string bytes{};
            for (auto i = 0x440; i < 0x4f0; ++i) {
                bytes += std::format("{:02x}{}", *(uint8_t*)((uintptr_t)layer + i), (i % 8) == 7 ? " " : "");
            }
            spdlog::info("[layers] {}  +0x440: {}", indent, bytes);
        }

        for (auto t = tdef != nullptr ? tdef->get_type() : nullptr; t != nullptr; t = t->get_super()) {
            const auto vars = utility::re_type::get_variables(t);

            for (auto i = 0; vars != nullptr && i < vars->get_num(); ++i) {
                const auto var = vars->data->descriptors[i];

                if (var == nullptr || var->get_name() == nullptr || var->get_typeName() == nullptr) {
                    continue;
                }

                if (std::string_view{var->get_typeName()}.find("TargetState") == std::string_view::npos) {
                    continue;
                }

                const auto state = ((::REManagedObject*)layer)->get_reflection_property<sdk::renderer::TargetState*>(var);

                if (state != nullptr) {
                    spdlog::info("[layers] {}  .{} ({}) @ {:x}:{}", indent, var->get_name(), var->get_typeName(), (uintptr_t)state, describe_state(state));
                }
            }
        }

        for (auto child : layer->get_layers()) {
            if (child != nullptr) {
                self(child, depth + 1);
            }
        }
    };

    if (const auto root = sdk::renderer::get_root_layer(); root != nullptr) {
        walk(root, 0);
    } else {
        spdlog::info("[layers] No root layer");
    }
}

void PathTracingDLSS::find_in_type_db(std::string_view needle) {
    const auto contains = [&](std::string_view haystack) {
        return std::ranges::search(haystack, needle, [](char a, char b) { return std::tolower(a) == std::tolower(b); }).begin() != haystack.end();
    };

    const auto tdb = sdk::RETypeDB::get();

    for (uint32_t i = 0; i < tdb->get_num_types(); ++i) {
        const auto t = tdb->get_type(i);

        if (t == nullptr || t->get_name() == nullptr) {
            continue;
        }

        const auto type_name = t->get_full_name();

        if (contains(type_name)) {
            spdlog::info("[typedb] type {}", type_name);
        }

        for (auto& method : t->get_methods()) {
            if (method.get_name() != nullptr && contains(method.get_name())) {
                std::string params{};

                for (auto param : method.get_param_types()) {
                    params += (params.empty() ? "" : ", ") + (param != nullptr ? param->get_full_name() : std::string{"?"});
                }

                const auto ret = method.get_return_type();
                spdlog::info("[typedb] method {} {}::{}({}) @ {:x}", ret != nullptr ? ret->get_full_name() : "?", type_name, method.get_name(), params,
                    (uintptr_t)method.get_function());
            }
        }

        for (auto field : t->get_fields()) {
            if (field != nullptr && field->get_name() != nullptr && contains(field->get_name())) {
                spdlog::info("[typedb] field {}::{}", type_name, field->get_name());
            }
        }
    }

    spdlog::info("[typedb] search for '{}' done", needle);
}
