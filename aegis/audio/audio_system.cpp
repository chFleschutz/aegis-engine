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
    std::erase_if(m_unowned, [this](const UnownedSound& playing) { return !m_engine->isPlaying(playing.sound); });
    std::erase_if(m_fading, [this](SoundId sound) { return !m_engine->isPlaying(sound); });
    if (!musicPlays())
        m_music.playing.reset(); // It ended: its clip needs to stay loaded no longer
    std::erase_if(m_music.fading, [this](SoundId sound) { return !m_engine->isPlaying(sound); });
    applyPause(registry);
    applyMusicPause(registry);
}

auto AudioSystem::Impl::play(world::Registry& registry, world::Entity entity) -> std::expected<void, Error>
{
    const auto& source = registry.get<AudioSource>(entity);
    if (source.clip.slot() && source.clip.state() == assets::AssetState::Pending)
    {
        stop(entity);
        m_waiting.push_back(entity);
        return {};
    }
    auto sound = startSound(source.clip, soundDesc(source, positionOf(registry, entity)), pauses(registry, source.bus));
    if (!sound)
        return std::unexpected{ std::move(sound.error()) };
    stop(entity);
    m_sounds.push_back({ .entity = entity, .sound = *sound, .bus = source.bus });
    return {};
}

auto AudioSystem::Impl::startSound(const assets::AssetRef<assets::AudioClip>& clip, const SoundDesc& desc, bool paused) -> std::expected<SoundId, Error>
{
    if (!clip)
        return makeError(ErrorCode::NotLoaded, std::format("The clip {} is not loaded: {}", clip.id(), assets::loadFailure(clip).value_or("it is still loading")));
    auto sound = m_engine->play(clip.shared(), desc, paused);
    if (!sound)
        return makeError(sound.error().code, std::format("The clip {} doesn't play: {}", clip.id(), sound.error().message));
    return sound;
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

auto AudioSystem::Impl::play(const world::Registry& registry, const assets::AssetRef<assets::AudioClip>& clip, const SoundDesc& desc)
    -> std::expected<SoundId, Error>
{
    auto sound = startSound(clip, desc, pauses(registry, desc.bus));
    if (sound)
        m_unowned.push_back({ .sound = *sound, .bus = desc.bus });
    return sound;
}

void AudioSystem::Impl::set(SoundId sound, const SoundDesc& desc)
{
    if (isUnowned(sound))
        m_engine->set(sound, desc);
}

void AudioSystem::Impl::stop(SoundId sound, float fadeSeconds)
{
    if (!isUnowned(sound))
        return;
    m_engine->stop(sound, fadeSeconds);
    if (!m_engine->isPlaying(sound)) // One that fades stays, so that a later stop finds it
        std::erase_if(m_unowned, [sound](const UnownedSound& playing) { return playing.sound == sound; });
}

auto AudioSystem::Impl::isPlaying(SoundId sound) const -> bool
{
    return isUnowned(sound) && m_engine->isPlaying(sound);
}

auto AudioSystem::Impl::isUnowned(SoundId sound) const -> bool
{
    return std::ranges::contains(m_unowned, sound, &UnownedSound::sound);
}

void AudioSystem::Impl::stopAll()
{
    for (const auto& playing : m_sounds)
        m_engine->stop(playing.sound);
    for (const auto& playing : m_unowned)
        m_engine->stop(playing.sound);
    for (const auto sound : m_fading)
        m_engine->stop(sound);
    stopMusic(0.0f);
    m_sounds.clear();
    m_unowned.clear();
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
    for (const auto& playing : m_unowned)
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

void placeListener(AudioEngine& engine, const world::Registry& registry)
{
    if (const auto camera = registry.first<MainCamera, GlobalTransform>())
    {
        const auto& transform = registry.get<GlobalTransform>(camera);
        engine.setListener(transform.location(), transform.forward(), transform.up());
    }
}

auto play(Entity entity) -> bool
{
    const auto refuse = [entity](std::string_view why) {
        entity.warnOnce(std::format("Cannot play the entity's sound: {}", why));
        return false;
    };
    if (!entity)
        return refuse("the entity is null or gone");
    auto* impl = SystemAccess::implOrWarn(entity.registry());
    if (!impl)
        return false;
    if (!entity.has<AudioSource>())
        return refuse("it has no AudioSource");
    const auto played = impl->play(entity.registry(), entity);
    return played ? true : refuse(describe(played.error()));
}

void stop(Entity entity, float fadeSeconds)
{
    if (auto* impl = entity ? SystemAccess::impl(entity.registry()) : nullptr)
        impl->stop(entity.id(), fadeSeconds);
}

auto isPlaying(Entity entity) -> bool
{
    const auto* impl = entity ? SystemAccess::impl(entity.registry()) : nullptr;
    return impl && impl->isPlaying(entity.id());
}

auto play(world::Registry& registry, const assets::AssetRef<assets::AudioClip>& clip, const SoundDesc& desc) -> SoundId
{
    auto* impl = SystemAccess::implOrWarn(registry);
    const bool loading = !clip && !assets::loadFailure(clip);
    if (!impl || loading)
        return {};
    const auto sound = impl->play(registry, clip, desc);
    if (!sound)
        world::warnOnce(registry, {}, std::format("Cannot play a sound: {}", describe(sound.error())));
    return sound.value_or(SoundId{});
}

void set(world::Registry& registry, SoundId sound, const SoundDesc& desc)
{
    if (auto* impl = SystemAccess::impl(registry))
        impl->set(sound, desc);
}

void stop(world::Registry& registry, SoundId sound, float fadeSeconds)
{
    if (auto* impl = SystemAccess::impl(registry))
        impl->stop(sound, fadeSeconds);
}

auto isPlaying(const world::Registry& registry, SoundId sound) -> bool
{
    const auto* impl = SystemAccess::impl(registry);
    return impl && impl->isPlaying(sound);
}

auto playAt(world::Registry& registry, const assets::AssetRef<assets::AudioClip>& clip, const math::Float3& location, float volume) -> bool
{
    return static_cast<bool>(play(registry, clip, { .volume = volume, .spatial = true, .position = location }));
}
}
