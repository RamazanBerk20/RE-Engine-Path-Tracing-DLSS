#pragma once

#include <mutex>
#include <vector>

#include <d3d12.h>
#include <wrl/client.h>

#include "Streamline.hpp"

#include <sl_dlss_d.h>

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
    bool restore_fireflies{}; // remove_fireflies ran this frame: DLSS gets back what it took out

    sl::FrameToken* token{}; // the game frame this belongs to
    sl::Constants constants{};
    sl::DLSSOptions options{};
    float sharpness{}; // 0 = none, 1 = strongest

    // The mod's own depth of field (see shaders/dof.hlsl), for stages where the engine's cannot follow the upscale.
    float dof_radius{};              // blur radius in output pixels of what is infinitely far away; 0 = none
    float dof_focus{};               // metres
    float dof_inverse_distance[2]{}; // 1 / distance in metres = |[0] * depth + [1]|

    // Ray Reconstruction instead of Super Resolution: it upscales too, and removes ray tracing noise with the
    // help of what the surfaces are made of. For that it needs the engine's G-buffer (in COPY_SOURCE).
    bool ray_reconstruction{};
    ID3D12Resource* gbuffer_base_color{}; // rgb base colour, a metallic
    ID3D12Resource* gbuffer_normal{};     // rg normal, b roughness
    float camera_right[3]{};              // world space
    float camera_up[3]{};
    float camera_forward[3]{};

    // Dev: show one of the Ray Reconstruction inputs instead of the result (see shaders/show.hlsl).
    int32_t guide_view{};
    float guide_gain{1.0f};

    // Dev: log the motion vector at the screen centre next to this, the motion the camera matrices predict there
    // (clip space units, previous position minus current).
    bool log_motion{};
    float expected_motion[2]{};
};

class Upscaler {
public:
    // Records DLSS on the list and copies the result into frame.output.
    void evaluate(ID3D12GraphicsCommandList* list, const UpscaleFrame& frame);

    // Takes path tracing fireflies out of image before the engine's post effects see it, and keeps them for the
    // frame's evaluate() (shaders/firefly.hlsl). image (render size) and motion are in COPY_SOURCE and left there.
    void remove_fireflies(ID3D12GraphicsCommandList* list, ID3D12Resource* image, ID3D12Resource* motion);

private:
    template <typename T> using ComPtr = Microsoft::WRL::ComPtr<T>;

    bool ensure_output(ID3D12GraphicsCommandList* list, ID3D12Resource* like);
    // A texture of ours with the size of `like` and the given format, in UNORDERED_ACCESS; made again when they change.
    bool ensure_texture(ID3D12GraphicsCommandList* list, ComPtr<ID3D12Resource>& texture, const D3D12_RESOURCE_DESC& like, DXGI_FORMAT format);
    // No light kept for evaluate() to put back.
    void drop_firefly_light();
    // The image that goes back to the engine: DLSS's, sharpened and with depth of field when asked for. Left in
    // COPY_SOURCE.
    ID3D12Resource* finish(ID3D12GraphicsCommandList* list, const UpscaleFrame& frame);

    // Streamline's DLSS calls are not thread safe; this covers all of them.
    std::mutex m_mutex{};
    ComPtr<ID3D12Resource> m_output{}; // DLSS writes here: it needs a UAV, which the engine's target may not allow
    ComPtr<ID3D12Resource> m_sharpened{}; // same size and format, created with m_output: where the passes after DLSS write
    ComPtr<ID3D12Resource> m_fireflies{}; // the image without them; its own texture may not allow a UAV
    ComPtr<ID3D12Resource> m_firefly_light{}; // what remove_fireflies took out, until evaluate() puts it back
    ComPtr<ID3D12Resource> m_restored{};      // the color input with it back

    // Material guides for Ray Reconstruction at render size, in UNORDERED_ACCESS between uses.
    bool ensure_guides(ID3D12GraphicsCommandList* list, uint32_t width, uint32_t height);
    bool make_guides(ID3D12GraphicsCommandList* list, const UpscaleFrame& frame);
    ComPtr<ID3D12Resource> m_diffuse_albedo{};
    ComPtr<ID3D12Resource> m_specular_albedo{};
    ComPtr<ID3D12Resource> m_normal_roughness{};
    sl::DLSSDOptions m_rr_options{};
    bool m_rr_options_set{};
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
