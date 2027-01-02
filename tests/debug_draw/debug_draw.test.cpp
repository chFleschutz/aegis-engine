#include <doctest/doctest.h>

import std;
import aegis.debug_draw;
import aegis.math;
import aegis.world;
import test_support;

namespace debug_draw = aegis::debug_draw;
namespace math = aegis::math;

namespace
{
using aegis::world::Registry;
using aegis::world::UpdateMode;
using aegis::world::World;
using debug_draw::DebugDrawSystem;
using Segment = DebugDrawSystem::Segment;
using test_support::LogCapture;

constexpr float thirtyFps{ 1.0f / 30.0f };
constexpr float highFps{ 1.0f / 144.0f };

// Calls what a test gives it in its hooks, as a script would
struct Drawer final : aegis::world::System
{
    std::function<void(Registry&)> inStep;
    std::function<void(Registry&)> inUpdate;

    [[nodiscard]] auto runsInEdit() const -> bool override { return true; }
    void onFixedUpdate(Registry& registry, float) override
    {
        if (inStep)
            inStep(registry);
    }
    void onUpdate(Registry& registry, float) override
    {
        if (inUpdate)
            inUpdate(registry);
    }
};

// A world as the engine sets it up, as far as debug lines need it
struct Fixture
{
    World world;

    Fixture()
    {
        world.addSystem<DebugDrawSystem>();
        world.addSystem<Drawer>();
        world.begin();
    }

    auto registry() -> Registry& { return world.registry(); }
    auto drawer() -> Drawer& { return *registry().context<Drawer>(); }

    // What the engine draws now, in the frame of the last update
    auto shown() -> std::span<const Segment> { return registry().context<DebugDrawSystem>()->due(registry()); }

    // A frame: an update, then what it shows. Each line a test draws starts at the x that identifies it.
    auto frame(float deltaSeconds, UpdateMode mode = UpdateMode::Play) -> std::vector<float>
    {
        world.update(deltaSeconds, mode);
        return shown() | std::views::transform([](const Segment& segment) { return segment.from.x; }) | std::ranges::to<std::vector>();
    }
};

void mark(Registry& registry, float x, float seconds = 0.0f)
{
    debug_draw::line(registry, { x, 0.0f, 0.0f }, { x, 1.0f, 0.0f }, { .seconds = seconds });
}

// Draws a line in the next update alone
void markOnce(Drawer& drawer, float x, float seconds)
{
    drawer.inUpdate = [&drawer, x, seconds](Registry& registry) {
        mark(registry, x, seconds);
        drawer.inUpdate = nullptr;
    };
}

using Xs = std::vector<float>;

auto near(const math::Float3& a, const math::Float3& b) -> bool
{
    return math::nearlyEqual(a, b, 1e-4f);
}
}

