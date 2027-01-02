#include <doctest/doctest.h>

import std;
import aegis.animation;
import aegis.assets.data;
import aegis.math;
import aegis.reflect;
import aegis.scripting;
import aegis.world;

// The events of a clip (ClipMarkerReached, ClipFinished), as a script of the entity that plays it reads them
namespace
{
using namespace aegis;
using animation::AnimationLayer;
using animation::AnimationSystem;
using animation::Animator;
using animation::ClipFinished;
using animation::ClipMarkerReached;
using animation::ClipPoint;
using animation::Pose;
using assets::AnimationClip;
using assets::ClipMarker;
using Names = std::vector<std::string>;
using Clip = assets::AssetRef<AnimationClip>;

// The events of one entity's clips: each marker's name, and the clips they and the ends came from
struct Heard
{
    Names markers;
    std::vector<std::uint64_t> markerClips;
    std::vector<std::uint64_t> finished;
};

// Records the events of its own entity's clips
struct ClipListener : scripting::Script
{
    Heard heard;

    void onUpdate(float) override
    {
        for (const auto& reached : events<ClipMarkerReached>())
        {
            if (reached.entity != entity())
                continue;
            heard.markers.push_back(reached.marker);
            heard.markerClips.push_back(reached.clip.id().value);
        }
        for (const auto& end : events<ClipFinished>())
        {
            if (end.entity == entity())
                heard.finished.push_back(end.clip.id().value);
        }
    }
};

// A clip of 'seconds' that holds a joint, with these markers
auto makeClip(std::uint64_t id, float seconds, std::vector<ClipMarker> markers) -> Clip
{
    auto clip = std::make_shared<AnimationClip>();
    clip->name = std::format("Clip{}", id);
    clip->duration = seconds;
    clip->channels.push_back(assets::AnimationChannel{ .target = "hip", .property = assets::AnimationProperty::Translation, .interpolation = assets::AnimationInterpolation::Linear, .times = { seconds }, .vectors = { math::Float3{ 0.0f } }, .rotations = {} });
    clip->markers = std::move(markers);
    return Clip::ready(assets::AssetId{ id }, std::move(clip));
}

constexpr std::uint64_t walkId = 1;
constexpr std::uint64_t runId = 2;

// A walk of 1 s and a run of 2 s, whose feet land at the same share of their lengths
auto walk() -> Clip
{
    return makeClip(walkId, 1.0f, { { .name = "Left", .time = 0.25f }, { .name = "Right", .time = 0.625f } });
}

auto run() -> Clip
{
    return makeClip(runId, 2.0f, { { .name = "Left", .time = 0.5f }, { .name = "Right", .time = 1.25f } });
}

// A clip of 1 s with a marker at either end and one half-way
auto bothEnds(std::uint64_t id = 3) -> Clip
{
    return makeClip(id, 1.0f, { { .name = "first", .time = 0.0f }, { .name = "middle", .time = 0.5f }, { .name = "last", .time = 1.0f } });
}

struct Fixture
{
    reflect::TypeRegistry types;
    world::World world;
    world::Entity entity;
    ClipListener* listener{ nullptr }; // The entity's script

    Fixture()
    {
        REQUIRE(scripting::registerScript<ClipListener>(types, "ClipListener"));
        world.addSystem<AnimationSystem>();
        world.addSystem<scripting::ScriptSystem>();

        auto skeleton = std::make_shared<assets::Skeleton>();
        skeleton->joints.push_back(assets::Joint{ .name = "hip", .parent = std::nullopt });
        entity = registry().create("Character");
        registry().add<Pose>(entity, Pose{ .skeleton = assets::AssetRef<assets::Skeleton>::ready(assets::AssetId{ 50 }, std::move(skeleton)) });
        const auto script = scripting::attachScript(registry(), types, entity, "ClipListener");
        REQUIRE(script);
        listener = static_cast<ClipListener*>(*script);
    }

    // With an Animator, in a world that has begun
    explicit Fixture(Animator playing) :
        Fixture{}
    {
        registry().add<Animator>(entity, std::move(playing));
        world.begin();
    }

    // With a layer, in a world that has begun
    explicit Fixture(AnimationLayer playing) :
        Fixture{}
    {
        registry().add<AnimationLayer>(entity, std::move(playing));
        world.begin();
    }

    auto registry() -> world::Registry& { return world.registry(); }
    auto animator() -> Animator& { return registry().get<Animator>(entity); }
    auto layer() -> AnimationLayer& { return registry().get<AnimationLayer>(entity); }

    void update(float seconds, int updates = 1, world::UpdateMode mode = world::UpdateMode::Play)
    {
        for (int index = 0; index < updates; ++index)
            world.update(seconds, mode);
    }

