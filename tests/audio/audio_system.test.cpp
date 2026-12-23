#include <doctest/doctest.h>

import std;
import aegis.asset_library;
import aegis.assets.data;
import aegis.audio;
import aegis.core;
import aegis.math;
import aegis.reflect;
import aegis.world;

namespace
{
using namespace aegis;
using audio::AudioSource;

auto makeClip(float seconds, std::uint64_t id = 42) -> assets::AssetRef<assets::AudioClip>
{
    auto clip = std::make_shared<assets::AudioClip>();
    clip->channels = 1;
    clip->sampleRate = 48000;
    clip->frames = static_cast<std::uint64_t>(seconds * 48000.0f);
    clip->samples.assign(clip->frames, 0.25f);
    return assets::AssetRef<assets::AudioClip>::ready(assets::AssetId{ id }, std::move(clip));
}

// A world with an AudioSystem playing through an engine without a device.
struct Fixture
{
    std::unique_ptr<audio::AudioEngine> engine;
    world::World world;

    Fixture()
    {
        auto created = audio::AudioEngine::create({ .device = false });
        REQUIRE(created);
        engine = std::move(*created);
        world.addSystem<audio::AudioSystem>(*engine);
    }

    auto registry() -> world::Registry& { return world.registry(); }

    auto addSource(AudioSource source) -> world::Entity
    {
        const auto entity = registry().create("Source");
        registry().add<AudioSource>(entity, std::move(source));
        return entity;
    }

    // Plays 'seconds' at 60 frames a second, as the engine does: the world updates, then the audio advances. Returns the
    // largest peak of those frames.
    auto run(float seconds, world::UpdateMode mode = world::UpdateMode::Play) -> float
    {
        constexpr float step{ 1.0f / 60.0f };
        float loudest{ 0.0f };
        for (float time = 0.0f; time < seconds; time += step)
        {
            world.update(step, mode);
            engine->advance(step);
            loudest = std::max(loudest, engine->stats().peak);
        }
        return loudest;
    }

    // Resets the world as the engine does for a new scene. The caller begins it.
    void resetKeepingMusic()
    {
        auto music = audio::takeMusic(registry());
        world.reset();
        world.addSystem<audio::AudioSystem>(*engine);
        audio::giveMusic(registry(), std::move(music));
    }
};

struct LogCapture
{
    std::vector<std::string> warnings;

    LogCapture()
    {
        log::setSink([this](const log::Message& message) {
            if (message.level == log::Level::Warn)
                warnings.emplace_back(message.text);
        });
    }
    LogCapture(const LogCapture&) = delete;
    auto operator=(const LogCapture&) -> LogCapture& = delete;
    ~LogCapture() { log::setSink({}); }
};
}

