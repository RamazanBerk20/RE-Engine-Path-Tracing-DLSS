#include <filesystem>

#include <spdlog/spdlog.h>

#include <sdk/Renderer.hpp>
#include <sdk/REType.hpp>
#include <sdk/RETypeDefinition.hpp>
#include <sdk/RETypeDB.hpp>

#include <sdk/Application.hpp>
#include <sdk/SceneManager.hpp>

#include "REFramework.hpp"
#include "ptdlss/CmdListHook.hpp"
#include "ptdlss/ShaderSwap.hpp"
#include "ScriptRunner.hpp"
#include "Graphics.hpp"
#include "PathTracingDLSS.hpp"
#include "ptdlss/Re4SaveScan.hpp"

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
    // Dev: everything unfolded, for screenshots of the whole menu.
    const auto unfold = [this] {
        if (m_dev_open_menu->value()) {
            ImGui::SetNextItemOpen(true);
        }
    };

    unfold();

    if (!ImGui::CollapsingHeader("Path Tracing & DLSS")) {
        return;
    }

    namespace streamline = ptdlss::streamline;

    // One line that says why a feature cannot be used, or nothing when it can.
    const auto unavailable = [&](sl::Feature feature, const char* name) {
        if (!g_framework->is_dx12()) {
            ImGui::TextWrapped("Needs DirectX 12. Switch the game's graphics API to DirectX 12.");
            return true;
        }

        if (m_tried_setup && !streamline::is_supported(feature)) {
            ImGui::TextWrapped("%s is not available on this system. The log has the reason.", name);
            return true;
        }

        return false;
    };

    ImGui::PushID("PathTracingDLSS");

    unfold();


    if (ImGui::TreeNode("Path Tracing")) {
        if (!m_path_tracing.is_available()) {
            ImGui::TextWrapped("This version of the game has no path tracer.");
        } else {
            m_pt_enabled->draw("Enabled");
            m_pt_samples->draw("Samples per pixel");
            m_pt_bounces->draw("Bounces");

        }

        ImGui::TreePop();
    }

    unfold();


    if (ImGui::TreeNode("DLSS Super Resolution")) {
        if (!unavailable(sl::kFeatureDLSS, "DLSS")) {
            m_sr_enabled->draw("Enabled");
            m_sr_quality->draw("Quality");
            m_sr_sharpness->draw("Sharpness");

            unfold();


            if (ImGui::TreeNode("Advanced")) {
                m_sr_model->draw("Model");
                m_sr_preset->draw("Preset");

                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("A fixed preset overrides Model. E and F are CNN models, J to M are transformer models.\nThe others no longer exist and fall back to NVIDIA's default.");
                }

                ImGui::TreePop();
            }
        }

        ImGui::TreePop();
    }

    unfold();


    if (ImGui::TreeNode("DLSS Ray Reconstruction")) {
        if (!unavailable(sl::kFeatureDLSS_RR, "Ray Reconstruction")) {
            m_rr_enabled->draw("Enabled");
            ImGui::TextWrapped("Denoises ray traced lighting and upscales in one step, in place of Super Resolution. Uses its Quality and Sharpness.");

            if (m_pt_enabled->value() && !m_rr_enabled->value()) {
                ImGui::TextWrapped("Kept on while Path Tracing is enabled, which is too noisy without it.");
            }
        }

        ImGui::TreePop();
    }

    unfold();


    if (ImGui::TreeNode("DLSS Frame Generation")) {
        if (!unavailable(sl::kFeatureDLSS_G, "Frame Generation")) {
            m_fg_enabled->draw("Enabled");
            m_fg_multiplier->draw("Multiplier");

            const auto info = streamline::frame_generation_info();

            if (info.max_generated_frames != 0 && m_fg_multiplier->value() > (int32_t)info.max_generated_frames) {
                ImGui::TextWrapped("This graphics card generates up to %ux.", info.max_generated_frames + 1);
            }

            if (m_fg_multiplier->value() == 0) {
                ImGui::TextWrapped("Auto generates as many frames as fit your display's refresh rate.");
            }
        }

        ImGui::TreePop();
    }

    unfold();


    if (ImGui::TreeNode("NVIDIA Reflex")) {
        if (!unavailable(sl::kFeatureReflex, "Reflex")) {
            m_reflex->draw("Low latency");

            if (m_fg_enabled->value() && m_reflex->value() == 0) {
                ImGui::TextWrapped("Kept on while Frame Generation is enabled, which needs it.");
            }
        }

        ImGui::TreePop();
    }

    unfold();


    if (ImGui::TreeNode("Game Effects")) {
        ImGui::TextWrapped("Chosen here, these win over the game's own options menu.");

        for (size_t i = 0; i < m_effects.size(); ++i) {
            if (m_game_settings.has((ptdlss::GameSettings::Effect)i)) {
                m_effects[i]->draw(ptdlss::GameSettings::EFFECT_NAMES[i]);
            }
        }

        unfold();

        if (ImGui::TreeNode("Strength")) {
            ImGui::TextWrapped("1 is as strong as the game has the effect.");

            for (size_t i = 0; i < m_strengths.size(); ++i) {
                if (m_game_settings.has_strength((ptdlss::GameSettings::Effect)i)) {
                    m_strengths[i]->draw(ptdlss::GameSettings::EFFECT_NAMES[i]);
                }
            }

            ImGui::TreePop();
        }

        ImGui::TextDisabled("Engine settings found with the help of JoHien's Graphics Enhancement scripts.");
        ImGui::TreePop();
    }

