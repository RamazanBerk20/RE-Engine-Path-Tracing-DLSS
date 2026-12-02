#pragma once

#include <mutex>
#include <vector>

#include <d3d12.h>
#include <wrl/client.h>

#include "Streamline.hpp"

namespace ptdlss {
// Everything one frame of DLSS needs. Filled while the engine records the frame, used later on the engine's
// render thread when the frame's command list reaches the upscale point.
struct UpscaleFrame {
    // Inputs are in COPY_SOURCE and output in COPY_DEST when evaluate() runs (see CmdListHook). When color and
    // output are the same texture (rendering at display size) it is in COPY_DEST.
    ID3D12Resource* color{};
    ID3D12Resource* depth{};
    ID3D12Resource* motion{};
    ID3D12Resource* exposure{}; // optional
    ID3D12Resource* output{};

    uint32_t render_width{};
    uint32_t render_height{};

    sl::FrameToken* token{}; // the game frame this belongs to
    sl::Constants constants{};
    sl::DLSSOptions options{};
    float sharpness{}; // 0 = none, 1 = strongest

    // Dev: log the motion vector at the screen centre next to this, the motion the camera matrices predict there
    // (clip space units, previous position minus current).
    bool log_motion{};
    float expected_motion[2]{};
};

class Upscaler {
public:
    // Records DLSS on the list and copies the result into frame.output.
    void evaluate(ID3D12GraphicsCommandList* list, const UpscaleFrame& frame);

private:
    template <typename T> using ComPtr = Microsoft::WRL::ComPtr<T>;

    bool ensure_output(ID3D12GraphicsCommandList* list, ID3D12Resource* like);
    // The image that goes back to the engine: m_output, sharpened when asked for. Left in COPY_SOURCE.
    ID3D12Resource* finish(ID3D12GraphicsCommandList* list, float sharpness);

    // Streamline's DLSS calls are not thread safe; this covers all of them.
    std::mutex m_mutex{};
    ComPtr<ID3D12Resource> m_output{}; // DLSS writes here: it needs a UAV, which the engine's target may not allow
    ComPtr<ID3D12Resource> m_sharpened{}; // same size and format, created with m_output
    static constexpr uint32_t RETIRE_FRAMES = 60;
    std::vector<std::pair<ComPtr<ID3D12Resource>, uint32_t>> m_retired{}; // replaced outputs and the frames they have left
    sl::DLSSOptions m_options{};
    bool m_options_set{};
    bool m_logged_error{};

    void log_motion(ID3D12GraphicsCommandList* list, const UpscaleFrame& frame);
    ComPtr<ID3D12Resource> m_motion_readback[4]{};
    float m_motion_expected[4][2]{};
    uint32_t m_motion_frame{};
};
} // namespace ptdlss
