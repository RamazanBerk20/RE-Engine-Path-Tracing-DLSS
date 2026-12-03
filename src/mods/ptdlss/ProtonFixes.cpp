#include <filesystem>
#include <fstream>
#include <string>

#include <windows.h>

#include <sdk/GameIdentity.hpp>

#include "ProtonFixes.hpp"

namespace ptdlss {
void install_proton_shader_quirks() {
    const auto ntdll = GetModuleHandleA("ntdll.dll");
    const auto under_wine = ntdll != nullptr && GetProcAddress(ntdll, "wine_get_version") != nullptr;

    if (!under_wine || !sdk::GameIdentity::get().is_re4() || GetEnvironmentVariableA("VKD3D_SHADER_QUIRKS", nullptr, 0) != 0 ||
        GetFileAttributesW(L"reframework\\ptdlss_disable.txt") != INVALID_FILE_ATTRIBUTES) {
        return;
    }

    wchar_t exe[MAX_PATH]{};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    auto file = std::filesystem::path{exe}.parent_path() / "ptdlss_shader_quirks.txt";

    // First time: the shaders vkd3d-proton compiled without the workaround are in its cache next to the game
    // and would be used again. The cache is rebuilt as the game runs.
    if (std::error_code error{}; !std::filesystem::exists(file, error)) {
        for (const auto name : {"vkd3d-proton.cache", "vkd3d-proton.cache.write"}) {
            std::filesystem::remove(file.parent_path() / name, error);
        }
    }

    {
        // The two shaders of vkd3d-proton pull request 3502 (CS_InstancingCompaction).
        std::ofstream out{file};
        out << "9c1fdb247cf0263c FORCE_TGSM_BARRIERS\n7ba6ba5976065496 FORCE_TGSM_BARRIERS\n";

        if (!out) {
            return;
        }
    }

    // vkd3d-proton reads the variable into a 128 character buffer; a longer path falls back to the name alone,
    // which works as long as the game was started from its own folder (Steam does that).
    auto value = file.string();

    if (value.size() > 120) {
        value = file.filename().string();
    }

    SetEnvironmentVariableA("VKD3D_SHADER_QUIRKS", value.c_str());
}
} // namespace ptdlss