#ifdef DEVELOPER
    unfold();

    if (ImGui::TreeNode("Developer")) {
        if (ImGui::Button("Dump render layers to log")) {
            dump_render_layers();
        }

        for (IModValue& option : m_dev_options) {
            option.draw(dynamic_cast<ModValue<bool>*>(&option) != nullptr ? "toggle" : "value");
        }

        ImGui::TreePop();
    }
#endif

    ImGui::PopID();
}

void PathTracingDLSS::on_scene_layer_update(sdk::renderer::layer::Scene* scene, void* render_context) {
    if (!m_upscaling_active || m_stage->engine_jitters() || scene->get_camera() != sdk::get_primary_camera()) {
        return;
    }

    // The engine's own sub-pixel jitter belongs to its TAA and is off while its DLSS stage runs; the missing
    // backend would have provided it. Ours goes into the same three constant blocks the engine's TAA jitters.
    const auto main = scene->get_scene_info();

    if (main == nullptr) {
        return;
    }

    static const auto halton = [](uint32_t index, uint32_t base) {
        auto result = 0.0f;
        auto fraction = 1.0f;

        for (; index > 0; index /= base) {
            fraction /= (float)base;
            result += fraction * (float)(index % base);
        }

        return result;
    };

    const auto scale = m_render_scale.load();
    const auto phases = std::max<uint32_t>(8, (uint32_t)std::ceil(8.0f / (scale * scale))); // DLSS's recommended sequence length
    const auto index = (m_jitter_index++ % phases) + 1;

    // Offset of the image in render pixels, x to the right and y down.
    m_jitter = {halton(index, 2) - 0.5f, halton(index, 3) - 0.5f};

    if (m_dev_no_jitter->value()) {
        m_jitter = {}; // dev: tells sub-pixel aliasing apart from noise
    }

    float size[4]{};
    static const auto get_size = sdk::find_method_definition("via.render.layer.Scene", "get_Size");

    if (get_size == nullptr) {
        return;
    }

    get_size->call<void*>(&size, sdk::get_thread_context(), scene);

    if (size[0] < 1.0f || size[1] < 1.0f) {
        return;
    }

    // Clip space spans 2 units over the image, with y up.
    const auto x = -2.0f * m_jitter.x / size[0];
    const auto y = 2.0f * m_jitter.y / size[1];
    const auto previous_view = std::exchange(m_previous_view, main->view_matrix);

    for (const auto name : {"SceneInfo", "DepthDistortionSceneInfo", "ZPrepassSceneInfo"}) {
        const auto info = scene->get_reflection_property<sdk::renderer::SceneInfo*>(name);

        if (info == nullptr) {
            continue;
        }

        // The previous frame gets this frame's offset too, so motion vectors do not contain the jitter.
        if (previous_view) {
            Matrix4x4f offset{0.0f};
            offset[2][0] = x;
            offset[2][1] = y;
            info->old_view_projection_matrix += offset * *previous_view;
        }

        info->projection_matrix[2][0] += x;
        info->projection_matrix[2][1] += y;
        info->inverse_projection_matrix = glm::inverse(info->projection_matrix);
        info->view_projection_matrix = info->projection_matrix * info->view_matrix;
        info->inverse_view_projection_matrix = glm::inverse(info->view_projection_matrix);
    }
}

bool PathTracingDLSS::on_pre_post_effect_layer_draw(sdk::renderer::layer::PostEffect* layer, void* render_context) {
    const auto scene = (sdk::renderer::layer::Scene*)layer->get_parent();

    if (m_upscaling_active && scene != nullptr && scene->get_camera() == sdk::get_primary_camera()) {
        // Where the engine's bloom comes before DLSS it would spread a firefly into a glowing square.
        if (m_path_tracing.is_active() && !m_stage->post_effects_after() && !m_dev_keep_fireflies->value()) {
            remove_fireflies(scene, (sdk::renderer::RenderContext*)render_context);
        }

        return m_stage->on_pre_post_effects(scene, (sdk::renderer::RenderContext*)render_context);
    }

    return true;
}

void PathTracingDLSS::remove_fireflies(sdk::renderer::layer::Scene* scene, sdk::renderer::RenderContext* context) {
    const auto texture = [](sdk::renderer::TargetState* state) -> sdk::renderer::Texture* {
        const auto rtv = state != nullptr ? state->get_rtv(0) : nullptr;
        return rtv != nullptr ? rtv->get_texture_d3d12().get() : nullptr;
    };
    const auto native = [](sdk::renderer::Texture* texture) -> ID3D12Resource* {
        const auto container = texture != nullptr ? texture->get_d3d12_resource_container() : nullptr;
        return container != nullptr ? container->get_native_resource() : nullptr;
    };

    const auto image = texture(scene->get_hdr_target());
    const auto motion = texture(scene->get_motion_vectors_state());
    const auto image_placeholder = image != nullptr ? get_placeholder(11, image) : nullptr;
    const auto motion_placeholder = motion != nullptr ? get_placeholder(12, motion) : nullptr;

    if (native(image) == nullptr || native(motion) == nullptr || native(image_placeholder) == nullptr || native(motion_placeholder) == nullptr) {
        return;
    }

    // Each "copy" makes the engine put its texture into a known state; none of them is really performed.
    context->copy_texture(motion_placeholder, motion);
    ptdlss::CmdListHook::push({m_frame_index, native(motion_placeholder), native(motion)});
    context->copy_texture(image_placeholder, image);
    ptdlss::CmdListHook::push({m_frame_index, native(image_placeholder), native(image),
        [this, image = native(image), motion = native(motion)](ID3D12GraphicsCommandList* list) { m_upscaler.remove_fireflies(list, image, motion); }});
    m_fireflies_frame = m_frame_index;
}

