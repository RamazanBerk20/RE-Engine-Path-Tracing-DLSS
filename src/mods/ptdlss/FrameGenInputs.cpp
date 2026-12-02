#include <spdlog/spdlog.h>

#include <sl_helpers.h>

#include "FrameGenInputs.hpp"

namespace ptdlss {
namespace {
constexpr auto READABLE = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;

void transition(ID3D12GraphicsCommandList* list, ID3D12Resource* resource, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) {
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = resource;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = before;
    barrier.Transition.StateAfter = after;
    list->ResourceBarrier(1, &barrier);
}
} // namespace

bool FrameGenInputs::copy(ID3D12GraphicsCommandList* list, Copy& copy, ID3D12Resource* source) {
    const auto desc = source->GetDesc();
    const auto current = copy.resource != nullptr ? copy.resource->GetDesc() : D3D12_RESOURCE_DESC{};

    if (copy.resource == nullptr || current.Width != desc.Width || current.Height != desc.Height || current.Format != desc.Format) {
        // Earlier frames' command lists may still be waiting to run with the old copy.
        if (copy.resource != nullptr) {
            m_retired.emplace_back(std::move(copy.resource), RETIRE_FRAMES);
        }

        ComPtr<ID3D12Device> device{};
        list->GetDevice(IID_PPV_ARGS(&device));

        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;

        // The same description as the source, flags included, so that a plain CopyResource is valid.
        if (const auto hr = device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&copy.resource)); FAILED(hr)) {
            spdlog::error("[FrameGenInputs] Failed to create a {}x{} copy (format {}): {:x}", desc.Width, desc.Height, (uint32_t)desc.Format, (uint32_t)hr);
            return false;
        }

        copy.readable = false;
    }

    if (copy.readable) {
        transition(list, copy.resource.Get(), READABLE, D3D12_RESOURCE_STATE_COPY_DEST);
    }

    list->CopyResource(copy.resource.Get(), source);
    transition(list, copy.resource.Get(), D3D12_RESOURCE_STATE_COPY_DEST, READABLE);
    copy.readable = true;
    return true;
}

void FrameGenInputs::capture(ID3D12GraphicsCommandList* list, const FrameGenFrame& frame) {
    std::erase_if(m_retired, [](auto& retired) { return --retired.second == 0; });

    if (frame.token == nullptr || !copy(list, m_depth, frame.depth) || !copy(list, m_motion, frame.motion) || !copy(list, m_hudless, frame.hudless)) {
        return;
    }

    const auto fail = [&](const char* what, sl::Result result) {
        if (!std::exchange(m_logged_error, true)) {
            spdlog::error("[FrameGenInputs] {} failed: {}", what, sl::getResultAsStr(result));
        }
    };

    if (const auto result = slSetConstants(frame.constants, *frame.token, streamline::FRAME_GENERATION_VIEWPORT); result != sl::Result::eOk) {
        return fail("slSetConstants", result);
    }

    const sl::Extent render_extent{0, 0, frame.render_width, frame.render_height};

    sl::Resource depth{sl::ResourceType::eTex2d, m_depth.resource.Get(), nullptr, nullptr, (uint32_t)READABLE};
    sl::Resource motion{sl::ResourceType::eTex2d, m_motion.resource.Get(), nullptr, nullptr, (uint32_t)READABLE};
    sl::Resource hudless{sl::ResourceType::eTex2d, m_hudless.resource.Get(), nullptr, nullptr, (uint32_t)READABLE};
    const sl::Extent hudless_extent{0, 0, frame.scene_in_backbuffer.width, frame.scene_in_backbuffer.height};

    const sl::ResourceTag tags[]{
        {&depth, sl::kBufferTypeDepth, sl::ResourceLifecycle::eValidUntilPresent, &render_extent},
        {&motion, sl::kBufferTypeMotionVectors, sl::ResourceLifecycle::eValidUntilPresent, &render_extent},
        {&hudless, sl::kBufferTypeHUDLessColor, sl::ResourceLifecycle::eValidUntilPresent, &hudless_extent},
        // No resource: this only tells Frame Generation which part of the back buffer is the scene.
        {nullptr, sl::kBufferTypeBackbuffer, sl::ResourceLifecycle::eValidUntilPresent, &frame.scene_in_backbuffer},
    };

    if (const auto result = slSetTagForFrame(*frame.token, streamline::FRAME_GENERATION_VIEWPORT, tags, (uint32_t)std::size(tags), (sl::CommandBuffer*)list); result != sl::Result::eOk) {
        return fail("slSetTagForFrame", result);
    }

    streamline::queue_present_frame(frame.token);
}
} // namespace ptdlss
