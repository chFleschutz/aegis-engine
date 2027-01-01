#include <doctest/doctest.h>

import std;
import aegis.math;
import aegis.render_passes;
import aegis.rhi;

namespace math = aegis::math;

namespace
{
using namespace aegis::render_graph;
using namespace aegis::render_passes;
using Segment = DebugLines::Segment;

constexpr math::Float4 red{ 1.0f, 0.0f, 0.0f, 1.0f };
constexpr math::Float4 green{ 0.0f, 1.0f, 0.0f, 0.5f };
constexpr float tolerance{ 1e-4f };

auto near(math::Float3 a, math::Float3 b) -> bool
{
    return math::nearlyEqual(a, b, tolerance);
}

auto sameColor(math::Float4 a, math::Float4 b) -> bool
{
    return a.x == b.x && a.y == b.y && a.z == b.z && a.w == b.w;
}

// How many of the three axes 'a' and 'b' differ on
auto differingAxes(math::Float3 a, math::Float3 b) -> int
{
    return (std::abs(a.x - b.x) > tolerance ? 1 : 0) + (std::abs(a.y - b.y) > tolerance ? 1 : 0) + (std::abs(a.z - b.z) > tolerance ? 1 : 0);
}

// Whether every end of 'segments' is the start or the end of another one: the segments close into loops
auto closed(std::span<const Segment> segments) -> bool
{
    for (const auto& segment : segments)
    {
        const auto joins = [&](math::Float3 point) {
            return std::ranges::count_if(segments, [&](const Segment& other) { return near(other.from, point) || near(other.to, point); }) >= 2;
        };
        if (!joins(segment.from) || !joins(segment.to))
            return false;
    }
    return true;
}

const FrameSceneSource scene; // Never bound: the graph is only planned
PipelineLibrary pipelines;    // Never asked for a pipeline: no pass creates its resources
RenderSettings settings;      // The passes only keep a reference
}