std::optional<sl::Constants> PathTracingDLSS::make_constants(sdk::renderer::layer::Scene* scene, uint32_t width, uint32_t height, Vector2f motion_scale, Vector2f jitter, bool reset) {
    // glm matrices (column vectors, column-major) have the same bytes as Streamline's (row vectors, row-major).
    const auto to_sl = [](const Matrix4x4f& m) {
        sl::float4x4 out{};
        memcpy(&out, &m, sizeof(out));
        return out;
    };

    // Camera data without the jitter.
    const auto info = scene->get_jitter_disable_scene_info();

    if (info == nullptr || width == 0 || height == 0) {
        return std::nullopt;
    }

    const auto& projection = info->projection_matrix;
    const auto clip_to_prev_clip = info->old_view_projection_matrix * info->inverse_view_projection_matrix;
    const auto& camera = info->inverse_view_matrix;

    sl::Constants constants{};
    constants.cameraViewToClip = to_sl(projection);
    constants.clipToCameraView = to_sl(info->inverse_projection_matrix);
    constants.clipToPrevClip = to_sl(clip_to_prev_clip);
    constants.prevClipToClip = to_sl(glm::inverse(clip_to_prev_clip));
    constants.jitterOffset = {jitter.x, jitter.y};
    // Streamline wants motion as a fraction of the image.
    constants.mvecScale = {motion_scale.x / (float)width, motion_scale.y / (float)height};
    constants.cameraPinholeOffset = {0.0f, 0.0f};
    constants.cameraRight = {camera[0][0], camera[0][1], camera[0][2]};
    constants.cameraUp = {camera[1][0], camera[1][1], camera[1][2]};
    constants.cameraFwd = {-camera[2][0], -camera[2][1], -camera[2][2]};
    constants.cameraPos = {camera[3][0], camera[3][1], camera[3][2]};
    constants.cameraNear = m_near;
    constants.cameraFar = m_far;
    constants.cameraFOV = 2.0f * std::atan(1.0f / projection[1][1]);
    constants.cameraAspectRatio = projection[1][1] / projection[0][0];
    constants.motionVectorsInvalidValue = 0.0f;
    constants.depthInverted = sl::Boolean::eTrue;
    constants.cameraMotionIncluded = sl::Boolean::eTrue;
    constants.motionVectors3D = sl::Boolean::eFalse;
    constants.reset = reset ? sl::Boolean::eTrue : sl::Boolean::eFalse;
    constants.orthographicProjection = sl::Boolean::eFalse;
    constants.motionVectorsDilated = sl::Boolean::eFalse;
    constants.motionVectorsJittered = sl::Boolean::eFalse;
    return constants;
}

