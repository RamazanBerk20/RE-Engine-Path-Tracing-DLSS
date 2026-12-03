#pragma once

#include <cstdint>
#include <optional>

#include <sdk/intrusive_ptr.hpp>

namespace sdk {
class ManagedObject;
}

namespace ptdlss {
struct PathTracingSettings {
    bool enabled{};
    // Indices into the engine's own choices, see PathTracing::SAMPLES and PathTracing::BOUNCES.
    int32_t samples{};
    int32_t bounces{};
};

// Switches the engine's ray tracer (via.render.ExperimentalRayTrace on the main camera) to pure path tracing:
// every light and shadow is traced, and the rasterized shadow maps are turned off.
// Based on the "Ray Tracing Tweaks" of praydog's REFramework, which this replaces.
class PathTracing {
public:
    // The only values the engine accepts.
    static constexpr const char* SAMPLES[]{"1", "2", "4"};
    static constexpr const char* BOUNCES[]{"0", "1", "2", "3", "7"};

    // Once per frame on the game's main thread. Gives the game its own settings back when not enabled.
    void update(const PathTracingSettings& settings);

    // False when the game has no ray tracer or it has no pure path tracing mode.
    bool is_available() const { return m_available; }
    bool is_active() const { return m_component.get() != nullptr; }

private:
    void restore();

    bool m_available{true}; // until the first update says otherwise
    sdk::intrusive_ptr<sdk::ManagedObject> m_component{}; // the ray tracer we changed
    bool m_created{};                                      // the camera had none, this one is ours
    bool m_game_enabled{};
    std::optional<int32_t> m_game_mode{};
    std::optional<float> m_game_sky_boost{}; // the sky light multiplier the game had, while ours is in place
    bool m_shadows_disabled{};
};
} // namespace ptdlss
