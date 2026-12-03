#pragma once

#include <array>
#include <cstdint>
#include <optional>

namespace ptdlss {
// The game's own graphics options that the mod takes over. The mod's choice is written every frame, so it
// wins over the game's menu; the game's own value comes back when the mod lets go of an option.
// Also how strong each effect is: numbers on the post effect components of the game's camera.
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
        // 1 leaves an effect as strong as the game has it.
        std::array<float, (size_t)Effect::Count> strengths{1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
        // The engine's depth of field cannot work here: it is switched off, and lens() says what the mod's own
        // has to do in its place.
        bool own_depth_of_field{};
    };

    // What the game focuses with.
    struct Lens {
        float focus{};    // metres
        float f_number{};
        float sensor{};   // metres: the height of the picture on the sensor
    };

    // Once per frame on the game's main thread.
    void update(const Request& request);

    // False when this game has no such option.
    bool has(Effect effect) const { return m_available[(size_t)effect]; }
    // False until a strength of this effect was found on the camera.
    bool has_strength(Effect effect) const { return m_has_strength[(size_t)effect]; }
    // Set while Request::own_depth_of_field is on and both the game and the user want depth of field.
    std::optional<Lens> lens() const { return m_lens; }

private:
    static constexpr size_t OPTIONS = (size_t)Effect::Count + 3;

    void apply(size_t index, std::optional<int32_t> value);
    void update_camera(const Request& request, bool depth_of_field);

    std::array<std::optional<int32_t>, OPTIONS> m_game_values{}; // what the game had before the mod took an option over
    std::array<bool, (size_t)Effect::Count> m_available{};

    // A strength the mod scales: the game's own value and what the mod made of it, to notice the game changing it.
    struct Scaled {
        void* owner{};
        float game{};
        float written{};
    };
    std::array<Scaled, 8> m_scaled{};
    std::array<bool, (size_t)Effect::Count> m_has_strength{};
    std::optional<Lens> m_lens{};
};
} // namespace ptdlss