bool PathTracingDLSS::on_pre_overlay_layer_draw(sdk::renderer::layer::Overlay* layer, void* render_context) {
    const auto scene = (sdk::renderer::layer::Scene*)layer->get_parent();

    if (scene == nullptr || scene->get_camera() != sdk::get_primary_camera()) {
        return true;
    }

    const auto native = [](sdk::renderer::Texture* texture) -> ID3D12Resource* {
        const auto container = texture != nullptr ? texture->get_d3d12_resource_container() : nullptr;
        return container != nullptr ? container->get_native_resource() : nullptr;
    };

#ifdef DEVELOPER
    if (static bool recording{}; std::exchange(recording, m_frame_recorder.is_active()) != m_frame_recorder.is_active()) {
        spdlog::info("[PathTracingDLSS] recording {} at frame {}", m_frame_recorder.is_active() ? "starts" : "ends", m_frame_index);
    }

    if (m_frame_recorder.is_active()) {
        const auto state = scene->get_target_state("PostMainTarget");
        const auto view = state != nullptr ? state->get_rtv(0) : nullptr;
        const auto image = view != nullptr ? view->get_texture_d3d12().get() : nullptr;
        const auto placeholder = image != nullptr ? get_placeholder(10, image) : nullptr;

        if (native(image) != nullptr && native(placeholder) != nullptr) {
            ((sdk::renderer::RenderContext*)render_context)->copy_texture(placeholder, image);
            ptdlss::CmdListHook::push({m_frame_index, native(placeholder), native(image),
                [this, frame = native(image)](ID3D12GraphicsCommandList* list) { m_frame_recorder.capture(list, frame); }});
        }
    }
#endif

    // The scene is finished and the GUI not drawn yet: the moment to hand Frame Generation this frame's depth
    // and motion vectors.
    if (!m_frame_generation_active) {
        return true;
    }

    const auto context = (sdk::renderer::RenderContext*)render_context;
    const auto depth = scene->get_depth_stencil();
    const auto motion_state = scene->get_motion_vectors_state();
    const auto motion_rtv = motion_state != nullptr ? motion_state->get_rtv(0) : nullptr;
    const auto motion = motion_rtv != nullptr ? motion_rtv->get_texture_d3d12().get() : nullptr;
    const auto display_state = scene->get_target_state("PostMainTarget");
    const auto display_rtv = display_state != nullptr ? display_state->get_rtv(0) : nullptr;
    const auto display = display_rtv != nullptr ? display_rtv->get_texture_d3d12().get() : nullptr;
    const auto jittered = scene->get_scene_info();
    const auto unjittered = scene->get_jitter_disable_scene_info();

    if (depth == nullptr || motion == nullptr || display == nullptr || jittered == nullptr || unjittered == nullptr) {
        return true;
    }

    const auto depth_placeholder = get_placeholder(5, depth);
    const auto motion_placeholder = get_placeholder(6, motion);
    const auto display_placeholder = get_placeholder(7, display);

    for (const auto texture : {depth, motion, display, depth_placeholder, motion_placeholder, display_placeholder}) {
        if (native(texture) == nullptr) {
            return true;
        }
    }

    ptdlss::FrameGenFrame frame{};
    frame.token = ptdlss::streamline::frame();
    frame.depth = native(depth);
    frame.motion = native(motion);
    frame.hudless = native(display);
    frame.render_width = motion->get_desc()->width;
    frame.render_height = motion->get_desc()->height;

    // Whatever jitters the camera this frame (the mod, the engine's TAA or its FSR 2 mode) does it by offsetting
    // the projection: clip space spans 2 units over the image, with y up.
    const Vector2f jitter{
        (jittered->projection_matrix[2][0] - unjittered->projection_matrix[2][0]) * -0.5f * (float)frame.render_width,
        (jittered->projection_matrix[2][1] - unjittered->projection_matrix[2][1]) * 0.5f * (float)frame.render_height,
    };

    // The engine's velocity target is in clip space units too.
    const auto constants = make_constants(scene, frame.render_width, frame.render_height,
        {(float)frame.render_width * 0.5f, (float)frame.render_height * -0.5f}, jitter, false);

    if (!constants) {
        return true;
    }

    frame.constants = *constants;

    // The games letterbox the scene to 16:9 inside the window.
    const auto scene_width = display->get_desc()->width;
    const auto scene_height = display->get_desc()->height;
    const auto window_width = (std::max)(g_framework->get_d3d12_hook()->get_display_width(), scene_width);
    const auto window_height = (std::max)(g_framework->get_d3d12_hook()->get_display_height(), scene_height);
    frame.scene_in_backbuffer = {(window_height - scene_height) / 2, (window_width - scene_width) / 2, scene_width, scene_height};

    // Each "copy" makes the engine put its texture into a known state; none of them is really performed.
    context->copy_texture(depth_placeholder, depth);
    ptdlss::CmdListHook::push({m_frame_index, native(depth_placeholder), frame.depth});
    context->copy_texture(display_placeholder, display);
    ptdlss::CmdListHook::push({m_frame_index, native(display_placeholder), frame.hudless});
    context->copy_texture(motion_placeholder, motion);
    ptdlss::CmdListHook::push({m_frame_index, native(motion_placeholder), frame.motion, [this, frame](ID3D12GraphicsCommandList* list) { m_frame_gen_inputs.capture(list, frame); }});
    return true;
}

bool PathTracingDLSS::on_pre_gui_draw_element(REComponent* gui_element, void* primitive_context) {
#ifdef DEVELOPER
    // Dev: every GUI element that gets drawn, once, with how its view adapts to the screen's aspect ratio.
    if (m_dev_log_gui->value() && gui_element != nullptr) {
        static std::unordered_set<std::string> seen{};
        const auto object = gui_element->get_game_object();

        if (object != nullptr && seen.insert(std::string{object->get_name()}).second) {
            const auto view = sdk::call_object_func_easy<REManagedObject*>(gui_element, "get_View");
            std::string description{"no view"};

            if (view != nullptr) {
                description = std::format("view type {} adjust {} scale {} anchor {}", sdk::call_object_func_easy<int32_t>(view, "get_ViewType"),
                    sdk::call_object_func_easy<bool>(view, "get_ResolutionAdjust"), sdk::call_object_func_easy<int32_t>(view, "get_ResAdjustScale"),
                    sdk::call_object_func_easy<int32_t>(view, "get_ResAdjustAnchor"));
            }

            spdlog::info("[gui] {}: {}", object->get_name(), description);
        }
    }
#endif

    return true;
}

