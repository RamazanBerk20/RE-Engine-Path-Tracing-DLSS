#pragma once

#include <atomic>
#include <chrono>

#include <sdk/intrusive_ptr.hpp>

#include "Mod.hpp"
#include "ptdlss/NativeStage.hpp"
#include "ptdlss/Upscaler.hpp"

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
    void on_scene_layer_update(sdk::renderer::layer::Scene* scene, void* render_context) override;

private:
    enum class Quality : int32_t { Auto, DLAA, Quality, Balanced, Performance, UltraPerformance };

    // Once per frame on the game's main thread: brings up Streamline and the engine hooks when the device
    // exists, and makes the engine render at the resolution the chosen quality needs.
    void update_upscaling();
    Quality resolve_quality() const;
    void set_render_scale(float scale);

    // The engine reached the point of its frame where the upscaled image is needed (see NativeStage).
    void on_native_evaluate(sdk::renderer::RenderContext* context, sdk::renderer::layer::Scene* scene, const ptdlss::native_stage::Inputs& inputs);
    // A tiny engine texture in the format of `like`, for CmdListHook markers.
    sdk::renderer::Texture* get_placeholder(size_t slot, sdk::renderer::Texture* like);

    // Dev tooling: logs every render layer with its render targets, to find where each game draws what.
    void dump_render_layers();
    // Dev tooling: logs every type, method and field of the game's type database whose name contains the text.
    void find_in_type_db(std::string_view needle);
    // Dev tooling: runs commands from reframework/ptdlss_cmd.txt so settings can be driven without the menu.
    void poll_command_file();

    std::chrono::steady_clock::time_point m_last_command_poll{};

    bool m_tried_setup{};
    bool m_native_stage{};
    bool m_upscaling_active{};
    std::optional<float> m_game_render_scale{}; // the game's own value, put back when upscaling is turned off
    std::atomic<uint32_t> m_output_height{};
    std::atomic<float> m_render_scale{1.0f};
    uint32_t m_jitter_index{};
    Vector2f m_jitter{};                      // this frame's image offset in render pixels
    std::optional<Matrix4x4f> m_previous_view{};
    std::atomic<float> m_near{0.1f};
    std::atomic<float> m_far{1000.0f};

    ptdlss::Upscaler m_upscaler{};

    struct Placeholder {
        sdk::renderer::Texture* texture{};
        uint32_t format{};
    };
    std::array<Placeholder, 5> m_placeholders{};

    const ModToggle::Ptr m_sr_enabled{ModToggle::create(generate_name("SuperResolution"), false)};
    const ModCombo::Ptr m_sr_quality{ModCombo::create(generate_name("SuperResolutionQuality"),
        {"Auto", "DLAA", "Quality", "Balanced", "Performance", "Ultra Performance"}, (int32_t)Quality::Auto)};
    // Index 0 is NVIDIA's default for the quality mode; the rest are the model presets A to M in order.
    const ModCombo::Ptr m_sr_preset{ModCombo::create(generate_name("SuperResolutionPreset"),
        {"Auto", "A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L", "M"}, 0)};

    // Tuning values for bring-up, set through the command file.
    const ModToggle::Ptr m_dev_log_motion{ModToggle::create(generate_name("DevLogMotion"), false)};
    const ModToggle::Ptr m_dev_before_post{ModToggle::create(generate_name("DevBeforePostEffects"), true)};
    const ModSlider::Ptr m_dev_motion_scale_x{ModSlider::create(generate_name("DevMotionScaleX"), -4.0f, 4.0f, 1.0f)};
    const ModSlider::Ptr m_dev_motion_scale_y{ModSlider::create(generate_name("DevMotionScaleY"), -4.0f, 4.0f, 1.0f)};
    const ModSlider::Ptr m_dev_jitter_scale_x{ModSlider::create(generate_name("DevJitterScaleX"), -4.0f, 4.0f, 1.0f)};
    const ModSlider::Ptr m_dev_jitter_scale_y{ModSlider::create(generate_name("DevJitterScaleY"), -4.0f, 4.0f, 1.0f)};

    ValueList m_options{
        *m_sr_enabled,
        *m_sr_quality,
        *m_sr_preset,
    };

    ValueList m_dev_options{
        *m_dev_log_motion,
        *m_dev_before_post,
        *m_dev_motion_scale_x,
        *m_dev_motion_scale_y,
        *m_dev_jitter_scale_x,
        *m_dev_jitter_scale_y,
    };
};
