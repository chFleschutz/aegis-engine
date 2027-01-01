// aegis.audio:audio_system_impl: an AudioSystem's state and how it plays its world's sounds and music, and how the free
// functions reach it.
// An implementation partition: aegis.audio's own, kept out of what games and the engine import, so a change to it
// rebuilds only aegis.audio. audio_system.cpp and music.cpp import it.
module aegis.audio:audio_system_impl;

import std;
import aegis.assets.data;
import aegis.world;
import :audio_engine;
import :audio_system;
import :error;

namespace aegis::audio
{
struct AudioSystem::Impl
{
    struct EntitySound
    {
        world::Entity entity;
        SoundId sound;
        Bus bus; // The one it started on: the AudioSource's may have changed since
    };

    // One that no entity owns: a script started it with the clip
    struct UnownedSound
    {
        SoundId sound;
        Bus bus; // The one it started on: set never changes it
    };

    explicit Impl(AudioEngine& engine) :
        m_engine{ &engine }
    {
    }

    // AudioSystem's onBegin and onUpdate
    void begin(world::Registry& registry);
    void update(world::Registry& registry);

    // The free functions of the same name, on this world, whose caller logs the error. play takes an entity with an
    // AudioSource.
    auto play(world::Registry& registry, world::Entity entity) -> std::expected<void, Error>;
    void stop(world::Entity entity, float fadeSeconds = 0.0f);
    [[nodiscard]] auto isPlaying(world::Entity entity) const -> bool;
    auto play(const world::Registry& registry, const assets::AssetRef<assets::AudioClip>& clip, const SoundDesc& desc)
        -> std::expected<SoundId, Error>;
    void set(SoundId sound, const SoundDesc& desc);
    void stop(SoundId sound, float fadeSeconds);
    [[nodiscard]] auto isPlaying(SoundId sound) const -> bool;
    auto playMusic(const world::Registry& registry, const assets::AssetRef<assets::AudioClip>& clip, const MusicDesc& desc)
        -> std::expected<void, Error>;
    void stopMusic(float fadeSeconds);
    [[nodiscard]] auto music() const -> std::optional<assets::AssetId>;
    [[nodiscard]] auto takeMusic() -> CarriedMusic;
    void giveMusic(CarriedMusic& carried); // Empties it, unless it plays on another engine

    // Plays 'clip' on the engine; the error names it.
    auto startSound(const assets::AssetRef<assets::AudioClip>& clip, const SoundDesc& desc, bool paused) -> std::expected<SoundId, Error>;
    // Starts 'clip' as the music and fades out the track before; an error leaves that as it is.
    auto startMusic(const world::Registry& registry, const assets::AssetRef<assets::AudioClip>& clip, const MusicDesc& desc)
        -> std::expected<void, Error>;
    // Starts the waiting track once its clip is no longer pending.
    void startWaitingMusic(const world::Registry& registry);
    // Stops the playing track, and with a fade of 0 those that still fade out.
    void fadeOutMusic(float fadeSeconds);
    // Whether m_music's track plays: one that doesn't loop may have ended.
    [[nodiscard]] auto musicPlays() const -> bool;
    // Whether the world's current update pauses the music.
    [[nodiscard]] static auto pausesMusic(const world::Registry& registry) -> bool;
    // applyPause for the music.
    void applyMusicPause(const world::Registry& registry);

    // Whether 'sound' is in m_unowned.
    [[nodiscard]] auto isUnowned(SoundId sound) const -> bool;
    void stopAll();
    // Whether the world's current update pauses the sounds on 'bus'.
    [[nodiscard]] auto pauses(const world::Registry& registry, Bus bus) const -> bool;
    // Pauses and resumes the playing sounds, all but the music, as the current update asks.
    void applyPause(const world::Registry& registry);
    // Starts the waiting sources whose clip is no longer pending.
    void startWaiting(world::Registry& registry);
    // Starts the AudioSources added since the last update that play on begin.
    void startAdded(world::Registry& registry);

    AudioEngine* m_engine;
    std::vector<EntitySound> m_sounds;    // The AudioSources playing
    std::vector<SoundId> m_fading;        // The sounds that AudioSources stopped with a fade, until they end
    std::vector<world::Entity> m_waiting; // The AudioSources played while their clip is pending
    std::vector<world::Entity> m_added;   // The AudioSources added after begin, not yet updated
    std::vector<UnownedSound> m_unowned;  // Those started and not yet seen finished
    CarriedMusic::Tracks m_music;
    bool m_beganInPlay{ false }; // The world began in UpdateMode::Play; the system's begun() is true after a begin in Edit too
};

struct SystemAccess
{
    // The state of the registry's AudioSystem, or null without one. Inline, which a function defined in a class of a
    // named module is not by itself, so that audio_system.cpp and music.cpp each compile it into their own calls.
    static inline auto impl(const world::Registry& registry) -> AudioSystem::Impl*
    {
        const auto* system = registry.context<AudioSystem>();
        return system ? system->m_impl.get() : nullptr;
    }

    // The same for a call that starts a sound: null after a warning that the world has none
    static inline auto implOrWarn(world::Registry& registry) -> AudioSystem::Impl*
    {
        auto* found = impl(registry);
        if (!found)
            world::warnOnce(registry, {}, "This world plays no sound: it has no AudioSystem");
        return found;
    }
};
}