TEST_SUITE("debug_draw: how long a line shows")
{
    TEST_CASE("a line drawn in a fixed step shows in every frame until the next step")
    {
        for (const float deltaSeconds : { thirtyFps, highFps })
        {
            CAPTURE(deltaSeconds);
            Fixture fixture;
            fixture.drawer().inStep = [](Registry& registry) { mark(registry, static_cast<float>(registry.time().steps)); };
            std::uint64_t framesWithoutStep{ 0 };
            std::uint64_t steps{ 0 };
            for (int i = 0; i < 300; ++i)
            {
                const auto shown = fixture.frame(deltaSeconds);
                const auto now = fixture.world.time().steps;
                framesWithoutStep += now == steps ? 1 : 0;
                steps = now;
                // The last step's line, never the one of a step before it or none
                REQUIRE(shown == (steps == 0 ? Xs{} : Xs{ static_cast<float>(steps) }));
            }
            CHECK(steps > 100);
            CHECK((framesWithoutStep > 0) == (deltaSeconds == highFps));
        }
    }

    TEST_CASE("a line drawn in an update shows in that frame alone")
    {
        for (const float deltaSeconds : { thirtyFps, highFps })
        {
            CAPTURE(deltaSeconds);
            Fixture fixture;
            markOnce(fixture.drawer(), 1.0f, 0.0f);
            CHECK(fixture.frame(deltaSeconds) == Xs{ 1.0f });
            CHECK(fixture.frame(deltaSeconds).empty());
        }
    }

    TEST_CASE("a line with seconds shows for that long in the world's scaled time")
    {
        for (const float deltaSeconds : { thirtyFps, highFps })
        {
            for (const float timeScale : { 1.0f, 0.5f })
            {
                CAPTURE(deltaSeconds);
                CAPTURE(timeScale);
                Fixture fixture;
                fixture.world.setTimeScale(timeScale);
                markOnce(fixture.drawer(), 1.0f, 0.5f);
                int frames{ 0 };
                while (!fixture.frame(deltaSeconds).empty() && frames < 1000)
                    ++frames;
                CHECK(static_cast<float>(frames) * deltaSeconds * timeScale == doctest::Approx(0.5f).epsilon(0.05));
            }
        }
    }

    TEST_CASE("seconds shorter than a step or a frame don't make a line flicker")
    {
        Fixture fixture;
        fixture.drawer().inStep = [](Registry& registry) { mark(registry, 1.0f, 0.001f); };
        while (fixture.world.time().steps == 0)
            (void)fixture.frame(highFps);
        for (int i = 0; i < 20; ++i)
            CHECK(fixture.frame(highFps) == Xs{ 1.0f });
    }

    TEST_CASE("the lines of a step and those with seconds stand still while the time scale is 0")
    {
        for (const float deltaSeconds : { thirtyFps, highFps })
        {
            CAPTURE(deltaSeconds);
            Fixture fixture;
            fixture.drawer().inStep = [](Registry& registry) { mark(registry, 1.0f); };
            while (fixture.world.time().steps == 0)
                (void)fixture.frame(deltaSeconds);
            markOnce(fixture.drawer(), 2.0f, 0.1f);
            (void)fixture.frame(deltaSeconds);

            fixture.world.setTimeScale(0.0f);
            for (int i = 0; i < 300; ++i)
            {
                auto shown = fixture.frame(deltaSeconds);
                std::ranges::sort(shown);
                REQUIRE(shown == Xs{ 1.0f, 2.0f });
            }
            // A paused game's menu still updates: its lines show a frame each
            fixture.drawer().inUpdate = [](Registry& registry) { mark(registry, static_cast<float>(registry.time().frame)); };
            for (int i = 0; i < 3; ++i)
                CHECK(fixture.frame(deltaSeconds).size() == 3);

            fixture.drawer().inUpdate = nullptr;
            fixture.world.setTimeScale(1.0f);
            for (int i = 0; i < 30; ++i)
                (void)fixture.frame(deltaSeconds);
            CHECK(fixture.frame(deltaSeconds) == Xs{ 1.0f });
        }
    }

    TEST_CASE("the lines of a step and those with seconds stand still while the editor pauses the play")
    {
        Fixture fixture;
        fixture.drawer().inStep = [](Registry& registry) { mark(registry, 1.0f); };
        markOnce(fixture.drawer(), 2.0f, 0.1f);
        CHECK(fixture.frame(thirtyFps) == Xs{ 1.0f, 2.0f });
        for (int i = 0; i < 300; ++i)
            REQUIRE(fixture.frame(thirtyFps, UpdateMode::Edit) == Xs{ 1.0f, 2.0f });
    }

    TEST_CASE("a system that draws in an edited world shows each frame's line alone")
    {
        Fixture fixture;
        fixture.drawer().inUpdate = [](Registry& registry) { mark(registry, static_cast<float>(registry.time().frame)); };
        for (int i = 1; i <= 5; ++i)
            CHECK(fixture.frame(thirtyFps, UpdateMode::Edit) == Xs{ static_cast<float>(i) });
    }

    TEST_CASE("what is drawn between two updates shows in the frame of the second")
    {
        Fixture fixture;
        mark(fixture.registry(), 1.0f); // As an onCreate that runs when the world begins
        CHECK(fixture.frame(thirtyFps) == Xs{ 1.0f });
        // As an onDestroy, which runs before the update's systems
        fixture.world.defer([](Registry& registry) { mark(registry, 2.0f); });
        CHECK(fixture.frame(thirtyFps) == Xs{ 2.0f });
        CHECK(fixture.frame(thirtyFps).empty());
    }

    TEST_CASE("a world that doesn't update keeps showing its last frame")
    {
        Fixture fixture;
        markOnce(fixture.drawer(), 1.0f, 0.0f);
        CHECK(fixture.frame(thirtyFps) == Xs{ 1.0f });
        CHECK(fixture.shown().size() == 1);
        CHECK(fixture.shown().size() == 1);
    }

    TEST_CASE("a reset drops every line")
    {
        Fixture fixture;
        markOnce(fixture.drawer(), 1.0f, 100.0f);
        CHECK(fixture.frame(thirtyFps) == Xs{ 1.0f });
        fixture.world.reset();
        fixture.world.addSystem<DebugDrawSystem>();
        fixture.world.begin();
        CHECK(fixture.frame(thirtyFps).empty());
    }
}

