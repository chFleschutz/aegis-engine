#include <doctest/doctest.h>

import std;
import aegis.assets.data;
import aegis.audio;

namespace
{
using aegis::audio::AudioEngine;
using aegis::audio::Bus;

// A mono clip of 'seconds' at 48 kHz holding a constant.
auto makeClip(float seconds) -> std::shared_ptr<aegis::assets::AudioClip>
{
    auto clip = std::make_shared<aegis::assets::AudioClip>();
    clip->channels = 1;
    clip->sampleRate = 48000;
    clip->frames = static_cast<std::uint64_t>(seconds * 48000.0f);
    clip->samples.assign(clip->frames, 0.25f);
    return clip;
}

// The clip of a test tone, decoded or streamed, without the last 'cut' bytes of its file.
auto toneClip(std::string_view name, bool streamed, std::size_t cut = 0) -> std::shared_ptr<aegis::assets::AudioClip>
{
    std::ifstream file{ std::filesystem::path{ AEGIS_TEST_AUDIO_DIR } / name, std::ios::binary };
    REQUIRE(file);
    const std::string text{ std::istreambuf_iterator<char>{ file }, {} };
    const auto bytes = std::as_bytes(std::span{ text }).first(text.size() - cut);
    auto clip = streamed ? aegis::audio::openClip({ bytes.begin(), bytes.end() }, name) : aegis::audio::decodeClip(bytes, name);
    REQUIRE(clip);
    return std::make_shared<aegis::assets::AudioClip>(std::move(*clip));
}

// makeClip's clip as a streamed one: a WAV file of the same samples.
auto makeStreamedClip(float seconds) -> std::shared_ptr<aegis::assets::AudioClip>
{
    const auto clip = makeClip(seconds);
    std::vector<std::byte> bytes;
    const auto text = [&bytes](std::string_view value) { bytes.append_range(std::as_bytes(std::span{ value })); };
    const auto number = [&bytes](auto value) { bytes.append_range(std::as_bytes(std::span{ &value, 1 })); };
    const auto dataSize = static_cast<std::uint32_t>(clip->samples.size() * sizeof(float));
    text("RIFF");
    number(std::uint32_t{ 36 } + dataSize);
    text("WAVEfmt ");
    number(std::uint32_t{ 16 });
    number(std::uint16_t{ 3 }); // Float samples
    number(std::uint16_t{ 1 }); // Mono
    number(std::uint32_t{ 48000 });
    number(std::uint32_t{ 48000 * sizeof(float) });
    number(std::uint16_t{ sizeof(float) });
    number(std::uint16_t{ 32 });
    text("data");
    number(dataSize);
    bytes.append_range(std::as_bytes(std::span{ clip->samples }));
    auto streamed = aegis::audio::openClip(std::move(bytes), "constant.wav");
    REQUIRE(streamed);
    REQUIRE(streamed->frames == clip->frames);
    return std::make_shared<aegis::assets::AudioClip>(std::move(*streamed));
}

// An engine without a device: sounds advance only by AudioEngine::advance.
auto makeEngine(std::uint32_t seed = 1) -> std::unique_ptr<AudioEngine>
{
    auto engine = AudioEngine::create({ .device = false, .seed = seed });
    REQUIRE(engine);
    REQUIRE_FALSE((*engine)->hasDevice());
    return std::move(*engine);
}

// The peak of each of the next 'count' frames.
auto framePeaks(AudioEngine& engine, int count) -> std::vector<float>
{
    std::vector<float> peaks;
    for (int frame = 0; frame < count; ++frame)
    {
        engine.advance(1.0f / 60.0f);
        peaks.push_back(engine.stats().peak);
    }
    return peaks;
}

// The peak of what 'engine' plays, after the frames the mixer's start may smooth.
auto settledPeak(AudioEngine& engine) -> float
{
    const auto peaks = framePeaks(engine, 10);
    CAPTURE(peaks);
    CHECK(peaks[8] == doctest::Approx(peaks[9])); // Settled
    return peaks.back();
}

// The settled peak of a constant clip played as 'desc'.
auto settledPeak(const aegis::audio::SoundDesc& desc) -> float
{
    const auto engine = makeEngine();
    REQUIRE(engine->play(makeClip(1.0f), desc));
    return settledPeak(*engine);
}

// The settled peaks of 'count' plays of a constant clip as 'desc', one after the other.
auto playPeaks(AudioEngine& engine, const aegis::audio::SoundDesc& desc, int count) -> std::vector<float>
{
    std::vector<float> peaks;
    for (int play = 0; play < count; ++play)
    {
        const auto sound = engine.play(makeClip(1.0f), desc);
        REQUIRE(sound);
        peaks.push_back(settledPeak(engine));
        engine.stop(*sound);
    }
    return peaks;
}

// How many steps of 1/600 s a 0.5 s clip played as 'desc' lasts; with 'setEachStep', 'desc' is set again before each.
auto playSteps(AudioEngine& engine, const aegis::audio::SoundDesc& desc, bool setEachStep = false) -> int
{
    const auto sound = engine.play(makeClip(0.5f), desc);
    REQUIRE(sound);
    int steps{ 0 };
    for (; engine.isPlaying(*sound) && steps < 10000; ++steps)
    {
        if (setEachStep)
            engine.set(*sound, desc);
        engine.advance(1.0f / 600.0f);
    }
    return steps;
}

// Mixes 'seconds' in frames of 1/60 s and returns the last frame's peak.
// Compare it with a small epsilon: doctest::Approx adds 1 to the value it scales, so 0.005 allows a peak about 0.005 off.
auto peakAfter(AudioEngine& engine, float seconds) -> float
{
    return framePeaks(engine, static_cast<int>(std::lround(seconds * 60.0f))).back();
}

constexpr float justBelowOne{ 0x1.fffffep-1f };
}

