#pragma once

#include <atomic>
#include <chrono>

#include <sdk/intrusive_ptr.hpp>

#include "Mod.hpp"
#include "ptdlss/FrameGenInputs.hpp"
#include "ptdlss/FrameRecorder.hpp"
#include "ptdlss/GameSettings.hpp"
#include "ptdlss/PathTracing.hpp"
#include "ptdlss/Stage.hpp"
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
    void on_application_entry(void* entry, const char* name, size_t hash) override;
    void on_scene_layer_update(sdk::renderer::layer::Scene* scene, void* render_context) override;
    bool on_pre_post_effect_layer_draw(sdk::renderer::layer::PostEffect* layer, void* render_context) override;
    bool on_pre_overlay_layer_draw(sdk::renderer::layer::Overlay* layer, void* render_context) override;
    bool on_pre_gui_draw_element(REComponent* gui_element, void* primitive_context) override;

private:
    enum class Quality : int32_t { Auto, DLAA, Quality, Balanced, Performance, UltraPerformance };

    // Once per frame on the game's main thread: brings up the game's upscale stage when the device exists, and
    // makes the engine render at the resolution the chosen quality needs.
    void update_upscaling();
    Quality resolve_quality() const;
    // Ray Reconstruction runs: chosen by the user, or forced by Path Tracing.
    bool ray_reconstruction() const;
    // Reflex and Frame Generation settings, once per frame on the main thread.
    void update_latency();
    void update_game_settings();
    // "Auto" where the driver cannot choose the multiplier itself (Linux): as many generated frames as fit
    // under the display's refresh rate.
    uint32_t auto_generated_frames(uint32_t max_generated);

    // The engine reached the point of its frame where the upscaled image is needed (see Stage).
    void on_stage_evaluate(sdk::renderer::RenderContext* context, sdk::renderer::layer::Scene* scene, const ptdlss::StageInputs& inputs);
    // The camera data Streamline wants with every frame. Sizes and motion scale are in render pixels.
    std::optional<sl::Constants> make_constants(sdk::renderer::layer::Scene* scene, uint32_t width, uint32_t height, Vector2f motion_scale, Vector2f jitter, bool reset);
    // Takes path tracing fireflies out of the scene image before the engine's post effects (see Upscaler).
    void remove_fireflies(sdk::renderer::layer::Scene* scene, sdk::renderer::RenderContext* context);
    // A tiny engine texture in the format of `like`, for CmdListHook markers.
    sdk::renderer::Texture* get_placeholder(size_t slot, sdk::renderer::Texture* like);

    // Dev tooling: logs every render layer with its render targets, to find where each game draws what.
    void dump_render_layers();
    // Dev tooling: logs every type, method and field of the game's type database whose name contains the text.
    void find_in_type_db(std::string_view needle);
    // Dev tooling: runs commands from reframework/ptdlss_cmd.txt so settings can be driven without the menu.
    void poll_command_file();

    std::chrono::steady_clock::time_point m_last_command_poll{};

    uint64_t m_frame_index{}; // frames recorded so far
    bool m_tried_setup{};
    std::unique_ptr<ptdlss::Stage> m_stage{};
    bool m_upscaling_active{};
    std::atomic<uint32_t> m_output_height{};
    std::atomic<float> m_render_scale{1.0f};
    uint32_t m_display_size_frames{}; // in a row at display size while a lower one is asked for, see on_stage_evaluate
    uint32_t m_jitter_index{};
    Vector2f m_jitter{};                      // this frame's image offset in render pixels
    std::optional<Matrix4x4f> m_previous_view{};
    std::atomic<float> m_near{0.1f};
    std::atomic<float> m_far{1000.0f};
    // The lens for the mod's own depth of field; an f-number of 0 while there is none.
    std::atomic<float> m_lens_focus{};
    std::atomic<float> m_lens_f_number{};
    std::atomic<float> m_lens_sensor{};
    uint64_t m_fireflies_frame{}; // the last frame remove_fireflies worked on

    ptdlss::Upscaler m_upscaler{};
    ptdlss::PathTracing m_path_tracing{};
    ptdlss::GameSettings m_game_settings{};
    ptdlss::FrameRecorder m_frame_recorder{}; // dev

    struct Placeholder {
        sdk::renderer::Texture* texture{};
        uint32_t format{};
    };
    std::array<Placeholder, 13> m_placeholders{};
    ptdlss::FrameGenInputs m_frame_gen_inputs{};
    bool m_frame_generation_active{};
    std::chrono::steady_clock::time_point m_last_frame_time{};
    std::chrono::steady_clock::time_point m_last_auto_decision{};
    float m_rendered_fps{60.0f};
    uint32_t m_auto_generated{1};

    const ModToggle::Ptr m_pt_enabled{ModToggle::create(generate_name("PathTracing"), false)};
    const ModCombo::Ptr m_pt_samples{ModCombo::create(generate_name("PathTracingSamples"),
        {std::begin(ptdlss::PathTracing::SAMPLES), std::end(ptdlss::PathTracing::SAMPLES)}, 0)};
    const ModCombo::Ptr m_pt_bounces{ModCombo::create(generate_name("PathTracingBounces"),
        {std::begin(ptdlss::PathTracing::BOUNCES), std::end(ptdlss::PathTracing::BOUNCES)}, 2)};

    const ModToggle::Ptr m_sr_enabled{ModToggle::create(generate_name("SuperResolution"), false)};
    const ModCombo::Ptr m_sr_quality{ModCombo::create(generate_name("SuperResolutionQuality"),
        {"Auto", "DLAA", "Quality", "Balanced", "Performance", "Ultra Performance"}, (int32_t)Quality::Auto)};
    // Index 0 is NVIDIA's default for the quality mode; the rest are the model presets A to M in order.
    const ModCombo::Ptr m_sr_preset{ModCombo::create(generate_name("SuperResolutionPreset"),
        {"Auto", "A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L", "M"}, 0)};

    const ModCombo::Ptr m_sr_model{ModCombo::create(generate_name("SuperResolutionModel"), {"Auto", "CNN (older)", "Transformer (newer)"}, 0)};
    const ModSlider::Ptr m_sr_sharpness{ModSlider::create(generate_name("SuperResolutionSharpness"), 0.0f, 1.0f, 0.3f)};

    const ModToggle::Ptr m_rr_enabled{ModToggle::create(generate_name("RayReconstruction"), false)};

    // One per GameSettings::Effect, in its order.
    static inline const std::vector<std::string> EFFECT_CHOICES{std::begin(ptdlss::GameSettings::CHOICE_NAMES), std::end(ptdlss::GameSettings::CHOICE_NAMES)};
    const std::array<ModCombo::Ptr, (size_t)ptdlss::GameSettings::Effect::Count> m_effects{
        ModCombo::create(generate_name("MotionBlur"), EFFECT_CHOICES, 0),
        ModCombo::create(generate_name("DepthOfField"), EFFECT_CHOICES, 0),
        ModCombo::create(generate_name("Bloom"), EFFECT_CHOICES, 0),
        ModCombo::create(generate_name("LensFlare"), EFFECT_CHOICES, 0),
        ModCombo::create(generate_name("FilmGrain"), EFFECT_CHOICES, 0),
        ModCombo::create(generate_name("LensDistortion"), EFFECT_CHOICES, 0),
        ModCombo::create(generate_name("ChromaticAberration"), EFFECT_CHOICES, 0),
    };
    // 1 is as strong as the game has the effect.
    const std::array<ModSlider::Ptr, (size_t)ptdlss::GameSettings::Effect::Count> m_strengths{
        ModSlider::create(generate_name("MotionBlurStrength"), 0.0f, 2.0f, 1.0f),
        ModSlider::create(generate_name("DepthOfFieldStrength"), 0.0f, 2.0f, 1.0f),
        ModSlider::create(generate_name("BloomStrength"), 0.0f, 2.0f, 1.0f),
        ModSlider::create(generate_name("LensFlareStrength"), 0.0f, 2.0f, 1.0f),
        ModSlider::create(generate_name("FilmGrainStrength"), 0.0f, 2.0f, 1.0f),
        ModSlider::create(generate_name("LensDistortionStrength"), 0.0f, 2.0f, 1.0f),
        ModSlider::create(generate_name("ChromaticAberrationStrength"), 0.0f, 2.0f, 1.0f),
    };


    const ModCombo::Ptr m_reflex{ModCombo::create(generate_name("Reflex"), {"Off", "On", "On + Boost"}, 1)};
    const ModToggle::Ptr m_fg_enabled{ModToggle::create(generate_name("FrameGeneration"), false)};
    // Index 0 lets the driver choose the multiplier; the rest are 2x to 6x in order.
    const ModCombo::Ptr m_fg_multiplier{ModCombo::create(generate_name("FrameGenerationMultiplier"), {"Auto", "2x", "3x", "4x", "5x", "6x"}, 1)};

    // Tuning values for bring-up, set through the command file.
    const ModToggle::Ptr m_dev_skip_evaluate{ModToggle::create(generate_name("DevSkipEvaluate"), false)};
    const ModToggle::Ptr m_dev_open_menu{ModToggle::create(generate_name("DevOpenMenu"), false)};
    const ModToggle::Ptr m_dev_log_gui{ModToggle::create(generate_name("DevLogGui"), false)};
    const ModToggle::Ptr m_dev_log_motion{ModToggle::create(generate_name("DevLogMotion"), false)};
    const ModToggle::Ptr m_dev_keep_fireflies{ModToggle::create(generate_name("DevKeepFireflies"), false)};
    const ModToggle::Ptr m_dev_original_tracer{ModToggle::create(generate_name("DevOriginalTracer"), false)};
    const ModToggle::Ptr m_dev_no_jitter{ModToggle::create(generate_name("DevNoJitter"), false)};
    const ModSlider::Ptr m_dev_motion_scale_x{ModSlider::create(generate_name("DevMotionScaleX"), -4.0f, 4.0f, 1.0f)};
    const ModSlider::Ptr m_dev_motion_scale_y{ModSlider::create(generate_name("DevMotionScaleY"), -4.0f, 4.0f, 1.0f)};
    const ModSlider::Ptr m_dev_jitter_scale_x{ModSlider::create(generate_name("DevJitterScaleX"), -4.0f, 4.0f, 1.0f)};
    const ModSlider::Ptr m_dev_guide_view{ModSlider::create(generate_name("DevGuideView"), 0.0f, 16.0f, 0.0f)};
    const ModSlider::Ptr m_dev_guide_gain{ModSlider::create(generate_name("DevGuideGain"), 0.0f, 16.0f, 1.0f)};
    const ModSlider::Ptr m_dev_jitter_scale_y{ModSlider::create(generate_name("DevJitterScaleY"), -4.0f, 4.0f, 1.0f)};

    ValueList m_options{
        *m_pt_enabled,
        *m_pt_samples,
        *m_pt_bounces,
        *m_sr_enabled,
        *m_sr_quality,
        *m_sr_preset,
        *m_sr_model,
        *m_sr_sharpness,
        *m_rr_enabled,
        *m_effects[0],
        *m_effects[1],
        *m_effects[2],
        *m_effects[3],
        *m_effects[4],
        *m_effects[5],
        *m_effects[6],
        *m_strengths[0],
        *m_strengths[1],
        *m_strengths[2],
        *m_strengths[3],
        *m_strengths[4],
        *m_strengths[5],
        *m_strengths[6],
        *m_reflex,
        *m_fg_enabled,
        *m_fg_multiplier,
    };

    ValueList m_dev_options{
        *m_dev_skip_evaluate,
        *m_dev_open_menu,
        *m_dev_log_gui,
        *m_dev_log_motion,
        *m_dev_keep_fireflies,
        *m_dev_original_tracer,
        *m_dev_no_jitter,
        *m_dev_motion_scale_x,
        *m_dev_motion_scale_y,
        *m_dev_jitter_scale_x,
        *m_dev_jitter_scale_y,
        *m_dev_guide_view,
        *m_dev_guide_gain,
    };
};
