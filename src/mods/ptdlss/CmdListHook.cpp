#include <algorithm>
#include <array>
#include <atomic>
#include <deque>
#include <memory>
#include <mutex>

#include <spdlog/spdlog.h>
#include <wrl/client.h>

#include <utility/PointerHook.hpp>

#include "CmdListHook.hpp"

namespace ptdlss {
namespace {
// ID3D12GraphicsCommandList vtable slots (fixed by the COM ABI).
enum Slot : size_t {
    Reset = 10,
    ClearState = 11,
    CopyTextureRegion = 16,
    CopyResource = 17,
    SetPipelineState = 25,
    SetDescriptorHeaps = 28,
    SetComputeRootSignature = 29,
    SetComputeRootDescriptorTable = 31,
    SetComputeRoot32BitConstant = 33,
    SetComputeRoot32BitConstants = 35,
    SetComputeRootConstantBufferView = 37,
    SetComputeRootShaderResourceView = 39,
    SetComputeRootUnorderedAccessView = 41,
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
std::array<std::unique_ptr<PointerHook>, 64> g_hooks{};
bool g_installed{};
std::mutex g_install_mutex{};

std::mutex g_marker_mutex{};
std::deque<CmdListHook::Marker> g_markers{};
std::array<std::atomic<ID3D12Resource*>, 32> g_placeholders{};

// Set while our callback records on a list, so its own calls are not mistaken for the engine's.
thread_local bool g_in_callback{};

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
    if (dst != nullptr && src != nullptr && on_copy(list, dst->pResource, src->pResource, dst->Type == D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX ? dst->SubresourceIndex : 0)) {
        return;
    }

    original<decltype(&copy_texture_region_hook)>(Slot::CopyTextureRegion)(list, dst, x, y, z, src, box);
}

void STDMETHODCALLTYPE copy_resource_hook(List* list, ID3D12Resource* dst, ID3D12Resource* src) {
    if (on_copy(list, dst, src, 0)) {
        return;
    }

    original<decltype(&copy_resource_hook)>(Slot::CopyResource)(list, dst, src);
}

void STDMETHODCALLTYPE set_pipeline_state_hook(List* list, ID3D12PipelineState* pso) {
    if (!g_in_callback) {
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
} // namespace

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
