#include <spdlog/spdlog.h>

#include <sl_helpers.h>

#include "ComputePass.hpp"
#include "Upscaler.hpp"
#include "shaders/dof.inc"
#include "shaders/firefly.inc"
#include "shaders/guides.inc"
#include "shaders/restore.inc"
#include "shaders/sharpen.inc"
#include "shaders/show.inc"

namespace ptdlss {
namespace {
ComputePass g_sharpen{g_sharpen_shader};
ComputePass g_dof{g_dof_shader};
ComputePass g_guides{g_guides_shader};
ComputePass g_firefly{g_firefly_shader};
ComputePass g_restore{g_restore_shader};
#ifdef DEVELOPER
ComputePass g_show{g_show_shader};
#endif

constexpr auto SHADER_RESOURCE = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;

void transition(ID3D12GraphicsCommandList* list, ID3D12Resource* resource, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) {
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = resource;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = before;
    barrier.Transition.StateAfter = after;
    list->ResourceBarrier(1, &barrier);
}

bool same_options(const sl::DLSSOptions& a, const sl::DLSSOptions& b) {
    return a.mode == b.mode && a.outputWidth == b.outputWidth && a.outputHeight == b.outputHeight && a.colorBuffersHDR == b.colorBuffersHDR &&
           a.useAutoExposure == b.useAutoExposure && a.dlaaPreset == b.dlaaPreset && a.qualityPreset == b.qualityPreset &&
           a.balancedPreset == b.balancedPreset && a.performancePreset == b.performancePreset && a.ultraPerformancePreset == b.ultraPerformancePreset;
}
} // namespace

bool Upscaler::ensure_output(ID3D12GraphicsCommandList* list, ID3D12Resource* like) {
    std::erase_if(m_retired, [](auto& retired) { return --retired.second == 0; });

    auto desc = like->GetDesc();

    if (m_output != nullptr) {
        const auto current = m_output->GetDesc();

        if (current.Width == desc.Width && current.Height == desc.Height && current.Format == desc.Format) {
            return true;
        }
    }

    ComPtr<ID3D12Device> device{};
    list->GetDevice(IID_PPV_ARGS(&device));

    desc.MipLevels = 1;
    desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    desc.Alignment = 0;

    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;

    // Command lists recorded for earlier frames may not have run on the GPU yet and still use the old texture.
    // Direct3D 12 does not keep it alive for them, so it is only let go a good number of frames later.
    if (m_output != nullptr) {
        m_retired.emplace_back(std::move(m_output), RETIRE_FRAMES);
        m_retired.emplace_back(std::move(m_sharpened), RETIRE_FRAMES);
    }

    if (const auto hr = device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr, IID_PPV_ARGS(&m_output));
        FAILED(hr) || FAILED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr, IID_PPV_ARGS(&m_sharpened)))) {
        m_output.Reset();
        spdlog::error("[Upscaler] Failed to create the {}x{} output texture (format {}): {:x}", desc.Width, desc.Height, (uint32_t)desc.Format, (uint32_t)hr);
        return false;
    }

    m_output->SetName(L"PathTracingDLSS upscaled output");
    spdlog::info("[Upscaler] Created {}x{} output texture, format {}", desc.Width, desc.Height, (uint32_t)desc.Format);
    return true;
}

bool Upscaler::ensure_guides(ID3D12GraphicsCommandList* list, uint32_t width, uint32_t height) {
    if (m_diffuse_albedo != nullptr) {
        const auto current = m_diffuse_albedo->GetDesc();

        if (current.Width == width && current.Height == height) {
            return true;
        }
    }

    ComPtr<ID3D12Device> device{};
    list->GetDevice(IID_PPV_ARGS(&device));

    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;

    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width = width;
    desc.Height = height;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.SampleDesc.Count = 1;
    desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

    const std::pair<ComPtr<ID3D12Resource>*, DXGI_FORMAT> guides[]{
        {&m_diffuse_albedo, DXGI_FORMAT_R8G8B8A8_UNORM},
        {&m_specular_albedo, DXGI_FORMAT_R8G8B8A8_UNORM},
        {&m_normal_roughness, DXGI_FORMAT_R16G16B16A16_FLOAT},
    };

    for (const auto& [guide, format] : guides) {
        // Same reason as for the output: earlier frames may still be using the old one.
        if (*guide != nullptr) {
            m_retired.emplace_back(std::move(*guide), RETIRE_FRAMES);
        }

        desc.Format = format;

        if (FAILED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr, IID_PPV_ARGS(guide->ReleaseAndGetAddressOf())))) {
            spdlog::error("[Upscaler] Failed to create a {}x{} guide texture", width, height);
            m_diffuse_albedo.Reset();
            return false;
        }
    }

    return true;
}