TEST_SUITE("render_passes::DebugLines")
{
    TEST_CASE("line appends one segment and clear removes them all")
    {
        DebugLines lines;
        lines.line({ 1.0f, 2.0f, 3.0f }, { 4.0f, 5.0f, 6.0f }, red);
        REQUIRE(lines.segments().size() == 1);
        CHECK(near(lines.segments()[0].from, { 1.0f, 2.0f, 3.0f }));
        CHECK(near(lines.segments()[0].to, { 4.0f, 5.0f, 6.0f }));
        CHECK(sameColor(lines.segments()[0].color, red));
        lines.clear();
        CHECK(lines.segments().empty());
    }

    TEST_CASE("box draws the twelve edges between its corners moved by the transform")
    {
        DebugLines lines;
        const math::Float3 offset{ 10.0f, -2.0f, 3.0f };
        lines.box({ -1.0f, -2.0f, -3.0f }, { 1.0f, 2.0f, 3.0f }, math::transformMatrix(offset, math::Quat::identity(), math::Float3{ 1.0f }), green);

        REQUIRE(lines.segments().size() == 12);
        for (const auto& segment : lines.segments())
        {
            // Every end is a corner of the moved box, and every edge runs along one axis
            for (const auto point : { segment.from - offset, segment.to - offset })
            {
                CHECK(std::abs(std::abs(point.x) - 1.0f) < tolerance);
                CHECK(std::abs(std::abs(point.y) - 2.0f) < tolerance);
                CHECK(std::abs(std::abs(point.z) - 3.0f) < tolerance);
            }
            CHECK(differingAxes(segment.from, segment.to) == 1);
            CHECK(sameColor(segment.color, green));
        }
        // No edge twice
        for (std::size_t i = 0; i < lines.segments().size(); ++i)
        {
            for (std::size_t j = i + 1; j < lines.segments().size(); ++j)
            {
                const auto& a = lines.segments()[i];
                const auto& b = lines.segments()[j];
                CHECK_FALSE(((near(a.from, b.from) && near(a.to, b.to)) || (near(a.from, b.to) && near(a.to, b.from))));
            }
        }
    }

    TEST_CASE("sphere draws three closed great circles on its radius")
    {
        DebugLines lines;
        const math::Float3 location{ 0.0f, 5.0f, 0.0f };
        const math::Float3 center{ 1.0f, 0.0f, 0.0f };
        lines.sphere(center, 2.0f, math::transformMatrix(location, math::Quat::identity(), math::Float3{ 1.0f }), red);

        REQUIRE(lines.segments().size() == 3 * debugCircleSegments);
        for (const auto& segment : lines.segments())
        {
            CHECK(math::distance(segment.from, location + center) == doctest::Approx(2.0f).epsilon(1e-4));
            CHECK(math::distance(segment.to, location + center) == doctest::Approx(2.0f).epsilon(1e-4));
        }
        // Each circle lies in one of the axis planes through the center
        for (std::uint32_t circle = 0; circle < 3; ++circle)
        {
            const auto segments = lines.segments().subspan(circle * debugCircleSegments, debugCircleSegments);
            CHECK(closed(segments));
            const auto flatAxis = [&](std::size_t axis) {
                return std::ranges::all_of(segments, [&](const Segment& s) { return std::abs(s.from[axis] - (location + center)[axis]) < tolerance; });
            };
            CHECK((flatAxis(0) || flatAxis(1) || flatAxis(2)));
        }
    }

    TEST_CASE("cone draws its rim and four edges from the apex to it")
    {
        DebugLines lines;
        const math::Float3 apex{ 1.0f, 2.0f, 3.0f };
        const math::Float3 axis{ 0.0f, 0.0f, -4.0f }; // Any length
        const float length = 2.0f;
        const float angle = math::radians(30.0f);
        lines.cone(apex, axis, length, angle, red);

        REQUIRE(lines.segments().size() == debugCircleSegments + 4);
        const auto rimCenter = apex + math::Float3{ 0.0f, 0.0f, -length };
        const float rimRadius = length * std::tan(angle);
        const auto rim = lines.segments().first(debugCircleSegments);
        CHECK(closed(rim));
        for (const auto& segment : rim)
        {
            CHECK(math::distance(segment.from, rimCenter) == doctest::Approx(rimRadius).epsilon(1e-4));
            CHECK(segment.from.z == doctest::Approx(rimCenter.z));
        }
        for (const auto& edge : lines.segments().subspan(debugCircleSegments))
        {
            CHECK(near(edge.from, apex));
            CHECK(math::distance(edge.to, rimCenter) == doctest::Approx(rimRadius).epsilon(1e-4));
            CHECK(math::distance(edge.to, apex) == doctest::Approx(length / std::cos(angle)).epsilon(1e-4));
        }
        // The edges a quarter turn apart: two pairs of opposite rim points
        const auto edges = lines.segments().subspan(debugCircleSegments);
        CHECK(near(edges[0].to + edges[2].to, rimCenter * 2.0f));
        CHECK(near(edges[1].to + edges[3].to, rimCenter * 2.0f));
        CHECK(std::abs(math::dot(edges[0].to - rimCenter, edges[1].to - rimCenter)) < tolerance);
    }

    TEST_CASE("frustum draws the twelve edges of the clip-space box unprojected")
    {
        const auto view = math::viewMatrix(math::Float3{ 1.0f, -4.0f, 2.0f }, math::Float3{ 0.0f, 1.0f, 0.0f });
        const auto projection = math::perspective(math::radians(60.0f), 16.0f / 9.0f, 0.5f, 20.0f);
        const auto viewProjection = projection * view;
        DebugLines lines;
        lines.frustum(math::inverse(viewProjection), red);

        REQUIRE(lines.segments().size() == 12);
        std::uint32_t farEnds{ 0 };
        for (const auto& segment : lines.segments())
        {
            // Each end projects back onto a corner of the clip-space box
            for (const auto point : { segment.from, segment.to })
            {
                const auto clip = viewProjection * math::Float4{ point, 1.0f };
                const auto ndc = clip.xyz() / clip.w;
                CHECK(std::abs(ndc.x) == doctest::Approx(1.0f).epsilon(1e-3));
                CHECK(std::abs(ndc.y) == doctest::Approx(1.0f).epsilon(1e-3));
                const bool atFar = std::abs(ndc.z - math::farDepth) < 1e-3f;
                CHECK((atFar || std::abs(ndc.z - math::nearDepth) < 1e-3f));
                farEnds += atFar ? 1 : 0;
            }
        }
        CHECK(farEnds == 12); // Four far edges (8 ends) and the four edges from near to far (4 ends)
    }

    TEST_CASE("grid draws world-aligned lines on its plane and colors every majorEvery-th")
    {
        const math::Float4 major{ 1.0f, 1.0f, 1.0f, 1.0f };
        SUBCASE("centered on the origin")
        {
            DebugLines lines;
            lines.grid({ 0.0f, 0.0f, 0.0f }, 2.0f, 1.0f, red, 2, major);
            // Lines at -2 to 2 on X and on Y
            REQUIRE(lines.segments().size() == 10);
            std::uint32_t majors{ 0 };
            for (const auto& segment : lines.segments())
            {
                CHECK(segment.from.z == 0.0f);
                CHECK(segment.to.z == 0.0f);
                CHECK(differingAxes(segment.from, segment.to) == 1);
                CHECK(math::distance(segment.from, segment.to) == doctest::Approx(4.0f));
                majors += sameColor(segment.color, major) ? 1 : 0;
            }
            CHECK(majors == 6); // At -2, 0 and 2, each way
        }
        SUBCASE("off the origin the lines stay on the multiples of the spacing")
        {
            DebugLines lines;
            lines.grid({ 0.5f, 0.0f, 1.0f }, 2.0f, 1.0f, red);
            // X from -1.5 to 2.5: lines at -1 to 2; Y from -2 to 2: lines at -2 to 2
            REQUIRE(lines.segments().size() == 4 + 5);
            for (std::uint32_t i = 0; i < 4; ++i)
            {
                const auto& segment = lines.segments()[i];
                CHECK(segment.from.x == doctest::Approx(-1.0f + static_cast<float>(i)));
                CHECK(segment.from.y == doctest::Approx(-2.0f));
                CHECK(segment.to.y == doctest::Approx(2.0f));
                CHECK(segment.from.z == 1.0f);
            }
            CHECK(std::ranges::none_of(lines.segments(), [&](const Segment& s) { return sameColor(s.color, major); }));
        }
        SUBCASE("a spacing of zero draws nothing")
        {
            DebugLines lines;
            lines.grid({}, 2.0f, 0.0f, red);
            CHECK(lines.segments().empty());
        }
    }
}