TEST_SUITE("audio::variation")
{
    using aegis::audio::variedPitch;
    using aegis::audio::variedVolume;

    TEST_CASE("a varied pitch lies as far below the pitch as above it")
    {
        CHECK(variedPitch(2.0f, 0.1f, 0.0f) == doctest::Approx(1.8f));
        CHECK(variedPitch(2.0f, 0.1f, 0.5f) == 2.0f);
        CHECK(variedPitch(2.0f, 0.1f, justBelowOne) == doctest::Approx(2.2f));
        CHECK(variedPitch(2.0f, 0.0f, 0.0f) == 2.0f);
        CHECK(variedPitch(2.0f, 0.0f, justBelowOne) == 2.0f);
    }

    TEST_CASE("a varied volume is never above the volume")
    {
        CHECK(variedVolume(2.0f, 0.5f, 0.0f) == 2.0f);
        CHECK(variedVolume(2.0f, 0.5f, 0.5f) == doctest::Approx(1.5f));
        CHECK(variedVolume(2.0f, 0.5f, justBelowOne) == doctest::Approx(1.0f));
        CHECK(variedVolume(2.0f, 0.0f, justBelowOne) == 2.0f);
    }

    TEST_CASE("a variation is clamped to 0 and 0.95")
    {
        CHECK(variedPitch(1.0f, 3.0f, 0.0f) == doctest::Approx(0.05f));
        CHECK(variedPitch(1.0f, -1.0f, 0.0f) == 1.0f);
        CHECK(variedVolume(1.0f, 3.0f, justBelowOne) == doctest::Approx(0.05f));
        CHECK(variedVolume(1.0f, -1.0f, justBelowOne) == 1.0f);
    }
}