// Leaves the guides readable (SHADER_RESOURCE); the caller puts them back.
bool Upscaler::make_guides(ID3D12GraphicsCommandList* list, const UpscaleFrame& frame) {
    if (!ensure_guides(list, frame.render_width, frame.render_height)) {
        return false;
    }

    const float constants[]{
        frame.camera_right[0], frame.camera_right[1], frame.camera_right[2], 0.0f,
        frame.camera_up[0], frame.camera_up[1], frame.camera_up[2], 0.0f,
        frame.camera_forward[0], frame.camera_forward[1], frame.camera_forward[2], 0.0f,
    };

    transition(list, frame.gbuffer_base_color, D3D12_RESOURCE_STATE_COPY_SOURCE, SHADER_RESOURCE);
    transition(list, frame.gbuffer_normal, D3D12_RESOURCE_STATE_COPY_SOURCE, SHADER_RESOURCE);
    const auto made = g_guides.dispatch(list, {{frame.gbuffer_base_color}, {frame.gbuffer_normal}},
        {m_diffuse_albedo.Get(), m_specular_albedo.Get(), m_normal_roughness.Get()}, constants, frame.render_width, frame.render_height);

    for (const auto guide : {m_diffuse_albedo.Get(), m_specular_albedo.Get(), m_normal_roughness.Get()}) {
        transition(list, guide, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, SHADER_RESOURCE);
    }

#ifdef DEVELOPER
    if (made && frame.guide_view != 0) {
        const float show[]{(float)frame.guide_view, (float)frame.render_width / (float)frame.options.outputWidth,
            (float)frame.render_height / (float)frame.options.outputHeight, frame.guide_gain,
            frame.camera_forward[0], frame.camera_forward[1], frame.camera_forward[2], 0.0f,
            frame.camera_right[0], frame.camera_right[1], frame.camera_right[2], 0.0f};

        transition(list, frame.motion, D3D12_RESOURCE_STATE_COPY_SOURCE, SHADER_RESOURCE);
        g_show.dispatch(list, {{frame.gbuffer_base_color}, {frame.gbuffer_normal}, {frame.motion}, {m_diffuse_albedo.Get()}, {m_specular_albedo.Get()}, {m_normal_roughness.Get()}},
            {m_output.Get()}, show, frame.options.outputWidth, frame.options.outputHeight);
        transition(list, frame.motion, SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_SOURCE);
    }
#endif

    transition(list, frame.gbuffer_base_color, SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_SOURCE);
    transition(list, frame.gbuffer_normal, SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_SOURCE);
    return made;
}

