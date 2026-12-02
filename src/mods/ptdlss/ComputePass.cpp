#include <mutex>

#include <spdlog/spdlog.h>

#include "ComputePass.hpp"

namespace ptdlss {
namespace {
using Microsoft::WRL::ComPtr;

// Descriptors for all passes. Handed out in a ring that is long enough for a descriptor to stay untouched
// until the command list that uses it has run (a pass needs a handful per frame).
constexpr uint32_t HEAP_SIZE = 2048;
std::mutex g_heap_mutex{};
ComPtr<ID3D12DescriptorHeap> g_heap{};
uint32_t g_heap_next{};
uint32_t g_descriptor_size{};

// The first of `count` consecutive free descriptors, or nothing when the heap could not be created.
bool allocate(ID3D12Device* device, uint32_t count, D3D12_CPU_DESCRIPTOR_HANDLE& cpu, D3D12_GPU_DESCRIPTOR_HANDLE& gpu) {
    std::scoped_lock _{g_heap_mutex};

    if (g_heap == nullptr) {
        D3D12_DESCRIPTOR_HEAP_DESC desc{};
        desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        desc.NumDescriptors = HEAP_SIZE;
        desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;

        if (FAILED(device->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&g_heap)))) {
            return false;
        }

        g_descriptor_size = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    }

    if (g_heap_next + count > HEAP_SIZE) {
        g_heap_next = 0;
    }

    cpu = g_heap->GetCPUDescriptorHandleForHeapStart();
    gpu = g_heap->GetGPUDescriptorHandleForHeapStart();
    cpu.ptr += (size_t)g_heap_next * g_descriptor_size;
    gpu.ptr += (uint64_t)g_heap_next * g_descriptor_size;
    g_heap_next += count;
    return true;
}
} // namespace

bool ComputePass::create(ID3D12Device* device, uint32_t inputs, uint32_t outputs) {
    D3D12_DESCRIPTOR_RANGE ranges[2]{};
    ranges[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    ranges[0].NumDescriptors = inputs;
    ranges[0].OffsetInDescriptorsFromTableStart = 0;
    ranges[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
    ranges[1].NumDescriptors = outputs;
    ranges[1].OffsetInDescriptorsFromTableStart = inputs;

    D3D12_ROOT_PARAMETER parameters[2]{};
    parameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    parameters[0].DescriptorTable.NumDescriptorRanges = 2;
    parameters[0].DescriptorTable.pDescriptorRanges = ranges;
    parameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    parameters[1].Constants.Num32BitValues = 16;

    D3D12_STATIC_SAMPLER_DESC sampler{};
    sampler.Filter = D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT;
    sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.MaxLOD = D3D12_FLOAT32_MAX;

    D3D12_ROOT_SIGNATURE_DESC desc{};
    desc.NumParameters = 2;
    desc.pParameters = parameters;
    desc.NumStaticSamplers = 1;
    desc.pStaticSamplers = &sampler;

    ComPtr<ID3DBlob> blob{};
    ComPtr<ID3DBlob> error{};

    if (FAILED(D3D12SerializeRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &error)) ||
        FAILED(device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&m_root_signature)))) {
        spdlog::error("[ComputePass] Failed to create the root signature");
        return false;
    }

    D3D12_COMPUTE_PIPELINE_STATE_DESC pipeline{};
    pipeline.pRootSignature = m_root_signature.Get();
    pipeline.CS = {m_bytecode.data(), m_bytecode.size()};

    if (const auto hr = device->CreateComputePipelineState(&pipeline, IID_PPV_ARGS(&m_pipeline)); FAILED(hr)) {
        spdlog::error("[ComputePass] Failed to create the pipeline: {:x}", (uint32_t)hr);
        return false;
    }

    return true;
}

bool ComputePass::dispatch(ID3D12GraphicsCommandList* list, std::initializer_list<Input> inputs, std::initializer_list<ID3D12Resource*> outputs,
                           std::span<const float> constants, uint32_t width, uint32_t height) {
    if (m_failed) {
        return false;
    }

    ComPtr<ID3D12Device> device{};
    list->GetDevice(IID_PPV_ARGS(&device));

    if (m_pipeline == nullptr && !create(device.Get(), (uint32_t)inputs.size(), (uint32_t)outputs.size())) {
        m_failed = true;
        return false;
    }

    D3D12_CPU_DESCRIPTOR_HANDLE cpu{};
    D3D12_GPU_DESCRIPTOR_HANDLE table{};

    if (!allocate(device.Get(), (uint32_t)(inputs.size() + outputs.size()), cpu, table)) {
        m_failed = true;
        return false;
    }

    for (const auto& input : inputs) {
        D3D12_SHADER_RESOURCE_VIEW_DESC view{};
        view.Format = input.format;
        view.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        view.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        view.Texture2D.MipLevels = 1;
        device->CreateShaderResourceView(input.resource, input.format != DXGI_FORMAT_UNKNOWN ? &view : nullptr, cpu);
        cpu.ptr += g_descriptor_size;
    }

    for (const auto output : outputs) {
        device->CreateUnorderedAccessView(output, nullptr, nullptr, cpu);
        cpu.ptr += g_descriptor_size;
    }

    float values[16]{};
    std::copy_n(constants.begin(), (std::min)(constants.size(), std::size(values)), values);

    const auto heap = g_heap.Get();
    list->SetDescriptorHeaps(1, &heap);
    list->SetComputeRootSignature(m_root_signature.Get());
    list->SetPipelineState(m_pipeline.Get());
    list->SetComputeRootDescriptorTable(0, table);
    list->SetComputeRoot32BitConstants(1, 16, values, 0);
    list->Dispatch((width + 7) / 8, (height + 7) / 8, 1);
    return true;
}
} // namespace ptdlss