    // What the script heard since the last call, the last update's events included: a pause moves nothing and lets it
    // read them
    auto heard() -> Heard
    {
        const float timeScale = world.timeScale();
        world.setTimeScale(0.0f);
        world.update(0.25f);
        world.setTimeScale(timeScale);
        return std::exchange(listener->heard, {});
    }
};
}

TEST_SUITE("animation")
{
    TEST_CASE("Clip marker reaches a script once per loop at any frame rate, forwards and backwards")
    {
        const auto clip = makeClip(walkId, 1.0f, { { .name = "Start", .time = 0.0f }, { .name = "Left", .time = 0.25f }, { .name = "Right", .time = 0.6f } });
        for (const int framesPerSecond : { 30, 60, 144 })
        {
            CAPTURE(framesPerSecond);
            Fixture forwards{ Animator{ .clip = clip } };
            forwards.update(1.0f / static_cast<float>(framesPerSecond), framesPerSecond * 7 / 2);
            CHECK(forwards.heard().markers == Names{ "Start", "Left", "Right", "Start", "Left", "Right", "Start", "Left", "Right", "Start", "Left" });

            Fixture backwards{ Animator{ .clip = clip, .speed = -1.0f } };
            backwards.update(1.0f / static_cast<float>(framesPerSecond), framesPerSecond * 7 / 2);
            CHECK(backwards.heard().markers == Names{ "Right", "Left", "Start", "Right", "Left", "Start", "Right", "Left", "Start", "Right" });
        }
    }

    TEST_CASE("Clip marker that both clips of a blend have is heard once per cycle, from the one with the larger share")
    {
        for (const int framesPerSecond : { 30, 60, 144 })
        {
            for (const float speed : { 1.0f, -1.0f })
            {
                for (const auto& [blend, heardClip] : { std::pair{ 0.0f, walkId }, std::pair{ 0.3f, walkId }, std::pair{ 0.5f, runId }, std::pair{ 0.8f, runId }, std::pair{ 1.0f, runId } })
                {
                    CAPTURE(framesPerSecond);
                    CAPTURE(speed);
                    CAPTURE(blend);
                    Fixture fixture{ Animator{ .clip = walk(), .blendClip = run(), .blend = blend, .speed = speed } };
                    // Two cycles and a tenth, of 1 s to 2 s by the blend
                    const auto updates = static_cast<int>(static_cast<float>(framesPerSecond) * (1.0f + blend) * 2.1f);
                    fixture.update(1.0f / static_cast<float>(framesPerSecond), updates);
                    const auto heard = fixture.heard();
                    CHECK(heard.markers == (speed > 0.0f ? Names{ "Left", "Right", "Left", "Right" } : Names{ "Right", "Left", "Right", "Left" }));
                    CHECK(heard.markerClips == std::vector<std::uint64_t>(4, heardClip));
                }
            }
        }
    }

    TEST_CASE("Clip marker of a cross-fade comes from the clip it fades to only")
    {
        for (const int framesPerSecond : { 30, 60, 144 })
        {
            for (const float speed : { 1.0f, -1.0f })
            {
                CAPTURE(framesPerSecond);
                CAPTURE(speed);
                const float seconds = 1.0f / static_cast<float>(framesPerSecond);
                Fixture fixture{ Animator{ .clip = walk(), .speed = speed } };
                fixture.update(seconds, framesPerSecond / 10);
                CHECK(fixture.heard().markers.empty());

                // Both clips pass a "Left" and a "Right" during the fade of 1.8 s
                REQUIRE(animation::crossFade(Entity{ fixture.registry(), fixture.entity }, run(), 1.8f));
                fixture.update(seconds, framesPerSecond * 17 / 10);
                REQUIRE(fixture.animator().fadeFrom);
                const auto heard = fixture.heard();
                CHECK(heard.markers == (speed > 0.0f ? Names{ "Left", "Right" } : Names{ "Right", "Left" }));
                CHECK(heard.markerClips == std::vector<std::uint64_t>(2, runId));
            }
        }
    }

    TEST_CASE("Clip marker at the time a step ends at comes with that step only")
    {
        Fixture fixture{ Animator{ .clip = bothEnds() } };
        fixture.update(0.25f);
        CHECK(fixture.heard().markers == Names{ "first" });
        fixture.update(0.25f);
        CHECK(fixture.heard().markers == Names{ "middle" });
        fixture.update(0.25f);
        CHECK(fixture.heard().markers.empty());
        fixture.update(0.25f); // To the end, which is the start of the next loop
        CHECK(fixture.heard().markers == Names{ "last", "first" });
        fixture.update(0.25f);
        CHECK(fixture.heard().markers.empty());

        Fixture backwards{ Animator{ .clip = bothEnds(), .speed = -1.0f } };
        CHECK(backwards.heard().markers.empty()); // A start that first waits in a pause
        backwards.update(0.25f);
        CHECK(backwards.heard().markers == Names{ "last" });
        backwards.update(0.25f);
        CHECK(backwards.heard().markers == Names{ "middle" });
        backwards.update(0.25f, 2);
        CHECK(backwards.heard().markers == Names{ "first" });
        backwards.update(0.25f);
        CHECK(backwards.heard().markers == Names{ "last" });
    }

    TEST_CASE("Clip marker at the very start comes with each start, whichever way the clip starts")
    {
        Fixture fixture{ Animator{ .clip = bothEnds(), .loop = false, .playOnBegin = false } };
        fixture.update(0.1f);
        CHECK(fixture.heard().markers.empty());

        // A start in a pause isn't lost, and one played again mid-clip is no start
        REQUIRE(animation::play(Entity{ fixture.registry(), fixture.entity }));
        fixture.update(0.1f, 3, world::UpdateMode::Edit);
        CHECK(fixture.heard().markers.empty());
        fixture.update(0.1f);
        CHECK(fixture.heard().markers == Names{ "first" });
        REQUIRE(animation::stop(Entity{ fixture.registry(), fixture.entity }));
        REQUIRE(animation::play(Entity{ fixture.registry(), fixture.entity }));
        fixture.update(0.1f);
        CHECK(fixture.heard().markers.empty());

        fixture.update(0.5f, 2);
        CHECK(fixture.heard().markers == Names{ "middle", "last" });
        REQUIRE(animation::play(Entity{ fixture.registry(), fixture.entity })); // From the end
        fixture.update(0.1f);
        CHECK(fixture.heard().markers == Names{ "first" });

        REQUIRE(animation::play(Entity{ fixture.registry(), fixture.entity }, bothEnds(4)));
        fixture.update(0.1f);
        CHECK(fixture.heard().markers == Names{ "first" });
        REQUIRE(animation::crossFade(Entity{ fixture.registry(), fixture.entity }, bothEnds(5), 0.5f));
        fixture.update(0.1f);
        CHECK(fixture.heard().markers == Names{ "first" });

        // Backwards the start is the clip's end
        fixture.animator().speed = -1.0f;
        REQUIRE(animation::play(Entity{ fixture.registry(), fixture.entity }, bothEnds()));
        fixture.update(0.1f);
        CHECK(fixture.heard().markers == Names{ "last" });

        // A looping clip that only waited for play
        Fixture waiting{ Animator{ .clip = bothEnds(), .playOnBegin = false } };
        REQUIRE(animation::play(Entity{ waiting.registry(), waiting.entity }));
        waiting.update(0.1f);
        CHECK(waiting.heard().markers == Names{ "first" });

        Fixture layered{ AnimationLayer{} };
        REQUIRE(animation::playLayer(Entity{ layered.registry(), layered.entity }, bothEnds()));
        layered.update(0.1f);
        CHECK(layered.heard().markers == Names{ "first" });
        REQUIRE(animation::playLayer(Entity{ layered.registry(), layered.entity }, bothEnds()));
        layered.update(0.1f);
        CHECK(layered.heard().markers == Names{ "first" });
    }

    TEST_CASE("Clip marker of a restored clip isn't repeated")
    {
        // As a save game restores them: a looping clip just back at its start, and one that doesn't loop mid-clip
        Fixture looping{ Animator{ .clip = bothEnds(), .time = 0.0f, .playing = true, .stateSet = true } };
        looping.update(0.1f);
        CHECK(looping.heard().markers.empty());
        Fixture once{ Animator{ .clip = bothEnds(), .loop = false, .time = 0.5f, .playing = true, .stateSet = true } };
        once.update(0.1f);
        CHECK(once.heard().markers.empty());
        Fixture layer{ AnimationLayer{ .clip = bothEnds(), .time = 0.5f, .playing = true, .level = 1.0f, .stateSet = true } };
        layer.update(0.1f);
        CHECK(layer.heard().markers.empty());

        // A looping layer that was stopped and still fades out, just back at its start
        Fixture fading{ AnimationLayer{ .clip = bothEnds(), .loop = true, .fadeOut = 1.0f, .time = 0.0f, .playing = false, .level = 0.5f, .stateSet = true } };
        fading.update(0.1f);
        CHECK(fading.heard().markers.empty());

        // One saved before its first step still has its start to come
        Fixture unmoved{ Animator{ .clip = bothEnds(), .loop = false, .time = 0.0f, .playing = true, .stateSet = true } };
        unmoved.update(0.1f);
        CHECK(unmoved.heard().markers == Names{ "first" });
    }

    TEST_CASE("Clip marker of a clip shorter than a step comes once per update")
    {
        const auto shortClip = makeClip(6, 0.1f, { { .name = "first", .time = 0.0f }, { .name = "middle", .time = 0.05f }, { .name = "last", .time = 0.1f } });
        for (const float speed : { 1.0f, -1.0f })
        {
            CAPTURE(speed);
            Fixture looping{ Animator{ .clip = shortClip, .speed = speed } };
            for (int index = 0; index < 4; ++index)
            {
                looping.update(0.27f);
                auto markers = looping.heard().markers;
                std::ranges::sort(markers);
                CHECK(markers == Names{ "first", "last", "middle" });
            }

            Fixture once{ Animator{ .clip = shortClip, .speed = speed, .loop = false } };
            once.update(0.27f, 3);
            const auto heard = once.heard();
            CHECK(heard.markers == (speed > 0.0f ? Names{ "first", "middle", "last" } : Names{ "last", "middle", "first" }));
            CHECK(heard.finished == std::vector<std::uint64_t>{ 6 });
        }
    }

    TEST_CASE("Clip marker and clip end wait through a pause, edit mode and a stop")
    {
        Fixture fixture{ Animator{ .clip = bothEnds(), .loop = false } };
        fixture.update(0.3f);
        CHECK(fixture.heard().markers == Names{ "first" });

        const auto silent = [&] {
            const auto heard = fixture.heard();
            return heard.markers.empty() && heard.finished.empty();
        };
        fixture.world.setTimeScale(0.0f);
        fixture.update(0.3f, 5);
        CHECK(silent());
        fixture.world.setTimeScale(1.0f);
        fixture.update(0.3f, 5, world::UpdateMode::Edit);
        CHECK(silent());
        REQUIRE(animation::stop(Entity{ fixture.registry(), fixture.entity }));
        fixture.update(0.3f, 5);
        CHECK(silent());

        REQUIRE(animation::play(Entity{ fixture.registry(), fixture.entity }));
        fixture.update(0.3f, 5);
        const auto heard = fixture.heard();
        CHECK(heard.markers == Names{ "middle", "last" });
        CHECK(heard.finished == std::vector<std::uint64_t>{ 3 });

        // A single pose ends with the first step after the pause
        fixture.world.setTimeScale(0.0f);
        REQUIRE(animation::play(Entity{ fixture.registry(), fixture.entity }, makeClip(7, 0.0f, { { .name = "pose", .time = 0.0f } })));
        fixture.update(0.3f, 2);
        CHECK(silent());
        fixture.world.setTimeScale(1.0f);
        fixture.update(0.3f, 2);
        const auto pose = fixture.heard();
        CHECK(pose.markers == Names{ "pose" });
        CHECK(pose.finished == std::vector<std::uint64_t>{ 7 });
    }

    TEST_CASE("Clip marker events: a world in edit mode emits none")
    {
        Fixture fixture;
        fixture.registry().add<Animator>(fixture.entity, Animator{ .clip = bothEnds(), .loop = false, .playing = true });
        fixture.registry().add<AnimationLayer>(fixture.entity, AnimationLayer{ .clip = bothEnds(), .playing = true });
        fixture.world.begin(world::UpdateMode::Edit);
        for (int index = 0; index < 5; ++index)
        {
            fixture.update(0.3f, 1, world::UpdateMode::Edit);
            CHECK(fixture.registry().events().read<ClipMarkerReached>().empty());
            CHECK(fixture.registry().events().read<ClipFinished>().empty());
        }
    }

    TEST_CASE("Clip marker of an AnimationLayer comes while its clip plays, its fade-out included")
    {
        Fixture fixture{ AnimationLayer{ .clip = walk(), .loop = true, .playOnBegin = true, .fadeOut = 0.5f } };
        fixture.update(0.125f, 4);
        CHECK(fixture.heard().markers == Names{ "Left" });
        REQUIRE(animation::stopLayer(Entity{ fixture.registry(), fixture.entity }));
        fixture.update(0.125f, 20);
        CHECK(fixture.heard().markers == Names{ "Right" });

        // Without a fade-out it is gone at once
        fixture.layer().fadeOut = 0.0f;
        REQUIRE(animation::playLayer(Entity{ fixture.registry(), fixture.entity }, walk()));
        fixture.update(0.125f);
        REQUIRE(animation::stopLayer(Entity{ fixture.registry(), fixture.entity }));
        fixture.update(0.125f, 20);
        CHECK(fixture.heard().markers.empty());
    }

    TEST_CASE("ClipFinished after the last Clip marker comes once for a clip that doesn't loop, forwards and backwards")
    {
        for (const float speed : { 1.0f, -1.0f })
        {
            CAPTURE(speed);
            Fixture animated{ Animator{ .clip = walk(), .speed = speed, .loop = false } };
            animated.update(0.3f, 10);
            CHECK(animated.heard().finished == std::vector<std::uint64_t>{ walkId });
            REQUIRE(animation::play(Entity{ animated.registry(), animated.entity }));
            animated.update(0.3f, 10);
            CHECK(animated.heard().finished == std::vector<std::uint64_t>{ walkId });

            Fixture layered{ AnimationLayer{ .clip = walk(), .speed = speed, .playOnBegin = true } };
            layered.update(0.3f, 10);
            CHECK(layered.heard().finished == std::vector<std::uint64_t>{ walkId });
        }

        // A reload made the clip shorter than what has played of it
        const auto clip = walk();
        Fixture shortened{ Animator{ .clip = clip, .loop = false } };
        shortened.update(0.3f, 3);
        clip.slot()->value = makeClip(walkId, 0.6f, {}).shared();
        shortened.update(0.3f, 2);
        CHECK(shortened.heard().finished == std::vector<std::uint64_t>{ walkId });
    }

    TEST_CASE("ClipFinished beside the Clip marker events doesn't come for a looping, stopped or replaced clip")
    {
        Fixture looping{ Animator{ .clip = walk() } };
        looping.update(0.3f, 10);
        CHECK(looping.heard().finished.empty());

        Fixture replaced{ Animator{ .clip = walk(), .loop = false } };
        replaced.update(0.3f);
        REQUIRE(animation::stop(Entity{ replaced.registry(), replaced.entity }));
        replaced.update(0.3f, 10);
        REQUIRE(animation::play(Entity{ replaced.registry(), replaced.entity }));
        replaced.update(0.3f);
        REQUIRE(animation::play(Entity{ replaced.registry(), replaced.entity }, run()));
        replaced.update(0.3f);
        REQUIRE(animation::crossFade(Entity{ replaced.registry(), replaced.entity }, walk(), 5.0f));
        replaced.update(0.3f);
        CHECK(replaced.heard().finished.empty());

        // A stopped layer whose clip ends before it has faded out
        Fixture layered{ AnimationLayer{ .clip = walk(), .playOnBegin = true, .fadeOut = 5.0f } };
        layered.update(0.3f);
        REQUIRE(animation::stopLayer(Entity{ layered.registry(), layered.entity }));
        layered.update(0.3f, 10);
        CHECK(layered.heard().finished.empty());
        CHECK(layered.layer().level == 0.0f);
    }

    TEST_CASE("ClipFinished and Clip marker of a blend at its end come once while a script keeps blending")
    {
        // Each with a marker at its end. The ratio of the first two lengths rounds down: the first times it ends short of the
        // second.
        const auto clipOf = [](std::uint64_t id, float seconds) { return makeClip(id, seconds, { { .name = "last", .time = seconds } }); };
        const std::vector<ClipPoint> points{ { .clip = clipOf(10, 2.3f), .at = 0.0f }, { .clip = clipOf(11, 0.7f), .at = 1.0f }, { .clip = clipOf(12, 1.5f), .at = 2.0f } };
        Fixture fixture{ Animator{ .clip = points[0].clip, .blendClip = points[1].clip, .loop = false } };
        for (int index = 0; index < 60; ++index)
        {
            // Through both pairs of clips and back, standing at the end for most of it
            const float value = 1.0f + 0.9f * std::sin(static_cast<float>(index) * 0.2f);
            REQUIRE(animation::blendClips(Entity{ fixture.registry(), fixture.entity }, points, value, 0.2f));
            fixture.update(0.1f);
        }
        const auto heard = fixture.heard();
        CHECK(heard.markers == Names{ "last" });
        REQUIRE(heard.finished.size() == 1);
        CHECK(heard.finished == heard.markerClips);

        for (const auto& [blend, heardClip] : { std::pair{ 0.4f, walkId }, std::pair{ 0.6f, runId } })
        {
            CAPTURE(blend);
            Fixture blended{ Animator{ .clip = walk(), .blendClip = run(), .blend = blend, .loop = false } };
            blended.update(0.3f, 10);
            CHECK(blended.heard().finished == std::vector<std::uint64_t>{ heardClip });
        }
    }
}
