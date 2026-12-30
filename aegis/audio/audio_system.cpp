module aegis.audio;

import std;
import aegis.core;
import aegis.world;
import :audio_system_impl;

namespace aegis::audio
{
namespace
{
auto soundDesc(const AudioSource& source, const math::Float3& position) -> SoundDesc
{
    return SoundDesc{
        .bus = source.bus,
        .volume = source.volume,
        .pitch = source.pitch,
        .pitchVariation = source.pitchVariation,
        .volumeVariation = source.volumeVariation,
        .fadeInSeconds = source.fadeInSeconds,
        .loop = source.loop,
        .spatial = source.spatial,
        .position = position,
        .minDistance = source.minDistance,
        .maxDistance = source.maxDistance,
    };
}

auto positionOf(world::Registry& registry, world::Entity entity) -> math::Float3
{
    if (registry.has<GlobalTransform>(entity))
        return registry.get<GlobalTransform>(entity).location();
    return registry.get<Transform>(entity).location;
}

// Whether a time scale of 0 pauses the sounds on 'bus'
auto pausesWithTime(Bus bus) -> bool
{
    switch (bus)
    {
    case Bus::Effects:
    case Bus::Ambience:
    case Bus::Voice:
        return true;
    case Bus::Master:
    case Bus::Music:
    case Bus::Ui:
        return false;
    }
    return false;
}
}

AudioSystem::AudioSystem(AudioEngine& engine) :
    m_impl{ std::make_unique<Impl>(engine) }
{
}

AudioSystem::~AudioSystem()
{
    m_impl->stopAll();
}

void AudioSystem::onAttach(world::Registry& registry)
{
    registry.addDestroyListener(this, [this](world::Registry&, world::Entity entity) { m_impl->stop(entity); });
    registry.onDestroy<AudioSource>().connect<&AudioSystem::onSourceDestroyed>(this);
    registry.onConstruct<AudioSource>().connect<&AudioSystem::onSourceAdded>(this);
}

void AudioSystem::onDetach(world::Registry& registry)
{
    m_impl->stopAll();
    registry.removeDestroyListener(this);
    registry.onDestroy<AudioSource>().disconnect(this);
    registry.onConstruct<AudioSource>().disconnect(this);
}

void AudioSystem::onBegin(world::Registry& registry)
{
    m_impl->begin(registry);
}

void AudioSystem::onUpdate(world::Registry& registry, float)
{
    m_impl->update(registry);
}

void AudioSystem::Impl::begin(world::Registry& registry)
{
    m_beganInPlay = registry.time().mode == world::UpdateMode::Play;
    if (!m_beganInPlay)
        return;

    std::vector<world::Entity> starting;
    for (auto&& [entity, source] : registry.view<AudioSource>().each())
    {
        if (source.playOnBegin)
            starting.emplace_back(entity);
    }
    for (const auto entity : starting)
    {
        if (auto played = play(registry, entity); !played)
            log::warn("An AudioSource does not play: {}", describe(played.error()));
    }
}

void AudioSystem::Impl::update(world::Registry& registry)
{
    if (registry.time().mode == world::UpdateMode::Edit)
    {
        if (m_beganInPlay)
            applyPause(registry);
        applyMusicPause(registry);
        return;
    }

    if (const auto camera = registry.first<MainCamera, GlobalTransform>())
    {
        const auto& transform = registry.get<GlobalTransform>(camera);
        m_engine->setListener(transform.location(), transform.forward(), transform.up());
    }
    startAdded(registry);
    startWaiting(registry);
    startWaitingMusic(registry);

    std::erase_if(m_sounds, [this, &registry](const EntitySound& playing) {
        if (!registry.valid(playing.entity) || !registry.has<AudioSource>(playing.entity) || !m_engine->isPlaying(playing.sound))
        {
            m_engine->stop(playing.sound);
            return true;
        }
        m_engine->set(playing.sound, soundDesc(registry.get<AudioSource>(playing.entity), positionOf(registry, playing.entity)));
        return false;
    });
    std::erase_if(m_oneShots, [this](const OneShot& playing) { return !m_engine->isPlaying(playing.sound); });
    std::erase_if(m_fading, [this](SoundId sound) { return !m_engine->isPlaying(sound); });
    if (!musicPlays())
        m_music.playing.reset(); // It ended: its clip needs to stay loaded no longer
    std::erase_if(m_music.fading, [this](SoundId sound) { return !m_engine->isPlaying(sound); });
    applyPause(registry);
    applyMusicPause(registry);
}

auto AudioSystem::Impl::play(world::Registry& registry, world::Entity entity) -> std::expected<void, Error>
{
    if (!registry.valid(entity) || !registry.has<AudioSource>(entity))
        return makeError(ErrorCode::NotLoaded, "The entity has no AudioSource");
    const auto& source = registry.get<AudioSource>(entity);
    if (source.clip.slot() && source.clip.state() == assets::AssetState::Pending)
    {
        stop(entity);
        m_waiting.push_back(entity);
        return {};
    }
    if (!source.clip)
        return makeError(ErrorCode::NotLoaded, std::format("The clip {} is not loaded", source.clip.id()));

    stop(entity);
    auto sound = m_engine->play(source.clip.shared(), soundDesc(source, positionOf(registry, entity)), pauses(registry, source.bus));
    if (!sound)
        return std::unexpected{ std::move(sound.error()) };
    m_sounds.push_back({ .entity = entity, .sound = *sound, .bus = source.bus });
    return {};
}

void AudioSystem::Impl::stop(world::Entity entity, float fadeSeconds)
{
    std::erase(m_added, entity);
    std::erase(m_waiting, entity);
    std::erase_if(m_sounds, [this, entity, fadeSeconds](const EntitySound& playing) {
        if (playing.entity != entity)
            return false;
        m_engine->stop(playing.sound, fadeSeconds);
        if (m_engine->isPlaying(playing.sound))
            m_fading.push_back(playing.sound);
        return true;
    });
}

auto AudioSystem::Impl::isPlaying(world::Entity entity) const -> bool
{
    return std::ranges::any_of(m_sounds, [this, entity](const EntitySound& playing) { return playing.entity == entity && m_engine->isPlaying(playing.sound); });
}

auto AudioSystem::Impl::playSound(const world::Registry& registry, const assets::AssetRef<assets::AudioClip>& clip, const SoundDesc& desc)
    -> std::expected<SoundId, Error>
{
    if (!clip)
        return makeError(ErrorCode::NotLoaded, std::format("The clip {} is not loaded", clip.id()));
    auto sound = m_engine->play(clip.shared(), desc, pauses(registry, desc.bus));
    if (!sound)
        return std::unexpected{ std::move(sound.error()) };
    m_oneShots.push_back({ .sound = *sound, .bus = desc.bus });
    return *sound;
}

void AudioSystem::Impl::set(SoundId sound, const SoundDesc& desc)
{
    if (isOneShot(sound))
        m_engine->set(sound, desc);
}

void AudioSystem::Impl::stop(SoundId sound, float fadeSeconds)
{
    if (!isOneShot(sound))
        return;
    m_engine->stop(sound, fadeSeconds);
    if (!m_engine->isPlaying(sound)) // One that fades stays, so that a later stop finds it
        std::erase_if(m_oneShots, [sound](const OneShot& playing) { return playing.sound == sound; });
}

auto AudioSystem::Impl::isPlaying(SoundId sound) const -> bool
{
    return isOneShot(sound) && m_engine->isPlaying(sound);
}

auto AudioSystem::Impl::isOneShot(SoundId sound) const -> bool
{
    return std::ranges::contains(m_oneShots, sound, &OneShot::sound);
}

void AudioSystem::Impl::stopAll()
{
    for (const auto& playing : m_sounds)
        m_engine->stop(playing.sound);
    for (const auto& playing : m_oneShots)
        m_engine->stop(playing.sound);
    for (const auto sound : m_fading)
        m_engine->stop(sound);
    stopMusic(0.0f);
    m_sounds.clear();
    m_oneShots.clear();
    m_fading.clear();
    m_waiting.clear();
    m_added.clear();
}

auto AudioSystem::Impl::pauses(const world::Registry& registry, Bus bus) const -> bool
{
    const auto& time = registry.time();
    if (time.mode == world::UpdateMode::Edit)
        return m_beganInPlay;
    return time.timeScale == 0.0f && pausesWithTime(bus);
}

void AudioSystem::Impl::applyPause(const world::Registry& registry)
{
    const auto apply = [&](SoundId sound, Bus bus) {
        if (pauses(registry, bus))
            m_engine->pause(sound);
        else
            m_engine->resume(sound);
    };
    for (const auto& playing : m_sounds)
        apply(playing.sound, playing.bus);
    for (const auto& playing : m_oneShots)
        apply(playing.sound, playing.bus);
}

void AudioSystem::Impl::startWaiting(world::Registry& registry)
{
    for (const auto entity : std::exchange(m_waiting, {}))
    {
        if (!registry.valid(entity) || !registry.has<AudioSource>(entity))
            continue;
        if (registry.get<AudioSource>(entity).clip.state() == assets::AssetState::Pending)
            m_waiting.push_back(entity);
        else if (auto played = play(registry, entity); !played)
            log::warn("An AudioSource does not play: {}", describe(played.error()));
    }
}

void AudioSystem::Impl::startAdded(world::Registry& registry)
{
    for (const auto entity : std::exchange(m_added, {}))
    {
        if (!registry.valid(entity) || !registry.has<AudioSource>(entity) || !registry.get<AudioSource>(entity).playOnBegin)
            continue;
        if (auto played = play(registry, entity); !played)
            log::warn("An AudioSource does not play: {}", describe(played.error()));
    }
}

void AudioSystem::onSourceDestroyed(entt::registry&, entt::entity entity)
{
    std::erase(m_impl->m_added, world::Entity{ entity });
    std::erase(m_impl->m_waiting, world::Entity{ entity });
}

void AudioSystem::onSourceAdded(entt::registry&, entt::entity entity)
{
    if (m_impl->m_beganInPlay)
        m_impl->m_added.emplace_back(entity);
}

auto play(world::Registry& registry, world::Entity entity) -> std::expected<void, Error>
{
    auto* system = registry.context<AudioSystem>();
    if (!system)
        return makeError(ErrorCode::NoAudio, "The world has no AudioSystem");
    return system->m_impl->play(registry, entity);
}

void stop(world::Registry& registry, world::Entity entity, float fadeSeconds)
{
    if (auto* system = registry.context<AudioSystem>())
        system->m_impl->stop(entity, fadeSeconds);
}

auto isPlaying(const world::Registry& registry, world::Entity entity) -> bool
{
    const auto* system = registry.context<AudioSystem>();
    return system && system->m_impl->isPlaying(entity);
}

auto playSound(world::Registry& registry, const assets::AssetRef<assets::AudioClip>& clip, const SoundDesc& desc) -> std::expected<SoundId, Error>
{
    auto* system = registry.context<AudioSystem>();
    if (!system)
        return makeError(ErrorCode::NoAudio, "The world has no AudioSystem");
    return system->m_impl->playSound(registry, clip, desc);
}

void set(world::Registry& registry, SoundId sound, const SoundDesc& desc)
{
    if (auto* system = registry.context<AudioSystem>())
        system->m_impl->set(sound, desc);
}

void stop(world::Registry& registry, SoundId sound, float fadeSeconds)
{
    if (auto* system = registry.context<AudioSystem>())
        system->m_impl->stop(sound, fadeSeconds);
}

auto isPlaying(const world::Registry& registry, SoundId sound) -> bool
{
    const auto* system = registry.context<AudioSystem>();
    return system && system->m_impl->isPlaying(sound);
}

auto playOneShot(world::Registry& registry, const assets::AssetRef<assets::AudioClip>& clip, const math::Float3& position, float volume)
    -> std::expected<void, Error>
{
    if (auto sound = playSound(registry, clip, { .volume = volume, .spatial = true, .position = position }); !sound)
        return std::unexpected{ std::move(sound.error()) };
    return {};
}
}