void PathTracingDLSS::on_pre_application_entry(void* entry, const char* name, size_t hash) {
    namespace streamline = ptdlss::streamline;

    // The engine's frame: read input (UpdateHID), simulate, then record the frame for the renderer between
    // BeginRendering and EndRendering. Reflex delays the start of the frame so that input is read as late as possible.
    switch (hash) {
    case "UpdateHID"_fnv:
        streamline::begin_frame();
        break;
    case "LockScene"_fnv:
        streamline::set_marker(sl::PCLMarker::eSimulationEnd);
        streamline::set_marker(sl::PCLMarker::eRenderSubmitStart);
        break;
    case "BeginRendering"_fnv:
        ++m_frame_index;
        poll_command_file();

        if (m_frame_index % 600 == 0) {
            if (const auto report = ptdlss::take_re4_save_scan_report(); !report.empty()) {
                spdlog::info("[SaveScan] {}", report);
            }
        }

        m_path_tracing.update({m_pt_enabled->value(), m_pt_samples->value(), m_pt_bounces->value()});
        ptdlss::shader_swap::set_path_tracing(m_path_tracing.is_active() && !m_dev_original_tracer->value());
        update_upscaling();
        update_game_settings();
        update_latency();
        break;
    default:
        break;
    }
}

void PathTracingDLSS::on_application_entry(void* entry, const char* name, size_t hash) {
    if (hash == "EndRendering"_fnv) {
        ptdlss::streamline::set_marker(sl::PCLMarker::eRenderSubmitEnd);
    }
}

void PathTracingDLSS::update_latency() {
    namespace streamline = ptdlss::streamline;

    if (!streamline::is_attached()) {
        return;
    }

    const auto frame_generation = m_fg_enabled->value() && streamline::is_supported(sl::kFeatureDLSS_G);
    // Frame Generation does not work without Reflex.
    const auto reflex = frame_generation && m_reflex->value() == 0 ? 1 : m_reflex->value();

    static constexpr sl::ReflexMode MODES[]{sl::ReflexMode::eOff, sl::ReflexMode::eLowLatency, sl::ReflexMode::eLowLatencyWithBoost};
    streamline::set_reflex(MODES[reflex]);

    const auto info = streamline::frame_generation_info();
    const auto multiplier = m_fg_multiplier->value();
    const auto automatic = multiplier == 0;
    const auto generated = automatic && !info.dynamic_supported ? auto_generated_frames(info.max_generated_frames) : (uint32_t)(std::max)(multiplier, 1);
    streamline::set_frame_generation({frame_generation, automatic, generated});
    m_frame_generation_active = frame_generation;
}

uint32_t PathTracingDLSS::auto_generated_frames(uint32_t max_generated) {
    const auto now = std::chrono::steady_clock::now();
    const auto frame_time = std::chrono::duration<float>(now - m_last_frame_time).count();
    m_last_frame_time = now;

    if (frame_time > 0.0f && frame_time < 0.5f) {
        m_rendered_fps += (1.0f / frame_time - m_rendered_fps) * 0.05f;
    }

    if (now - m_last_auto_decision < std::chrono::milliseconds{500}) {
        return m_auto_generated;
    }

    m_last_auto_decision = now;

    DEVMODEW mode{};
    mode.dmSize = sizeof(mode);
    const auto refresh = EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &mode) && mode.dmDisplayFrequency > 1 ? (float)mode.dmDisplayFrequency : 60.0f;

    // Generating one more frame also slows rendering down a little, so the two thresholds cannot both hold
    // for neighbouring multipliers and the choice does not flip back and forth.
    const auto presented = (float)(m_auto_generated + 1);

    if (m_auto_generated < (std::max)(max_generated, 1u) && m_rendered_fps * (presented + 1.0f) <= refresh * 0.97f) {
        ++m_auto_generated;
    } else if (m_auto_generated > 1 && m_rendered_fps * presented > refresh * 1.1f) {
        --m_auto_generated;
    }

    return m_auto_generated;
}

PathTracingDLSS::Quality PathTracingDLSS::resolve_quality() const {
    const auto quality = (Quality)m_sr_quality->value();

    if (quality != Quality::Auto) {
        return quality;
    }

    // NVIDIA's guidance: the higher the output resolution, the lower the input can be.
    const auto height = m_output_height.load();

    if (height > 2160) {
        return Quality::UltraPerformance;
    }

    return height > 1440 ? Quality::Performance : Quality::Quality;
}

bool PathTracingDLSS::ray_reconstruction() const {
    // A path traced image is too noisy to show without it.
    return (m_rr_enabled->value() || (m_pt_enabled->value() && m_path_tracing.is_available())) && ptdlss::streamline::is_supported(sl::kFeatureDLSS_RR);
}

void PathTracingDLSS::update_upscaling() {
    if (!g_framework->is_dx12()) {
        return;
    }

    const auto device = g_framework->get_d3d12_hook()->get_device();

    if (device == nullptr) {
        return;
    }

    if (!m_tried_setup) {
        m_tried_setup = true;

        // Streamline is normally up already, from the moment the game created its device.
        if (ptdlss::streamline::init() && ptdlss::streamline::attach(device) && ptdlss::CmdListHook::install(device)) {
            m_stage = ptdlss::create_stage([this](auto context, auto scene, const auto& inputs) { on_stage_evaluate(context, scene, inputs); });
        }
    }

    if (m_stage == nullptr) {
        return;
    }

    static constexpr float SCALES[]{1.0f, 1.0f, 2.0f / 3.0f, 0.58f, 0.5f, 1.0f / 3.0f};
    // Ray Reconstruction upscales as well, so either one makes the engine render at the lower resolution.
    const auto active = (m_sr_enabled->value() && ptdlss::streamline::is_supported(sl::kFeatureDLSS)) ||
                        ray_reconstruction();

    m_render_scale = SCALES[(int32_t)resolve_quality()];
    m_stage->update(active, m_render_scale);

    if (active) {
        if (const auto camera = sdk::get_primary_camera(); camera != nullptr) {
            m_near = sdk::call_object_func_easy<float>(camera, "get_NearClipPlane");
            m_far = sdk::call_object_func_easy<float>(camera, "get_FarClipPlane");
        }
    }

    m_upscaling_active = active;
}

