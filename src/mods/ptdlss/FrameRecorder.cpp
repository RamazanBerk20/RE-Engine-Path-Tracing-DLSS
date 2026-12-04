#include <fstream>

#include <spdlog/spdlog.h>

#include "ComputePass.hpp"
#include "FrameRecorder.hpp"
#include "shaders/downsample.inc"

namespace ptdlss {
namespace {
ComputePass g_downsample{g_downsample_shader};
constexpr uint64_t FRAME_BYTES = (uint64_t)FrameRecorder::WIDTH * 4 * FrameRecorder::HEIGHT;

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

void FrameRecorder::start(uint32_t frames, std::filesystem::path file, std::optional<std::array<uint32_t, 2>> crop) {
    m_file = std::move(file);
    m_crop[0] = crop ? (float)(*crop)[0] : -1.0f;
    m_crop[1] = crop ? (float)(*crop)[1] : -1.0f;
    m_requested = frames;
}

void FrameRecorder::capture(ID3D12GraphicsCommandList* list, ID3D12Resource* frame) {
    if (const auto requested = m_requested.exchange(0); requested != 0 && m_remaining == 0 && m_writing_in == 0) {
        ComPtr<ID3D12Device> device{};
        list->GetDevice(IID_PPV_ARGS(&device));

        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;

        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width = WIDTH;
        desc.Height = HEIGHT;
        desc.DepthOrArraySize = 1;
        desc.MipLevels = 1;
        desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

        if (m_small == nullptr && FAILED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr, IID_PPV_ARGS(&m_small)))) {
            return;
        }

        heap.Type = D3D12_HEAP_TYPE_READBACK;
        desc = {};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Width = FRAME_BYTES * requested;
        desc.Height = 1;
        desc.DepthOrArraySize = 1;
        desc.MipLevels = 1;
        desc.SampleDesc.Count = 1;
        desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

        // Nothing still uses the previous recording's buffer: it was written out many frames ago.
        if (FAILED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(m_readback.ReleaseAndGetAddressOf())))) {
            return;
        }

        m_total = requested;
        m_remaining = requested;
    }

    if (m_remaining > 0) {
        const auto source = frame->GetDesc();

        transition(list, frame, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        g_downsample.dispatch(list, {{frame}}, {m_small.Get()}, m_crop, WIDTH, HEIGHT);
        transition(list, frame, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_SOURCE);
        transition(list, m_small.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);

        D3D12_TEXTURE_COPY_LOCATION dst{};
        dst.pResource = m_readback.Get();
        dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        dst.PlacedFootprint.Offset = FRAME_BYTES * (m_total - m_remaining);
        dst.PlacedFootprint.Footprint = {DXGI_FORMAT_R8G8B8A8_UNORM, WIDTH, HEIGHT, 1, WIDTH * 4};

        D3D12_TEXTURE_COPY_LOCATION src{};
        src.pResource = m_small.Get();
        src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;

        list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
        transition(list, m_small.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);

        if (--m_remaining == 0) {
            m_writing_in = 30;
        }
    } else if (m_writing_in > 0 && --m_writing_in == 0) {
        void* data{};

        if (SUCCEEDED(m_readback->Map(0, nullptr, &data))) {
            std::ofstream{m_file, std::ios::binary}.write((const char*)data, (std::streamsize)(FRAME_BYTES * m_total));
            m_readback->Unmap(0, nullptr);
            spdlog::info("[FrameRecorder] Wrote {} frames to {}", m_total, m_file.string());
        }
    }
}
} // namespace ptdlss
