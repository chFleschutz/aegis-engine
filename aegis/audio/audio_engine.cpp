module;

#include <miniaudio.h>

module aegis.audio;

import std;
import aegis.core;

namespace aegis::audio
{
namespace
{
// What a sound of a streamed clip reads: a decoder of its own over the clip's bytes. A data source around miniaudio's
// decoder, because that can't rewind a Vorbis file that doesn't tell its length, and so wouldn't loop it: this one opens
// the decoder again. miniaudio keeps pointers to it, so it never moves.
struct ClipStream
{
    ma_data_source_base base{}; // First: miniaudio takes a pointer to the stream for one to its base
    ma_decoder decoder{};
    const assets::AudioClip* clip{ nullptr };
    bool baseReady{ false };
    bool decoderReady{ false };

    ClipStream() = default;
    ClipStream(const ClipStream&) = delete;
    ClipStream(ClipStream&&) = delete;
    auto operator=(const ClipStream&) -> ClipStream& = delete;
    auto operator=(ClipStream&&) -> ClipStream& = delete;

    ~ClipStream()
    {
        closeDecoder();
        if (baseReady)
            ma_data_source_uninit(&base);
    }

    // 'source' outlives the stream.
    [[nodiscard]] auto open(const assets::AudioClip& source) -> ma_result
    {
        static constexpr ma_data_source_vtable functions{
            .onRead = [](ma_data_source* self, void* samples, ma_uint64 count, ma_uint64* read) { return ma_decoder_read_pcm_frames(&of(self).decoder, samples, count, read); },
            .onSeek = [](ma_data_source* self, ma_uint64 frame) { return of(self).seek(frame); },
            .onGetDataFormat = [](ma_data_source* self, ma_format* format, ma_uint32* channels, ma_uint32* sampleRate, ma_channel* map, std::size_t mapSize) { return ma_decoder_get_data_format(&of(self).decoder, format, channels, sampleRate, map, mapSize); },
            .onGetCursor = [](ma_data_source* self, ma_uint64* cursor) { return ma_decoder_get_cursor_in_pcm_frames(&of(self).decoder, cursor); },
            .onGetLength = [](ma_data_source* self, ma_uint64* length) {
                *length = of(self).clip->frames;
                return MA_SUCCESS; },
            .onSetLooping = nullptr,
            .flags = 0,
        };
        clip = &source;
        auto config = ma_data_source_config_init();
        config.vtable = &functions;
        if (const auto result = ma_data_source_init(&config, &base); result != MA_SUCCESS)
            return result;
        baseReady = true;
        return openDecoder();
    }

private:
    static auto of(ma_data_source* source) -> ClipStream& { return *static_cast<ClipStream*>(source); }

    auto openDecoder() -> ma_result
    {
        const auto config = ma_decoder_config_init(ma_format_f32, clip->channels, clip->sampleRate);
        const auto result = ma_decoder_init_memory(clip->encoded.data(), clip->encoded.size(), &config, &decoder);
        decoderReady = result == MA_SUCCESS;
        return result;
    }

    void closeDecoder()
    {
        if (decoderReady)
            ma_decoder_uninit(&decoder);
        decoderReady = false;
    }

    auto seek(ma_uint64 frame) -> ma_result
    {
        const auto result = ma_decoder_seek_to_pcm_frame(&decoder, frame);
        if (result == MA_SUCCESS || frame != 0)
            return result;
        closeDecoder();
        return openDecoder();
    }
};

// A playing sound: the clip it reads, its own place in the clip and miniaudio's sound. The place is a cursor over the
// samples of a decoded clip, and a decoder over the bytes of a streamed one. miniaudio keeps pointers to them and to
// the sound, so a Voice never moves.
struct Voice
{
    std::shared_ptr<const assets::AudioClip> clip;
    ma_audio_buffer_ref buffer{};
    ClipStream stream;
    ma_sound sound{};
    bool bufferReady{ false };
    bool soundReady{ false };
    bool paused{ false };
    bool fadesIn{ false };
    ma_uint64 fadeOutEnd{ 0 }; // The engine's time, in frames, at which a stop with a fade ends the sound; 0 without one
    float pitchFactor{ 1.0f }; // Drawn when the sound starts; they scale every pitch and volume it is given
    float volumeFactor{ 1.0f };

