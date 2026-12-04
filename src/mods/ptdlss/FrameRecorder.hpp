#pragma once

#include <array>
#include <atomic>
#include <filesystem>
#include <optional>

#include <d3d12.h>
#include <wrl/client.h>

namespace ptdlss {
// Dev tool: saves a 512x288 copy of every frame for a number of frames, as raw RGBA8 one frame after the
// other. Screen recorders cannot see single-frame glitches (objects popping in and out); this can. With a crop
// corner it saves that 512x288 window at full size instead, for glitches a few pixels big.
class FrameRecorder {
public:
    static constexpr uint32_t WIDTH = 512;
    static constexpr uint32_t HEIGHT = 288;

    // The next `frames` frames are recorded and then written to `file`.
    void start(uint32_t frames, std::filesystem::path file, std::optional<std::array<uint32_t, 2>> crop = std::nullopt);
    bool is_active() const { return m_requested != 0 || m_remaining > 0 || m_writing_in > 0; }

    // Once per frame while active, with the finished frame in COPY_SOURCE.
    void capture(ID3D12GraphicsCommandList* list, ID3D12Resource* frame);

private:
    template <typename T> using ComPtr = Microsoft::WRL::ComPtr<T>;

    std::atomic<uint32_t> m_requested{};
    std::filesystem::path m_file{};
    float m_crop[2]{-1.0f, -1.0f}; // negative: the whole frame made small
    uint32_t m_total{};
    uint32_t m_remaining{};
    uint32_t m_writing_in{}; // frames until the GPU has surely finished the last copy
    ComPtr<ID3D12Resource> m_small{};
    ComPtr<ID3D12Resource> m_readback{};
};
} // namespace ptdlss
