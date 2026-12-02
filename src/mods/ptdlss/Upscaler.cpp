#include <spdlog/spdlog.h>

#include <sl_helpers.h>

#include "Upscaler.hpp"

namespace ptdlss {
namespace {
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

    // The previous texture may still be used by a frame the GPU has not finished; the ComPtr only drops our
    // reference and D3D12 keeps the resource alive until its last command list is done.
    m_output.Reset();

    if (const auto hr = device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr, IID_PPV_ARGS(&m_output)); FAILED(hr)) {
        spdlog::error("[Upscaler] Failed to create the {}x{} output texture (format {}): {:x}", desc.Width, desc.Height, (uint32_t)desc.Format, (uint32_t)hr);
        return false;
    }

    m_output->SetName(L"PathTracingDLSS upscaled output");
    spdlog::info("[Upscaler] Created {}x{} output texture, format {}", desc.Width, desc.Height, (uint32_t)desc.Format);
    return true;
}

void Upscaler::evaluate(ID3D12GraphicsCommandList* list, const UpscaleFrame& frame) {
    std::scoped_lock _{m_mutex};

    const auto fail = [&](const char* what, sl::Result result) {
        if (!m_logged_error) {
            spdlog::error("[Upscaler] {} failed: {}", what, sl::getResultAsStr(result));
            m_logged_error = true;
        }
    };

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

    // A token per evaluated frame; constants and tags below belong to it.
    const auto token = streamline::begin_frame();

    if (token == nullptr) {
        return;
    }

    if (const auto result = slSetConstants(frame.constants, *token, streamline::VIEWPORT); result != sl::Result::eOk) {
        return fail("slSetConstants", result);
    }

    const sl::Extent render_extent{0, 0, frame.render_width, frame.render_height};
    const sl::Extent output_extent{0, 0, frame.options.outputWidth, frame.options.outputHeight};

    sl::Resource color{sl::ResourceType::eTex2d, frame.color, nullptr, nullptr, D3D12_RESOURCE_STATE_COPY_SOURCE};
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

    transition(list, m_output.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
    list->CopyResource(frame.output, m_output.Get());
    transition(list, m_output.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
}
} // namespace ptdlss
