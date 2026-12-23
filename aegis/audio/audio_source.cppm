export module aegis.audio:audio_source;

import std;
import aegis.assets.data;
import aegis.reflect;
import :audio_engine;

// The save-file names of a sound's bus
export template<>
struct aegis::reflect::EnumNames<aegis::audio::Bus>
{
    static constexpr auto values = std::to_array<std::pair<std::string_view, aegis::audio::Bus>>({
        { "Master", aegis::audio::Bus::Master },
        { "Effects", aegis::audio::Bus::Effects },
        { "Music", aegis::audio::Bus::Music },
        { "Ambience", aegis::audio::Bus::Ambience },
        { "Voice", aegis::audio::Bus::Voice },
        { "Ui", aegis::audio::Bus::Ui },
    });
};

export namespace aegis::audio
{
/// @brief A sound an entity plays, from where the entity is. A playing world's AudioSystem starts it on begin or when it
///        is added to a playing world (playOnBegin), or when a script calls audio::play, and follows the entity's
///        GlobalTransform while it plays.
struct AudioSource
{
    assets::AssetRef<assets::AudioClip> clip;
    /// @brief The bus whose volume scales it, and which says whether a paused game pauses it (AudioSystem). Read when
    ///        it starts: a change while it plays counts from its next play.
    Bus bus{ Bus::Effects };
    float volume{ 1.0f };
    /// @brief Playback speed: 2 is an octave up and twice as fast.
    float pitch{ 1.0f };
    /// @brief Each play's pitch is drawn once, when it starts, up to this fraction above or below 'pitch' (0 to 0.95).
    float pitchVariation{ 0.0f };
    /// @brief Each play's volume is drawn once, when it starts, up to this fraction below 'volume' (0 to 0.95).
    float volumeVariation{ 0.0f };
    /// @brief Each play starts silent and reaches its volume after this time; a loop's repeats don't fade.
    float fadeInSeconds{ 0.0f };
    bool loop{ false };
    bool playOnBegin{ true };
    /// @brief Heard from the entity's position (panned and attenuated); otherwise heard the same everywhere.
    bool spatial{ true };
    /// @brief Full volume up to this distance from the listener, then inverse attenuation.
    float minDistance{ 1.0f };
    /// @brief The attenuation stops here.
    float maxDistance{ 100.0f };
};

/// @brief Registers AudioSource (see world::registerComponent), so a scene file saves it and the editor shows it.
auto registerComponents(reflect::TypeRegistry& types) -> std::expected<void, reflect::Error>;
}