    Voice() = default;
    Voice(const Voice&) = delete;
    Voice(Voice&&) = delete;
    auto operator=(const Voice&) -> Voice& = delete;
    auto operator=(Voice&&) -> Voice& = delete;

    ~Voice()
    {
        if (soundReady)
            ma_sound_uninit(&sound); // Before what it reads
        if (bufferReady)
            ma_audio_buffer_ref_uninit(&buffer);
    }

    // Makes what the sound reads, at the clip's start: miniaudio resamples from the clip's rate to the mix's.
    [[nodiscard]] auto openSource() -> std::expected<ma_data_source*, Error>
    {
        const auto cannotRead = [](ma_result result) {
            return makeError(ErrorCode::PlayFailed, std::format("Cannot read the clip ({})", ma_result_description(result)));
        };
        if (!clip->encoded.empty())
        {
            if (const auto result = stream.open(*clip); result != MA_SUCCESS)
                return cannotRead(result);
            return &stream;
        }
        if (const auto result = ma_audio_buffer_ref_init(ma_format_f32, clip->channels, clip->samples.data(), clip->frames, &buffer); result != MA_SUCCESS)
            return cannotRead(result);
        bufferReady = true;
        buffer.sampleRate = clip->sampleRate;
        return &buffer;
    }
};

constexpr float maxVariation{ 0.95f }; // Below 1, so that a varied pitch never reaches 0

void apply(Voice& voice, const SoundDesc& desc)
{
    auto& sound = voice.sound;
    ma_sound_set_volume(&sound, desc.volume * voice.volumeFactor);
    ma_sound_set_pitch(&sound, desc.pitch * voice.pitchFactor);
    ma_sound_set_looping(&sound, desc.loop ? MA_TRUE : MA_FALSE);
    ma_sound_set_spatialization_enabled(&sound, desc.spatial ? MA_TRUE : MA_FALSE);
    ma_sound_set_position(&sound, desc.position.x, desc.position.y, desc.position.z);
    ma_sound_set_min_distance(&sound, desc.minDistance);
    ma_sound_set_max_distance(&sound, desc.maxDistance);
}

auto playing(const Voice& voice) -> bool
{
    // miniaudio stops a paused sound, so it doesn't report it as playing. One the audio thread was still mixing when it
    // was paused may have reached its end there: it is finished.
    if (ma_sound_at_end(&voice.sound) == MA_TRUE)
        return false;
    // miniaudio still reports a sound as playing at the very frame its scheduled stop is due
    if (voice.fadeOutEnd != 0 && ma_engine_get_time_in_pcm_frames(ma_sound_get_engine(&voice.sound)) >= voice.fadeOutEnd)
        return false;
    return voice.paused || ma_sound_is_playing(&voice.sound) == MA_TRUE;
}

// How many frames of the mix a fade lasts: 0 for no time or less, at most what miniaudio's fader counts to.
auto fadeFrames(float seconds, std::uint32_t sampleRate) -> ma_uint64
{
    if (!(seconds > 0.0f))
        return 0;
    constexpr double maxFrames{ std::numeric_limits<std::uint32_t>::max() };
    return static_cast<ma_uint64>(std::min(static_cast<double>(seconds) * sampleRate, maxFrames));
}
}

auto variedPitch(float pitch, float variation, float unit) -> float
{
    return pitch * (1.0f + std::clamp(variation, 0.0f, maxVariation) * (2.0f * unit - 1.0f));
}

auto variedVolume(float volume, float variation, float unit) -> float
{
    return volume * (1.0f - std::clamp(variation, 0.0f, maxVariation) * unit);
}

struct AudioEngine::Impl
{
    static constexpr std::size_t groupCount{ std::to_underlying(Bus::Ui) }; // Every bus but Master, the first

