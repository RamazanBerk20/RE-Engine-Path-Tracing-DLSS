#include <algorithm>
#include <array>
#include <atomic>
#include <deque>
#include <format>
#include <fstream>
#include <memory>
#include <mutex>

#include <spdlog/spdlog.h>
#include <wrl/client.h>

#include <utility/PointerHook.hpp>

#include "CmdListHook.hpp"
#include "ShaderSwap.hpp"

namespace ptdlss {
namespace {
// ID3D12GraphicsCommandList vtable slots (fixed by the COM ABI).
enum Slot : size_t {
    Reset = 10,
    ClearState = 11,
    Dispatch = 14,
    CopyTextureRegion = 16,
    CopyResource = 17,
    SetPipelineState = 25,
    ResourceBarrier = 26,
    SetDescriptorHeaps = 28,
    SetComputeRootSignature = 29,
    SetComputeRootDescriptorTable = 31,
    SetComputeRoot32BitConstant = 33,
    SetComputeRoot32BitConstants = 35,
    SetComputeRootConstantBufferView = 37,
    SetComputeRootShaderResourceView = 39,
    SetComputeRootUnorderedAccessView = 41,
    SetMarker = 56,
    BeginEvent = 57,
    EndEvent = 58,
    ExecuteIndirect = 59,
    BuildRaytracingAccelerationStructure = 72, // ID3D12GraphicsCommandList4
    SetPipelineState1 = 75,
    DispatchRays = 76,
};

using List = ID3D12GraphicsCommandList;

struct RootArg {
    enum class Kind : uint8_t { None, Table, Cbv, Srv, Uav, Constants };
    static constexpr uint32_t MAX_CONSTANTS = 16;

    Kind kind{Kind::None};
    uint32_t num_constants{};
    uint64_t value{}; // descriptor table handle or GPU virtual address
    uint32_t constants[MAX_CONSTANTS]{};
};

// What the engine last set on one command list, as far as our callback can disturb it.
struct ListState {
    static constexpr size_t MAX_ARGS = 32;

    std::atomic<List*> owner{};
    ID3D12PipelineState* pso{};
    ID3D12RootSignature* compute_root_signature{};
    uint32_t num_heaps{};
    ID3D12DescriptorHeap* heaps[2]{};
    RootArg args[MAX_ARGS]{};