TEST_SUITE("audio::AudioSystem")
{
    TEST_CASE("a source that plays on begin is started once")
    {
        Fixture fixture;
        fixture.addSource({ .clip = makeClip(0.5f) });
        fixture.world.begin();
        CHECK(fixture.engine->stats().started == 1);
        fixture.run(0.2f);
        CHECK(fixture.engine->stats().started == 1);
        CHECK(fixture.engine->stats().playing == 1);
    }

    TEST_CASE("a source that does not play on begin waits for play")
    {
        Fixture fixture;
        const auto entity = fixture.addSource({ .clip = makeClip(0.5f), .playOnBegin = false });
        fixture.world.begin();
        CHECK(fixture.engine->stats().started == 0);

        REQUIRE(audio::play(fixture.registry(), entity));
        CHECK(fixture.engine->stats().started == 1);
        CHECK(audio::isPlaying(fixture.world.registry(), entity));

        audio::stop(fixture.registry(), entity);
        CHECK(fixture.engine->stats().playing == 0);
    }

    TEST_CASE("a looping source keeps playing")
    {
        Fixture fixture;
        const auto entity = fixture.addSource({ .clip = makeClip(0.1f), .loop = true });
        fixture.world.begin();
        fixture.run(1.0f);
        CHECK(audio::isPlaying(fixture.registry(), entity));
        CHECK(fixture.engine->stats().playing == 1);
        CHECK(fixture.engine->stats().started == 1);
    }

    TEST_CASE("a source that does not loop ends with its clip")
    {
        Fixture fixture;
        const auto entity = fixture.addSource({ .clip = makeClip(0.1f) });
        fixture.world.begin();
        fixture.run(0.5f);
        CHECK_FALSE(audio::isPlaying(fixture.registry(), entity));
        CHECK(fixture.engine->stats().playing == 0);
    }

    TEST_CASE("a one-shot is counted")
    {
        Fixture fixture;
        fixture.world.begin();
        REQUIRE(audio::playOneShot(fixture.registry(), makeClip(0.1f), { 1.0f, 2.0f, 3.0f }, 0.5f));
        CHECK(fixture.engine->stats().started == 1);
        CHECK(fixture.engine->stats().playing == 1);
        fixture.run(0.5f);
        CHECK(fixture.engine->stats().playing == 0);
    }

    TEST_CASE("three plays of one clip overlap")
    {
        Fixture fixture;
        fixture.world.begin();
        const auto clip = makeClip(1.0f);
        std::vector<audio::SoundId> sounds;
        for (int i = 0; i < 3; ++i)
        {
            const auto sound = audio::playSound(fixture.registry(), clip, {});
            REQUIRE(sound);
            sounds.push_back(*sound);
            fixture.run(0.1f);
        }
        CHECK(fixture.engine->stats().playing == 3);
        for (const auto sound : sounds)
            CHECK(audio::isPlaying(fixture.registry(), sound));

        audio::stop(fixture.registry(), sounds[1]);
        CHECK(fixture.engine->stats().playing == 2);
        CHECK(audio::isPlaying(fixture.registry(), sounds[0]));
        CHECK_FALSE(audio::isPlaying(fixture.registry(), sounds[1]));
        CHECK(audio::isPlaying(fixture.registry(), sounds[2]));
    }

    TEST_CASE("a non-spatial sound is as loud wherever the listener is, a spatial one is not")
    {
        const auto peakFrom = [](float distance, bool spatial) {
            Fixture fixture;
            fixture.engine->setListener({ 0.0f, 0.0f, distance }, { 0.0f, 0.0f, -1.0f }, { 0.0f, 1.0f, 0.0f });
            fixture.world.begin();
            REQUIRE(audio::playSound(fixture.registry(), makeClip(5.0f), { .spatial = spatial }));
            fixture.run(0.2f);
            return fixture.engine->stats().peak;
        };
        CHECK(peakFrom(1.0f, false) == doctest::Approx(0.25f));
        CHECK(peakFrom(50.0f, false) == doctest::Approx(0.25f));
        CHECK(peakFrom(50.0f, true) < 0.5f * peakFrom(1.0f, true));
    }

    TEST_CASE("a looping sound plays past its clip's end until it is stopped")
    {
        Fixture fixture;
        fixture.world.begin();
        const auto sound = audio::playSound(fixture.registry(), makeClip(0.1f), { .loop = true });
        REQUIRE(sound);
        fixture.run(1.0f);
        CHECK(audio::isPlaying(fixture.registry(), *sound));
        CHECK(fixture.engine->stats().peak > 0.0f);
        CHECK(fixture.engine->stats().started == 1);

        audio::stop(fixture.registry(), *sound);
        CHECK_FALSE(audio::isPlaying(fixture.registry(), *sound));
        CHECK(fixture.engine->stats().playing == 0);
        CHECK(fixture.run(0.1f) == 0.0f);
    }

    TEST_CASE("at pitch 2 a sound ends in half its clip's length")
    {
        Fixture fixture;
        fixture.world.begin();
        const auto sound = audio::playSound(fixture.registry(), makeClip(1.0f), { .pitch = 2.0f });
        REQUIRE(sound);
        fixture.run(0.4f);
        CHECK(audio::isPlaying(fixture.registry(), *sound));
        fixture.run(0.2f);
        CHECK_FALSE(audio::isPlaying(fixture.registry(), *sound));
    }

    TEST_CASE("set moves a spatial sound")
    {
        Fixture fixture;
        fixture.world.begin();
        audio::SoundDesc desc{ .spatial = true, .position = { 0.0f, 0.0f, -1.0f } };
        const auto sound = audio::playSound(fixture.registry(), makeClip(5.0f), desc);
        REQUIRE(sound);
        fixture.run(0.2f);
        const auto nearPeak = fixture.engine->stats().peak;
        REQUIRE(nearPeak > 0.0f);

        desc.position = { 0.0f, 0.0f, -50.0f };
        audio::set(fixture.registry(), *sound, desc);
        fixture.run(0.2f);
        CHECK(fixture.engine->stats().peak > 0.0f);
        CHECK(fixture.engine->stats().peak < 0.5f * nearPeak);
    }

    TEST_CASE("the ID of another world's sound, of an ended one or the default does nothing")
    {
        Fixture fixture;
        world::World other;
        other.addSystem<audio::AudioSystem>(*fixture.engine);
        fixture.world.begin();
        const auto sound = audio::playSound(fixture.registry(), makeClip(5.0f), {});
        const auto ended = audio::playSound(fixture.registry(), makeClip(0.1f), {});
        REQUIRE(sound);
        REQUIRE(ended);
        fixture.run(0.2f);

        CHECK_FALSE(audio::isPlaying(other.registry(), *sound));
        audio::set(other.registry(), *sound, { .volume = 0.0f });
        audio::stop(other.registry(), *sound);
        for (const auto nothing : { *ended, audio::SoundId{} })
        {
            CHECK_FALSE(audio::isPlaying(fixture.registry(), nothing));
            audio::set(fixture.registry(), nothing, { .volume = 0.0f });
            audio::stop(fixture.registry(), nothing);
        }
        fixture.run(0.2f);
        CHECK(audio::isPlaying(fixture.registry(), *sound));
        CHECK(fixture.engine->stats().peak == doctest::Approx(0.25f));
    }

    TEST_CASE("a source is heard at the volume of its bus, a changed bus from its next play")
    {
        Fixture fixture;
        const auto entity = fixture.addSource({ .clip = makeClip(5.0f), .bus = audio::Bus::Music, .spatial = false });
        fixture.world.begin();
        fixture.run(0.2f);
        CHECK(fixture.engine->stats().peak == doctest::Approx(0.25f));
        fixture.engine->setBusVolume(audio::Bus::Music, 0.5f);
        fixture.run(0.2f);
        CHECK(fixture.engine->stats().peak == doctest::Approx(0.125f));

        fixture.registry().get<AudioSource>(entity).bus = audio::Bus::Effects;
        fixture.run(0.2f);
        CHECK(fixture.engine->stats().peak == doctest::Approx(0.125f));
        REQUIRE(audio::play(fixture.registry(), entity));
        fixture.run(0.2f);
        CHECK(fixture.engine->stats().peak == doctest::Approx(0.25f));
    }

    TEST_CASE("a one-shot plays on Effects")
    {
        Fixture fixture;
        fixture.world.begin();
        fixture.engine->setBusVolume(audio::Bus::Effects, 0.0f);
        REQUIRE(audio::playOneShot(fixture.registry(), makeClip(5.0f), {}));
        fixture.run(0.2f);
        CHECK(fixture.engine->stats().playing == 1);
        CHECK(fixture.engine->stats().peak == 0.0f);
        fixture.engine->setBusVolume(audio::Bus::Effects, 1.0f);
        fixture.run(0.2f);
        CHECK(fixture.engine->stats().peak > 0.0f);
    }

    TEST_CASE("a bus's volume stays when the world is reset")
    {
        Fixture fixture;
        fixture.world.begin();
        fixture.engine->setBusVolume(audio::Bus::Music, 0.5f);
        fixture.world.reset();
        CHECK(fixture.engine->busVolume(audio::Bus::Music) == 0.5f);
    }

    TEST_CASE("a source keeps the volume its play drew, and draws again for the next play")
    {
        Fixture fixture;
        const auto entity = fixture.addSource({ .clip = makeClip(5.0f), .volumeVariation = 0.5f, .spatial = false });
        fixture.world.begin();
        fixture.run(0.2f);
        const auto drawn = fixture.engine->stats().peak;
        CHECK(drawn >= 0.125f * 0.999f);
        CHECK(drawn < 0.25f);
        fixture.run(0.2f);
        CHECK(fixture.engine->stats().peak == doctest::Approx(drawn));

        REQUIRE(audio::play(fixture.registry(), entity));
        fixture.run(0.2f);
        CHECK(fixture.engine->stats().peak != doctest::Approx(drawn));
    }

    TEST_CASE("the variations are registered fields between 0 and 0.95")
    {
        reflect::TypeRegistry types;
        REQUIRE(audio::registerComponents(types));
        const auto* type = types.find<AudioSource>();
        REQUIRE(type);
        for (const std::string_view name : { "pitchVariation", "volumeVariation" })
        {
            CAPTURE(name);
            const auto field = std::ranges::find_if(type->fields, [name](const auto& each) { return each.name == name; });
            REQUIRE(field != type->fields.end());
            CHECK(field->meta.min == 0.0);
            CHECK(field->meta.max == 0.95);
        }
    }

    TEST_CASE("the fade-in is a registered field in seconds, never below 0")
    {
        reflect::TypeRegistry types;
        REQUIRE(audio::registerComponents(types));
        const auto* type = types.find<AudioSource>();
        REQUIRE(type);
        const auto field = std::ranges::find_if(type->fields, [](const auto& each) { return each.name == "fadeInSeconds"; });
        REQUIRE(field != type->fields.end());
        CHECK(field->meta.min == 0.0);
        CHECK(field->meta.unit == "s");
    }

    TEST_CASE("the bus is a registered field that lists the six buses")
    {
        reflect::TypeRegistry types;
        REQUIRE(audio::registerComponents(types));
        const auto* type = types.find<AudioSource>();
        REQUIRE(type);
        CHECK(std::ranges::any_of(type->fields, [](const auto& field) { return field.name == "bus"; }));
        CHECK(AudioSource{}.bus == audio::Bus::Effects);

        std::vector<std::string_view> names;
        for (const auto& [name, bus] : reflect::EnumNames<audio::Bus>::values)
            names.push_back(name);
        CHECK(names == std::vector<std::string_view>{ "Master", "Effects", "Music", "Ambience", "Voice", "Ui" });
    }

    TEST_CASE("a clip that is not loaded does not play")
    {
        Fixture fixture;
        const assets::AssetRef<assets::AudioClip> pending{ assets::AssetId{ 7 } };
        const auto entity = fixture.addSource({ .clip = pending, .playOnBegin = false });
        CHECK(audio::play(fixture.registry(), entity).error().code == audio::ErrorCode::NotLoaded);
        CHECK(audio::playOneShot(fixture.registry(), pending, {}).error().code == audio::ErrorCode::NotLoaded);
        CHECK(audio::playSound(fixture.registry(), pending, {}).error().code == audio::ErrorCode::NotLoaded);
        AssetCache cache;
        const auto loading = cache.reserve<assets::AudioClip>(assets::AssetId{ 8 });
        CHECK(audio::playSound(fixture.registry(), loading, {}).error().code == audio::ErrorCode::NotLoaded);
        CHECK(fixture.engine->stats().started == 0);
    }

    TEST_CASE("an entity without an AudioSource does not play")
    {
        Fixture fixture;
        const auto entity = fixture.registry().create("Silent");
        CHECK(audio::play(fixture.registry(), entity).error().code == audio::ErrorCode::NotLoaded);
    }

    TEST_CASE("destroying the entity stops its sound")
    {
        Fixture fixture;
        const auto entity = fixture.addSource({ .clip = makeClip(1.0f) });
        fixture.world.begin();
        REQUIRE(fixture.engine->stats().playing == 1);
        fixture.registry().destroy(entity);
        CHECK(fixture.engine->stats().playing == 0);
    }

    TEST_CASE("removing the AudioSource stops its sound on the next update")
    {
        Fixture fixture;
        const auto entity = fixture.addSource({ .clip = makeClip(1.0f) });
        fixture.world.begin();
        fixture.registry().remove<AudioSource>(entity);
        fixture.world.update(0.01f);
        CHECK(fixture.engine->stats().playing == 0);
    }

    TEST_CASE("resetting the world stops every sound and removes the system")
    {
        Fixture fixture;
        fixture.addSource({ .clip = makeClip(1.0f), .loop = true });
        fixture.world.begin();
        REQUIRE(audio::playOneShot(fixture.registry(), makeClip(1.0f), {}));
        const auto loop = audio::playSound(fixture.registry(), makeClip(1.0f), { .loop = true });
        REQUIRE(loop);
        REQUIRE(fixture.engine->stats().playing == 3);

        fixture.world.reset();
        CHECK(fixture.engine->stats().playing == 0);
        CHECK_FALSE(audio::isPlaying(fixture.registry(), *loop));
        CHECK(fixture.registry().context<audio::AudioSystem>() == nullptr);
        CHECK(audio::playOneShot(fixture.registry(), makeClip(1.0f), {}).error().code == audio::ErrorCode::NoAudio);
    }

    TEST_CASE("a source fades in when it starts")
    {
        Fixture fixture;
        fixture.addSource({ .clip = makeClip(5.0f), .fadeInSeconds = 1.0f, .spatial = false });
        fixture.world.begin();
        fixture.run(0.5f);
        CHECK(fixture.engine->stats().peak == doctest::Approx(0.125f).epsilon(0.005));
        fixture.run(0.6f);
        CHECK(fixture.engine->stats().peak == doctest::Approx(0.25f));
    }

    TEST_CASE("a source stopped with a fade is free at once, and a new play overlaps the fading sound")
    {
        Fixture fixture;
        const auto entity = fixture.addSource({ .clip = makeClip(5.0f) });
        fixture.world.begin();
        fixture.run(0.2f);
        audio::stop(fixture.registry(), entity, 1.0f);
        CHECK_FALSE(audio::isPlaying(fixture.registry(), entity));
        CHECK(fixture.engine->stats().playing == 1);

        REQUIRE(audio::play(fixture.registry(), entity));
        CHECK(audio::isPlaying(fixture.registry(), entity));
        CHECK(fixture.engine->stats().playing == 2);
        fixture.run(0.5f);
        CHECK(fixture.engine->stats().playing == 2);
        fixture.run(0.6f);
        CHECK(fixture.engine->stats().playing == 1);
        CHECK(audio::isPlaying(fixture.registry(), entity));
    }

    TEST_CASE("a fading sound stays where its source was")
    {
        Fixture fixture;
        const auto entity = fixture.addSource({ .clip = makeClip(5.0f) });
        fixture.world.begin();
        fixture.run(0.2f);
        const auto nearPeak = fixture.engine->stats().peak;
        REQUIRE(nearPeak > 0.0f);
        audio::stop(fixture.registry(), entity, 1.0f);
        fixture.registry().get<GlobalTransform>(entity).matrix = math::transformMatrix({ 0.0f, 0.0f, -100.0f }, math::Quat::identity(), math::Float3{ 1.0f });
        fixture.run(0.5f);
        CHECK(fixture.engine->stats().peak == doctest::Approx(nearPeak / 2.0f).epsilon(0.005));
    }

    TEST_CASE("destroying the entity leaves its fading sound and cuts the one it plays")
    {
        Fixture fixture;
        const auto entity = fixture.addSource({ .clip = makeClip(5.0f) });
        fixture.world.begin();
        fixture.run(0.2f);
        audio::stop(fixture.registry(), entity, 1.0f);
        REQUIRE(audio::play(fixture.registry(), entity));
        REQUIRE(fixture.engine->stats().playing == 2);
        fixture.registry().destroy(entity);
        fixture.run(0.1f);
        CHECK(fixture.engine->stats().playing == 1);
        CHECK(fixture.engine->stats().peak > 0.0f);
        fixture.run(1.0f);
        CHECK(fixture.engine->stats().playing == 0);
    }

    TEST_CASE("a sound stopped by its ID with a fade plays until it ends, or a stop without one")
    {
        Fixture fixture;
        fixture.world.begin();
        const auto faded = audio::playSound(fixture.registry(), makeClip(5.0f), { .loop = true });
        const auto cut = audio::playSound(fixture.registry(), makeClip(5.0f), { .loop = true });
        REQUIRE(faded);
        REQUIRE(cut);
        fixture.run(0.2f);
        audio::stop(fixture.registry(), *faded, 1.0f);
        audio::stop(fixture.registry(), *cut, 1.0f);
        fixture.run(0.5f);
        CHECK(audio::isPlaying(fixture.registry(), *faded));
        CHECK(audio::isPlaying(fixture.registry(), *cut));

        audio::stop(fixture.registry(), *cut);
        CHECK_FALSE(audio::isPlaying(fixture.registry(), *cut));
        CHECK(fixture.engine->stats().playing == 1);
        fixture.run(0.6f);
        CHECK_FALSE(audio::isPlaying(fixture.registry(), *faded));
        CHECK(fixture.engine->stats().playing == 0);
    }

    TEST_CASE("a pause leaves the fading sounds, which finish their fade")
    {
        for (const auto mode : { world::UpdateMode::Play, world::UpdateMode::Edit }) // A time scale of 0, then the editor's pause
        {
            CAPTURE(std::to_underlying(mode));
            Fixture fixture;
            const auto entity = fixture.addSource({ .clip = makeClip(5.0f), .spatial = false });
            fixture.world.begin();
            const auto sound = audio::playSound(fixture.registry(), makeClip(5.0f), {});
            REQUIRE(sound);
            fixture.run(0.2f);
            audio::stop(fixture.registry(), entity, 1.0f);
            audio::stop(fixture.registry(), *sound, 1.0f);
            fixture.world.setTimeScale(mode == world::UpdateMode::Play ? 0.0f : 1.0f);
            fixture.run(0.5f, mode);
            CHECK(fixture.engine->stats().playing == 2);
            CHECK(fixture.engine->stats().paused == 0);
            CHECK(fixture.engine->stats().peak == doctest::Approx(2.0f * 0.125f).epsilon(0.01));
            fixture.run(0.6f, mode);
            CHECK(fixture.engine->stats().playing == 0);
        }
    }

    TEST_CASE("a stop with a fade cuts a paused source")
    {
        Fixture fixture;
        const auto entity = fixture.addSource({ .clip = makeClip(5.0f) });
        fixture.world.begin();
        fixture.world.setTimeScale(0.0f);
        fixture.run(0.1f);
        REQUIRE(fixture.engine->stats().paused == 1);
        audio::stop(fixture.registry(), entity, 1.0f);
        CHECK(fixture.engine->stats().playing == 0);
        fixture.world.setTimeScale(1.0f);
        CHECK(fixture.run(0.2f) == 0.0f);
    }

    TEST_CASE("a reset cuts the fading sounds")
    {
        Fixture fixture;
        const auto entity = fixture.addSource({ .clip = makeClip(5.0f) });
        fixture.world.begin();
        const auto sound = audio::playSound(fixture.registry(), makeClip(5.0f), {});
        REQUIRE(sound);
        fixture.run(0.2f);
        audio::stop(fixture.registry(), entity, 1.0f);
        audio::stop(fixture.registry(), *sound, 1.0f);
        REQUIRE(fixture.engine->stats().playing == 2);
        fixture.world.reset();
        CHECK(fixture.engine->stats().playing == 0);
        fixture.engine->advance(0.1f);
        CHECK(fixture.engine->stats().peak == 0.0f);
    }

    TEST_CASE("a world in edit mode makes no sound")
    {
        Fixture fixture;
        fixture.addSource({ .clip = makeClip(1.0f) });
        fixture.world.begin(world::UpdateMode::Edit);
        fixture.world.update(0.1f, world::UpdateMode::Edit);
        CHECK(fixture.engine->stats().started == 0);
    }

    TEST_CASE("a source added to a world that began in edit mode never starts by itself, and audio::play plays it")
    {
        Fixture fixture;
        fixture.world.begin(world::UpdateMode::Edit);
        const auto entity = fixture.addSource({ .clip = makeClip(1.0f) });
        fixture.run(0.1f, world::UpdateMode::Edit);
        fixture.run(0.1f);
        CHECK(fixture.engine->stats().started == 0);

        REQUIRE(audio::play(fixture.registry(), entity));
        CHECK(fixture.run(0.1f) > 0.0f);
    }

    TEST_CASE("a time scale of 0 pauses an effect, which plays on from its place")
    {
        Fixture fixture;
        const auto entity = fixture.addSource({ .clip = makeClip(1.0f) });
        fixture.world.begin();
        CHECK(fixture.run(0.5f) > 0.0f);

        fixture.world.setTimeScale(0.0f);
        CHECK(fixture.run(2.0f) == 0.0f);
        CHECK(audio::isPlaying(fixture.registry(), entity));
        CHECK(fixture.engine->stats().playing == 1);
        CHECK(fixture.engine->stats().paused == 1);

        fixture.world.setTimeScale(1.0f);
        CHECK(fixture.run(0.4f) > 0.0f);
        CHECK(audio::isPlaying(fixture.registry(), entity));
        CHECK(fixture.engine->stats().paused == 0);
        fixture.run(0.2f);
        CHECK_FALSE(audio::isPlaying(fixture.registry(), entity));
        CHECK(fixture.engine->stats().playing == 0);
        CHECK(fixture.engine->stats().started == 1);
    }

    TEST_CASE("a time scale of 0 pauses Effects, Ambience and Voice, not Music, Ui and Master")
    {
        for (const auto& [name, bus] : reflect::EnumNames<audio::Bus>::values)
        {
            CAPTURE(name);
            Fixture fixture;
            const auto entity = fixture.addSource({ .clip = makeClip(1.0f), .bus = bus });
            fixture.world.begin();
            fixture.run(0.5f);
            fixture.world.setTimeScale(0.0f);
            fixture.run(0.4f);
            CHECK(audio::isPlaying(fixture.registry(), entity));
            const auto pauses = bus == audio::Bus::Effects || bus == audio::Bus::Ambience || bus == audio::Bus::Voice;
            CHECK(fixture.engine->stats().paused == (pauses ? 1 : 0));
            fixture.run(0.2f); // Past the clip's end for one that plays on
            CHECK(audio::isPlaying(fixture.registry(), entity) == pauses);
        }
    }

    TEST_CASE("a source is paused by the bus it started on")
    {
        Fixture fixture;
        const auto entity = fixture.addSource({ .clip = makeClip(5.0f), .bus = audio::Bus::Music });
        fixture.world.begin();
        fixture.run(0.1f);
        fixture.registry().get<AudioSource>(entity).bus = audio::Bus::Effects;
        fixture.world.setTimeScale(0.0f);
        CHECK(fixture.run(0.1f) > 0.0f);
        CHECK(fixture.engine->stats().paused == 0);
    }

    TEST_CASE("a time scale between 0 and 1 changes neither a sound's speed nor whether it plays")
    {
        Fixture fixture;
        const auto entity = fixture.addSource({ .clip = makeClip(1.0f) });
        fixture.world.begin();
        fixture.world.setTimeScale(0.5f);
        fixture.run(0.9f);
        CHECK(audio::isPlaying(fixture.registry(), entity));
        CHECK(fixture.engine->stats().paused == 0);
        fixture.run(0.2f);
        CHECK_FALSE(audio::isPlaying(fixture.registry(), entity));
    }

    TEST_CASE("a sound started during a pause is heard when the pause ends")
    {
        Fixture fixture;
        fixture.world.begin();
        fixture.world.setTimeScale(0.0f);
        fixture.run(0.1f);
        const auto entity = fixture.addSource({ .clip = makeClip(1.0f) });
        REQUIRE(audio::playOneShot(fixture.registry(), makeClip(1.0f), {}));
        CHECK(fixture.engine->stats().paused == 1); // Before any update: no mix may hear its start
        CHECK(fixture.run(2.0f) == 0.0f);
        CHECK(audio::isPlaying(fixture.registry(), entity));
        CHECK(fixture.engine->stats().paused == 2);

        fixture.world.setTimeScale(1.0f);
        CHECK(fixture.run(0.9f) > 0.0f);
        CHECK(fixture.engine->stats().playing == 2);
        fixture.run(0.2f);
        CHECK(fixture.engine->stats().playing == 0);
    }

    TEST_CASE("a time scale of 0 pauses a one-shot by the bus it started on, not one on Ui")
    {
        Fixture fixture;
        fixture.world.begin();
        const auto effect = audio::playSound(fixture.registry(), makeClip(1.0f), {});
        const auto click = audio::playSound(fixture.registry(), makeClip(1.0f), { .bus = audio::Bus::Ui });
        REQUIRE(effect);
        REQUIRE(click);
        fixture.run(0.5f);
        fixture.world.setTimeScale(0.0f);
        audio::set(fixture.registry(), *effect, { .bus = audio::Bus::Ui }); // Ignored: a sound keeps its bus
        CHECK(fixture.run(0.4f) > 0.0f);
        CHECK(fixture.engine->stats().playing == 2);
        CHECK(fixture.engine->stats().paused == 1);

        const auto during = audio::playSound(fixture.registry(), makeClip(0.1f), { .bus = audio::Bus::Ui });
        REQUIRE(during);
        CHECK(fixture.engine->stats().paused == 1); // Started during the pause, it plays at once
        fixture.run(0.2f);
        CHECK_FALSE(audio::isPlaying(fixture.registry(), *during));
        CHECK_FALSE(audio::isPlaying(fixture.registry(), *click));
        CHECK(audio::isPlaying(fixture.registry(), *effect));
        CHECK(fixture.run(0.1f) == 0.0f);

        fixture.world.setTimeScale(1.0f);
        CHECK(fixture.run(0.4f) > 0.0f);
        fixture.run(0.2f);
        CHECK_FALSE(audio::isPlaying(fixture.registry(), *effect));
    }

    TEST_CASE("an edit update of a playing world pauses every bus until the next play update")
    {
        Fixture fixture;
        const auto music = fixture.addSource({ .clip = makeClip(1.0f), .bus = audio::Bus::Music });
        fixture.addSource({ .clip = makeClip(1.0f) });
        fixture.world.begin();
        fixture.run(0.5f);
        const auto added = fixture.addSource({ .clip = makeClip(1.0f) });
        CHECK(fixture.run(2.0f, world::UpdateMode::Edit) == 0.0f);
        CHECK(audio::isPlaying(fixture.registry(), music));
        CHECK_FALSE(audio::isPlaying(fixture.registry(), added)); // It starts at the next update in play
        CHECK(fixture.engine->stats().paused == 2);

        // The time scale pauses the effects on: the music alone resumes
        fixture.world.setTimeScale(0.0f);
        CHECK(fixture.run(0.1f) > 0.0f);
        CHECK(fixture.engine->stats().playing == 3);
        CHECK(fixture.engine->stats().paused == 2);

        fixture.world.setTimeScale(1.0f);
        fixture.run(0.3f);
        CHECK(audio::isPlaying(fixture.registry(), music));
        CHECK(fixture.engine->stats().paused == 0);
        fixture.run(0.2f);
        CHECK_FALSE(audio::isPlaying(fixture.registry(), music));
    }

    TEST_CASE("destroying a paused source's entity and resetting the world end the paused sounds")
    {
        Fixture fixture;
        const auto entity = fixture.addSource({ .clip = makeClip(1.0f) });
        fixture.addSource({ .clip = makeClip(1.0f), .loop = true });
        fixture.world.begin();
        REQUIRE(audio::playOneShot(fixture.registry(), makeClip(1.0f), {}));
        fixture.world.setTimeScale(0.0f);
        fixture.run(0.1f);
        REQUIRE(fixture.engine->stats().paused == 3);

        fixture.registry().destroy(entity);
        CHECK(fixture.engine->stats().playing == 2);
        CHECK(fixture.engine->stats().paused == 2);
        fixture.world.reset();
        CHECK(fixture.engine->stats().playing == 0);
        CHECK(fixture.engine->stats().paused == 0);
    }

    TEST_CASE("a world without an AudioSystem has no audio")
    {
        world::World world;
        const auto entity = world.registry().create("Source");
        CHECK(audio::play(world.registry(), entity).error().code == audio::ErrorCode::NoAudio);
        audio::stop(world.registry(), entity); // Nothing to stop
        CHECK_FALSE(audio::isPlaying(world.registry(), entity));
        CHECK(audio::playOneShot(world.registry(), makeClip(0.1f), {}).error().code == audio::ErrorCode::NoAudio);
        CHECK(audio::playSound(world.registry(), makeClip(0.1f), {}).error().code == audio::ErrorCode::NoAudio);
        audio::set(world.registry(), audio::SoundId{ 1 }, {});
        audio::stop(world.registry(), audio::SoundId{ 1 });
        CHECK_FALSE(audio::isPlaying(world.registry(), audio::SoundId{ 1 }));
    }

    TEST_CASE("a source whose clip is pending starts on the update after the clip fills")
    {
        Fixture fixture;
        AssetCache cache;
        constexpr assets::AssetId clipId{ 0x434c };
        const auto entity = fixture.addSource({ .clip = cache.reserve<assets::AudioClip>(clipId) });
        fixture.world.begin(); // Plays on begin: it waits, and logs nothing
        fixture.run(0.1f);
        CHECK(fixture.engine->stats().started == 0);
        CHECK_FALSE(audio::isPlaying(fixture.world.registry(), entity));

        (void)cache.fill(clipId, makeClip(0.5f).shared());
        fixture.run(1.0f / 60.0f);
        CHECK(fixture.engine->stats().started == 1);
        CHECK(audio::isPlaying(fixture.world.registry(), entity));
    }

    TEST_CASE("a source waiting for its clip never starts once its entity is destroyed, its source removed or it is stopped")
    {
        Fixture fixture;
        AssetCache cache;
        constexpr assets::AssetId clipId{ 0x434c };
        const auto destroyed = fixture.addSource({ .clip = cache.reserve<assets::AudioClip>(clipId) });
        const auto removed = fixture.addSource({ .clip = cache.reserve<assets::AudioClip>(clipId) });
        const auto stopped = fixture.addSource({ .clip = cache.reserve<assets::AudioClip>(clipId) });
        fixture.world.begin();
        fixture.run(0.1f);

        fixture.registry().destroy(destroyed);
        fixture.registry().remove<AudioSource>(removed);
        fixture.registry().add<AudioSource>(removed, AudioSource{ .clip = cache.reserve<assets::AudioClip>(clipId), .playOnBegin = false });
        audio::stop(fixture.registry(), stopped);
        (void)cache.fill(clipId, makeClip(0.5f).shared());
        fixture.run(0.1f);
        CHECK(fixture.engine->stats().started == 0);
    }

    TEST_CASE("a source added to a playing world starts on the next update")
    {
        Fixture fixture;
        LogCapture log;
        fixture.world.begin();
        const auto starting = fixture.addSource({ .clip = makeClip(0.5f) });
        const auto waiting = fixture.addSource({ .clip = makeClip(0.5f), .playOnBegin = false });
        const auto stopped = fixture.addSource({ .clip = makeClip(0.5f) });
        audio::stop(fixture.registry(), stopped);
        CHECK(fixture.engine->stats().started == 0);

        fixture.run(1.0f / 60.0f);
        CHECK(audio::isPlaying(fixture.registry(), starting));
        CHECK_FALSE(audio::isPlaying(fixture.registry(), waiting));
        CHECK_FALSE(audio::isPlaying(fixture.registry(), stopped));
        CHECK(fixture.engine->stats().started == 1);
        CHECK(log.warnings.empty());

        // A clip ref with no slot is not loaded: it warns as on begin rather than waiting silently
        fixture.addSource({ .clip = assets::AssetRef<assets::AudioClip>{ assets::AssetId{ 7 } } });
        fixture.run(1.0f / 60.0f);
        REQUIRE(log.warnings.size() == 1);
        CHECK(log.warnings[0].starts_with("An AudioSource does not play"));
        CHECK(fixture.engine->stats().started == 1);
    }

    TEST_CASE("music that is asked for again plays on, at the new volume")
    {
        Fixture fixture;
        fixture.world.begin();
        const auto track = makeClip(1.0f);
        CHECK_FALSE(audio::music(fixture.registry()));
        REQUIRE(audio::playMusic(fixture.registry(), track, { .fadeSeconds = 0.0f, .loop = false }));
        CHECK(audio::music(fixture.registry()) == track.id());
        fixture.run(0.5f);
        CHECK(fixture.engine->stats().peak == doctest::Approx(0.25f));

        REQUIRE(audio::playMusic(fixture.registry(), track, { .volume = 0.5f }));
        CHECK(fixture.engine->stats().started == 1);
        CHECK(fixture.engine->stats().playing == 1);
        fixture.run(0.4f);
        CHECK(fixture.engine->stats().peak == doctest::Approx(0.125f));

        // It still doesn't loop. Ended, it is no music, so the same clip starts again
        fixture.run(0.2f);
        CHECK_FALSE(audio::music(fixture.registry()));
        CHECK(fixture.engine->stats().playing == 0);
        REQUIRE(audio::playMusic(fixture.registry(), track));
        CHECK(fixture.engine->stats().started == 2);
        CHECK(audio::music(fixture.registry()) == track.id());
    }

    TEST_CASE("music loops, fades in and is heard at the volume of the Music bus")
    {
        Fixture fixture;
        fixture.world.begin();
        REQUIRE(audio::playMusic(fixture.registry(), makeClip(0.1f)));
        fixture.run(0.5f);
        CHECK(fixture.engine->stats().peak == doctest::Approx(0.125f).epsilon(0.005));
        fixture.run(0.6f);
        CHECK(fixture.engine->stats().peak == doctest::Approx(0.25f));
        CHECK(fixture.engine->stats().started == 1);
        fixture.engine->setBusVolume(audio::Bus::Music, 0.5f);
        fixture.run(0.1f);
        CHECK(fixture.engine->stats().peak == doctest::Approx(0.125f));
    }

    TEST_CASE("another track fades in while the one before fades out")
    {
        Fixture fixture;
        fixture.world.begin();
        const auto next = makeClip(5.0f, 43);
        REQUIRE(audio::playMusic(fixture.registry(), makeClip(5.0f), { .fadeSeconds = 0.0f }));
        fixture.run(0.2f);
        REQUIRE(audio::playMusic(fixture.registry(), next));
        CHECK(audio::music(fixture.registry()) == next.id());
        for (int i = 0; i < 9; ++i)
        {
            CAPTURE(i);
            fixture.run(0.1f);
            CHECK(fixture.engine->stats().playing == 2);
            CHECK(fixture.engine->stats().peak == doctest::Approx(0.25f).epsilon(0.005)); // The two fades add up to one track
        }
        fixture.run(0.2f);
        CHECK(fixture.engine->stats().playing == 1);
        CHECK(fixture.engine->stats().peak == doctest::Approx(0.25f));
    }

    TEST_CASE("a track asked for during a cross-fade fades both others out, one of them asked for again too")
    {
        Fixture fixture;
        fixture.world.begin();
        const auto first = makeClip(5.0f);
        REQUIRE(audio::playMusic(fixture.registry(), first, { .fadeSeconds = 0.0f }));
        fixture.run(0.2f);
        REQUIRE(audio::playMusic(fixture.registry(), makeClip(5.0f, 43)));
        fixture.run(0.5f);
        REQUIRE(audio::playMusic(fixture.registry(), first)); // Fading out: it starts anew
        CHECK(fixture.engine->stats().started == 3);
        CHECK(fixture.engine->stats().playing == 3);
        fixture.run(0.6f); // The first fade-out has ended
        CHECK(fixture.engine->stats().playing == 2);
        fixture.run(0.5f);
        CHECK(fixture.engine->stats().playing == 1);
        CHECK(audio::music(fixture.registry()) == first.id());
        CHECK(fixture.engine->stats().peak == doctest::Approx(0.25f));
    }

    TEST_CASE("stopMusic fades to silence and leaves no music at once, and a fade of 0 cuts what still fades")
    {
        Fixture fixture;
        fixture.world.begin();
        REQUIRE(audio::playMusic(fixture.registry(), makeClip(5.0f), { .fadeSeconds = 0.0f }));
        fixture.run(0.2f);
        audio::stopMusic(fixture.registry());
        CHECK_FALSE(audio::music(fixture.registry()));
        fixture.run(0.5f);
        CHECK(fixture.engine->stats().peak == doctest::Approx(0.125f).epsilon(0.005));
        fixture.run(0.6f);
        CHECK(fixture.engine->stats().playing == 0);
        CHECK(fixture.run(0.1f) == 0.0f);

        REQUIRE(audio::playMusic(fixture.registry(), makeClip(5.0f), { .fadeSeconds = 0.0f }));
        fixture.run(0.2f);
        audio::stopMusic(fixture.registry());
        fixture.run(0.2f);
        audio::stopMusic(fixture.registry(), 0.0f);
        CHECK(fixture.engine->stats().playing == 0);
    }

    TEST_CASE("a plain reset and a destroyed world end the music, the fading tracks too")
    {
        Fixture fixture;
        fixture.world.begin();
        REQUIRE(audio::playMusic(fixture.registry(), makeClip(5.0f), { .fadeSeconds = 0.0f }));
        fixture.run(0.2f);
        REQUIRE(audio::playMusic(fixture.registry(), makeClip(5.0f, 43)));
        fixture.run(0.2f);
        REQUIRE(audio::playMusic(fixture.registry(), makeClip(5.0f, 44)));
        REQUIRE(fixture.engine->stats().playing == 3);
        fixture.world.reset();
        CHECK(fixture.engine->stats().playing == 0);
        CHECK_FALSE(audio::music(fixture.registry()));

        {
            world::World other;
            other.addSystem<audio::AudioSystem>(*fixture.engine);
            other.begin();
            REQUIRE(audio::playMusic(other.registry(), makeClip(5.0f)));
            CHECK(fixture.engine->stats().playing == 1);
        }
        CHECK(fixture.engine->stats().playing == 0);
    }

    TEST_CASE("music taken before a reset and given after plays on from its place")
    {
        Fixture fixture;
        fixture.addSource({ .clip = makeClip(5.0f) });
        fixture.world.begin();
        const auto track = makeClip(1.0f, 43);
        REQUIRE(audio::playMusic(fixture.registry(), track, { .fadeSeconds = 0.0f, .loop = false }));
        fixture.run(0.5f);
        REQUIRE(fixture.engine->stats().playing == 2);

        fixture.resetKeepingMusic();
        CHECK(fixture.engine->stats().playing == 1); // The source's sound ended
        CHECK(audio::music(fixture.registry()) == track.id());
        fixture.world.begin();
        REQUIRE(audio::playMusic(fixture.registry(), track, { .loop = false })); // As the new level's script does
        CHECK(fixture.engine->stats().started == 2);
        fixture.run(0.4f);
        CHECK(fixture.engine->stats().peak == doctest::Approx(0.25f));
        CHECK(audio::music(fixture.registry()) == track.id());
        fixture.run(0.2f);
        CHECK_FALSE(audio::music(fixture.registry()));
    }

    TEST_CASE("a reset during a cross-fade is not heard, and the new world owns both tracks")
    {
        Fixture fixture;
        fixture.world.begin();
        REQUIRE(audio::playMusic(fixture.registry(), makeClip(5.0f), { .fadeSeconds = 0.0f }));
        fixture.run(0.2f);
        REQUIRE(audio::playMusic(fixture.registry(), makeClip(5.0f, 43)));
        fixture.run(0.5f);
        fixture.resetKeepingMusic();
        CHECK(fixture.engine->stats().playing == 2);
        fixture.world.begin();
        fixture.run(0.2f);
        CHECK(fixture.engine->stats().playing == 2);
        CHECK(fixture.engine->stats().peak == doctest::Approx(0.25f).epsilon(0.005));
        fixture.world.reset(); // The new world owns both, the fading one too
        CHECK(fixture.engine->stats().playing == 0);
    }

    TEST_CASE("carried music that no world takes stops, and an empty one leaves the world's music")
    {
        Fixture fixture;
        world::World silent;
        CHECK(audio::takeMusic(silent.registry()).empty()); // No AudioSystem
        fixture.world.begin();
        CHECK(audio::takeMusic(fixture.registry()).empty());

        const auto track = makeClip(5.0f);
        const auto play = [&] { REQUIRE(audio::playMusic(fixture.registry(), track, { .fadeSeconds = 0.0f })); };
        play();
        audio::giveMusic(fixture.registry(), {});
        CHECK(audio::music(fixture.registry()) == track.id());
        {
            const auto carried = audio::takeMusic(fixture.registry());
            CHECK_FALSE(carried.empty());
            CHECK_FALSE(audio::music(fixture.registry()));
            CHECK(fixture.engine->stats().playing == 1);
        }
        CHECK(fixture.engine->stats().playing == 0);

        play();
        audio::giveMusic(silent.registry(), audio::takeMusic(fixture.registry()));
        CHECK(fixture.engine->stats().playing == 0);

        // Another engine doesn't know its sounds
        Fixture other;
        play();
        audio::giveMusic(other.registry(), audio::takeMusic(fixture.registry()));
        CHECK(fixture.engine->stats().playing == 0);
        CHECK_FALSE(audio::music(other.registry()));

        // Assigning over music stops it, and giving some replaces the world's own
        play();
        auto carried = audio::takeMusic(fixture.registry());
        play();
        CHECK(fixture.engine->stats().playing == 2);
        carried = audio::takeMusic(fixture.registry());
        CHECK(fixture.engine->stats().playing == 1);
        REQUIRE(audio::playMusic(fixture.registry(), makeClip(5.0f, 43)));
        audio::giveMusic(fixture.registry(), std::move(carried));
        CHECK(fixture.engine->stats().playing == 1);
        CHECK(audio::music(fixture.registry()) == track.id());

        // One that only fades out ends beside the world's own
        fixture.run(0.1f);
        audio::stopMusic(fixture.registry());
        carried = audio::takeMusic(fixture.registry());
        CHECK_FALSE(carried.empty());
        play();
        audio::giveMusic(fixture.registry(), std::move(carried));
        CHECK(fixture.engine->stats().playing == 2);
        CHECK(audio::music(fixture.registry()) == track.id());
        fixture.world.reset();
        CHECK(fixture.engine->stats().playing == 0);
    }

    TEST_CASE("music whose clip is pending waits, through a reset too, while the track before plays on")
    {
        Fixture fixture;
        AssetCache cache;
        constexpr assets::AssetId nextId{ 0x434c };
        fixture.world.begin();
        REQUIRE(audio::playMusic(fixture.registry(), makeClip(5.0f), { .fadeSeconds = 0.0f }));
        REQUIRE(audio::playMusic(fixture.registry(), cache.reserve<assets::AudioClip>(nextId)));
        REQUIRE(audio::playMusic(fixture.registry(), cache.reserve<assets::AudioClip>(nextId), { .volume = 0.5f }));
        CHECK(audio::music(fixture.registry()) == nextId);
        fixture.run(0.5f);
        fixture.resetKeepingMusic();
        fixture.world.begin();
        fixture.run(0.5f);
        CHECK(audio::music(fixture.registry()) == nextId);
        CHECK(fixture.engine->stats().started == 1);
        CHECK(fixture.engine->stats().peak == doctest::Approx(0.25f));

        (void)cache.fill(nextId, makeClip(5.0f).shared());
        fixture.run(0.5f);
        CHECK(fixture.engine->stats().started == 2);
        CHECK(fixture.engine->stats().playing == 2);
        fixture.run(0.6f);
        CHECK(fixture.engine->stats().playing == 1);
        CHECK(fixture.engine->stats().peak == doctest::Approx(0.125f)); // At the volume of the second call
        CHECK(audio::music(fixture.registry()) == nextId);
    }

    TEST_CASE("a later call replaces the track that waits, and stopMusic ends the wait")
    {
        Fixture fixture;
        AssetCache cache;
        constexpr assets::AssetId waitingId{ 0x434c };
        const auto track = makeClip(5.0f);
        fixture.world.begin();
        REQUIRE(audio::playMusic(fixture.registry(), track, { .fadeSeconds = 0.0f }));
        REQUIRE(audio::playMusic(fixture.registry(), cache.reserve<assets::AudioClip>(waitingId)));
        REQUIRE(audio::playMusic(fixture.registry(), track));
        CHECK(audio::music(fixture.registry()) == track.id());

        REQUIRE(audio::playMusic(fixture.registry(), cache.reserve<assets::AudioClip>(waitingId)));
        audio::stopMusic(fixture.registry(), 0.0f);
        CHECK_FALSE(audio::music(fixture.registry()));
        (void)cache.fill(waitingId, makeClip(5.0f).shared());
        fixture.run(0.1f);
        CHECK(fixture.engine->stats().started == 1);
        CHECK(fixture.engine->stats().playing == 0);
    }

    TEST_CASE("music that can't play leaves the track before: an error at once, a warning after a wait")
    {
        Fixture fixture;
        LogCapture log;
        AssetCache cache;
        const auto track = makeClip(5.0f);
        fixture.world.begin();
        REQUIRE(audio::playMusic(fixture.registry(), track, { .fadeSeconds = 0.0f }));
        const assets::AssetRef<assets::AudioClip> unloaded{ assets::AssetId{ 7 } };
        CHECK(audio::playMusic(fixture.registry(), unloaded).error().code == audio::ErrorCode::NotLoaded);
        CHECK(audio::music(fixture.registry()) == track.id());

        const auto failing = cache.reserve<assets::AudioClip>(assets::AssetId{ 8 });
        REQUIRE(audio::playMusic(fixture.registry(), failing));
        failing.slot()->state = assets::AssetState::Failed;
        fixture.run(0.1f);
        REQUIRE(log.warnings.size() == 1);
        CHECK(log.warnings[0].starts_with("The music does not play"));
        CHECK(audio::music(fixture.registry()) == track.id());
        CHECK(fixture.engine->stats().started == 1);
        CHECK(fixture.engine->stats().peak == doctest::Approx(0.25f));
    }

    TEST_CASE("a time scale of 0 leaves the music playing, an edit update pauses it, in a world just reset too")
    {
        Fixture fixture;
        fixture.world.begin();
        const auto track = makeClip(1.0f);
        REQUIRE(audio::playMusic(fixture.registry(), track, { .fadeSeconds = 0.0f, .loop = false }));
        fixture.world.setTimeScale(0.0f);
        CHECK(fixture.run(0.5f) > 0.0f);
        CHECK(fixture.engine->stats().paused == 0);

        fixture.run(1.0f / 60.0f, world::UpdateMode::Edit);
        CHECK(fixture.run(1.0f, world::UpdateMode::Edit) == 0.0f);
        CHECK(fixture.engine->stats().paused == 1);
        CHECK(audio::music(fixture.registry()) == track.id());

        fixture.resetKeepingMusic();
        fixture.world.begin(world::UpdateMode::Edit);
        CHECK(fixture.run(1.0f, world::UpdateMode::Edit) == 0.0f);
        CHECK(audio::music(fixture.registry()) == track.id());
        CHECK(fixture.run(0.4f) > 0.0f);
        CHECK(audio::music(fixture.registry()) == track.id());
        fixture.run(0.2f);
        CHECK_FALSE(audio::music(fixture.registry()));
    }

    TEST_CASE("a playing world reset and then paused in the editor pauses the music it carried")
    {
        Fixture fixture;
        fixture.world.begin();
        REQUIRE(audio::playMusic(fixture.registry(), makeClip(5.0f), { .fadeSeconds = 0.0f }));
        fixture.run(0.2f);
        fixture.resetKeepingMusic();
        fixture.world.begin(world::UpdateMode::Edit);
        CHECK(fixture.run(0.2f, world::UpdateMode::Edit) == 0.0f);
        CHECK(fixture.engine->stats().paused == 1);
    }

    TEST_CASE("a world without an AudioSystem has no music")
    {
        world::World world;
        CHECK(audio::playMusic(world.registry(), makeClip(0.1f)).error().code == audio::ErrorCode::NoAudio);
        audio::stopMusic(world.registry()); // Nothing to stop
        CHECK_FALSE(audio::music(world.registry()));
    }
}
