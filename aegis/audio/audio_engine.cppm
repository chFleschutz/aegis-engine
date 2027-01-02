export module aegis.audio:audio_engine;

import std;
import aegis.assets.data;
import aegis.math;
import :error;

export namespace aegis::audio
{
/// @brief Identifies a sound an AudioEngine plays: a plain value, never reused. The default names no sound.
struct SoundId
{
    std::uint64_t value{ 0 };

    [[nodiscard]] auto valid() const noexcept -> bool { return value != 0; }
    /// @brief Whether it names a sound, which may have ended since (isPlaying)
    [[nodiscard]] explicit operator bool() const noexcept { return valid(); }
    [[nodiscard]] friend auto operator==(const SoundId&, const SoundId&) -> bool = default;
};

/// @brief The group a sound plays on, with a volume of its own (AudioEngine::setBusVolume). Every other bus feeds Master.
enum class Bus : std::uint8_t
{
    Master,  ///< The whole mix; a sound played on it is scaled by Master's volume alone
    Effects, ///< What a sound plays on unless it says otherwise
    Music,
    Ambience,
    Voice,
    Ui
};

/// @brief How a sound plays; AudioEngine::set changes all but its bus, its variations and its fade-in while
///        it plays.
struct SoundDesc
{
    /// @brief Read when the sound starts: AudioEngine::set ignores a changed bus.
    Bus bus{ Bus::Effects };
    float volume{ 1.0f };
    /// @brief Playback speed: 2 is an octave up and twice as fast.
    float pitch{ 1.0f };
    /// @brief Each play's pitch is drawn once, up to this fraction above or below 'pitch' (variedPitch), and stays with
    ///        the sound. Read when the sound starts, like volumeVariation: AudioEngine::set ignores both.
    float pitchVariation{ 0.0f };
    /// @brief Each play's volume is drawn once, up to this fraction below 'volume' (variedVolume).
    float volumeVariation{ 0.0f };
    /// @brief The sound starts silent and reaches its volume after this time, linearly; 0 starts it at its volume. Once,
    ///        not at each repeat of a loop. Read when the sound starts: AudioEngine::set ignores it.
    float fadeInSeconds{ 0.0f };
    bool loop{ false };
    /// @brief Placed at 'position' and heard from the listener (panned and attenuated); otherwise heard as it is.
    bool spatial{ false };
    math::Float3 position{};
    /// @brief Full volume up to this distance from the listener, then inverse attenuation (rolloff 1).
    float minDistance{ 1.0f };
    /// @brief The attenuation stops here: farther away the sound stays as quiet as at this distance.
    float maxDistance{ 100.0f };
};

/// @brief The pitch of a play that drew 'unit', in [0, 1): 'pitch' times a factor in [1 - variation, 1 + variation],
///        exactly 'pitch' at 0.5. 'variation' is clamped to [0, 0.95].
[[nodiscard]] auto variedPitch(float pitch, float variation, float unit) -> float;

/// @brief The volume of a play that drew 'unit', in [0, 1): 'volume' times a factor in [1 - variation, 1], so 'volume' is
///        the loudest. 'variation' is clamped to [0, 0.95].
[[nodiscard]] auto variedVolume(float volume, float variation, float unit) -> float;

/// @brief What tests read to see that a sound played, and how loud, without hearing it.
struct AudioStats
{
    std::uint64_t started{ 0 }; ///< Sounds started since the engine was created
    std::uint32_t playing{ 0 }; ///< Sounds playing now: started, and neither finished nor stopped; the paused and the fading ones too
    std::uint32_t paused{ 0 };  ///< The playing sounds that are paused
    /// @brief The largest absolute sample, over all channels, of what was mixed between the last two advance calls:
    ///        without a device, what the last advance itself mixed. 0 when nothing was mixed.
    float peak{ 0.0f };
};

/// @brief miniaudio's engine: the device, the mix of every playing sound and the listener. One per Engine, shared
///        by its worlds (each world's AudioSystem plays its own sounds through it).
class AudioEngine
{
public:
    struct Desc
    {
        /// @brief Play through the default audio device. Without one, nothing is heard and the mix advances by frame
        ///        time only (advance): headless runs and tests, the same on every machine. A device that cannot start
        ///        falls back to that, with a warning.
        bool device{ true };
        /// @brief The mix's format; clips of other rates are resampled.
        std::uint32_t sampleRate{ 48000 };
        std::uint32_t channels{ 2 };
        /// @brief Where the generator behind SoundDesc's variations starts: the same plays in the same order draw the
        ///        same pitches and volumes on every machine.
        std::uint32_t seed{ 1 };
    };