    void clear() {
        pso = nullptr;
        compute_root_signature = nullptr;
        num_heaps = 0;
        for (auto& arg : args) {
            arg.kind = RootArg::Kind::None;
        }
    }
};

// A list is recorded by one thread at a time, so only claiming a slot needs to be atomic.
std::array<ListState, 128> g_states{};
std::array<std::unique_ptr<PointerHook>, 80> g_hooks{};
bool g_installed{};
std::mutex g_install_mutex{};

std::mutex g_marker_mutex{};
std::deque<CmdListHook::Marker> g_markers{};
std::array<std::atomic<ID3D12Resource*>, 32> g_placeholders{};

// Set while our callback records on a list, so its own calls are not mistaken for the engine's.
thread_local bool g_in_callback{};

// Dev tool, see CmdListHook::trace.
std::atomic<int64_t> g_trace_until{}; // steady_clock ticks, 0 = off
std::mutex g_trace_mutex{};
std::ofstream g_trace_file{};

bool tracing() {
    const auto until = g_trace_until.load(std::memory_order_relaxed);

    if (until == 0 || g_in_callback) {
        return false;
    }

    if (std::chrono::steady_clock::now().time_since_epoch().count() > until) {
        std::scoped_lock _{g_trace_mutex};

        if (g_trace_until.exchange(0) != 0) {
            g_trace_file.close();
            spdlog::info("[CmdListHook] Trace written");
        }

        return false;
    }

    return true;
}

void trace_line(const std::string& line) {
    std::scoped_lock _{g_trace_mutex};

    if (g_trace_file.is_open()) {
        g_trace_file << line << '\n';
    }
}

std::string describe(ID3D12Resource* resource) {
    if (resource == nullptr) {
        return "null";
    }

    const auto desc = resource->GetDesc();

    if (desc.Dimension == D3D12_RESOURCE_DIMENSION_BUFFER) {
        return std::format("{:x}(buffer {})", (uintptr_t)resource, desc.Width);
    }

    return std::format("{:x}({}x{}x{} fmt {} mips {} flags {:x})", (uintptr_t)resource, desc.Width, desc.Height, desc.DepthOrArraySize, (uint32_t)desc.Format,
        desc.MipLevels, (uint32_t)desc.Flags);
}

ListState* find_state(List* list, bool create) {
    for (auto& state : g_states) {
        if (state.owner.load(std::memory_order_relaxed) == list) {
            return &state;
        }
    }

    if (!create) {
        return nullptr;
    }

    for (auto& state : g_states) {
        List* expected = nullptr;
        if (state.owner.compare_exchange_strong(expected, list)) {
            state.clear();
            return &state;
        }
    }

    static std::atomic<bool> warned{};

    if (!warned.exchange(true)) {
        spdlog::warn("[CmdListHook] More command lists than state slots, some lists will not have their state restored");
    }

    return nullptr;
}

template <typename T> T original(Slot slot) {
    return g_hooks[slot]->get_original<T>();
}

void restore(List* list, const ListState& state) {
    if (state.num_heaps > 0) {
        list->SetDescriptorHeaps(state.num_heaps, state.heaps);
    }

    if (state.compute_root_signature != nullptr) {
        list->SetComputeRootSignature(state.compute_root_signature);

        for (uint32_t i = 0; i < ListState::MAX_ARGS; ++i) {
            const auto& arg = state.args[i];

            switch (arg.kind) {
            case RootArg::Kind::Table:
                list->SetComputeRootDescriptorTable(i, D3D12_GPU_DESCRIPTOR_HANDLE{arg.value});
                break;
            case RootArg::Kind::Cbv:
                list->SetComputeRootConstantBufferView(i, arg.value);
                break;
            case RootArg::Kind::Srv:
                list->SetComputeRootShaderResourceView(i, arg.value);
                break;
            case RootArg::Kind::Uav:
                list->SetComputeRootUnorderedAccessView(i, arg.value);
                break;
            case RootArg::Kind::Constants:
                list->SetComputeRoot32BitConstants(i, arg.num_constants, arg.constants, 0);
                break;
            default:
                break;
            }
        }
    }

    if (state.pso != nullptr) {
        list->SetPipelineState(state.pso);
    }
}

bool is_placeholder(ID3D12Resource* resource) {
    for (auto& placeholder : g_placeholders) {
        const auto current = placeholder.load(std::memory_order_relaxed);

        if (current == nullptr) {
            return false;
        }

        if (current == resource) {
            return true;
        }
    }

    return false;
}

// Called for every copy the engine records. True when the copy involves a placeholder and must be dropped.
bool on_copy(List* list, ID3D12Resource* dst, ID3D12Resource* src, uint32_t dst_subresource) {
    if (g_in_callback || (!is_placeholder(dst) && !is_placeholder(src))) {
        return false;
    }

    // A texture with several planes (depth + stencil) is copied plane by plane; only the first one counts.
    if (dst_subresource != 0) {
        return true;
    }

    CmdListHook::Callback callback{};

    {
        std::scoped_lock _{g_marker_mutex};

        const auto it = std::ranges::find_if(g_markers, [&](const auto& marker) { return marker.dst == dst && marker.src == src; });

        if (it == g_markers.end()) {
            return true;
        }

        // What is still pending from earlier frames never reached a command list.
        const auto frame = it->frame;
        callback = std::move(it->callback);
        g_markers.erase(it);
        std::erase_if(g_markers, [&](const auto& marker) { return marker.frame < frame; });
    }

    if (callback) {
        g_in_callback = true;
        callback(list);

        if (const auto state = find_state(list, false); state != nullptr) {
            restore(list, *state);
        }

        g_in_callback = false;
    }

    return true;
}

HRESULT STDMETHODCALLTYPE reset_hook(List* list, ID3D12CommandAllocator* allocator, ID3D12PipelineState* initial_state) {
    if (const auto state = find_state(list, true); state != nullptr) {
        state->clear();
        state->pso = initial_state;
    }

    return original<decltype(&reset_hook)>(Slot::Reset)(list, allocator, initial_state);
}

void STDMETHODCALLTYPE clear_state_hook(List* list, ID3D12PipelineState* pipeline_state) {
    if (const auto state = find_state(list, false); state != nullptr) {
        state->clear();
        state->pso = pipeline_state;
    }

    original<decltype(&clear_state_hook)>(Slot::ClearState)(list, pipeline_state);
}

void STDMETHODCALLTYPE copy_texture_region_hook(List* list, const D3D12_TEXTURE_COPY_LOCATION* dst, UINT x, UINT y, UINT z,
                                                const D3D12_TEXTURE_COPY_LOCATION* src, const D3D12_BOX* box) {
    if (tracing() && dst != nullptr && src != nullptr) {
        trace_line(std::format("{:x} copy-region {} <- {}", (uintptr_t)list, describe(dst->pResource), describe(src->pResource)));
    }

    if (dst != nullptr && src != nullptr && on_copy(list, dst->pResource, src->pResource, dst->Type == D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX ? dst->SubresourceIndex : 0)) {
        return;
    }

    original<decltype(&copy_texture_region_hook)>(Slot::CopyTextureRegion)(list, dst, x, y, z, src, box);
}

void STDMETHODCALLTYPE copy_resource_hook(List* list, ID3D12Resource* dst, ID3D12Resource* src) {
    if (tracing()) {
        trace_line(std::format("{:x} copy {} <- {}", (uintptr_t)list, describe(dst), describe(src)));
    }

    if (on_copy(list, dst, src, 0)) {
        return;
    }

    original<decltype(&copy_resource_hook)>(Slot::CopyResource)(list, dst, src);
}

void STDMETHODCALLTYPE set_pipeline_state_hook(List* list, ID3D12PipelineState* pso) {
    if (!g_in_callback) {
        pso = shader_swap::substitute(pso); // the patched path tracer
        if (const auto state = find_state(list, false); state != nullptr) {
            state->pso = pso;
        }
    }

    original<decltype(&set_pipeline_state_hook)>(Slot::SetPipelineState)(list, pso);
}

void STDMETHODCALLTYPE set_descriptor_heaps_hook(List* list, UINT num, ID3D12DescriptorHeap* const* heaps) {
    if (!g_in_callback) {
        if (const auto state = find_state(list, false); state != nullptr) {
            state->num_heaps = num <= 2 ? num : 0;
            for (uint32_t i = 0; i < state->num_heaps; ++i) {
                state->heaps[i] = heaps[i];
            }
        }
    }

    original<decltype(&set_descriptor_heaps_hook)>(Slot::SetDescriptorHeaps)(list, num, heaps);
}

void STDMETHODCALLTYPE set_compute_root_signature_hook(List* list, ID3D12RootSignature* root_signature) {
    if (!g_in_callback) {
        if (const auto state = find_state(list, false); state != nullptr && state->compute_root_signature != root_signature) {
            // A new root signature makes every argument of the old one stale.
            state->compute_root_signature = root_signature;
            for (auto& arg : state->args) {
                arg.kind = RootArg::Kind::None;
            }
        }
    }

    original<decltype(&set_compute_root_signature_hook)>(Slot::SetComputeRootSignature)(list, root_signature);
}

void track_arg(List* list, UINT index, RootArg::Kind kind, uint64_t value) {
    if (g_in_callback || index >= ListState::MAX_ARGS) {
        return;
    }

    if (const auto state = find_state(list, false); state != nullptr) {
        state->args[index].kind = kind;
        state->args[index].value = value;
    }
}

void STDMETHODCALLTYPE set_compute_root_descriptor_table_hook(List* list, UINT index, D3D12_GPU_DESCRIPTOR_HANDLE handle) {
    track_arg(list, index, RootArg::Kind::Table, handle.ptr);
    original<decltype(&set_compute_root_descriptor_table_hook)>(Slot::SetComputeRootDescriptorTable)(list, index, handle);
}

void STDMETHODCALLTYPE set_compute_root_cbv_hook(List* list, UINT index, D3D12_GPU_VIRTUAL_ADDRESS address) {
    track_arg(list, index, RootArg::Kind::Cbv, address);
    original<decltype(&set_compute_root_cbv_hook)>(Slot::SetComputeRootConstantBufferView)(list, index, address);
}

void STDMETHODCALLTYPE set_compute_root_srv_hook(List* list, UINT index, D3D12_GPU_VIRTUAL_ADDRESS address) {
    track_arg(list, index, RootArg::Kind::Srv, address);
    original<decltype(&set_compute_root_srv_hook)>(Slot::SetComputeRootShaderResourceView)(list, index, address);
}

void STDMETHODCALLTYPE set_compute_root_uav_hook(List* list, UINT index, D3D12_GPU_VIRTUAL_ADDRESS address) {
    track_arg(list, index, RootArg::Kind::Uav, address);
    original<decltype(&set_compute_root_uav_hook)>(Slot::SetComputeRootUnorderedAccessView)(list, index, address);
}

void track_constants(List* list, UINT index, UINT num, const void* data, UINT offset) {
    if (g_in_callback || index >= ListState::MAX_ARGS || offset + num > RootArg::MAX_CONSTANTS) {
        return;
    }

    if (const auto state = find_state(list, false); state != nullptr) {
        auto& arg = state->args[index];

        if (arg.kind != RootArg::Kind::Constants) {
            arg.kind = RootArg::Kind::Constants;
            arg.num_constants = 0;
        }

        memcpy(&arg.constants[offset], data, num * sizeof(uint32_t));
        arg.num_constants = std::max<uint32_t>(arg.num_constants, offset + num);
    }
}

void STDMETHODCALLTYPE set_compute_root_constant_hook(List* list, UINT index, UINT value, UINT offset) {
    track_constants(list, index, 1, &value, offset);
    original<decltype(&set_compute_root_constant_hook)>(Slot::SetComputeRoot32BitConstant)(list, index, value, offset);
}

void STDMETHODCALLTYPE set_compute_root_constants_hook(List* list, UINT index, UINT num, const void* data, UINT offset) {
    track_constants(list, index, num, data, offset);
    original<decltype(&set_compute_root_constants_hook)>(Slot::SetComputeRoot32BitConstants)(list, index, num, data, offset);
}
void STDMETHODCALLTYPE dispatch_hook(List* list, UINT x, UINT y, UINT z) {
    if (tracing()) {
        const auto state = find_state(list, false);
        trace_line(std::format("{:x} dispatch {} {} {} pso {:x} rs {:x}", (uintptr_t)list, x, y, z, state != nullptr ? (uintptr_t)state->pso : 0,
            state != nullptr ? (uintptr_t)state->compute_root_signature : 0));
    }

    original<decltype(&dispatch_hook)>(Slot::Dispatch)(list, x, y, z);
}

void STDMETHODCALLTYPE resource_barrier_hook(List* list, UINT num, const D3D12_RESOURCE_BARRIER* barriers) {
    if (tracing()) {
        for (UINT i = 0; i < num; ++i) {
            const auto& barrier = barriers[i];

            if (barrier.Type == D3D12_RESOURCE_BARRIER_TYPE_TRANSITION && barrier.Transition.pResource != nullptr &&
                barrier.Transition.pResource->GetDesc().Dimension != D3D12_RESOURCE_DIMENSION_BUFFER) {
                trace_line(std::format("{:x} barrier {} {:x} -> {:x}", (uintptr_t)list, describe(barrier.Transition.pResource),
                    (uint32_t)barrier.Transition.StateBefore, (uint32_t)barrier.Transition.StateAfter));
            } else if (barrier.Type == D3D12_RESOURCE_BARRIER_TYPE_UAV && barrier.UAV.pResource != nullptr &&
                       barrier.UAV.pResource->GetDesc().Dimension != D3D12_RESOURCE_DIMENSION_BUFFER) {
                trace_line(std::format("{:x} uav-barrier {}", (uintptr_t)list, describe(barrier.UAV.pResource)));
            }
        }
    }

    original<decltype(&resource_barrier_hook)>(Slot::ResourceBarrier)(list, num, barriers);
}

// PIX events: metadata 1 is an ANSI string, 2 a UTF-16 one; anything else is shown as its printable bytes.
std::string event_name(UINT metadata, const void* data, UINT size) {
    std::string name{};

    if (metadata == 2) {
        for (UINT i = 0; i + 1 < size && ((const wchar_t*)data)[i / 2] != 0; i += 2) {
            name += (char)((const wchar_t*)data)[i / 2];
        }
    } else {
        for (UINT i = 0; i < size; ++i) {
            const auto c = ((const char*)data)[i];
            if (c >= 32 && c < 127) {
                name += c;
            }
        }
    }

    return name;
}

void STDMETHODCALLTYPE begin_event_hook(List* list, UINT metadata, const void* data, UINT size) {
    if (tracing()) {
        trace_line(std::format("{:x} begin-event {}", (uintptr_t)list, event_name(metadata, data, size)));
    }

    original<decltype(&begin_event_hook)>(Slot::BeginEvent)(list, metadata, data, size);
}

void STDMETHODCALLTYPE end_event_hook(List* list) {
    if (tracing()) {
        trace_line(std::format("{:x} end-event", (uintptr_t)list));
    }

    original<decltype(&end_event_hook)>(Slot::EndEvent)(list);
}

void STDMETHODCALLTYPE set_marker_hook(List* list, UINT metadata, const void* data, UINT size) {
    if (tracing()) {
        trace_line(std::format("{:x} marker {}", (uintptr_t)list, event_name(metadata, data, size)));
    }

    original<decltype(&set_marker_hook)>(Slot::SetMarker)(list, metadata, data, size);
}

void STDMETHODCALLTYPE execute_indirect_hook(List* list, ID3D12CommandSignature* signature, UINT max_count, ID3D12Resource* args, UINT64 args_offset,
                                             ID3D12Resource* count, UINT64 count_offset) {
    if (tracing()) {
        const auto state = find_state(list, false);
        trace_line(std::format("{:x} execute-indirect max {} pso {:x}", (uintptr_t)list, max_count, state != nullptr ? (uintptr_t)state->pso : 0));
    }

    original<decltype(&execute_indirect_hook)>(Slot::ExecuteIndirect)(list, signature, max_count, args, args_offset, count, count_offset);
}

void STDMETHODCALLTYPE build_acceleration_structure_hook(List* list, const void* desc, UINT num_postbuild, const void* postbuild) {
    if (tracing()) {
        trace_line(std::format("{:x} build-acceleration-structure", (uintptr_t)list));
    }

    original<decltype(&build_acceleration_structure_hook)>(Slot::BuildRaytracingAccelerationStructure)(list, desc, num_postbuild, postbuild);
}

void STDMETHODCALLTYPE set_pipeline_state1_hook(List* list, ID3D12StateObject* state_object) {
    if (tracing()) {
        trace_line(std::format("{:x} set-state-object {:x}", (uintptr_t)list, (uintptr_t)state_object));
    }

    original<decltype(&set_pipeline_state1_hook)>(Slot::SetPipelineState1)(list, state_object);
}

void STDMETHODCALLTYPE dispatch_rays_hook(List* list, const D3D12_DISPATCH_RAYS_DESC* desc) {
    if (tracing()) {
        trace_line(std::format("{:x} dispatch-rays {} {} {}", (uintptr_t)list, desc->Width, desc->Height, desc->Depth));
    }

    original<decltype(&dispatch_rays_hook)>(Slot::DispatchRays)(list, desc);
}
} // namespace

void CmdListHook::trace(std::filesystem::path file, std::chrono::milliseconds duration) {
    std::scoped_lock _{g_trace_mutex};
    g_trace_file = std::ofstream{file};
    g_trace_until = (std::chrono::steady_clock::now() + duration).time_since_epoch().count();
    spdlog::info("[CmdListHook] Tracing for {} ms to {}", duration.count(), file.string());
}

bool CmdListHook::install(ID3D12Device* device) {
    std::scoped_lock _{g_install_mutex};

    if (g_installed) {
        return true;
    }

    // Any list of this device has the vtable every other list uses.
    Microsoft::WRL::ComPtr<ID3D12CommandAllocator> allocator{};
    Microsoft::WRL::ComPtr<List> list{};

    if (FAILED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator))) ||
        FAILED(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(), nullptr, IID_PPV_ARGS(&list)))) {
        spdlog::error("[CmdListHook] Failed to create a command list to read the vtable from");
        return false;
    }

    list->Close();

    const auto vtable = *(void***)list.Get();
    const auto hook = [&](Slot slot, auto fn) { g_hooks[slot] = std::make_unique<PointerHook>(&vtable[slot], (void*)fn); };

    hook(Slot::Reset, &reset_hook);
    hook(Slot::ClearState, &clear_state_hook);
    hook(Slot::CopyTextureRegion, &copy_texture_region_hook);
    hook(Slot::CopyResource, &copy_resource_hook);
    hook(Slot::SetPipelineState, &set_pipeline_state_hook);
    hook(Slot::SetDescriptorHeaps, &set_descriptor_heaps_hook);
    hook(Slot::SetComputeRootSignature, &set_compute_root_signature_hook);
    hook(Slot::SetComputeRootDescriptorTable, &set_compute_root_descriptor_table_hook);
    hook(Slot::SetComputeRoot32BitConstant, &set_compute_root_constant_hook);
    hook(Slot::SetComputeRoot32BitConstants, &set_compute_root_constants_hook);
    hook(Slot::SetComputeRootConstantBufferView, &set_compute_root_cbv_hook);
    hook(Slot::SetComputeRootShaderResourceView, &set_compute_root_srv_hook);
    hook(Slot::SetComputeRootUnorderedAccessView, &set_compute_root_uav_hook);