TEST_SUITE("debug_draw: what a world holds")
{
    TEST_CASE("past the limit new shapes are dropped with one warning, until lines are over")
    {
        const LogCapture log;
        Fixture fixture;
        for (std::size_t i = 0; i < debug_draw::maxSegments - 1; ++i)
            mark(fixture.registry(), 1.0f);
        debug_draw::sphere(fixture.registry(), {}, 1.0f); // Doesn't fit whole
        CHECK(log.count("debug lines") == 1);
        mark(fixture.registry(), 2.0f);
        for (int i = 0; i < 3; ++i)
            mark(fixture.registry(), 3.0f);
        const auto shown = fixture.frame(thirtyFps);
        CHECK(shown.size() == debug_draw::maxSegments);
        CHECK(shown.back() == 2.0f);
        CHECK(log.count("debug lines") == 1);

        markOnce(fixture.drawer(), 4.0f, 0.0f);
        CHECK(fixture.frame(thirtyFps) == Xs{ 4.0f });
    }

    TEST_CASE("the steps of one update don't count against each other")
    {
        const LogCapture log;
        Fixture fixture;
        fixture.drawer().inStep = [](Registry& registry) {
            for (std::size_t i = 0; i < debug_draw::maxSegments; ++i)
                mark(registry, static_cast<float>(registry.time().steps));
        };
        const auto shown = fixture.frame(0.1f);
        REQUIRE(fixture.world.time().steps > 3);
        CHECK(shown.size() == debug_draw::maxSegments);
        CHECK(shown.front() == static_cast<float>(fixture.world.time().steps));
        CHECK(log.warnings.empty());
    }

    TEST_CASE("the last frame's lines don't count against what is drawn before the next update")
    {
        const LogCapture log;
        Fixture fixture;
        const auto fill = [](Registry& registry, float x) {
            for (std::size_t i = 0; i < debug_draw::maxSegments; ++i)
                mark(registry, x);
        };
        fill(fixture.registry(), 1.0f);
        CHECK(fixture.frame(thirtyFps).size() == debug_draw::maxSegments);
        fixture.world.defer([&fill](Registry& registry) { fill(registry, 2.0f); });
        const auto shown = fixture.frame(thirtyFps);
        CHECK(shown.size() == debug_draw::maxSegments);
        CHECK(shown.front() == 2.0f);
        CHECK(log.warnings.empty());
    }

    TEST_CASE("a world without the system draws nothing and warns of nothing")
    {
        const LogCapture log;
        World world;
        debug_draw::line(world.registry(), {}, math::worldUp);
        debug_draw::box(world.registry(), {}, math::Float3{ 1.0f }, math::Quat::identity());
        debug_draw::sphere(world.registry(), {}, 1.0f);
        debug_draw::arrow(world.registry(), {}, math::worldUp);
        CHECK(log.warnings.empty());
    }

    TEST_CASE("a shape with a point that is not finite is dropped")
    {
        Fixture fixture;
        auto& registry = fixture.registry();
        for (const float bad : { std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity() })
        {
            debug_draw::line(registry, { bad, 0.0f, 0.0f }, {});
            debug_draw::line(registry, {}, { 0.0f, 0.0f, bad });
            debug_draw::box(registry, { 0.0f, bad, 0.0f }, math::Float3{ 1.0f }, math::Quat::identity());
            debug_draw::box(registry, {}, { 1.0f, 1.0f, bad }, math::Quat::identity());
            debug_draw::sphere(registry, {}, bad);
            debug_draw::arrow(registry, {}, { bad, 0.0f, 0.0f });
        }
        CHECK(fixture.frame(thirtyFps).empty());
        // Seconds that are no number count as 0
        mark(registry, 1.0f, std::numeric_limits<float>::quiet_NaN());
        CHECK(fixture.frame(thirtyFps) == Xs{ 1.0f });
        CHECK(fixture.frame(thirtyFps).empty());
    }
}