void PathTracingDLSS::update_game_settings() {
    ptdlss::GameSettings::Request request{};
    request.upscaling = m_upscaling_active;
    request.replace_antialiasing = m_stage != nullptr && !m_stage->uses_game_upscaler();

    request.own_depth_of_field = m_upscaling_active && m_stage != nullptr &&
                                 m_stage->replaces_depth_of_field(m_pt_enabled->value() && m_path_tracing.is_available());

    for (size_t i = 0; i < m_effects.size(); ++i) {
        request.effects[i] = (ptdlss::GameSettings::Choice)m_effects[i]->value();
        request.strengths[i] = m_strengths[i]->value();
    }

    m_game_settings.update(request);

    const auto lens = m_game_settings.lens().value_or(ptdlss::GameSettings::Lens{});
    m_lens_focus = lens.focus;
    m_lens_sensor = lens.sensor;
    m_lens_f_number = lens.f_number;
}

sdk::renderer::Texture* PathTracingDLSS::get_placeholder(size_t slot, sdk::renderer::Texture* like) {
    auto& placeholder = m_placeholders[slot];
    const auto like_desc = like->get_desc();

    if (placeholder.texture != nullptr && placeholder.format == like_desc->format) {
        return placeholder.texture;
    }

    // The engine's texture description is larger than the part the SDK names; copy all of it.
    uint8_t desc[0x80]{};
    memcpy(desc, like_desc, sizeof(desc));

    const auto new_desc = (sdk::renderer::Texture::Desc*)desc;
    new_desc->width = 8;
    new_desc->height = 8;
    new_desc->mip = 1;

    // shortcut: a replaced placeholder is never released because queued render commands may still name it;
    // formats only change with a graphics setting, so this leaks a handful of 8x8 textures at most.
    placeholder.texture = sdk::renderer::create_texture(new_desc);
    placeholder.format = like_desc->format;

    if (placeholder.texture != nullptr) {
        if (const auto container = placeholder.texture->get_d3d12_resource_container(); container != nullptr) {
            ptdlss::CmdListHook::add_placeholder(container->get_native_resource());
        }
    }

    return placeholder.texture;
}

