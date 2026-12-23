export module aegis.audio:audio_system;

import std;
import aegis.assets.data;
import aegis.math;
import aegis.world;
import :audio_engine;
import :error;

export namespace aegis::audio
{
/// @brief Starts the entity's AudioSource in the world of 'registry' from the beginning, ending the sound it played
///        before. One whose clip slot is pending waits for it instead: each update tries again, starting it once the
///        clip is ready or logging why it doesn't play (the clip failed). stop, a destroyed entity, a removed AudioSource
///        and a reset end the wait.
/// @return ErrorCode::NoAudio if the world has no AudioSystem, ErrorCode::NotLoaded if the entity has no AudioSource or
///         its clip is not loaded (and not pending), or AudioEngine::play's errors.
auto play(world::Registry& registry, world::Entity entity) -> std::expected<void, Error>;

/// @brief Stops the sound of the entity's AudioSource in the world of 'registry', or its wait for a pending clip;
///        nothing if it plays none or the world has no AudioSystem. With 'fadeSeconds' the sound fades to silence over that
///        time (AudioEngine::stop) but is no longer the entity's: isPlaying is false at once, the sound stays where it was,
///        and play starts a new one beside it, which with AudioSource::fadeInSeconds is a cross-fade. Neither destroying
///        the entity nor a second stop ends it, only a reset or destroyed world.
void stop(world::Registry& registry, world::Entity entity, float fadeSeconds = 0.0f);

/// @brief Whether the entity's AudioSource in the world of 'registry' is playing (not while it waits for its clip),
///        paused included; false if the world has no AudioSystem.
[[nodiscard]] auto isPlaying(const world::Registry& registry, world::Entity entity) -> bool;

/// @brief Plays 'clip' in the world of 'registry' as 'desc' says, owned by no entity: for a sound that is not placed (a
///        menu click), loops, plays on another bus or at another pitch, or that the script moves or stops through the
///        SoundId. For a shot or a hit that is only heard at a place, playOneShot is shorter; for a sound that follows an
///        entity, use an AudioSource. The sound ends with its clip unless it loops, on stop, and when the world is reset
///        or destroyed. Several plays of one clip overlap.
/// @return ErrorCode::NoAudio if the world has no AudioSystem, ErrorCode::NotLoaded if the clip is not loaded, pending
///         included (a one-shot doesn't wait), or AudioEngine::play's errors.
/// @note A SoundId names nothing after a save game is loaded: a script that holds a loop starts it again in onCreate.
auto playSound(world::Registry& registry, const assets::AssetRef<assets::AudioClip>& clip, const SoundDesc& desc) -> std::expected<SoundId, Error>;

/// @brief Changes how a 'sound' that playSound started in the world of 'registry' plays, as AudioEngine::set does: a script
///        moves a spatial one this way. Nothing for any other ID: an ended sound's, another world's or the default.
void set(world::Registry& registry, SoundId sound, const SoundDesc& desc);

/// @brief Stops a 'sound' that playSound started in the world of 'registry'; nothing for any other ID. With 'fadeSeconds'
///        it fades to silence over that time first, as AudioEngine::stop does: until then isPlaying is true and a stop
///        without a fade cuts it.
void stop(world::Registry& registry, SoundId sound, float fadeSeconds = 0.0f);

/// @brief Whether 'sound' was started by playSound in the world of 'registry' and still plays, paused included; false for
///        any other ID.
[[nodiscard]] auto isPlaying(const world::Registry& registry, SoundId sound) -> bool;

/// @brief Plays 'clip' once at 'position' in the world of 'registry' (spatial, with SoundDesc's distances, on Bus::Effects),
///        owned by no entity: for a shot or a hit that a script starts and forgets. playSound plays one any other way, or
///        one to move or stop.
/// @return playSound's errors.
auto playOneShot(world::Registry& registry, const assets::AssetRef<assets::AudioClip>& clip, const math::Float3& position, float volume = 1.0f)
    -> std::expected<void, Error>;

/// @brief How playMusic plays a track.
struct MusicDesc
{
    float volume{ 1.0f };
    /// @brief How long the track fades in, and the one before it fades out; 0 cuts from one to the other.
    float fadeSeconds{ 1.0f };
    bool loop{ true };
};

/// @brief Makes 'clip' the music of the world of 'registry': its one track, not spatial, on Bus::Music. It fades in while the
///        track before fades out, beside any that still fades out from an earlier change. If it is the world's music already
///        (the same asset ID; playing or waiting), nothing starts and only its volume changes, to 'desc.volume' at once: a
///        level's script calls this in onCreate, and a restart of the level or a next one with the same track plays on. A
///        track that is fading out, or that didn't loop and has ended, is no longer the music and starts from its beginning.
///
///        One whose clip slot is pending waits: the track before plays on until an update finds the clip ready, or stays if
///        the clip failed, which logs a warning. A later call replaces the track that waits.
/// @return ErrorCode::NoAudio if the world has no AudioSystem, ErrorCode::NotLoaded if the clip is not loaded (and not
///         pending), or AudioEngine::play's errors; the music is then what it was.
/// @note The music outlasts a scene change and the load of a save game: the engine takes it before it resets the world and
///       gives it back after (takeMusic). What the old scene's scripts ask of the music in their onDestroy is lost.
auto playMusic(world::Registry& registry, const assets::AssetRef<assets::AudioClip>& clip, const MusicDesc& desc = {}) -> std::expected<void, Error>;

/// @brief Ends the music of the world of 'registry', and a track's wait for its clip. The track fades to silence over
///        'fadeSeconds', but is no longer the world's music: music is none at once. 0 cuts it, and what still fades out from
///        an earlier change. Nothing if the world has no music or no AudioSystem.
void stopMusic(world::Registry& registry, float fadeSeconds = 1.0f);

/// @brief The clip of the music of the world of 'registry': the track that waits for its clip, else the one that plays, paused
///        included; none if there is neither, or no AudioSystem.
[[nodiscard]] auto music(const world::Registry& registry) -> std::optional<assets::AssetId>;

/// @brief A world's music between takeMusic and giveMusic: the track that plays, the one that waits for its clip and those
///        still fading out. It owns their sounds, and stops them when it is destroyed still holding them.
/// @note Must not outlive the AudioEngine that plays it.
class CarriedMusic
{
public:
    CarriedMusic() = default;
    CarriedMusic(const CarriedMusic&) = delete;
    CarriedMusic(CarriedMusic&& other) noexcept;
    ~CarriedMusic();