TEST_SUITE("debug_draw: the shapes")
{
    TEST_CASE("a line has its ends and its color")
    {
        Fixture fixture;
        debug_draw::line(fixture.registry(), { 1.0f, 2.0f, 3.0f }, { 4.0f, 5.0f, 6.0f }, { .color = { 1, 0, 0.5f, 0.25f } });
        fixture.world.update(thirtyFps);
        const auto shown = fixture.shown();
        REQUIRE(shown.size() == 1);
        CHECK(near(shown[0].from, { 1.0f, 2.0f, 3.0f }));
        CHECK(near(shown[0].to, { 4.0f, 5.0f, 6.0f }));
        CHECK(shown[0].color == math::Float4{ 1.0f, 0.0f, 0.5f, 0.25f });
    }

    TEST_CASE("a box is the 12 edges of its turned half extents")
    {
        Fixture fixture;
        const math::Float3 center{ 10.0f, 0.0f, 0.0f };
        // A quarter turn about up: the half extent along x lies along y and the other way round
        debug_draw::box(fixture.registry(), center, { 1.0f, 2.0f, 3.0f }, math::Quat::fromAxisAngle(math::worldUp, math::radians(90.0f)));
        fixture.world.update(thirtyFps);
        const auto shown = fixture.shown();
        REQUIRE(shown.size() == 12);
        std::array<int, 3> along{};
        for (const auto& edge : shown)
        {
            for (const auto& end : { edge.from, edge.to })
                CHECK(near(math::abs(end - center), { 2.0f, 1.0f, 3.0f }));
            const auto length = math::abs(edge.to - edge.from);
            along[0] += near(length, { 4.0f, 0.0f, 0.0f }) ? 1 : 0;
            along[1] += near(length, { 0.0f, 2.0f, 0.0f }) ? 1 : 0;
            along[2] += near(length, { 0.0f, 0.0f, 6.0f }) ? 1 : 0;
        }
        CHECK(along == std::array{ 4, 4, 4 });
    }

    TEST_CASE("a sphere is three closed circles at its radius")
    {
        Fixture fixture;
        const math::Float3 center{ 1.0f, 2.0f, 3.0f };
        debug_draw::sphere(fixture.registry(), center, 2.0f);
        fixture.world.update(thirtyFps);
        const auto shown = fixture.shown();
        REQUIRE(shown.size() == 96);
        for (std::size_t i = 0; i < shown.size(); ++i)
        {
            CHECK(math::distance(shown[i].from, center) == doctest::Approx(2.0f));
            const auto circle = i / debug_draw::circleSegments * debug_draw::circleSegments;
            CHECK(near(shown[i].to, shown[circle + (i + 1) % debug_draw::circleSegments].from));
            // Each circle lies in the plane of two axes
            const auto normal = std::array{ math::worldUp, math::worldRight, math::worldForward }[i / debug_draw::circleSegments];
            CHECK(math::dot(shown[i].from - center, normal) == doctest::Approx(0.0f).epsilon(1e-4));
        }
    }

    TEST_CASE("an arrow's head ends at its tip and points along it")
    {
        for (const auto& tip : { math::Float3{ 0.0f, 0.0f, 8.0f }, math::Float3{ 0.3f, -0.4f, 0.0f } })
        {
            CAPTURE(tip.z);
            Fixture fixture;
            debug_draw::arrow(fixture.registry(), {}, tip);
            fixture.world.update(thirtyFps);
            const auto shown = fixture.shown();
            REQUIRE(shown.size() == 5);
            CHECK(near(shown[0].from, {}));
            CHECK(near(shown[0].to, tip));
            const auto length = math::length(tip);
            math::Float3 sum;
            for (const auto& side : shown.subspan(1))
            {
                CHECK(near(side.from, tip));
                const float back = math::dot(tip - side.to, tip / length);
                CHECK(back == doctest::Approx(std::min(length * 0.25f, 0.25f)));
                sum += side.to;
            }
            // The four sides stand around the shaft
            CHECK(math::length(math::cross(sum, tip)) < 1e-3f);
        }
    }

    TEST_CASE("an arrow of no length draws nothing")
    {
        Fixture fixture;
        debug_draw::arrow(fixture.registry(), math::worldUp, math::worldUp);
        CHECK(fixture.frame(thirtyFps).empty());
    }
}
