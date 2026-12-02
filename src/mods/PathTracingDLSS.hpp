#pragma once

#include <chrono>

#include "Mod.hpp"

// Path tracing, DLSS Super Resolution, Ray Reconstruction, Frame Generation and Reflex.
// Everything the user can change lives under the one "Path Tracing & DLSS" header.
class PathTracingDLSS : public Mod {
public:
    static std::shared_ptr<PathTracingDLSS>& get();

    std::string_view get_name() const override { return "PathTracingDLSS"; }

    void on_config_load(const utility::Config& cfg) override;
    void on_config_save(utility::Config& cfg) override;
    void on_draw_ui() override;
    void on_pre_application_entry(void* entry, const char* name, size_t hash) override;

private:
    // Dev tooling: logs every render layer with its render targets, to find where each game draws what.
    void dump_render_layers();
    // Dev tooling: logs every type, method and field of the game's type database whose name contains the text.
    void find_in_type_db(std::string_view needle);
    // Dev tooling: runs commands from reframework/ptdlss_cmd.txt so settings can be driven without the menu.
    void poll_command_file();

    std::chrono::steady_clock::time_point m_last_command_poll{};

    ValueList m_options{};
};