    auto operator=(const CarriedMusic&) -> CarriedMusic& = delete;
    auto operator=(CarriedMusic&& other) noexcept -> CarriedMusic&;

    /// @brief Whether it holds no track: none that plays, waits or fades out.
    [[nodiscard]] auto empty() const noexcept -> bool;

private:
    friend class AudioSystem;

    struct Track
    {
        assets::AssetRef<assets::AudioClip> clip; // Keeps the asset loaded while the scene around it changes
        SoundDesc desc;                           // As it plays, for a changed volume
        SoundId sound;
    };

    struct Request
    {
        assets::AssetRef<assets::AudioClip> clip;
        MusicDesc desc;
    };

    // An AudioSystem holds its music as these too
    struct Tracks
    {
        std::optional<Track> playing;   // Its sound may have ended since
        std::optional<Request> waiting; // Its clip was pending at the last update
        std::vector<SoundId> fading;    // The tracks before, until they end
    };

    CarriedMusic(AudioEngine& engine, Tracks tracks);
    void stop();

    AudioEngine* m_engine{ nullptr }; // Null only without tracks
    Tracks m_tracks;
};

/// @brief Takes the music from the world of 'registry' without stopping it, to give it back after a reset of the world, which
///        ends every sound the world still has. The engine does this around each of its resets; a plain World::reset doesn't.
/// @return Empty if the world has no music or no AudioSystem.
[[nodiscard]] auto takeMusic(world::Registry& registry) -> CarriedMusic;

/// @brief Makes 'carried' the music of the world of 'registry', where it plays on from its place. Music that the world has
///        already is cut, unless 'carried' is empty or holds only tracks that fade out. Without an AudioSystem on the same
///        AudioEngine, 'carried' stops.
void giveMusic(world::Registry& registry, CarriedMusic&& carried);

/// @brief Plays a world's sounds through the engine's AudioEngine: starts the AudioSource components that play on
///        begin, and those added to the playing world with playOnBegin at its next update (which reads playOnBegin
///        then), follows the playing ones' GlobalTransform once per frame and places the listener on the world's main
///        camera. It ends its sounds when their entity or AudioSource goes, and all of them when the world is reset or
///        destroyed. A source whose clip is still pending (a load that finishes later) waits, and starts at the first
///        update that finds the clip ready.
///
///        It also plays the world's music (playMusic), which ends as every sound does, unless a reset's caller takes it first
///        (takeMusic), as the engine does.
///
///        While the world's time scale is 0 (World::setTimeScale), the sounds on Bus::Effects, Ambience and Voice are
///        paused, and one started then starts paused; those on Music, Ui and Master play on. A time scale above 0
///        changes neither pitch nor speed.
///
///        Only a playing world makes sound. An update in UpdateMode::Edit of a world that began in UpdateMode::Play (the
///        editor's paused play) pauses its sounds on every bus until the next one in Play, and does nothing else; a
///        world that began in Edit starts no source by itself. Any update in Edit pauses the music, however the world began.
///
///        A sound stopped with a fade is paused by neither and finishes its fade; one stopped while it is paused is cut.
/// @note World::addSystem makes it the registry's context (world::Registry::setContext), where the free functions above
///       find it.
class AudioSystem : public world::System
{
public:
    explicit AudioSystem(AudioEngine& engine) :
        m_engine{ &engine }
    {
    }