#ifdef DEVELOPER
    hook(Slot::Dispatch, &dispatch_hook);
    hook(Slot::ResourceBarrier, &resource_barrier_hook);
    hook(Slot::SetMarker, &set_marker_hook);
    hook(Slot::BeginEvent, &begin_event_hook);
    hook(Slot::EndEvent, &end_event_hook);
    hook(Slot::ExecuteIndirect, &execute_indirect_hook);

    // The ray tracing calls only exist where the list is an ID3D12GraphicsCommandList4.
    if (Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList4> list4{}; SUCCEEDED(list.As(&list4))) {
        hook(Slot::BuildRaytracingAccelerationStructure, &build_acceleration_structure_hook);
        hook(Slot::SetPipelineState1, &set_pipeline_state1_hook);
        hook(Slot::DispatchRays, &dispatch_rays_hook);
    }
#endif

    spdlog::info("[CmdListHook] Hooked command list vtable @ {:x}", (uintptr_t)vtable);
    g_installed = true;
    return true;
}

void CmdListHook::add_placeholder(ID3D12Resource* resource) {
    for (auto& placeholder : g_placeholders) {
        ID3D12Resource* expected = nullptr;

        if (placeholder.compare_exchange_strong(expected, resource) || expected == resource) {
            return;
        }
    }

    spdlog::error("[CmdListHook] Out of placeholder slots");
}

void CmdListHook::push(Marker marker) {
    std::scoped_lock _{g_marker_mutex};

    // Markers only pile up if the engine stopped recording our copies; keep the list short then.
    if (g_markers.size() >= 64) {
        g_markers.pop_front();
    }

    g_markers.push_back(std::move(marker));
}
} // namespace ptdlss