    /// @return ErrorCode::DeviceFailed if miniaudio's engine cannot start even without a device, or cannot make a bus.
    [[nodiscard]] static auto create(const Desc& desc) -> std::expected<std::unique_ptr<AudioEngine>, Error>;

    AudioEngine(const AudioEngine&) = delete;
    AudioEngine(AudioEngine&&) = delete;
    ~AudioEngine();

    auto operator=(const AudioEngine&) -> AudioEngine& = delete;
    auto operator=(AudioEngine&&) -> AudioEngine& = delete;

    /// @brief Plays through an audio device (Desc::device, and it started).
    [[nodiscard]] auto hasDevice() const noexcept -> bool;

    /// @brief Starts 'clip' from its beginning, or with 'paused' holds it there until resume. The sound keeps the clip
    ///        alive while it plays. A streamed clip is decoded where the mix is made (with a device, on its thread), by each
    ///        of its sounds for itself: that suits a music track or two, not many short effects at once.
    /// @return ErrorCode::NotLoaded for a null or empty clip, ErrorCode::PlayFailed if miniaudio cannot read a streamed
    ///         clip's bytes or create the sound.
    [[nodiscard]] auto play(std::shared_ptr<const assets::AudioClip> clip, const SoundDesc& desc, bool paused = false)
        -> std::expected<SoundId, Error>;

    /// @brief Changes how 'sound' plays, all but its bus, its variations and its fade-in: the new volume and pitch are scaled
    ///        by what the sound drew when it started, and a fade goes on. Nothing for a sound that finished or was stopped.
    void set(SoundId sound, const SoundDesc& desc);

    /// @brief Stops 'sound' and frees it; nothing for one that finished or was stopped. With 'fadeSeconds' it goes linearly
    ///        to silence over that time first, from the volume it has, and counts as playing until then; advance frees it.
    ///        A paused sound has nothing to fade and is cut. A second stop cuts a fading sound when its fade is 0 and
    ///        changes nothing otherwise.
    void stop(SoundId sound, float fadeSeconds = 0.0f);

    /// @brief Silences 'sound' and keeps its place in the clip until resume; it still counts as playing. Nothing for a
    ///        sound that is paused, fades out, finished or was stopped.
    void pause(SoundId sound);

    /// @brief Plays a paused 'sound' on from where it was paused; nothing for any other.
    void resume(SoundId sound);

    [[nodiscard]] auto isPaused(SoundId sound) const -> bool;

    /// @brief Whether 'sound' is playing: started, and neither finished nor stopped, paused or not. A looping sound
    ///        plays until it is stopped, and one stopped with a fade until the fade ends.
    [[nodiscard]] auto isPlaying(SoundId sound) const -> bool;

    /// @brief Scales every sound on 'bus', and for Bus::Master the whole mix: a sound is heard at its own volume times
    ///        its bus's times Master's. Below 0 is 0; above 1 amplifies. Each bus starts at 1, and a volume belongs to
    ///        the engine, not to a world: it stays when a world is reset.
    void setBusVolume(Bus bus, float volume);

    [[nodiscard]] auto busVolume(Bus bus) const -> float;

    /// @brief Places the listener the spatial sounds are heard from: one for every world's. audio::placeListener puts it
    ///        on a world's main camera, which the Engine does each frame for the world that renders.
    void setListener(const math::Float3& position, const math::Float3& forward, const math::Float3& up);

    /// @brief Once per frame. Without a device, mixes 'deltaSeconds' of audio (and drops it), so sounds advance by
    ///        frame time; with one, the device mixes on its own thread. Either way frees the sounds that finished.
    void advance(float deltaSeconds);

    [[nodiscard]] auto stats() const -> AudioStats;

private:
    struct Impl;

    explicit AudioEngine(std::unique_ptr<Impl> impl);

    std::unique_ptr<Impl> m_impl;
};
}
