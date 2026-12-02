#include <filesystem>
#include <unordered_map>

#include <spdlog/spdlog.h>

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

bool init() {
    if (g_initialized) {
        return true;
    }

    const auto dir = REFramework::get_persistent_dir("reframework") / "streamline";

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