TEST_SUITE("render_passes::DebugLinePass")
{
    TEST_CASE("the ground grid and then the debug lines draw onto a main view's Final after its scene passes and before the output passes")
    {
        for (const bool gpuDriven : { false, true })
        {
            CAPTURE(gpuDriven);
            const GroundGrid grid;
            const DebugLines lines;
            GraphBuilder builder;
            addDefaultPasses(builder,
                { .scene = scene, .pipelines = pipelines, .settings = settings, .gpuDriven = gpuDriven, .targetFormat = aegis::rhi::Format::BGRA8_SRGB, .ui = true },
                [&](GraphBuilder& graph, const DefaultPassesDesc& desc, const ViewContext& view) {
                    addScenePasses(graph, desc, view);
                    graph.add<GroundGridPass>(grid, desc, view);
                    graph.add<DebugLinePass>(lines, desc, view);
                });

            const auto plan = builder.plan();
            REQUIRE_MESSAGE(plan.has_value(), plan.error().message);
            std::vector<std::string_view> names;
            for (const auto pass : plan->order)
                names.push_back(builder.declarations().passName(pass));
            const auto position = [&names](std::string_view name) { return std::ranges::find(names, name) - names.begin(); };
            REQUIRE(position("Main/Debug Lines") < std::ssize(names));
            CHECK(position("Main/Post Processing") < position("Main/Ground Grid"));
            CHECK(position("Main/Ground Grid") < position("Main/Debug Lines"));
            CHECK(position("Main/Debug Lines") < position("UI"));
            CHECK(builder.declarations().find("Main/DebugLineSegments").has_value());
        }
    }
}
