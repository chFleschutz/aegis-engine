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

// An engine without a device: sounds advance only by AudioEngine::advance.
auto makeEngine() -> std::unique_ptr<AudioEngine>
{
    auto engine = AudioEngine::create({ .device = false });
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

    TEST_CASE("an empty clip is not played")
    {
        const auto engine = makeEngine();
        CHECK(engine->play(nullptr, {}).error().code == aegis::audio::ErrorCode::NotLoaded);
        CHECK(engine->play(std::make_shared<aegis::assets::AudioClip>(), {}).error().code == aegis::audio::ErrorCode::NotLoaded);
        CHECK(engine->stats().started == 0);
    }
}