// Dev tool: copies one motion vector texel per frame into a readback buffer and logs the one copied three
// frames ago (long enough for the GPU to have run it) with what the camera matrices predicted for it.
void Upscaler::log_motion(ID3D12GraphicsCommandList* list, const UpscaleFrame& frame) {
    const auto slot = m_motion_frame++ % std::size(m_motion_readback);
    auto& buffer = m_motion_readback[slot];

    if (buffer == nullptr) {
        ComPtr<ID3D12Device> device{};
        list->GetDevice(IID_PPV_ARGS(&device));

        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_READBACK;

        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Width = 256;
        desc.Height = 1;
        desc.DepthOrArraySize = 1;
        desc.MipLevels = 1;
        desc.SampleDesc.Count = 1;
        desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

        if (FAILED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&buffer)))) {
            return;
        }
    } else {
        uint16_t* data{};
        const D3D12_RANGE range{0, 8};

        if (SUCCEEDED(buffer->Map(0, &range, (void**)&data))) {
            const auto half_to_float = [](uint16_t h) {
                const auto exponent = (h >> 10) & 0x1f;
                const auto mantissa = h & 0x3ff;
                const auto value = exponent == 0 ? std::ldexp((float)mantissa, -24) : std::ldexp((float)(mantissa | 0x400), exponent - 25);
                return (h & 0x8000) != 0 ? -value : value;
            };
            const auto is_float = frame.motion->GetDesc().Format == DXGI_FORMAT_R16G16_FLOAT;
            const auto value = [&](size_t i) { return is_float ? half_to_float(data[i]) : (float)(int16_t)data[i] / 32767.0f; };

            if (m_motion_frame % 30 == 0) {
                spdlog::info("[Upscaler] motion at centre: texture ({}, {}, {}, {}) expected clip ({}, {}) render {}x{}", value(0), value(1),
                    is_float ? 0.0f : value(2), is_float ? 0.0f : value(3), m_motion_expected[slot][0], m_motion_expected[slot][1], frame.render_width, frame.render_height);
            }

            buffer->Unmap(0, nullptr);
        }
    }

    m_motion_expected[slot][0] = frame.expected_motion[0];
    m_motion_expected[slot][1] = frame.expected_motion[1];

    D3D12_TEXTURE_COPY_LOCATION dst{};
    dst.pResource = buffer.Get();
    dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dst.PlacedFootprint.Footprint = {frame.motion->GetDesc().Format, 1, 1, 1, 256};

    D3D12_TEXTURE_COPY_LOCATION src{};
    src.pResource = frame.motion;
    src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;

    const D3D12_BOX box{frame.render_width / 2, frame.render_height / 2, 0, frame.render_width / 2 + 1, frame.render_height / 2 + 1, 1};
    list->CopyTextureRegion(&dst, 0, 0, 0, &src, &box);
}

