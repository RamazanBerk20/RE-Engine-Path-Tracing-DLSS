#pragma once

#include <vector>

#include <d3d12.h>
#include <wrl/client.h>

#include "Streamline.hpp"

namespace ptdlss {
// What Frame Generation needs to know about one rendered frame.
struct FrameGenFrame {
    sl::FrameToken* token{};
    // In COPY_SOURCE when capture() runs (see CmdListHook).
    ID3D12Resource* depth{};
    ID3D12Resource* motion{};
    // The finished scene before the game draws its GUI on it. With it Frame Generation can tell the GUI from
    // the scene and keeps the GUI out of the interpolation.
    ID3D12Resource* hudless{};
    uint32_t render_width{};
    uint32_t render_height{};
    sl::Constants constants{};
    // Where the scene sits in the back buffer (the games letterbox to 16:9).
    sl::Extent scene_in_backbuffer{};
};

// Keeps copies of a frame's depth, motion vectors and GUI-less image until the frame is presented: by then the engine may have
// moved its own textures to states we cannot know, and Streamline has to be told the state of what it reads.
class FrameGenInputs {
public:
    void capture(ID3D12GraphicsCommandList* list, const FrameGenFrame& frame);

private:
    template <typename T> using ComPtr = Microsoft::WRL::ComPtr<T>;

    struct Copy {
        ComPtr<ID3D12Resource> resource{};
        bool readable{}; // in the shader resource state rather than COPY_DEST
    };

    bool copy(ID3D12GraphicsCommandList* list, Copy& copy, ID3D12Resource* source);

    Copy m_depth{};
    Copy m_motion{};
    Copy m_hudless{};
    static constexpr uint32_t RETIRE_FRAMES = 60;
    std::vector<std::pair<ComPtr<ID3D12Resource>, uint32_t>> m_retired{}; // replaced copies and the frames they have left
    bool m_logged_error{};
};
} // namespace ptdlss
