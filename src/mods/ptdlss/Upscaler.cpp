#include <spdlog/spdlog.h>

#include <sl_helpers.h>

#include "ComputePass.hpp"
#include "Upscaler.hpp"
#include "shaders/sharpen.inc"

namespace ptdlss {
namespace {
ComputePass g_sharpen{g_sharpen_shader};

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

    sl::Resource color{sl::ResourceType::eTex2d, frame.color, nullptr, nullptr,
        (uint32_t)(frame.color == frame.output ? D3D12_RESOURCE_STATE_COPY_DEST : D3D12_RESOURCE_STATE_COPY_SOURCE)};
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

    const sl::BaseStructure* inputs[]{&streamline::VIEWPORT, &tags[0], &tags[1], &tags[2], &tags[3], &tags[4]};
    const auto num_inputs = (uint32_t)std::size(inputs) - (frame.exposure == nullptr ? 1 : 0);

    if (const auto result = slEvaluateFeature(sl::kFeatureDLSS, *token, inputs, num_inputs, (sl::CommandBuffer*)list); result != sl::Result::eOk) {
        return fail("slEvaluateFeature", result);
    }

    const auto result = finish(list, frame.sharpness);
    list->CopyResource(frame.output, result);
    transition(list, result, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
}

ID3D12Resource* Upscaler::finish(ID3D12GraphicsCommandList* list, float sharpness) {
    if (sharpness > 0.0f) {
        const auto desc = m_output->GetDesc();
        const float constants[]{sharpness};

        transition(list, m_output.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        const auto sharpened = g_sharpen.dispatch(list, {{m_output.Get()}}, {m_sharpened.Get()}, constants, (uint32_t)desc.Width, desc.Height);
        transition(list, m_output.Get(), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);

        if (sharpened) {
            transition(list, m_sharpened.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
            return m_sharpened.Get();
        }
    }

    transition(list, m_output.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
    return m_output.Get();
}
} // namespace ptdlss