void Upscaler::evaluate(ID3D12GraphicsCommandList* list, const UpscaleFrame& frame) {
    std::scoped_lock _{m_mutex};

    if (frame.log_motion) {
        log_motion(list, frame);
    }

    const auto fail = [&](const char* what, sl::Result result) {
        if (!m_logged_error) {
            spdlog::error("[Upscaler] {} failed: {}", what, sl::getResultAsStr(result));
            m_logged_error = true;
        }
    };

    // Last line of defence against a size mismatch (see PathTracingDLSS::on_stage_evaluate): the textures as
    // Direct3D sees them must cover what DLSS is told to read and write.
    const auto covers = [](ID3D12Resource* resource, uint32_t width, uint32_t height) {
        const auto desc = resource->GetDesc();
        return desc.Width >= width && desc.Height >= height;
    };

    if (!covers(frame.color, frame.render_width, frame.render_height) || !covers(frame.depth, frame.render_width, frame.render_height) ||
        !covers(frame.motion, frame.render_width, frame.render_height) || !covers(frame.output, frame.options.outputWidth, frame.options.outputHeight)) {
        return;
    }

    if (!ensure_output(list, frame.output)) {
        return;
    }

    if (!m_options_set || !same_options(m_options, frame.options)) {
        if (const auto result = slDLSSSetOptions(streamline::VIEWPORT, frame.options); result != sl::Result::eOk) {
            return fail("slDLSSSetOptions", result);
        }

        m_options = frame.options;
        m_options_set = true;
        m_logged_error = false;
        spdlog::info("[Upscaler] DLSS mode {} preset {} {}x{} -> {}x{}", (uint32_t)frame.options.mode, (uint32_t)frame.options.qualityPreset, frame.render_width,
            frame.render_height, frame.options.outputWidth, frame.options.outputHeight);
    }

    const auto token = frame.token;

    if (token == nullptr) {
        return;
    }

    if (const auto result = slSetConstants(frame.constants, *token, streamline::VIEWPORT); result != sl::Result::eOk) {
        return fail("slSetConstants", result);
    }

    const sl::Extent render_extent{0, 0, frame.render_width, frame.render_height};
    const sl::Extent output_extent{0, 0, frame.options.outputWidth, frame.options.outputHeight};

    auto color_texture = frame.color;
    auto color_state = frame.color == frame.output ? D3D12_RESOURCE_STATE_COPY_DEST : D3D12_RESOURCE_STATE_COPY_SOURCE;

    // The light remove_fireflies took out for the engine's post effects goes back in for DLSS.
    if (frame.restore_fireflies && m_firefly_light != nullptr) {
        const auto desc = frame.color->GetDesc();
        const auto light = m_firefly_light->GetDesc();

        if (light.Width == desc.Width && light.Height == desc.Height && ensure_texture(list, m_restored, desc, desc.Format)) {
            transition(list, frame.color, color_state, SHADER_RESOURCE);
            transition(list, m_firefly_light.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, SHADER_RESOURCE);
            const auto done = g_restore.dispatch(list, {{frame.color}, {m_firefly_light.Get()}}, {m_restored.Get()}, {}, (uint32_t)desc.Width, desc.Height);
            transition(list, m_firefly_light.Get(), SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            transition(list, frame.color, SHADER_RESOURCE, color_state);

            if (done) {
                color_texture = m_restored.Get();
                color_state = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
            }
        }
    }

    sl::Resource color{sl::ResourceType::eTex2d, color_texture, nullptr, nullptr, (uint32_t)color_state};
    sl::Resource depth{sl::ResourceType::eTex2d, frame.depth, nullptr, nullptr, D3D12_RESOURCE_STATE_COPY_SOURCE};
    sl::Resource motion{sl::ResourceType::eTex2d, frame.motion, nullptr, nullptr, D3D12_RESOURCE_STATE_COPY_SOURCE};
    sl::Resource exposure{sl::ResourceType::eTex2d, frame.exposure, nullptr, nullptr, D3D12_RESOURCE_STATE_COPY_SOURCE};
    sl::Resource output{sl::ResourceType::eTex2d, m_output.Get(), nullptr, nullptr, D3D12_RESOURCE_STATE_UNORDERED_ACCESS};

    sl::ResourceTag tags[]{
        {&color, sl::kBufferTypeScalingInputColor, sl::ResourceLifecycle::eValidUntilEvaluate, &render_extent},
        {&depth, sl::kBufferTypeDepth, sl::ResourceLifecycle::eValidUntilEvaluate, &render_extent},
        {&motion, sl::kBufferTypeMotionVectors, sl::ResourceLifecycle::eValidUntilEvaluate, &render_extent},
        {&output, sl::kBufferTypeScalingOutputColor, sl::ResourceLifecycle::eValidUntilEvaluate, &output_extent},
        {&exposure, sl::kBufferTypeExposure, sl::ResourceLifecycle::eValidUntilEvaluate, nullptr},
    };

    std::vector<const sl::BaseStructure*> inputs{&streamline::VIEWPORT, &tags[0], &tags[1], &tags[2], &tags[3]};

    if (frame.exposure != nullptr) {
        inputs.push_back(&tags[4]);
    }

    const auto ray_reconstruction = frame.ray_reconstruction && frame.gbuffer_base_color != nullptr && frame.gbuffer_normal != nullptr && make_guides(list, frame);

    sl::Resource diffuse_albedo{sl::ResourceType::eTex2d, m_diffuse_albedo.Get(), nullptr, nullptr, (uint32_t)SHADER_RESOURCE};
    sl::Resource specular_albedo{sl::ResourceType::eTex2d, m_specular_albedo.Get(), nullptr, nullptr, (uint32_t)SHADER_RESOURCE};
    sl::Resource normal_roughness{sl::ResourceType::eTex2d, m_normal_roughness.Get(), nullptr, nullptr, (uint32_t)SHADER_RESOURCE};

    const sl::ResourceTag guide_tags[]{
        {&diffuse_albedo, sl::kBufferTypeAlbedo, sl::ResourceLifecycle::eValidUntilEvaluate, &render_extent},
        {&specular_albedo, sl::kBufferTypeSpecularAlbedo, sl::ResourceLifecycle::eValidUntilEvaluate, &render_extent},
        {&normal_roughness, sl::kBufferTypeNormalRoughness, sl::ResourceLifecycle::eValidUntilEvaluate, &render_extent},
        // shortcut: reflections are told to move like the surface they are seen on, which is what the engine
        // can provide. Give Ray Reconstruction real reflection motion or hit distances if it ever exposes them.
        {&motion, sl::kBufferTypeSpecularMotionVectors, sl::ResourceLifecycle::eValidUntilEvaluate, &render_extent},
    };

    auto evaluated = sl::Result::eOk;

    if (ray_reconstruction) {
        sl::DLSSDOptions options{};
        options.mode = frame.options.mode;
        options.outputWidth = frame.options.outputWidth;
        options.outputHeight = frame.options.outputHeight;
        options.colorBuffersHDR = sl::Boolean::eTrue;
        options.normalRoughnessMode = sl::DLSSDNormalRoughnessMode::ePacked;

        if (!m_rr_options_set || m_rr_options.mode != options.mode || m_rr_options.outputWidth != options.outputWidth || m_rr_options.outputHeight != options.outputHeight) {
            if (const auto result = slDLSSDSetOptions(streamline::VIEWPORT, options); result != sl::Result::eOk) {
                return fail("slDLSSDSetOptions", result);
            }

            m_rr_options = options;
            m_rr_options_set = true;
            spdlog::info("[Upscaler] Ray Reconstruction mode {} {}x{} -> {}x{}", (uint32_t)options.mode, frame.render_width, frame.render_height, options.outputWidth, options.outputHeight);
        }

        for (const auto& tag : guide_tags) {
            inputs.push_back(&tag);
        }

        if (frame.guide_view == 0) {
            evaluated = slEvaluateFeature(sl::kFeatureDLSS_RR, *token, inputs.data(), (uint32_t)inputs.size(), (sl::CommandBuffer*)list);
        }

        for (const auto guide : {m_diffuse_albedo.Get(), m_specular_albedo.Get(), m_normal_roughness.Get()}) {
            transition(list, guide, SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        }
    } else {
        evaluated = slEvaluateFeature(sl::kFeatureDLSS, *token, inputs.data(), (uint32_t)inputs.size(), (sl::CommandBuffer*)list);
    }

    if (evaluated != sl::Result::eOk) {
        return fail("slEvaluateFeature", evaluated);
    }

    const auto result = finish(list, frame);
    list->CopyResource(frame.output, result);
    transition(list, result, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
}

ID3D12Resource* Upscaler::finish(ID3D12GraphicsCommandList* list, const UpscaleFrame& frame) {
    const auto width = frame.options.outputWidth;
    const auto height = frame.options.outputHeight;
    auto source = m_output.Get();
    auto target = m_sharpened.Get();

    // A pass reads the image so far and writes the other one, which is the image from then on.
    const auto read = [&] { transition(list, source, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, SHADER_RESOURCE); };
    const auto written = [&](bool done) {
        transition(list, source, SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);

        if (done) {
            std::swap(source, target);
        }
    };

    if (frame.sharpness > 0.0f) {
        const float constants[]{frame.sharpness};

        read();
        written(g_sharpen.dispatch(list, {{source}}, {target}, constants, width, height));
    }

    // The view a shader reads the engine's depth through.
    auto depth_format = DXGI_FORMAT_UNKNOWN;

    switch (frame.depth->GetDesc().Format) {
    case DXGI_FORMAT_R32_TYPELESS: depth_format = DXGI_FORMAT_R32_FLOAT; break;
    case DXGI_FORMAT_R32G8X24_TYPELESS: depth_format = DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS; break;
    case DXGI_FORMAT_R24G8_TYPELESS: depth_format = DXGI_FORMAT_R24_UNORM_X8_TYPELESS; break;
    default: break;
    }

    if (frame.dof_radius > 0.0f && depth_format != DXGI_FORMAT_UNKNOWN) {
        transition(list, frame.depth, D3D12_RESOURCE_STATE_COPY_SOURCE, SHADER_RESOURCE);

        // The widest blur: more would show the gaps between the samples.
        const auto max_radius = 0.02f * (float)height;

        for (const auto part : {1.0f, 0.2f}) {
            const float constants[]{(float)frame.render_width / (float)width, (float)frame.render_height / (float)height,
                frame.dof_inverse_distance[0], frame.dof_inverse_distance[1], frame.dof_focus, frame.dof_radius * part, max_radius * part};

            read();
            written(g_dof.dispatch(list, {{source}, {frame.depth, depth_format}}, {target}, constants, width, height));
        }

        transition(list, frame.depth, SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_SOURCE);
    }

    transition(list, source, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
    return source;
}

bool Upscaler::ensure_texture(ID3D12GraphicsCommandList* list, ComPtr<ID3D12Resource>& texture, const D3D12_RESOURCE_DESC& like, DXGI_FORMAT format) {
    if (texture != nullptr) {
        const auto current = texture->GetDesc();

        if (current.Width == like.Width && current.Height == like.Height && current.Format == format) {
            return true;
        }

        // Same reason as for the output: earlier frames may still be using the old one.
        m_retired.emplace_back(std::move(texture), RETIRE_FRAMES);
    }

    ComPtr<ID3D12Device> device{};
    list->GetDevice(IID_PPV_ARGS(&device));

    auto desc = like;
    desc.Format = format;
    desc.MipLevels = 1;
    desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    desc.Alignment = 0;

    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;

    if (FAILED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr, IID_PPV_ARGS(texture.ReleaseAndGetAddressOf())))) {
        spdlog::error("[Upscaler] Failed to create a {}x{} texture (format {})", desc.Width, desc.Height, (uint32_t)format);
        texture.Reset();
        return false;
    }

    return true;
}

void Upscaler::drop_firefly_light() {
    // Same reason as for the output: earlier frames may still be using it.
    if (m_firefly_light != nullptr) {
        m_retired.emplace_back(std::move(m_firefly_light), RETIRE_FRAMES);
    }
}

void Upscaler::remove_fireflies(ID3D12GraphicsCommandList* list, ID3D12Resource* image, ID3D12Resource* motion) {
    std::scoped_lock _{m_mutex};
    const auto desc = image->GetDesc();

    // The copy back needs a texture just like the image, which a typeless one or one with mip maps is not. Without
    // m_firefly_light, evaluate() puts nothing back.
    if (desc.MipLevels != 1 || desc.DepthOrArraySize != 1 || desc.SampleDesc.Count != 1 ||
        (desc.Format != DXGI_FORMAT_R11G11B10_FLOAT && desc.Format != DXGI_FORMAT_R16G16B16A16_FLOAT) ||
        !ensure_texture(list, m_fireflies, desc, desc.Format) || !ensure_texture(list, m_firefly_light, desc, DXGI_FORMAT_R16G16B16A16_FLOAT)) {
        drop_firefly_light();
        return;
    }

    // Last frame's result tells a firefly from a small light. Before there is one the image stands in for it,
    // which leaves the image as it is.
    const auto history = m_output != nullptr ? m_output.Get() : image;
    const auto motion_format = motion->GetDesc().Format == DXGI_FORMAT_R16G16_TYPELESS ? DXGI_FORMAT_R16G16_FLOAT : DXGI_FORMAT_UNKNOWN;

    transition(list, image, D3D12_RESOURCE_STATE_COPY_SOURCE, SHADER_RESOURCE);
    transition(list, motion, D3D12_RESOURCE_STATE_COPY_SOURCE, SHADER_RESOURCE);

    if (history != image) {
        transition(list, history, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, SHADER_RESOURCE);
    }

    const auto done = g_firefly.dispatch(list, {{image}, {motion, motion_format}, {history}}, {m_fireflies.Get(), m_firefly_light.Get()}, {},
        (uint32_t)desc.Width, desc.Height);

    if (history != image) {
        transition(list, history, SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    }

    transition(list, motion, SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_SOURCE);

    if (!done) {
        transition(list, image, SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_SOURCE);
        drop_firefly_light();
        return;
    }

    transition(list, image, SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_DEST);
    transition(list, m_fireflies.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
    list->CopyResource(image, m_fireflies.Get());
    transition(list, m_fireflies.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    transition(list, image, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE);
}
} // namespace ptdlss