    ma_engine engine{};
    std::array<ma_sound_group, groupCount> groups{};
    std::size_t groupsReady{ 0 };
    bool device{ false };
    std::uint32_t sampleRate{ 0 };
    std::uint32_t channels{ 0 };
    std::unordered_map<std::uint64_t, std::unique_ptr<Voice>> voices;
    std::uint64_t nextId{ 1 };
    std::uint64_t started{ 0 };
    std::mt19937 random;
    double pendingFrames{ 0.0 };            // The part of a frame advance has not mixed yet
    std::vector<float> scratch;             // What advance mixes into without a device
    std::atomic<float> runningPeak{ 0.0f }; // Since the last advance; raised by the thread that mixes
    float peak{ 0.0f };                     // What the last advance took from runningPeak

    Impl() = default;
    Impl(const Impl&) = delete;
    Impl(Impl&&) = delete;
    auto operator=(const Impl&) -> Impl& = delete;
    auto operator=(Impl&&) -> Impl& = delete;

    ~Impl()
    {
        voices.clear(); // Before the groups and the engine they play in
        for (auto& group : std::span{ groups }.first(groupsReady))
            ma_sound_group_uninit(&group);
        ma_engine_uninit(&engine);
    }

    // Uniform in [0, 1), from the top 24 bits, which a float holds exactly: std::uniform_real_distribution's results
    // differ between the standard libraries.
    [[nodiscard]] auto drawUnit() -> float
    {
        return static_cast<float>(random() >> 8u) * 0x1p-24f;
    }

    [[nodiscard]] auto find(SoundId sound) const -> Voice*
    {
        const auto it = voices.find(sound.value);
        return it == voices.end() ? nullptr : it->second.get();
    }

    // Null for Master: its sounds play straight into the engine, whose volume is Master's.
    [[nodiscard]] auto groupOf(Bus bus) -> ma_sound_group*
    {
        return bus == Bus::Master ? nullptr : &groups[std::to_underlying(bus) - 1u];
    }

