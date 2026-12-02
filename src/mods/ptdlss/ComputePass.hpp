#pragma once

#include <initializer_list>
#include <span>

#include <d3d12.h>
#include <wrl/client.h>

namespace ptdlss {
// One compute shader of ours, run on the engine's command list from a CmdListHook callback (which puts the
// engine's own compute state back afterwards).
//
// The shader sees its inputs as t0, t1, ... and its outputs as u0, u1, ..., up to 16 numbers as the constant
// buffer b0, and a clamping linear sampler as s0.
class ComputePass {
public:
    template <size_t N> explicit ComputePass(const unsigned char (&bytecode)[N]) : m_bytecode{bytecode, N} {}

    struct Input {
        ID3D12Resource* resource{};                  // in NON_PIXEL_SHADER_RESOURCE
        DXGI_FORMAT format{DXGI_FORMAT_UNKNOWN};     // only for textures whose own format is typeless
    };

    // Outputs are in UNORDERED_ACCESS. One thread group covers 8x8 pixels of width x height.
    bool dispatch(ID3D12GraphicsCommandList* list, std::initializer_list<Input> inputs, std::initializer_list<ID3D12Resource*> outputs,
                  std::span<const float> constants, uint32_t width, uint32_t height);

private:
    template <typename T> using ComPtr = Microsoft::WRL::ComPtr<T>;

    bool create(ID3D12Device* device, uint32_t inputs, uint32_t outputs);

    std::span<const unsigned char> m_bytecode{};
    ComPtr<ID3D12RootSignature> m_root_signature{};
    ComPtr<ID3D12PipelineState> m_pipeline{};
    bool m_failed{};
};
} // namespace ptdlss
