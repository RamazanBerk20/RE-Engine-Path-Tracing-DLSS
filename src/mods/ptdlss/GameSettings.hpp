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
    };

    // Once per frame on the game's main thread.
    void update(const Request& request);

    // False when this game has no such option.
    bool has(Effect effect) const { return m_available[(size_t)effect]; }

private:
    static constexpr size_t OPTIONS = (size_t)Effect::Count + 3;

    void apply(size_t index, std::optional<int32_t> value);

    std::array<std::optional<int32_t>, OPTIONS> m_game_values{}; // what the game had before the mod took an option over
    std::array<bool, (size_t)Effect::Count> m_available{};
};
} // namespace ptdlss