TEST_SUITE("audio::AudioEngine")
{
    TEST_CASE("a sound counts as started and plays until its clip ends")
    {
        const auto engine = makeEngine();
        const auto sound = engine->play(makeClip(0.1f), {});
        REQUIRE(sound);
        CHECK(sound->valid());
        CHECK(engine->stats().started == 1);
        CHECK(engine->stats().playing == 1);
        CHECK(engine->isPlaying(*sound));

        engine->advance(0.05f);
        CHECK(engine->isPlaying(*sound));
        engine->advance(0.1f);
        CHECK_FALSE(engine->isPlaying(*sound));
        CHECK(engine->stats().playing == 0);
        CHECK(engine->stats().started == 1);
    }

    TEST_CASE("a paused sound is silent, counts as playing and keeps its place")
    {
        const auto engine = makeEngine();
        const auto sound = engine->play(makeClip(0.3f), {});
        REQUIRE(sound);
        engine->advance(0.2f);
        CHECK_FALSE(engine->isPaused(*sound));

        engine->pause(*sound);
        engine->pause(*sound); // Again: nothing
        engine->advance(1.0f);
        CHECK(engine->stats().peak == 0.0f);
        CHECK(engine->isPaused(*sound));
        CHECK(engine->isPlaying(*sound));
        CHECK(engine->stats().playing == 1);
        CHECK(engine->stats().paused == 1);

        engine->resume(*sound);
        CHECK_FALSE(engine->isPaused(*sound));
        engine->advance(0.05f);
        CHECK(engine->stats().peak > 0.0f);
        CHECK(engine->isPlaying(*sound));
        CHECK(engine->stats().paused == 0);
        engine->advance(0.1f);
        CHECK_FALSE(engine->isPlaying(*sound));
    }

    TEST_CASE("a sound started paused waits at its beginning")
    {
        const auto engine = makeEngine();
        const auto sound = engine->play(makeClip(0.2f), {}, true);
        REQUIRE(sound);
        CHECK(engine->isPaused(*sound));
        CHECK(engine->stats().started == 1);
        engine->advance(1.0f);
        CHECK(engine->stats().peak == 0.0f);

        engine->resume(*sound);
        engine->advance(0.15f);
        CHECK(engine->stats().peak > 0.0f);
        CHECK(engine->isPlaying(*sound));
        engine->advance(0.1f);
        CHECK_FALSE(engine->isPlaying(*sound));
    }

    TEST_CASE("pause and resume do nothing for a sound that ended or was stopped")
    {
        const auto engine = makeEngine();
        const auto ended = engine->play(makeClip(0.1f), {});
        const auto stopped = engine->play(makeClip(1.0f), {});
        REQUIRE(ended);
        REQUIRE(stopped);
        engine->advance(0.2f);
        engine->pause(*stopped);
        engine->stop(*stopped);
        for (const auto sound : { *ended, *stopped, aegis::audio::SoundId{} })
        {
            engine->pause(sound);
            CHECK_FALSE(engine->isPaused(sound));
            engine->resume(sound);
            CHECK_FALSE(engine->isPlaying(sound));
        }
        engine->advance(0.1f);
        CHECK(engine->stats().peak == 0.0f);
        CHECK(engine->stats().playing == 0);
        CHECK(engine->stats().paused == 0);
    }

    TEST_CASE("a looping sound keeps playing past its clip's end")
    {
        const auto engine = makeEngine();
        const auto sound = engine->play(makeClip(0.1f), { .loop = true });
        REQUIRE(sound);
        for (int frame = 0; frame < 60; ++frame)
            engine->advance(1.0f / 60.0f);
        CHECK(engine->isPlaying(*sound));
        CHECK(engine->stats().playing == 1);
    }

    TEST_CASE("set changes a playing sound to stop looping")
    {
        const auto engine = makeEngine();
        const auto sound = engine->play(makeClip(0.1f), { .loop = true });
        REQUIRE(sound);
        engine->advance(0.25f);
        engine->set(*sound, { .loop = false });
        engine->advance(0.25f);
        CHECK_FALSE(engine->isPlaying(*sound));
    }

    TEST_CASE("a stopped sound plays no more")
    {
        const auto engine = makeEngine();
        const auto sound = engine->play(makeClip(1.0f), {});
        REQUIRE(sound);
        engine->stop(*sound);
        CHECK_FALSE(engine->isPlaying(*sound));
        CHECK(engine->stats().playing == 0);
        engine->stop(*sound); // A second stop does nothing
    }

    TEST_CASE("each sound gets its own ID")
    {
        const auto engine = makeEngine();
        const auto clip = makeClip(1.0f);
        const auto first = engine->play(clip, {});
        const auto second = engine->play(clip, { .spatial = true, .position = { 3.0f, 0.0f, 0.0f } });
        REQUIRE(first);
        REQUIRE(second);
        CHECK(*first != *second);
        CHECK(engine->stats().started == 2);
        CHECK(engine->stats().playing == 2);
    }

    TEST_CASE("a clip of another sample rate plays for its own length")
    {
        const auto engine = makeEngine();
        auto clip = makeClip(0.2f);
        clip->sampleRate = 24000; // The same frames now last 0.4 s
        const auto sound = engine->play(clip, {});
        REQUIRE(sound);
        engine->advance(0.3f);
        CHECK(engine->isPlaying(*sound));
        engine->advance(0.2f);
        CHECK_FALSE(engine->isPlaying(*sound));
    }

    TEST_CASE("the peak is 0 with nothing playing")
    {
        const auto engine = makeEngine();
        CHECK(engine->stats().peak == 0.0f);
        CHECK(framePeaks(*engine, 3) == std::vector{ 0.0f, 0.0f, 0.0f });
    }

    TEST_CASE("the peak follows a sound's volume")
    {
        CHECK(settledPeak({ .volume = 1.0f }) == doctest::Approx(0.25f));
        CHECK(settledPeak({ .volume = 0.5f }) == doctest::Approx(0.125f));
    }

    TEST_CASE("a spatial sound is quieter four times its minimum distance away")
    {
        const auto peakAt = [](float distance) {
            return settledPeak({ .spatial = true, .position = { 0.0f, 0.0f, -distance }, .minDistance = 2.0f });
        };
        const auto nearPeak = peakAt(2.0f);
        CHECK(nearPeak > 0.0f);
        CHECK(peakAt(8.0f) == doctest::Approx(nearPeak / 4.0f).epsilon(0.01)); // Inverse attenuation, rolloff 1
    }

    TEST_CASE("the peak returns to 0 when nothing is mixed and after the clip ends")
    {
        const auto engine = makeEngine();
        REQUIRE(engine->play(makeClip(0.1f), {}));
        engine->advance(0.05f);
        CHECK(engine->stats().peak > 0.0f);
        engine->advance(0.0f); // Mixes nothing
        CHECK(engine->stats().peak == 0.0f);
        engine->advance(0.1f); // Past the clip's end
        CHECK(engine->stats().peak > 0.0f);
        CHECK(engine->stats().playing == 0);
        engine->advance(0.1f);
        CHECK(engine->stats().peak == 0.0f);
    }

    TEST_CASE("a bus starts at volume 1 and keeps the volume it is given, never below 0")
    {
        const auto engine = makeEngine();
        for (const auto bus : { Bus::Master, Bus::Effects, Bus::Music, Bus::Ambience, Bus::Voice, Bus::Ui })
        {
            CAPTURE(std::to_underlying(bus));
            CHECK(engine->busVolume(bus) == 1.0f);
            engine->setBusVolume(bus, 1.5f);
            CHECK(engine->busVolume(bus) == 1.5f);
            engine->setBusVolume(bus, -1.0f);
            CHECK(engine->busVolume(bus) == 0.0f);
            engine->setBusVolume(bus, 1.0f);
        }
    }

    TEST_CASE("a sound is heard at its volume times its bus's times Master's")
    {
        const auto engine = makeEngine();
        REQUIRE(engine->play(makeClip(5.0f), { .bus = Bus::Effects }));
        const auto full = settledPeak(*engine);
        CHECK(full == doctest::Approx(0.25f));
        engine->setBusVolume(Bus::Effects, 0.5f);
        CHECK(settledPeak(*engine) == doctest::Approx(full / 2.0f));
        engine->setBusVolume(Bus::Master, 0.5f);
        CHECK(settledPeak(*engine) == doctest::Approx(full / 4.0f));
        engine->setBusVolume(Bus::Master, 1.0f);
        engine->setBusVolume(Bus::Effects, 2.0f); // Amplifies
        CHECK(settledPeak(*engine) == doctest::Approx(full * 2.0f));
    }

    TEST_CASE("each bus scales its own sounds alone")
    {
        for (const auto bus : { Bus::Effects, Bus::Music, Bus::Ambience, Bus::Voice, Bus::Ui })
        {
            CAPTURE(std::to_underlying(bus));
            const auto engine = makeEngine();
            engine->setBusVolume(bus, 0.0f);
            REQUIRE(engine->play(makeClip(5.0f), { .bus = bus }));
            CHECK(settledPeak(*engine) == 0.0f);
            const auto other = bus == Bus::Effects ? Bus::Music : Bus::Effects;
            REQUIRE(engine->play(makeClip(5.0f), { .bus = other }));
            CHECK(settledPeak(*engine) == doctest::Approx(0.25f));
        }
    }

    TEST_CASE("a sound on Master ignores the other buses")
    {
        const auto engine = makeEngine();
        REQUIRE(engine->play(makeClip(5.0f), { .bus = Bus::Master }));
        engine->setBusVolume(Bus::Effects, 0.0f);
        CHECK(settledPeak(*engine) == doctest::Approx(0.25f));
        engine->setBusVolume(Bus::Master, 0.5f);
        CHECK(settledPeak(*engine) == doctest::Approx(0.125f));
    }

    TEST_CASE("set leaves a playing sound on its bus")
    {
        const auto engine = makeEngine();
        const auto sound = engine->play(makeClip(5.0f), { .bus = Bus::Music });
        REQUIRE(sound);
        engine->setBusVolume(Bus::Music, 0.0f);
        engine->set(*sound, { .bus = Bus::Effects });
        CHECK(settledPeak(*engine) == 0.0f);
    }

    TEST_CASE("without a variation every play has the same volume and length")
    {
        const auto engine = makeEngine();
        const auto peaks = playPeaks(*engine, {}, 2);
        CHECK(peaks[0] == peaks[1]);
        CHECK(peaks[0] == doctest::Approx(0.25f));
        const auto steps = playSteps(*engine, {});
        CHECK(steps > 0);
        CHECK(playSteps(*engine, {}) == steps);
    }

    TEST_CASE("a volume variation makes plays differ, each at most as loud as its volume")
    {
        const auto engine = makeEngine();
        const auto peaks = playPeaks(*engine, { .volumeVariation = 0.5f }, 20);
        CAPTURE(peaks);
        const auto [quietest, loudest] = std::ranges::minmax(peaks);
        CHECK(quietest >= 0.125f * 0.999f);
        CHECK(loudest <= 0.25f * 1.001f);
        CHECK(quietest < 0.9f * loudest);
    }

    TEST_CASE("a pitch variation makes plays differ in length")
    {
        const auto engine = makeEngine();
        const auto unvaried = playSteps(*engine, {});
        std::vector<int> lengths;
        for (int play = 0; play < 10; ++play)
            lengths.push_back(playSteps(*engine, { .pitchVariation = 0.5f }));
        CAPTURE(lengths);
        const auto [shortest, longest] = std::ranges::minmax(lengths);
        CHECK(shortest < unvaried);
        CHECK(longest > unvaried);
        CHECK(shortest >= unvaried * 2 / 3 - 1); // Pitch 1.5
        CHECK(longest <= unvaried * 2 + 1);      // Pitch 0.5
    }

    TEST_CASE("engines with the same seed vary their plays alike, with another seed otherwise")
    {
        const auto peaksOf = [](std::uint32_t seed) { return playPeaks(*makeEngine(seed), { .volumeVariation = 0.5f }, 5); };
        const auto peaks = peaksOf(7);
        CHECK(peaksOf(7) == peaks);
        CHECK(peaksOf(8) != peaks);
    }

    TEST_CASE("set keeps the pitch and volume a sound drew, whatever variation it is given")
    {
        const aegis::audio::SoundDesc varied{ .pitchVariation = 0.5f, .volumeVariation = 0.5f };
        const auto length = playSteps(*makeEngine(), varied);
        CHECK(length != playSteps(*makeEngine(), {}));
        CHECK(playSteps(*makeEngine(), varied, true) == length);

        const auto engine = makeEngine();
        const auto sound = engine->play(makeClip(5.0f), varied);
        REQUIRE(sound);
        const auto drawn = settledPeak(*engine);
        CHECK(drawn < 0.25f);
        engine->set(*sound, { .volume = 0.5f });
        CHECK(settledPeak(*engine) == doctest::Approx(drawn / 2.0f));
        engine->set(*sound, { .volumeVariation = 0.9f });
        CHECK(settledPeak(*engine) == doctest::Approx(drawn));
    }

    TEST_CASE("a sound fades in over its time, whatever set changes meanwhile")
    {
        const auto engine = makeEngine();
        const auto sound = engine->play(makeClip(5.0f), { .fadeInSeconds = 1.0f });
        REQUIRE(sound);
        CHECK(peakAfter(*engine, 1.0f / 60.0f) < 0.01f);
        CHECK(peakAfter(*engine, 0.5f - 1.0f / 60.0f) == doctest::Approx(0.125f).epsilon(0.005));
        engine->set(*sound, { .volume = 0.5f, .fadeInSeconds = 5.0f });
        CHECK(peakAfter(*engine, 0.25f) == doctest::Approx(0.75f * 0.125f).epsilon(0.005));
        engine->set(*sound, {});
        CHECK(peakAfter(*engine, 0.25f) == doctest::Approx(0.25f).epsilon(0.005));
        CHECK(settledPeak(*engine) == doctest::Approx(0.25f));
    }

    TEST_CASE("a looping sound fades in once, not at each repeat")
    {
        const auto engine = makeEngine();
        REQUIRE(engine->play(makeClip(0.2f), { .fadeInSeconds = 0.5f, .loop = true }));
        CHECK(peakAfter(*engine, 0.25f) == doctest::Approx(0.125f).epsilon(0.01)); // In the second repeat
        peakAfter(*engine, 0.25f);
        for (const auto peak : framePeaks(*engine, 30))
            CHECK(peak == doctest::Approx(0.25f));
    }

    TEST_CASE("a sound that starts paused fades in when it resumes")
    {
        const auto engine = makeEngine();
        const auto sound = engine->play(makeClip(5.0f), { .fadeInSeconds = 1.0f }, true);
        REQUIRE(sound);
        CHECK(peakAfter(*engine, 2.0f) == 0.0f);
        engine->resume(*sound);
        CHECK(peakAfter(*engine, 0.5f) == doctest::Approx(0.125f).epsilon(0.005));
    }

    TEST_CASE("a stop with a fade goes to silence over its time, then ends the sound")
    {
        const auto engine = makeEngine();
        const auto sound = engine->play(makeClip(0.3f), { .loop = true });
        REQUIRE(sound);
        CHECK(settledPeak(*engine) == doctest::Approx(0.25f));
        engine->stop(*sound, 1.0f);
        CHECK(engine->isPlaying(*sound));
        CHECK(peakAfter(*engine, 0.5f) == doctest::Approx(0.125f).epsilon(0.005));
        CHECK(engine->isPlaying(*sound));
        CHECK(engine->stats().playing == 1);
        CHECK(peakAfter(*engine, 0.5f) < 0.01f);
        CHECK_FALSE(engine->isPlaying(*sound));
        CHECK(engine->stats().playing == 0);
        CHECK(peakAfter(*engine, 0.1f) == 0.0f);
    }

    TEST_CASE("a stop without a fade is silent in the next frame")
    {
        const auto engine = makeEngine();
        const auto sound = engine->play(makeClip(5.0f), {});
        REQUIRE(sound);
        CHECK(settledPeak(*engine) == doctest::Approx(0.25f));
        engine->stop(*sound);
        CHECK(peakAfter(*engine, 1.0f / 60.0f) == 0.0f);
    }

    TEST_CASE("a second stop cuts a fading sound without a fade and changes nothing with one")
    {
        const auto engine = makeEngine();
        const auto sound = engine->play(makeClip(5.0f), {});
        REQUIRE(sound);
        CHECK(settledPeak(*engine) == doctest::Approx(0.25f));
        engine->stop(*sound, 1.0f);
        CHECK(peakAfter(*engine, 0.25f) == doctest::Approx(0.75f * 0.25f).epsilon(0.005));
        engine->stop(*sound, 10.0f);
        CHECK(peakAfter(*engine, 0.25f) == doctest::Approx(0.5f * 0.25f).epsilon(0.005));
        engine->stop(*sound);
        CHECK_FALSE(engine->isPlaying(*sound));
        CHECK(peakAfter(*engine, 1.0f / 60.0f) == 0.0f);
    }

    TEST_CASE("a stop during a fade-in fades from the volume it reached")
    {
        const auto engine = makeEngine();
        const auto sound = engine->play(makeClip(5.0f), { .fadeInSeconds = 1.0f });
        REQUIRE(sound);
        CHECK(peakAfter(*engine, 0.5f) == doctest::Approx(0.125f).epsilon(0.005));
        engine->stop(*sound, 1.0f);
        const auto peaks = framePeaks(*engine, 30);
        CHECK(std::ranges::max(peaks) < 0.125f * 1.05f);
        CHECK(peaks.back() == doctest::Approx(0.0625f).epsilon(0.005));
    }

    TEST_CASE("a fade-in stopped with a fade before anything was mixed is never heard")
    {
        const auto engine = makeEngine();
        const auto sound = engine->play(makeClip(5.0f), { .fadeInSeconds = 1.0f });
        REQUIRE(sound);
        engine->stop(*sound, 1.0f);
        const auto peaks = framePeaks(*engine, 30);
        CHECK(std::ranges::max(peaks) == 0.0f);
        CHECK_FALSE(engine->isPlaying(*sound));
    }

    TEST_CASE("pause leaves a sound that fades out, and a stop with a fade cuts a paused one")
    {
        const auto engine = makeEngine();
        const auto fading = engine->play(makeClip(5.0f), {});
        REQUIRE(fading);
        CHECK(settledPeak(*engine) == doctest::Approx(0.25f));
        engine->stop(*fading, 1.0f);
        engine->pause(*fading);
        CHECK_FALSE(engine->isPaused(*fading));
        CHECK(peakAfter(*engine, 0.5f) == doctest::Approx(0.125f).epsilon(0.005));
        peakAfter(*engine, 0.5f);
        CHECK_FALSE(engine->isPlaying(*fading));

        const auto paused = engine->play(makeClip(5.0f), {});
        REQUIRE(paused);
        peakAfter(*engine, 0.1f);
        engine->pause(*paused);
        engine->stop(*paused, 1.0f);
        CHECK_FALSE(engine->isPlaying(*paused));
        CHECK(engine->stats().playing == 0);
    }

    TEST_CASE("a fade of no time, less or NaN is none")
    {
        const auto engine = makeEngine();
        for (const auto seconds : { 0.0f, -1.0f, std::numeric_limits<float>::quiet_NaN() })
        {
            CAPTURE(seconds);
            const auto sound = engine->play(makeClip(5.0f), { .fadeInSeconds = seconds });
            REQUIRE(sound);
            CHECK(settledPeak(*engine) == doctest::Approx(0.25f));
            engine->stop(*sound, seconds);
            CHECK_FALSE(engine->isPlaying(*sound));
        }
    }

    TEST_CASE("a streamed clip plays for its own length and is kept while it does")
    {
        for (const auto& [name, seconds] : { std::pair{ "tone_mono.wav", 0.2f }, std::pair{ "tone_stereo.ogg", 0.5f } })
        {
            CAPTURE(name);
            const auto engine = makeEngine();
            auto clip = toneClip(name, true);
            const std::weak_ptr<const aegis::assets::AudioClip> kept{ clip };
            const auto sound = engine->play(std::move(clip), {});
            REQUIRE(sound);
            engine->advance(seconds - 0.02f);
            CHECK(engine->isPlaying(*sound));
            CHECK_FALSE(kept.expired());
            engine->advance(0.04f);
            CHECK_FALSE(engine->isPlaying(*sound));
            CHECK(kept.expired());
        }
    }

    TEST_CASE("a streamed clip is as loud as the decoded one in every frame, however it plays")
    {
        const std::array descs{
            aegis::audio::SoundDesc{},
            aegis::audio::SoundDesc{ .volume = 0.5f, .loop = true },
            aegis::audio::SoundDesc{ .pitch = 1.5f, .loop = true },
            aegis::audio::SoundDesc{ .pitch = 0.7f, .spatial = true, .position = { 3.0f, 0.0f, 0.0f } },
            aegis::audio::SoundDesc{ .fadeInSeconds = 0.3f, .loop = true },
        };
        for (const std::string_view name : { "tone_mono.wav", "tone_stereo.ogg" })
        {
            for (std::size_t i = 0; i < descs.size(); ++i)
            {
                CAPTURE(name);
                CAPTURE(i);
                // Plays, is set to another volume, pauses, resumes and fades out
                const auto peaks = [&](bool streamed) {
                    const auto engine = makeEngine();
                    const auto sound = engine->play(toneClip(name, streamed), descs[i]);
                    REQUIRE(sound);
                    auto all = framePeaks(*engine, 8);
                    auto louder = descs[i];
                    louder.volume *= 1.5f;
                    engine->set(*sound, louder);
                    all.append_range(framePeaks(*engine, 2));
                    engine->pause(*sound);
                    all.append_range(framePeaks(*engine, 5));
                    engine->resume(*sound);
                    all.append_range(framePeaks(*engine, 40));
                    engine->stop(*sound, 0.2f);
                    all.append_range(framePeaks(*engine, 20));
                    CHECK_FALSE(engine->isPlaying(*sound));
                    return all;
                };
                const auto streamed = peaks(true);
                CHECK(std::ranges::max(streamed) > 0.05f);
                CHECK(streamed == peaks(false));
            }
        }
    }

    TEST_CASE("a streamed clip loops even if its file doesn't tell its length")
    {
        const auto peaks = [](bool streamed) {
            const auto engine = makeEngine();
            // Cut inside its last page, where a Vorbis file says how long it is
            const auto sound = engine->play(toneClip("tone_stereo.ogg", streamed, 500), { .loop = true });
            REQUIRE(sound);
            auto all = framePeaks(*engine, 120);
            CHECK(engine->isPlaying(*sound));
            return all;
        };
        const auto streamed = peaks(true);
        CHECK(streamed.back() > 0.05f);
        CHECK(streamed == peaks(false));
    }

    TEST_CASE("two sounds of one streamed clip play independently")
    {
        const auto engine = makeEngine();
        const auto clip = makeStreamedClip(1.0f);
        const auto first = engine->play(clip, {});
        REQUIRE(first);
        CHECK(peakAfter(*engine, 0.5f) == doctest::Approx(0.25f).epsilon(0.005));
        const auto second = engine->play(clip, {});
        REQUIRE(second);
        CHECK(peakAfter(*engine, 0.4f) == doctest::Approx(0.5f).epsilon(0.005));
        CHECK(peakAfter(*engine, 0.2f) == doctest::Approx(0.25f).epsilon(0.005));
        CHECK_FALSE(engine->isPlaying(*first));
        CHECK(engine->isPlaying(*second));
        CHECK(peakAfter(*engine, 0.5f) == 0.0f);
        CHECK_FALSE(engine->isPlaying(*second));
    }

    TEST_CASE("a streamed clip whose bytes are no audio file is an error")
    {
        const auto engine = makeEngine();
        const auto clip = makeStreamedClip(0.1f);
        clip->encoded.assign(64, std::byte{ 1 });
        const auto sound = engine->play(clip, {});
        REQUIRE_FALSE(sound);
        CHECK(sound.error().code == aegis::audio::ErrorCode::PlayFailed);
        CHECK(engine->stats().started == 0);
    }

    TEST_CASE("an empty clip is not played")
    {
        const auto engine = makeEngine();
        CHECK(engine->play(nullptr, {}).error().code == aegis::audio::ErrorCode::NotLoaded);
        CHECK(engine->play(std::make_shared<aegis::assets::AudioClip>(), {}).error().code == aegis::audio::ErrorCode::NotLoaded);
        const auto neither = makeClip(0.1f); // It has a length, but neither samples nor a file's bytes
        neither->samples.clear();
        CHECK(engine->play(neither, {}).error().code == aegis::audio::ErrorCode::NotLoaded);
        CHECK(engine->stats().started == 0);
    }
}