void PathTracingDLSS::on_stage_evaluate(sdk::renderer::RenderContext* context, sdk::renderer::layer::Scene* scene, const ptdlss::StageInputs& inputs) {
    const auto native = [](sdk::renderer::Texture* texture) -> ID3D12Resource* {
        const auto container = texture != nullptr ? texture->get_d3d12_resource_container() : nullptr;
        return container != nullptr ? container->get_native_resource() : nullptr;
    };

    // Rendering at display size: the engine has one image and DLSS anti-aliases it in place.
    const auto in_place = inputs.color == inputs.output;

    sdk::renderer::Texture* const textures[]{inputs.color, inputs.depth, inputs.motion, inputs.exposure, inputs.output};
    ID3D12Resource* resources[std::size(textures)]{};
    sdk::renderer::Texture* placeholders[std::size(textures)]{};

    for (size_t i = 0; i < std::size(textures); ++i) {
        if (textures[i] == nullptr && i == 3) {
            continue; // exposure is optional
        }

        resources[i] = native(textures[i]);
        placeholders[i] = textures[i] != nullptr ? get_placeholder(i, textures[i]) : nullptr;

        if (resources[i] == nullptr || native(placeholders[i]) == nullptr) {
            spdlog::debug("[PathTracingDLSS] frame {} skipped: no texture {}", m_frame_index, i);
            return;
        }
    }

    const auto output_desc = inputs.output->get_desc();
    m_output_height = output_desc->height;

    // While the engine changes resolution its sizes and textures disagree for a frame or two. DLSS reading past
    // the end of a texture faults the GPU, so such a frame is left to the engine's own image.
    for (const auto texture : {inputs.color, inputs.depth, inputs.motion}) {
        const auto desc = texture->get_desc();

        if (inputs.width == 0 || inputs.height == 0 || desc->width < inputs.width || desc->height < inputs.height) {
            spdlog::debug("[PathTracingDLSS] frame {} skipped: {}x{} wanted from a {}x{} texture", m_frame_index, inputs.width, inputs.height, desc->width, desc->height);
            return;
        }
    }

    if (output_desc->width < inputs.width || output_desc->height < inputs.height) {
        spdlog::debug("[PathTracingDLSS] frame {} skipped: output {}x{} smaller than {}x{}", m_frame_index, output_desc->width, output_desc->height, inputs.width, inputs.height);
        return;
    }

    // When upscaling comes on (Ray Reconstruction with Path Tracing, say) the engine renders a few more frames at
    // display size. DLSS shown them makes a feature for display size that Streamline replaces three frames later,
    // and replacing a feature that new froze RE7 for good. Those frames need no upscaling: the engine's own image
    // stays. A game that never lowers its size still gets DLSS after a second or so.
    if (!in_place || m_render_scale > 0.99f) {
        m_display_size_frames = 0;
    } else if (++m_display_size_frames < 60) {
        return;
    }

    ptdlss::UpscaleFrame frame{};
    frame.token = ptdlss::streamline::frame();
    frame.color = resources[0];
    frame.depth = resources[1];
    frame.motion = resources[2];
    frame.exposure = resources[3];
    frame.output = resources[4];
    frame.render_width = inputs.width;
    frame.render_height = inputs.height;
    frame.restore_fireflies = m_fireflies_frame == m_frame_index;

    // The mode follows the resolution the engine really rendered this frame at, which lags a setting change.
    const auto ratio = (float)inputs.height / (float)output_desc->height;
    const auto mode = ratio > 0.9f ? sl::DLSSMode::eDLAA : ratio > 0.62f ? sl::DLSSMode::eMaxQuality : ratio > 0.54f ? sl::DLSSMode::eBalanced :
                      ratio > 0.4f ? sl::DLSSMode::eMaxPerformance : sl::DLSSMode::eUltraPerformance;
    auto preset = (sl::DLSSPreset)m_sr_preset->value(); // the combo is in the enum's order

    if (preset == sl::DLSSPreset::eDefault && m_sr_model->value() != 0) {
        // The CNN models that are left: F for the two extremes, E for everything between. K is the transformer.
        const auto extreme = mode == sl::DLSSMode::eDLAA || mode == sl::DLSSMode::eUltraPerformance;
        preset = m_sr_model->value() == 2 ? sl::DLSSPreset::ePresetK : extreme ? sl::DLSSPreset::ePresetF : sl::DLSSPreset::ePresetE;
    }

    frame.sharpness = m_sr_sharpness->value();

    if (const float f_number = m_lens_f_number, sensor = m_lens_sensor, focus = m_lens_focus; f_number > 0.0f && sensor > 0.0f) {
        // A thin lens: what is infinitely far away is blurred over focal length^2 / (f-number * (focus - focal
        // length)) of the sensor. Taken as the radius, which is what matches the look of the engine's own.
        const auto info = scene->get_jitter_disable_scene_info();
        const auto unproject = info != nullptr ? info->inverse_projection_matrix : Matrix4x4f{};
        const auto focal_length = info != nullptr ? 0.5f * sensor * info->projection_matrix[1][1] : 0.0f;
        const auto strength = m_strengths[(size_t)ptdlss::GameSettings::Effect::DepthOfField]->value();

        if (info != nullptr && focus > focal_length && unproject[3][2] != 0.0f) {
            frame.dof_radius = strength * focal_length * focal_length / (f_number * (focus - focal_length)) / sensor * (float)output_desc->height;
            frame.dof_focus = focus;
            frame.dof_inverse_distance[0] = unproject[2][3] / unproject[3][2];
            frame.dof_inverse_distance[1] = unproject[3][3] / unproject[3][2];
        }
    }

    auto& options = frame.options;
    options.mode = mode;
    options.outputWidth = output_desc->width;
    options.outputHeight = output_desc->height;
    options.colorBuffersHDR = sl::Boolean::eTrue;
    options.dlaaPreset = preset;
    options.qualityPreset = preset;
    options.balancedPreset = preset;
    options.performancePreset = preset;
    options.ultraPerformancePreset = preset;

    const auto constants = make_constants(scene, inputs.width, inputs.height,
        {inputs.motion_scale.x * m_dev_motion_scale_x->value(), inputs.motion_scale.y * m_dev_motion_scale_y->value()},
        {inputs.jitter.value_or(m_jitter).x * m_dev_jitter_scale_x->value(), inputs.jitter.value_or(m_jitter).y * m_dev_jitter_scale_y->value()}, inputs.reset);

    if (!constants) {
        spdlog::debug("[PathTracingDLSS] frame {} skipped: no camera", m_frame_index);
        return;
    }

    frame.constants = *constants;
    frame.constants.motionVectorsJittered = inputs.motion_jittered ? sl::Boolean::eTrue : sl::Boolean::eFalse;

    // Ray Reconstruction also wants to know what the surfaces are made of: the second and third G-buffer textures.
    sdk::renderer::Texture* gbuffer[2]{};
    sdk::renderer::Texture* gbuffer_placeholders[2]{};

    if (ray_reconstruction()) {
        const auto state = scene->get_target_state("GBufferTarget");
        auto usable = state != nullptr && state->get_rtv_count() >= 3;

        for (size_t i = 0; usable && i < 2; ++i) {
            const auto view = state->get_rtv((int32_t)i + 1);
            gbuffer[i] = view != nullptr ? view->get_texture_d3d12().get() : nullptr;
            gbuffer_placeholders[i] = gbuffer[i] != nullptr ? get_placeholder(8 + i, gbuffer[i]) : nullptr;
            usable = native(gbuffer[i]) != nullptr && native(gbuffer_placeholders[i]) != nullptr && gbuffer[i]->get_desc()->width >= inputs.width &&
                     gbuffer[i]->get_desc()->height >= inputs.height;
        }

        if (usable) {
            frame.ray_reconstruction = true;
            frame.gbuffer_base_color = native(gbuffer[0]);
            frame.gbuffer_normal = native(gbuffer[1]);
            memcpy(frame.camera_right, &constants->cameraRight, sizeof(frame.camera_right));
            memcpy(frame.camera_up, &constants->cameraUp, sizeof(frame.camera_up));
            memcpy(frame.camera_forward, &constants->cameraFwd, sizeof(frame.camera_forward));
            frame.guide_view = (int32_t)m_dev_guide_view->value();
            frame.guide_gain = m_dev_guide_gain->value();
        }
    }

#ifdef DEVELOPER
    if (m_dev_log_motion->value()) {
        // Where the point at the screen centre was last frame, far away so only camera rotation counts.
        const auto info = scene->get_jitter_disable_scene_info();
        const auto previous = info->old_view_projection_matrix * info->inverse_view_projection_matrix * Vector4f{0.0f, 0.0f, 0.0001f, 1.0f};
        frame.log_motion = true;
        frame.expected_motion[0] = previous.x / previous.w;
        frame.expected_motion[1] = previous.y / previous.w;
    }

    // A few frames now and then, and the first ones after a change of size.
    static uint32_t logged_width{};
    static uint32_t burst{};
    static uint64_t logged_frame{};

    if (std::exchange(logged_width, inputs.width) != inputs.width || m_frame_index - std::exchange(logged_frame, m_frame_index) > 1) {
        burst = 6;
    }

    if (static uint32_t frames{}; frames++ % 240 < 4 || (burst > 0 && burst-- > 0)) {
        spdlog::info("[PathTracingDLSS] frame {} ({}): {}x{} (texture {}x{} format {}) -> {}x{} jitter ({}, {}) reset {} in place {} exposure {} depth format {} lens {} m f/{} {} m blur {} px", frames, m_frame_index, inputs.width, inputs.height,
            inputs.color->get_desc()->width, inputs.color->get_desc()->height, (uint32_t)inputs.color->get_desc()->format,
            output_desc->width, output_desc->height, constants->jitterOffset.x, constants->jitterOffset.y, inputs.reset, in_place, inputs.exposure != nullptr,
            (uint32_t)resources[1]->GetDesc().Format, m_lens_focus.load(), m_lens_f_number.load(), m_lens_sensor.load(), frame.dof_radius);
    }
#endif

    if (m_dev_skip_evaluate->value()) {
        return;
    }

    // Each "copy" makes the engine put its texture into a known state; none of them is really performed.
    for (size_t i = in_place ? 1 : 0; i < 4; ++i) {
        if (textures[i] != nullptr) {
            context->copy_texture(placeholders[i], textures[i]);
            ptdlss::CmdListHook::push({m_frame_index, native(placeholders[i]), resources[i]});
        }
    }

    for (size_t i = 0; frame.ray_reconstruction && i < 2; ++i) {
        context->copy_texture(gbuffer_placeholders[i], gbuffer[i]);
        ptdlss::CmdListHook::push({m_frame_index, native(gbuffer_placeholders[i]), native(gbuffer[i])});
    }

    context->copy_texture(inputs.output, placeholders[4]);
    ptdlss::CmdListHook::push({m_frame_index, resources[4], native(placeholders[4]), [this, frame](ID3D12GraphicsCommandList* list) { m_upscaler.evaluate(list, frame); }});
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

    for (IModValue& option : m_dev_options) {
        option.config_load(commands);
    }

    Graphics::get()->on_config_load(commands); // the ultrawide options, for testing them without the menu

    if (commands.get<bool>("PathTracingDLSS_DumpRenderLayers").value_or(false)) {
        dump_render_layers();
    }

    if (const auto needle = commands.get("PathTracingDLSS_FindInTypeDB"); needle.has_value()) {
        find_in_type_db(*needle);
    }

    if (const auto ms = commands.get("PathTracingDLSS_TraceCommands"); ms.has_value()) {
        ptdlss::CmdListHook::trace(REFramework::get_persistent_dir("reframework") / "cmdtrace.txt", std::chrono::milliseconds{std::clamp(std::atoi(ms->c_str()), 1, 1000)});
    }

    // REFramework's "Reset scripts" button: other mods' scripts read their settings files only when they start.
    if (commands.get<bool>("PathTracingDLSS_ResetScripts").value_or(false)) {
        ScriptRunner::get()->reset_scripts();
    }

    // A Lua file next to the command file, for poking at the engine while the game runs.
    if (const auto frames = commands.get("PathTracingDLSS_RecordFrames"); frames.has_value()) {
        // PathTracingDLSS_RecordAt=<x>,<y>: a full size window with that top left corner instead of the whole frame.
        std::optional<std::array<uint32_t, 2>> crop{};

        if (const auto at = commands.get("PathTracingDLSS_RecordAt"); at.has_value()) {
            if (uint32_t x{}, y{}; sscanf_s(at->c_str(), "%u,%u", &x, &y) == 2) {
                crop = std::array{x, y};
            }
        }

        m_frame_recorder.start((uint32_t)std::clamp(std::atoi(frames->c_str()), 1, 6000), REFramework::get_persistent_dir("reframework") / "frames.raw", crop);
    }

    if (const auto script = commands.get("PathTracingDLSS_RunLua"); script.has_value()) {
        ScriptRunner::get()->with_main_state([&](auto& state) {
            if (state != nullptr) {
                state->run_script((REFramework::get_persistent_dir("reframework") / *script).string());
            }
        });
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