    AudioSystem(const AudioSystem&) = delete;
    AudioSystem(AudioSystem&&) = delete;
    ~AudioSystem() override;

    auto operator=(const AudioSystem&) -> AudioSystem& = delete;
    auto operator=(AudioSystem&&) -> AudioSystem& = delete;

    /// @brief After the transforms and the cameras, whose results it reads
    [[nodiscard]] auto phase() const -> world::Phase override { return world::Phase::LateUpdate; }

    /// @brief To pause the sounds of a playing world that an editor pauses
    [[nodiscard]] auto runsInEdit() const -> bool override { return true; }

    void onAttach(world::Registry& registry) override;
    void onDetach(world::Registry& registry) override;
    void onBegin(world::Registry& registry) override;
    void onUpdate(world::Registry& registry, float deltaSeconds) override;

private:
    friend auto play(world::Registry& registry, world::Entity entity) -> std::expected<void, Error>;
    friend void stop(world::Registry& registry, world::Entity entity, float fadeSeconds);
    friend auto isPlaying(const world::Registry& registry, world::Entity entity) -> bool;
    friend auto playSound(world::Registry& registry, const assets::AssetRef<assets::AudioClip>& clip, const SoundDesc& desc)
        -> std::expected<SoundId, Error>;
    friend void set(world::Registry& registry, SoundId sound, const SoundDesc& desc);
    friend void stop(world::Registry& registry, SoundId sound, float fadeSeconds);
    friend auto isPlaying(const world::Registry& registry, SoundId sound) -> bool;
    friend auto playMusic(world::Registry& registry, const assets::AssetRef<assets::AudioClip>& clip, const MusicDesc& desc)
        -> std::expected<void, Error>;
    friend void stopMusic(world::Registry& registry, float fadeSeconds);
    friend auto music(const world::Registry& registry) -> std::optional<assets::AssetId>;
    friend auto takeMusic(world::Registry& registry) -> CarriedMusic;
    friend void giveMusic(world::Registry& registry, CarriedMusic&& carried);

    struct EntitySound
    {
        world::Entity entity;
        SoundId sound;
        Bus bus; // The one it started on: the AudioSource's may have changed since
    };

    struct OneShot
    {
        SoundId sound;
        Bus bus; // The one it started on: set never changes it
    };

    // The free functions of the same name, on this world
    auto play(world::Registry& registry, world::Entity entity) -> std::expected<void, Error>;
    void stop(world::Entity entity, float fadeSeconds = 0.0f);
    [[nodiscard]] auto isPlaying(world::Entity entity) const -> bool;
    auto playSound(const world::Registry& registry, const assets::AssetRef<assets::AudioClip>& clip, const SoundDesc& desc)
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

    // Whether 'sound' is in m_oneShots.
    [[nodiscard]] auto isOneShot(SoundId sound) const -> bool;
    void stopAll();
    // Whether the world's current update pauses the sounds on 'bus'.
    [[nodiscard]] auto pauses(const world::Registry& registry, Bus bus) const -> bool;
    // Pauses and resumes the playing sounds, all but the music, as the current update asks.
    void applyPause(const world::Registry& registry);
    // Starts the waiting sources whose clip is no longer pending.
    void startWaiting(world::Registry& registry);
    void onSourceDestroyed(entt::registry& registry, entt::entity entity);
    // Queues an AudioSource added after a begin in Play for the next update, which starts it by its playOnBegin
    void onSourceAdded(entt::registry& registry, entt::entity entity);
    // Starts the AudioSources added since the last update that play on begin.
    void startAdded(world::Registry& registry);

    AudioEngine* m_engine;
    std::vector<EntitySound> m_sounds;    // The AudioSources playing
    std::vector<SoundId> m_fading;        // The sounds that AudioSources stopped with a fade, until they end
    std::vector<world::Entity> m_waiting; // The AudioSources played while their clip is pending
    std::vector<world::Entity> m_added;   // The AudioSources added after begin, not yet updated
    std::vector<OneShot> m_oneShots;      // The one-shots started and not yet seen finished
    CarriedMusic::Tracks m_music;
    bool m_beganInPlay{ false }; // The world began in UpdateMode::Play; begun() is true after a begin in Edit too
};
}
