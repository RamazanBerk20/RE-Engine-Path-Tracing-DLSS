#pragma once

#include <array>
#include <cstdint>
#include <optional>

namespace ptdlss {
// The game's own graphics options that the mod takes over. The mod's choice is written every frame, so it
// wins over the game's menu; the game's own value comes back when the mod lets go of an option.
class GameSettings {
public:
    enum class Effect : size_t { MotionBlur, DepthOfField, Bloom, LensFlare, FilmGrain, LensDistortion, ChromaticAberration, Count };
    static constexpr const char* EFFECT_NAMES[]{"Motion blur", "Depth of field", "Bloom", "Lens flare", "Film grain", "Lens distortion", "Chromatic aberration"};

    enum class Choice : int32_t { Game, Off, On };
    static constexpr const char* CHOICE_NAMES[]{"Game setting", "Off", "On"};

    struct Request {
        // DLSS is running: interlaced and checkerboard rendering cannot work together with it and are switched off.
        bool upscaling{};
        // Also switch off the game's own anti-aliasing and upscaler (not where the stage builds on them).
        bool replace_antialiasing{};
        std::array<Choice, (size_t)Effect::Count> effects{};
        // Every model is drawn in its most detailed version at any distance, so nothing switches models
        // ("pops") as the camera moves.
        bool full_detail_models{};
        // Objects are drawn without the engine's GPU instance compaction. That compute shader has a race that
        // newer NVIDIA drivers expose under Proton: objects drop out of the list for a frame and pop in and
        // out (vkd3d-proton issue 3287, fixed there on 2026-11-20; this is for Proton builds older than that).
        bool no_instanced_draw{};
    };

    // Once per frame on the game's main thread.
    void update(const Request& request);

    // False when this game has no such option.
    bool has(Effect effect) const { return m_available[(size_t)effect]; }
    bool has_full_detail_models() const { return m_has_full_detail; }
    bool has_instanced_draw() const { return m_has_instanced_draw; }

private:
    static constexpr size_t OPTIONS = (size_t)Effect::Count + 3;

    void apply(size_t index, std::optional<int32_t> value);

    std::array<std::optional<int32_t>, OPTIONS> m_game_values{}; // what the game had before the mod took an option over
    std::array<bool, (size_t)Effect::Count> m_available{};
    bool m_has_full_detail{};
    bool m_forced_full_detail{}; // the mod switched the engine's level of detail off and has to switch it back
    bool m_has_instanced_draw{};
    bool m_forced_no_instancing{};
};
} // namespace ptdlss
