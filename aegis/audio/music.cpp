module aegis.audio;

import std;
import aegis.core;
import aegis.world;
import :audio_system_impl;

// The world's music: AudioSystem's part of it, CarriedMusic and the free functions
namespace aegis::audio
{
CarriedMusic::CarriedMusic(AudioEngine& engine, Tracks tracks) :
    m_engine{ &engine },
    m_tracks{ std::move(tracks) }
{
}

CarriedMusic::CarriedMusic(CarriedMusic&& other) noexcept :
    m_engine{ std::exchange(other.m_engine, nullptr) },
    m_tracks{ std::exchange(other.m_tracks, {}) }
{
}

CarriedMusic::~CarriedMusic()
{
    stop();
}

auto CarriedMusic::operator=(CarriedMusic&& other) noexcept -> CarriedMusic&
{
    if (this != &other)
    {
        stop();
        m_engine = std::exchange(other.m_engine, nullptr);
        m_tracks = std::exchange(other.m_tracks, {});
    }
    return *this;
}

auto CarriedMusic::empty() const noexcept -> bool
{
    return !m_tracks.playing && !m_tracks.waiting && m_tracks.fading.empty();
}

void CarriedMusic::stop()
{
    if (m_tracks.playing)
        m_engine->stop(m_tracks.playing->sound);
    for (const auto sound : m_tracks.fading)
        m_engine->stop(sound);
    m_tracks = {};
}

auto AudioSystem::Impl::playMusic(const world::Registry& registry, const assets::AssetRef<assets::AudioClip>& clip, const MusicDesc& desc)
    -> std::expected<void, Error>
{
    if (m_music.waiting && m_music.waiting->clip == clip)
    {
        m_music.waiting->desc.volume = desc.volume;
        return {};
    }
    if (musicPlays() && m_music.playing->clip == clip)
    {
        m_music.waiting.reset();
        m_music.playing->desc.volume = desc.volume;
        m_engine->set(m_music.playing->sound, m_music.playing->desc);
        return {};
    }
    if (clip.slot() && clip.state() == assets::AssetState::Pending)
    {
        m_music.waiting = CarriedMusic::Request{ .clip = clip, .desc = desc };
        return {};
    }
    return startMusic(registry, clip, desc);
}

auto AudioSystem::Impl::startMusic(const world::Registry& registry, const assets::AssetRef<assets::AudioClip>& clip, const MusicDesc& desc)
    -> std::expected<void, Error>
{
    if (!clip)
        return makeError(ErrorCode::NotLoaded, std::format("The clip {} is not loaded", clip.id()));
    const SoundDesc soundDesc{ .bus = Bus::Music, .volume = desc.volume, .fadeInSeconds = desc.fadeSeconds, .loop = desc.loop };
    auto sound = m_engine->play(clip.shared(), soundDesc, pausesMusic(registry));
    if (!sound)
        return std::unexpected{ std::move(sound.error()) };
    m_music.waiting.reset();
    fadeOutMusic(desc.fadeSeconds);
    m_music.playing = CarriedMusic::Track{ .clip = clip, .desc = soundDesc, .sound = *sound };
    return {};
}

void AudioSystem::Impl::startWaitingMusic(const world::Registry& registry)
{
    if (!m_music.waiting || m_music.waiting->clip.state() == assets::AssetState::Pending)
        return;
    const auto request = *std::exchange(m_music.waiting, std::nullopt);
    if (auto started = startMusic(registry, request.clip, request.desc); !started)
        log::warn("The music does not play: {}", describe(started.error()));
}

void AudioSystem::Impl::stopMusic(float fadeSeconds)
{
    m_music.waiting.reset();
    fadeOutMusic(fadeSeconds);
}

void AudioSystem::Impl::fadeOutMusic(float fadeSeconds)
{
    if (const auto track = std::exchange(m_music.playing, std::nullopt))
        m_music.fading.push_back(track->sound);
    // Those that fade already keep their fade, unless this one is 0 (AudioEngine::stop)
    std::erase_if(m_music.fading, [this, fadeSeconds](SoundId sound) {
        m_engine->stop(sound, fadeSeconds);
        return !m_engine->isPlaying(sound);
    });
}

auto AudioSystem::Impl::music() const -> std::optional<assets::AssetId>
{
    if (m_music.waiting)
        return m_music.waiting->clip.id();
    if (musicPlays())
        return m_music.playing->clip.id();
    return std::nullopt;
}

auto AudioSystem::Impl::takeMusic() -> CarriedMusic
{
    if (!musicPlays())
        m_music.playing.reset();
    std::erase_if(m_music.fading, [this](SoundId sound) { return !m_engine->isPlaying(sound); });
    return CarriedMusic{ *m_engine, std::exchange(m_music, {}) };
}

void AudioSystem::Impl::giveMusic(CarriedMusic& carried)
{
    if (carried.empty() || carried.m_engine != m_engine)
        return;
    auto tracks = std::exchange(carried.m_tracks, {});
    if (!tracks.playing && !tracks.waiting) // Only tracks that fade out: they end beside the music the world has
    {
        m_music.fading.append_range(tracks.fading);
        return;
    }
    stopMusic(0.0f);
    m_music = std::move(tracks);
}

auto AudioSystem::Impl::musicPlays() const -> bool
{
    return m_music.playing && m_engine->isPlaying(m_music.playing->sound);
}

auto AudioSystem::Impl::pausesMusic(const world::Registry& registry) -> bool
{
    return registry.time().mode == world::UpdateMode::Edit;
}

void AudioSystem::Impl::applyMusicPause(const world::Registry& registry)
{
    if (!m_music.playing)
        return;
    if (pausesMusic(registry))
        m_engine->pause(m_music.playing->sound);
    else
        m_engine->resume(m_music.playing->sound);
}

auto playMusic(world::Registry& registry, const assets::AssetRef<assets::AudioClip>& clip, const MusicDesc& desc) -> std::expected<void, Error>
{
    auto* system = registry.context<AudioSystem>();
    if (!system)
        return makeError(ErrorCode::NoAudio, "The world has no AudioSystem");
    return system->m_impl->playMusic(registry, clip, desc);
}

void stopMusic(world::Registry& registry, float fadeSeconds)
{
    if (auto* system = registry.context<AudioSystem>())
        system->m_impl->stopMusic(fadeSeconds);
}

auto music(const world::Registry& registry) -> std::optional<assets::AssetId>
{
    const auto* system = registry.context<AudioSystem>();
    return system ? system->m_impl->music() : std::nullopt;
}

auto takeMusic(world::Registry& registry) -> CarriedMusic
{
    auto* system = registry.context<AudioSystem>();
    return system ? system->m_impl->takeMusic() : CarriedMusic{};
}

void giveMusic(world::Registry& registry, CarriedMusic&& carried)
{
    auto given = std::move(carried); // Stops here unless a system takes it
    if (auto* system = registry.context<AudioSystem>())
        system->m_impl->giveMusic(given);
}
}