    // miniaudio's onProcess, after each chunk it mixes: on the audio thread with a device, so no lock and no
    // allocation. Only one thread mixes, so between the load and the store runningPeak can only drop to 0.
    static void measurePeak(void* userData, float* samples, ma_uint64 frames)
    {
        auto& impl = *static_cast<Impl*>(userData);
        auto chunkPeak = 0.0f;
        for (const auto sample : std::span{ samples, static_cast<std::size_t>(frames * impl.channels) })
            chunkPeak = std::max(chunkPeak, std::abs(sample));
        if (chunkPeak > impl.runningPeak.load(std::memory_order_relaxed))
            impl.runningPeak.store(chunkPeak, std::memory_order_relaxed);
    }
};

auto AudioEngine::create(const Desc& desc) -> std::expected<std::unique_ptr<AudioEngine>, Error>
{
    auto impl = std::make_unique<Impl>();
    impl->sampleRate = desc.sampleRate;
    impl->channels = desc.channels;
    impl->random.seed(desc.seed);

    auto config = ma_engine_config_init();
    config.channels = desc.channels;
    config.sampleRate = desc.sampleRate;
    config.onProcess = &Impl::measurePeak;
    config.pProcessUserData = impl.get();
    if (desc.device)
    {
        if (const auto result = ma_engine_init(&config, &impl->engine); result == MA_SUCCESS)
            impl->device = true;
        else
            log::warn("No audio device ({}): sound is mixed without one and not heard", ma_result_description(result));
    }
    if (!impl->device)
    {
        config.noDevice = MA_TRUE;
        if (const auto result = ma_engine_init(&config, &impl->engine); result != MA_SUCCESS)
            return makeError(ErrorCode::DeviceFailed, std::format("Cannot start miniaudio's engine ({})", ma_result_description(result)));
    }
    for (auto& group : impl->groups)
    {
        // A bus has no pitch: without the flag miniaudio would resample every bus, even at pitch 1
        if (const auto result = ma_sound_group_init(&impl->engine, MA_SOUND_FLAG_NO_PITCH, nullptr, &group); result != MA_SUCCESS)
            return makeError(ErrorCode::DeviceFailed, std::format("Cannot make an audio bus ({})", ma_result_description(result)));
        ++impl->groupsReady;
    }
    return std::unique_ptr<AudioEngine>{ new AudioEngine{ std::move(impl) } };
}

AudioEngine::AudioEngine(std::unique_ptr<Impl> impl) :
    m_impl{ std::move(impl) }
{
}

AudioEngine::~AudioEngine() = default;

auto AudioEngine::hasDevice() const noexcept -> bool
{
    return m_impl->device;
}

auto AudioEngine::play(std::shared_ptr<const assets::AudioClip> clip, const SoundDesc& desc, bool paused) -> std::expected<SoundId, Error>
{
    if (!clip || clip->frames == 0 || clip->channels == 0 || (clip->samples.empty() && clip->encoded.empty()))
        return makeError(ErrorCode::NotLoaded, "The clip is not loaded or holds no audio");

    auto voice = std::make_unique<Voice>();
    voice->clip = std::move(clip);
    const auto source = voice->openSource();
    if (!source)
        return std::unexpected{ source.error() };
    if (const auto result = ma_sound_init_from_data_source(&m_impl->engine, *source, 0, m_impl->groupOf(desc.bus), &voice->sound);
        result != MA_SUCCESS)
        return makeError(ErrorCode::PlayFailed, std::format("Cannot create a sound ({})", ma_result_description(result)));
    voice->soundReady = true;

    ma_sound_set_attenuation_model(&voice->sound, ma_attenuation_model_inverse);
    ma_sound_set_rolloff(&voice->sound, 1.0f);
    // Both are drawn even without a variation, so giving one sound a variation doesn't change what the others draw
    voice->pitchFactor = variedPitch(1.0f, desc.pitchVariation, m_impl->drawUnit());
    voice->volumeFactor = variedVolume(1.0f, desc.volumeVariation, m_impl->drawUnit());
    apply(*voice, desc);
    // miniaudio's fader is a volume of its own, so set doesn't touch a fade. It counts the frames the sound mixes: a sound
    // that starts paused fades in when it resumes.
    if (const auto frames = fadeFrames(desc.fadeInSeconds, m_impl->sampleRate); frames > 0)
    {
        ma_sound_set_fade_in_pcm_frames(&voice->sound, 0.0f, 1.0f, frames);
        voice->fadesIn = true;
    }
    voice->paused = paused; // miniaudio makes a sound stopped, so a paused one only waits for its start
    if (const auto result = paused ? MA_SUCCESS : ma_sound_start(&voice->sound); result != MA_SUCCESS)
        return makeError(ErrorCode::PlayFailed, std::format("Cannot start a sound ({})", ma_result_description(result)));

    const SoundId id{ m_impl->nextId++ };
    m_impl->voices.emplace(id.value, std::move(voice));
    ++m_impl->started;
    return id;
}

void AudioEngine::set(SoundId sound, const SoundDesc& desc)
{
    if (auto* voice = m_impl->find(sound))
        apply(*voice, desc);
}

void AudioEngine::stop(SoundId sound, float fadeSeconds)
{
    auto* voice = m_impl->find(sound);
    if (!voice)
        return;

    // miniaudio takes up a fade when it next mixes the sound, so a fade-out would replace a fade-in it hasn't begun and
    // start at full volume. Such a sound is still silent and is cut, like a paused one, whose fade would not advance.
    const auto unheard = voice->paused || (voice->fadesIn && ma_sound_get_time_in_pcm_frames(&voice->sound) == 0);
    const auto frames = fadeFrames(fadeSeconds, m_impl->sampleRate);
    if (frames == 0 || unheard || !playing(*voice))
    {
        ma_sound_stop(&voice->sound);
        m_impl->voices.erase(sound.value);
    }
    else if (voice->fadeOutEnd == 0)
    {
        voice->fadeOutEnd = ma_engine_get_time_in_pcm_frames(&m_impl->engine) + frames;
        ma_sound_set_stop_time_with_fade_in_pcm_frames(&voice->sound, voice->fadeOutEnd, frames);
    }
}

void AudioEngine::pause(SoundId sound)
{
    // Not one that fades out: its stop is due at a time of the engine, which passes during a pause, and its fade would wait
    if (auto* voice = m_impl->find(sound); voice && !voice->paused && voice->fadeOutEnd == 0 && playing(*voice))
    {
        ma_sound_stop(&voice->sound);
        voice->paused = true;
    }
}

void AudioEngine::resume(SoundId sound)
{
    // Not one that reached its end: ma_sound_start would play it again from its beginning
    if (auto* voice = m_impl->find(sound); voice && voice->paused && playing(*voice))
    {
        ma_sound_start(&voice->sound);
        voice->paused = false;
    }
}

auto AudioEngine::isPaused(SoundId sound) const -> bool
{
    const auto* voice = m_impl->find(sound);
    return voice && voice->paused && playing(*voice);
}

auto AudioEngine::isPlaying(SoundId sound) const -> bool
{
    const auto* voice = m_impl->find(sound);
    return voice && playing(*voice);
}

void AudioEngine::setBusVolume(Bus bus, float volume)
{
    const auto clamped = std::max(0.0f, volume);
    if (auto* group = m_impl->groupOf(bus))
        ma_sound_group_set_volume(group, clamped);
    else
        ma_engine_set_volume(&m_impl->engine, clamped);
}

auto AudioEngine::busVolume(Bus bus) const -> float
{
    if (const auto* group = m_impl->groupOf(bus))
        return ma_sound_group_get_volume(group);
    return ma_engine_get_volume(&m_impl->engine);
}

void AudioEngine::setListener(const math::Float3& position, const math::Float3& forward, const math::Float3& up)
{
    ma_engine_listener_set_position(&m_impl->engine, 0, position.x, position.y, position.z);
    ma_engine_listener_set_direction(&m_impl->engine, 0, forward.x, forward.y, forward.z);
    ma_engine_listener_set_world_up(&m_impl->engine, 0, up.x, up.y, up.z);
}

void AudioEngine::advance(float deltaSeconds)
{
    if (!m_impl->device && deltaSeconds > 0.0f)
    {
        m_impl->pendingFrames += static_cast<double>(deltaSeconds) * m_impl->sampleRate;
        auto frames = static_cast<ma_uint64>(m_impl->pendingFrames);
        m_impl->pendingFrames -= static_cast<double>(frames);
        constexpr ma_uint64 chunkFrames{ 4096 };
        m_impl->scratch.resize(chunkFrames * m_impl->channels);
        while (frames > 0)
        {
            const auto chunk = std::min(frames, chunkFrames);
            ma_engine_read_pcm_frames(&m_impl->engine, m_impl->scratch.data(), chunk, nullptr);
            frames -= chunk;
        }
    }
    m_impl->peak = m_impl->runningPeak.exchange(0.0f, std::memory_order_relaxed);
    std::erase_if(m_impl->voices, [](const auto& entry) { return !playing(*entry.second); });
}

auto AudioEngine::stats() const -> AudioStats
{
    const auto playingCount = std::ranges::count_if(m_impl->voices, [](const auto& entry) { return playing(*entry.second); });
    const auto pausedCount = std::ranges::count_if(m_impl->voices, [](const auto& entry) { return entry.second->paused && playing(*entry.second); });
    return AudioStats{
        .started = m_impl->started,
        .playing = static_cast<std::uint32_t>(playingCount),
        .paused = static_cast<std::uint32_t>(pausedCount),
        .peak = m_impl->peak,
    };
}
}
