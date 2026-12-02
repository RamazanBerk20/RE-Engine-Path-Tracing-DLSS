#include <filesystem>
#include <mutex>
#include <unordered_map>

#include <dxgi1_4.h>
#include <intrin.h>
#include <spdlog/spdlog.h>

#include <wrl/client.h>

#include <utility/FunctionHook.hpp>
#include <utility/Module.hpp>
#include <utility/PointerHook.hpp>

#include <sl_helpers.h>

#include "REFramework.hpp"
#include "Streamline.hpp"

namespace ptdlss::streamline {
namespace {
bool g_initialized{};
bool g_attached{};
std::unordered_map<sl::Feature, bool> g_supported{};

// Identifies this mod to NGX. Any fixed GUID works for an application without an NVIDIA-assigned id.
constexpr auto PROJECT_ID = "adbfbfa5-8fe4-4e78-805e-bf3bdd432e4d";

void on_log(sl::LogType type, const char* msg) {
    std::string_view text{msg};

    while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) {
        text.remove_suffix(1);
    }

    switch (type) {
    case sl::LogType::eError:
        spdlog::error("[Streamline] {}", text);
        break;
    case sl::LogType::eWarn:
        spdlog::warn("[Streamline] {}", text);
        break;
    default:
        spdlog::info("[Streamline] {}", text);
        break;
    }
}
} // namespace

