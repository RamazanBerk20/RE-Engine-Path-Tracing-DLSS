#include <condition_variable>
#include <deque>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <memory>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <spdlog/spdlog.h>

#include <wrl/client.h>

#include <utility/PointerHook.hpp>

#include "REFramework.hpp"
#include "ShaderPatch.hpp"
#include "ShaderSwap.hpp"

namespace ptdlss::shader_swap {
namespace {
using Microsoft::WRL::ComPtr;

// ID3D12Device vtable slots (fixed by the COM ABI).
constexpr size_t CREATE_COMPUTE_PIPELINE_STATE = 11;
constexpr size_t CREATE_PIPELINE_LIBRARY = 44; // ID3D12Device1
constexpr size_t CREATE_PIPELINE_STATE = 47;   // ID3D12Device2
// ID3D12PipelineLibrary vtable slots.
constexpr size_t LOAD_COMPUTE_PIPELINE = 10;
constexpr size_t LOAD_PIPELINE = 13; // ID3D12PipelineLibrary1

std::unique_ptr<PointerHook> g_compute_hook{};
std::unique_ptr<PointerHook> g_stream_hook{};
std::unique_ptr<PointerHook> g_library_hook{};
std::unique_ptr<PointerHook> g_load_compute_hook{};
std::unique_ptr<PointerHook> g_load_pipeline_hook{};

// Set while this module creates a pipeline itself, so it is not taken for one of the game's.
thread_local bool g_ours{};

// FNV-1a over the whole bytecode: names a shader across runs of the same game build.
uint64_t shader_id(const void* data, size_t size) {
    uint64_t hash = 0xcbf29ce484222325ull;

    for (size_t i = 0; i < size; ++i) {
        hash = (hash ^ ((const uint8_t*)data)[i]) * 0x100000001b3ull;
    }

    return hash;
}

// A ray tracing pipeline of the game's that may be the path tracer, kept until it is patched.
struct Candidate {
    ComPtr<ID3D12PipelineState> original{}; // held, so its address never names another pipeline
    ComPtr<ID3D12Device> device{};
    ComPtr<ID3D12RootSignature> root_signature{};
    std::vector<uint8_t> bytecode{};
    UINT node_mask{};
    D3D12_PIPELINE_STATE_FLAGS flags{};
    uint64_t id{};
};

std::mutex g_queue_mutex{};
std::condition_variable g_queue_signal{};
std::deque<Candidate> g_queue{};
std::atomic<bool> g_started{};
std::atomic<bool> g_active{};

std::shared_mutex g_map_mutex{};
std::unordered_map<ID3D12PipelineState*, ComPtr<ID3D12PipelineState>> g_map{}; // original -> patched
std::atomic<size_t> g_map_size{};
#ifdef DEVELOPER
std::unordered_map<ID3D12PipelineState*, uint64_t> g_ids{}; // dev: every remembered pipeline's shader id, under g_map_mutex
std::unordered_set<ID3D12PipelineState*> g_seen{};       // dev: pipelines already named in the log
#endif

void remember(ID3D12Device* device, const D3D12_COMPUTE_PIPELINE_STATE_DESC& desc, void* pipeline) {
    if (g_ours || pipeline == nullptr || desc.CS.pShaderBytecode == nullptr || !shader_patch::uses_ray_queries(desc.CS.pShaderBytecode, desc.CS.BytecodeLength)) {
        return;
    }

    Candidate candidate{};
    candidate.original = (ID3D12PipelineState*)pipeline;
    candidate.device = device;
    candidate.root_signature = desc.pRootSignature;
    candidate.bytecode.assign((const uint8_t*)desc.CS.pShaderBytecode, (const uint8_t*)desc.CS.pShaderBytecode + desc.CS.BytecodeLength);
    candidate.node_mask = desc.NodeMask;
    candidate.flags = desc.Flags;
    candidate.id = shader_id(desc.CS.pShaderBytecode, desc.CS.BytecodeLength);

    {
        std::scoped_lock _{g_queue_mutex};
        g_queue.push_back(std::move(candidate));
    }

    g_queue_signal.notify_one();
}

// Patches the remembered pipelines one by one, once path tracing has been switched on for the first time.
void worker() {
    for (;;) {
        Candidate candidate{};

        {
            std::unique_lock lock{g_queue_mutex};
            g_queue_signal.wait(lock, [] { return !g_queue.empty(); });
            candidate = std::move(g_queue.front());
            g_queue.pop_front();
        }

        const auto patched = shader_patch::patch(candidate.bytecode.data(), candidate.bytecode.size(), candidate.id);
#ifdef DEVELOPER
        {
            std::unique_lock _{g_map_mutex};
            g_ids[candidate.original.Get()] = candidate.id;
        }
#endif

        if (!patched) {
            continue;
        }

        D3D12_COMPUTE_PIPELINE_STATE_DESC desc{};
        desc.pRootSignature = candidate.root_signature.Get();
        desc.CS = {patched->data(), patched->size()};
        desc.NodeMask = candidate.node_mask;
        desc.Flags = candidate.flags;
        ComPtr<ID3D12PipelineState> pipeline{};

        g_ours = true;
        const auto result = candidate.device->CreateComputePipelineState(&desc, IID_PPV_ARGS(&pipeline));
        g_ours = false;

        if (FAILED(result)) {
            spdlog::error("[ShaderSwap] {:016x}: the patched pipeline could not be created ({:x})", candidate.id, (uint32_t)result);
            continue;
        }

        std::unique_lock _{g_map_mutex};
        g_map[candidate.original.Get()] = std::move(pipeline);
        g_map_size = g_map.size();
    }
}

#ifdef DEVELOPER
// Dev: the bytecode that takes the place of shader `id` when the pipeline is built, from
// reframework/shaders/replace/<id>.dxil, to try a patch without rebuilding the mod.
const std::vector<uint8_t>* replacement(uint64_t id) {
    static std::mutex mutex{};
    static std::unordered_map<uint64_t, std::optional<std::vector<uint8_t>>> cache{};
    std::scoped_lock _{mutex};

    if (const auto it = cache.find(id); it != cache.end()) {
        return it->second ? &*it->second : nullptr;
    }

    auto& entry = cache[id];
    std::ifstream file{REFramework::get_persistent_dir("reframework") / "shaders" / "replace" / std::format("{:016x}.dxil", id), std::ios::binary};

    if (file) {
        entry = std::vector<uint8_t>{std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
    }

    return entry ? &*entry : nullptr;
}

// Dev: the description with the replacement shader, or nothing.
std::optional<D3D12_COMPUTE_PIPELINE_STATE_DESC> replaced(const D3D12_COMPUTE_PIPELINE_STATE_DESC& desc) {
    if (desc.CS.pShaderBytecode == nullptr || desc.CS.BytecodeLength == 0) {
        return std::nullopt;
    }

    const auto id = shader_id(desc.CS.pShaderBytecode, desc.CS.BytecodeLength);
    const auto bytes = replacement(id);

    if (bytes == nullptr) {
        return std::nullopt;
    }

    auto copy = desc;
    copy.CS = {bytes->data(), bytes->size()};
    copy.CachedPSO = {}; // made from the original shader
    spdlog::info("[ShaderSwap] Compute shader {:016x} replaced from file ({} bytes)", id, bytes->size());
    return copy;
}

// Dev: every compute shader goes to reframework/shaders/<id>.dxil, with a log line naming its pipeline.
void dump(const D3D12_SHADER_BYTECODE& cs, void* pipeline, const char* how) {
    if (cs.pShaderBytecode == nullptr || cs.BytecodeLength == 0) {
        return;
    }

    const auto id = shader_id(cs.pShaderBytecode, cs.BytecodeLength);
    static std::mutex mutex{};
    std::scoped_lock _{mutex};
    const auto dir = REFramework::get_persistent_dir("reframework") / "shaders";
    const auto file = dir / std::format("{:016x}.dxil", id);
    std::error_code ec{};

    if (!std::filesystem::exists(file, ec)) {
        std::filesystem::create_directories(dir, ec);
        std::ofstream{file, std::ios::binary}.write((const char*)cs.pShaderBytecode, (std::streamsize)cs.BytecodeLength);
    }

    spdlog::info("[ShaderSwap] {} pipeline {:x} compute shader {:016x} ({} bytes)", how, (uintptr_t)pipeline, id, cs.BytecodeLength);
}
#endif

HRESULT STDMETHODCALLTYPE create_compute_pipeline_state_hook(ID3D12Device* device, const D3D12_COMPUTE_PIPELINE_STATE_DESC* desc, REFIID riid, void** pipeline) {
    const auto original = g_compute_hook->get_original<decltype(&create_compute_pipeline_state_hook)>();
#ifdef DEVELOPER
    if (desc != nullptr && !g_ours) {
        if (const auto swapped = replaced(*desc); swapped) {
            return original(device, &*swapped, riid, pipeline);
        }
    }
#endif
    const auto result = original(device, desc, riid, pipeline);

    if (SUCCEEDED(result) && desc != nullptr && pipeline != nullptr) {
#ifdef DEVELOPER
        if (!g_ours) {
            dump(desc->CS, *pipeline, "compute");
        }
#endif
        remember(device, *desc, *pipeline);
    }

    return result;
}

// A pipeline state stream: subobjects one after the other, each a type tag followed by its payload, aligned to a
// pointer. Only the compute shader is looked for; the stream is walked by the payload sizes D3D12 defines.
const D3D12_SHADER_BYTECODE* find_compute_shader(const D3D12_PIPELINE_STATE_STREAM_DESC* desc) {
    auto at = (const uint8_t*)desc->pPipelineStateSubobjectStream;
    const auto end = at + desc->SizeInBytes;

    while (at + sizeof(void*) <= end) {
        const auto type = *(const D3D12_PIPELINE_STATE_SUBOBJECT_TYPE*)at;
        size_t payload{};

        switch (type) {
        case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_ROOT_SIGNATURE: payload = sizeof(ID3D12RootSignature*); break;
        case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_VS:
        case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PS:
        case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DS:
        case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_HS:
        case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_GS:
        case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_CS:
        case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_AS:
        case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_MS: payload = sizeof(D3D12_SHADER_BYTECODE); break;
        case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_NODE_MASK: payload = sizeof(UINT); break;
        case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_CACHED_PSO: payload = sizeof(D3D12_CACHED_PIPELINE_STATE); break;
        case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_FLAGS: payload = sizeof(D3D12_PIPELINE_STATE_FLAGS); break;
        default: return nullptr; // a graphics pipeline, or a subobject this walk does not know
        }

        const auto payload_at = at + ((sizeof(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE) + alignof(void*) - 1) & ~(alignof(void*) - 1));

        if (type == D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_CS) {
            return (const D3D12_SHADER_BYTECODE*)payload_at;
        }

        at = payload_at + ((payload + alignof(void*) - 1) & ~(alignof(void*) - 1));
    }

    return nullptr;
}

HRESULT STDMETHODCALLTYPE create_pipeline_state_hook(ID3D12Device2* device, const D3D12_PIPELINE_STATE_STREAM_DESC* desc, REFIID riid, void** pipeline) {
    const auto result = g_stream_hook->get_original<decltype(&create_pipeline_state_hook)>()(device, desc, riid, pipeline);
#ifdef DEVELOPER
    if (SUCCEEDED(result) && desc != nullptr && pipeline != nullptr) {
        if (const auto cs = find_compute_shader(desc); cs != nullptr) {
            dump(*cs, *pipeline, "stream");
        }
    }
#endif
    return result;
}

HRESULT STDMETHODCALLTYPE load_compute_pipeline_hook(ID3D12PipelineLibrary* library, LPCWSTR name, const D3D12_COMPUTE_PIPELINE_STATE_DESC* desc, REFIID riid,
                                                     void** pipeline) {
    ComPtr<ID3D12Device> device{};
    library->GetDevice(IID_PPV_ARGS(&device));
#ifdef DEVELOPER
    // A replaced shader is built anew instead: the library holds the pipeline made from the original.
    if (desc != nullptr && device != nullptr) {
        if (const auto swapped = replaced(*desc); swapped) {
            return g_compute_hook->get_original<decltype(&create_compute_pipeline_state_hook)>()(device.Get(), &*swapped, riid, pipeline);
        }
    }
#endif
    const auto result = g_load_compute_hook->get_original<decltype(&load_compute_pipeline_hook)>()(library, name, desc, riid, pipeline);

    if (SUCCEEDED(result) && desc != nullptr && pipeline != nullptr && device != nullptr) {
#ifdef DEVELOPER
        dump(desc->CS, *pipeline, "library");
#endif
        remember(device.Get(), *desc, *pipeline);
    }

    return result;
}

HRESULT STDMETHODCALLTYPE load_pipeline_hook(ID3D12PipelineLibrary1* library, LPCWSTR name, const D3D12_PIPELINE_STATE_STREAM_DESC* desc, REFIID riid, void** pipeline) {
    const auto result = g_load_pipeline_hook->get_original<decltype(&load_pipeline_hook)>()(library, name, desc, riid, pipeline);
#ifdef DEVELOPER
    if (SUCCEEDED(result) && desc != nullptr && pipeline != nullptr) {
        if (const auto cs = find_compute_shader(desc); cs != nullptr) {
            dump(*cs, *pipeline, "library stream");
        }
    }
#endif
    return result;
}

HRESULT STDMETHODCALLTYPE create_pipeline_library_hook(ID3D12Device1* device, const void* blob, SIZE_T size, REFIID riid, void** library) {
    const auto result = g_library_hook->get_original<decltype(&create_pipeline_library_hook)>()(device, blob, size, riid, library);

    if (SUCCEEDED(result) && library != nullptr && *library != nullptr && g_load_compute_hook == nullptr) {
        // Every library shares this vtable.
        const auto vtable = *(void***)*library;
        g_load_compute_hook = std::make_unique<PointerHook>(&vtable[LOAD_COMPUTE_PIPELINE], (void*)&load_compute_pipeline_hook);

        if (ComPtr<ID3D12PipelineLibrary1> library1{}; SUCCEEDED(((IUnknown*)*library)->QueryInterface(IID_PPV_ARGS(&library1)))) {
            g_load_pipeline_hook = std::make_unique<PointerHook>(&vtable[LOAD_PIPELINE], (void*)&load_pipeline_hook);
        }

        spdlog::info("[ShaderSwap] Hooked pipeline library loads");
    }

    return result;
}
} // namespace

void install(ID3D12Device* device) {
    static std::once_flag once{};
    std::call_once(once, [&] {
        const auto vtable = *(void***)device;
        g_compute_hook = std::make_unique<PointerHook>(&vtable[CREATE_COMPUTE_PIPELINE_STATE], (void*)&create_compute_pipeline_state_hook);

        if (ComPtr<ID3D12Device1> device1{}; SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&device1)))) {
            g_library_hook = std::make_unique<PointerHook>(&vtable[CREATE_PIPELINE_LIBRARY], (void*)&create_pipeline_library_hook);
        }