namespace {
// Frame Generation only works on a swapchain Streamline created, on a command queue it knows about, and
// Streamline's housekeeping runs from that swapchain's Present. So the game's own device, queue and swapchain
// creation calls are caught here and passed through Streamline ("manual hooking" in its documentation).
// The game keeps using the native device for everything else.
std::unique_ptr<FunctionHook> g_create_device_hook{};
std::unique_ptr<FunctionHook> g_create_factory_hooks[3]{};
std::unique_ptr<PointerHook> g_create_command_queue_hook{};
std::unique_ptr<PointerHook> g_create_swapchain_hook{};
std::unique_ptr<PointerHook> g_create_swapchain_for_hwnd_hook{};
std::mutex g_bootstrap_mutex{};
ID3D12Device* g_game_device{};  // native
ID3D12Device* g_proxy_device{}; // Streamline's wrapper around it
// Set while one of the hooks below calls into Streamline, which calls the hooked native functions itself.
thread_local bool g_inside_streamline{};

bool called_by_game(void* return_address) {
    return utility::get_module_within((uintptr_t)return_address).value_or(nullptr) == utility::get_executable();
}

// ID3D12Device::CreateCommandQueue
HRESULT STDMETHODCALLTYPE create_command_queue_hook(ID3D12Device* device, const D3D12_COMMAND_QUEUE_DESC* desc, REFIID riid, void** queue) {
    // The device is shared by everything in the process (under vkd3d-proton REFramework's throwaway device is the
    // same object), so the caller decides: only the game's own queues are Streamline's business.
    if (device == g_game_device && g_proxy_device != nullptr && !g_inside_streamline && called_by_game(_ReturnAddress())) {
        g_inside_streamline = true;
        const auto result = g_proxy_device->CreateCommandQueue(desc, riid, queue);
        g_inside_streamline = false;
        return result;
    }

    return g_create_command_queue_hook->get_original<decltype(&create_command_queue_hook)>()(device, desc, riid, queue);
}

// True when the swapchain is the game's own Direct3D 12 one and has to be created by Streamline.
// The caller's address says nothing here: REFramework hooks the same factory function and calls through.
bool wants_streamline_swapchain(IUnknown* queue, HWND hwnd) {
    if (g_inside_streamline || g_proxy_device == nullptr || queue == nullptr || hwnd == nullptr || hwnd == GetDesktopWindow()) {
        return false;
    }

    // REFramework finds the swapchain's functions by creating a throwaway one on a window of its own.
    char window_class[64]{};
    GetClassNameA(hwnd, window_class, sizeof(window_class));

    if (std::string_view{window_class}.starts_with("REFRAMEWORK")) {
        return false;
    }

    Microsoft::WRL::ComPtr<ID3D12CommandQueue> d3d12_queue{};
    return SUCCEEDED(queue->QueryInterface(IID_PPV_ARGS(&d3d12_queue)));
}

// Streamline's wrapper around the factory the game is calling. The wrapper holds the factory's reference.
template <typename T> T* upgrade_factory(T* factory) {
    void* proxy = factory;
    factory->AddRef();

    if (const auto result = slUpgradeInterface(&proxy); result != sl::Result::eOk) {
        spdlog::error("[Streamline] slUpgradeInterface on the DXGI factory failed: {}", sl::getResultAsStr(result));
        factory->Release();
        return nullptr;
    }

    return (T*)proxy;
}

// IDXGIFactory::CreateSwapChain
HRESULT STDMETHODCALLTYPE create_swapchain_hook(IDXGIFactory* factory, IUnknown* queue, DXGI_SWAP_CHAIN_DESC* desc, IDXGISwapChain** swapchain) {
    if (desc != nullptr && wants_streamline_swapchain(queue, desc->OutputWindow)) {
        if (const auto proxy = upgrade_factory(factory); proxy != nullptr) {
            g_inside_streamline = true;
            const auto result = proxy->CreateSwapChain(queue, desc, swapchain);
            g_inside_streamline = false;
            proxy->Release();
            spdlog::info("[Streamline] Created the game's swapchain (CreateSwapChain): {:x}", (uint32_t)result);
            return result;
        }
    }

    return g_create_swapchain_hook->get_original<decltype(&create_swapchain_hook)>()(factory, queue, desc, swapchain);
}

// IDXGIFactory2::CreateSwapChainForHwnd
HRESULT STDMETHODCALLTYPE create_swapchain_for_hwnd_hook(IDXGIFactory2* factory, IUnknown* queue, HWND hwnd, const DXGI_SWAP_CHAIN_DESC1* desc,
                                                         const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* fullscreen_desc, IDXGIOutput* output, IDXGISwapChain1** swapchain) {
    if (wants_streamline_swapchain(queue, hwnd)) {
        if (const auto proxy = upgrade_factory(factory); proxy != nullptr) {
            g_inside_streamline = true;
            const auto result = proxy->CreateSwapChainForHwnd(queue, hwnd, desc, fullscreen_desc, output, swapchain);
            g_inside_streamline = false;
            proxy->Release();
            spdlog::info("[Streamline] Created the game's swapchain (CreateSwapChainForHwnd): {:x}", (uint32_t)result);
            return result;
        }
    }

    return g_create_swapchain_for_hwnd_hook->get_original<decltype(&create_swapchain_for_hwnd_hook)>()(factory, queue, hwnd, desc, fullscreen_desc, output, swapchain);
}

// D3D12CreateDevice
HRESULT WINAPI create_device_hook(IUnknown* adapter, D3D_FEATURE_LEVEL level, REFIID riid, void** device) {
    const auto result = g_create_device_hook->get_original<decltype(create_device_hook)>()(adapter, level, riid, device);

    // A null device pointer is a capability probe.
    if (FAILED(result) || device == nullptr || *device == nullptr || !called_by_game(_ReturnAddress())) {
        return result;
    }

    std::scoped_lock _{g_bootstrap_mutex};

    if (g_game_device != nullptr) {
        return result;
    }

    Microsoft::WRL::ComPtr<ID3D12Device> native{};

    if (FAILED(((IUnknown*)*device)->QueryInterface(IID_PPV_ARGS(&native))) || !init() || !attach(native.Get())) {
        return result;
    }

    void* proxy = native.Get();
    native->AddRef(); // held by the wrapper

    if (const auto upgraded = slUpgradeInterface(&proxy); upgraded != sl::Result::eOk) {
        spdlog::error("[Streamline] slUpgradeInterface on the device failed: {}", sl::getResultAsStr(upgraded));
        native->Release();
        return result;
    }

    g_game_device = native.Get();
    g_proxy_device = (ID3D12Device*)proxy;

    const auto device_vtable = *(void***)native.Get();
    g_create_command_queue_hook = std::make_unique<PointerHook>(&device_vtable[8], (void*)&create_command_queue_hook);

    spdlog::info("[Streamline] Attached to the game's device {:x}", (uintptr_t)g_game_device);
    return result;
}

void hook_create_device() {
    static std::once_flag once{};
    std::call_once(once, [] {
        // The game loads d3d12.dll itself, later than this.
        if (const auto d3d12 = LoadLibraryA("d3d12.dll"); d3d12 != nullptr) {
            g_create_device_hook = std::make_unique<FunctionHook>((uintptr_t)GetProcAddress(d3d12, "D3D12CreateDevice"), &create_device_hook);
            g_create_device_hook->create();
        }
    });
}

template <size_t N, typename... Args> HRESULT WINAPI create_factory_hook(Args... args) {
    // Factories are created before devices, outside of DllMain: the place to get ready for the device.
    hook_create_device();

    const auto result = g_create_factory_hooks[N]->template get_original<HRESULT WINAPI(Args...)>()(args...);
    const auto factory = std::get<sizeof...(Args) - 1>(std::tie(args...));

    if (SUCCEEDED(result) && factory != nullptr && *factory != nullptr) {
        static std::once_flag once{};
        std::call_once(once, [&] {
            // Every factory shares this vtable.
            const auto vtable = *(void***)*factory;
            g_create_swapchain_hook = std::make_unique<PointerHook>(&vtable[10], (void*)&create_swapchain_hook);
            g_create_swapchain_for_hwnd_hook = std::make_unique<PointerHook>(&vtable[15], (void*)&create_swapchain_for_hwnd_hook);
        });
    }

    return result;
}
} // namespace

void install_early_hooks() {
    // Escape hatch: with this file next to the game, the mod leaves device and swapchain creation alone.
    if (GetFileAttributesW(L"reframework\\ptdlss_disable.txt") != INVALID_FILE_ATTRIBUTES) {
        return;
    }

    const auto dxgi = GetModuleHandleA("dxgi.dll");

    if (dxgi == nullptr) {
        return;
    }

    const auto hook = [&](size_t n, const char* name, auto fn) {
        if (const auto target = GetProcAddress(dxgi, name); target != nullptr) {
            g_create_factory_hooks[n] = std::make_unique<FunctionHook>((uintptr_t)target, fn);
            g_create_factory_hooks[n]->create();
        }
    };

    hook(0, "CreateDXGIFactory", &create_factory_hook<0, REFIID, void**>);
    hook(1, "CreateDXGIFactory1", &create_factory_hook<1, REFIID, void**>);
    hook(2, "CreateDXGIFactory2", &create_factory_hook<2, UINT, REFIID, void**>);
}

bool init() {
    if (g_initialized) {
        return true;
    }

    // Next to the game, not in REFramework's data folder (which moves to AppData when the game folder is read-only).
    const auto dir = std::filesystem::path{*utility::get_module_path(utility::get_executable())}.parent_path() / "reframework" / "streamline";

    // sl.interposer.dll is delay-loaded: loading it by full path first is what makes the sl* imports resolve.
    if (LoadLibraryW((dir / "sl.interposer.dll").c_str()) == nullptr) {
        spdlog::error("[Streamline] Could not load {} (error {})", (dir / "sl.interposer.dll").string(), GetLastError());
        return false;
    }

    static const auto plugin_dir = dir.wstring();
    static const wchar_t* plugin_dirs[]{plugin_dir.c_str()};
    static const sl::Feature features[]{sl::kFeatureDLSS};

    sl::Preferences pref{};
    pref.logLevel = sl::LogLevel::eDefault;
    pref.logMessageCallback = &on_log;
    pref.pathsToPlugins = plugin_dirs;
    pref.numPathsToPlugins = 1;
    // No over-the-air plugin updates: the DLLs next to the mod are the ones that were tested.
    pref.flags = sl::PreferenceFlags::eDisableCLStateTracking | sl::PreferenceFlags::eUseManualHooking | sl::PreferenceFlags::eUseFrameBasedResourceTagging;
    pref.featuresToLoad = features;
    pref.numFeaturesToLoad = (uint32_t)std::size(features);
    pref.engine = sl::EngineType::eCustom;
    pref.engineVersion = "RE Engine";
    pref.projectId = PROJECT_ID;
    pref.renderAPI = sl::RenderAPI::eD3D12;

    if (const auto result = slInit(pref); result != sl::Result::eOk) {
        spdlog::error("[Streamline] slInit failed: {}", sl::getResultAsStr(result));
        return false;
    }

    spdlog::info("[Streamline] Initialized from {}", dir.string());
    g_initialized = true;
    return true;
}

bool attach(ID3D12Device* device) {
    if (g_attached) {
        return true;
    }

    if (!g_initialized || device == nullptr) {
        return false;
    }

    if (const auto result = slSetD3DDevice(device); result != sl::Result::eOk) {
        spdlog::error("[Streamline] slSetD3DDevice failed: {}", sl::getResultAsStr(result));
        return false;
    }

    auto luid = device->GetAdapterLuid();
    sl::AdapterInfo adapter{};
    adapter.deviceLUID = (uint8_t*)&luid;
    adapter.deviceLUIDSizeInBytes = sizeof(luid);

    for (const auto feature : {sl::kFeatureDLSS}) {
        const auto result = slIsFeatureSupported(feature, adapter);
        g_supported[feature] = result == sl::Result::eOk;
        spdlog::info("[Streamline] Feature {}: {}", (uint32_t)feature, sl::getResultAsStr(result));
    }

    g_attached = true;
    return true;
}

bool is_attached() {
    return g_attached;
}

bool is_supported(sl::Feature feature) {
    const auto it = g_supported.find(feature);
    return it != g_supported.end() && it->second;
}

sl::FrameToken* begin_frame() {
    sl::FrameToken* token{};

    if (!g_attached || slGetNewFrameToken(token) != sl::Result::eOk) {
        return nullptr;
    }

    return token;
}
} // namespace ptdlss::streamline