        if (ComPtr<ID3D12Device2> device2{}; SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&device2)))) {
            g_stream_hook = std::make_unique<PointerHook>(&vtable[CREATE_PIPELINE_STATE], (void*)&create_pipeline_state_hook);
        }

        spdlog::info("[ShaderSwap] Hooked pipeline creation on device {:x}", (uintptr_t)device);
    });
}

void set_path_tracing(bool active) {
    g_active = active;

    if (active && !g_started.exchange(true)) {
        std::thread{worker}.detach();
        spdlog::info("[ShaderSwap] Patching the path tracing shaders in the background");
    }
}

ID3D12PipelineState* substitute(ID3D12PipelineState* pipeline) {
    if (!g_active.load(std::memory_order_relaxed) || g_map_size.load(std::memory_order_relaxed) == 0 || pipeline == nullptr) {
        return pipeline;
    }

#ifdef DEVELOPER
    // Dev: names each ray tracing shader the first time it runs while path tracing is on.
    if (std::unique_lock _{g_map_mutex}; g_ids.contains(pipeline) && g_seen.insert(pipeline).second) {
        spdlog::info("[ShaderSwap] path tracing runs {:016x} ({})", g_ids[pipeline], g_map.contains(pipeline) ? "patched" : "not patched");
    }
#endif

    std::shared_lock _{g_map_mutex};
    const auto it = g_map.find(pipeline);
    return it != g_map.end() ? it->second.Get() : pipeline;
}
} // namespace ptdlss::shader_swap
