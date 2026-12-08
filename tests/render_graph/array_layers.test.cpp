#include <doctest/doctest.h>

import std;
import aegis.render_graph;
import aegis.rhi;

namespace
{
using namespace aegis::render_graph;
using aegis::rhi::Extent2D;
using aegis::rhi::Format;
using detail::compilePlan;
using detail::describePlan;

constexpr TextureDesc cascades{ .format = Format::D32_SFLOAT, .extent = { 2048, 2048 }, .arrayLayers = 3 };

// The message of a plan that must have failed with InvalidGraph.
auto messageOf(const std::expected<GraphPlan, Error>& plan) -> std::string
{
    REQUIRE_FALSE(plan.has_value());
    CHECK(plan.error().code == ErrorCode::InvalidGraph);
    return plan.error().message;
}
}

TEST_SUITE("render_graph array layers")
{
    TEST_CASE("an access names one layer, and prints it")
    {
        const auto layer = access::depthAttachment.onLayer(2);

        CHECK(layer.usage == Usage::DepthAttachment);
        CHECK(layer.layer == 2u);
        CHECK(layer != access::depthAttachment);
        CHECK(detail::usageName(layer) == "DepthAttachment(layer 2)");
        CHECK(detail::usageName(access::colorAttachment.onLayer(0)) == "ColorAttachment(layer 0)");
        CHECK_FALSE(access::depthAttachment.layer.has_value());
    }

    TEST_CASE("passes writing one layer each run in order with a barrier between them, and a pass reads the whole array")
    {
        ResourceDeclarations declarations;
        declarations.beginPass("Cascade1");
        declarations.addReference("Cascades", access::depthAttachment.onLayer(1));
        declarations.beginPass("Cascade0");
        declarations.addTexture("Cascades", access::depthAttachment.onLayer(0), cascades);
        declarations.beginPass("Cascade2");
        declarations.addReference("Cascades", access::depthAttachment.onLayer(2));
        declarations.beginPass("Lighting");
        declarations.addReference("Cascades", access::sampledFragment);

        const auto plan = compilePlan(declarations);
        REQUIRE(plan.has_value());
        // The creator first, wherever it is declared; then the writers and the reader in declaration order.
        CHECK(plan->order == std::vector<std::uint32_t>{ 1, 0, 2, 3 });
        // State is the whole image's: each layer's write waits for the one before, and the read for the last.
        CHECK(describePlan(declarations, *plan) ==
              "1. Cascade0\n"
              "    create Cascades DepthAttachment(layer 0)\n"
              "    barrier Cascades: undefined -> DepthAttachment(layer 0)\n"
              "2. Cascade1\n"
              "    use    Cascades DepthAttachment(layer 1)\n"
              "    barrier Cascades: DepthAttachment(layer 0) -> DepthAttachment(layer 1)\n"
              "3. Cascade2\n"
              "    use    Cascades DepthAttachment(layer 2)\n"
              "    barrier Cascades: DepthAttachment(layer 1) -> DepthAttachment(layer 2)\n"
              "4. Lighting\n"
              "    use    Cascades Sampled(Fragment)\n"
              "    barrier Cascades: DepthAttachment(layer 2) -> Sampled(Fragment)\n"
              "resources\n"
              "    Cascades: texture D32_SFLOAT, 3 layers\n");
    }

    TEST_CASE("a pass writing two layers of one texture writes the whole image")
    {
        ResourceDeclarations declarations;
        declarations.beginPass("Faces");
        declarations.addTexture("Faces", access::colorAttachment.onLayer(0), { .format = Format::RGBA8_UNORM, .arrayLayers = 2 });
        declarations.addReference("Faces", access::colorAttachment.onLayer(1));

        const auto plan = compilePlan(declarations);
        REQUIRE(plan.has_value());
        REQUIRE(plan->transitions[0].size() == 1);
        CHECK(plan->transitions[0][0].to == access::colorAttachment);
    }

    TEST_CASE("rejects a layer of an imported texture, naming the pass")
    {
        ResourceDeclarations declarations;
        declarations.beginPass("Import");
        declarations.importTexture("Shadows", access::depthAttachment.onLayer(1),
            { .format = Format::D32_SFLOAT, .after = access::sampledFragment });

        const auto message = messageOf(compilePlan(declarations));
        CHECK(message.contains("'Import'"));
        CHECK(message.contains("'Shadows'"));
    }

    TEST_CASE("rejects a layer in a state a texture is left or imported in")
    {
        {
            ResourceDeclarations declarations;
            declarations.beginPass("Leave");
            declarations.addTexture("Cascades", access::depthAttachment, cascades, access::depthAttachment.onLayer(0));
            CHECK(messageOf(compilePlan(declarations)).contains("'Cascades'"));
        }
        {
            ResourceDeclarations declarations;
            declarations.beginPass("Import");
            declarations.importTexture("Shadows", access::sampledFragment,
                { .format = Format::D32_SFLOAT, .before = access::depthAttachment.onLayer(0), .after = access::sampledFragment });
            CHECK(messageOf(compilePlan(declarations)).contains("'Shadows'"));
        }
    }
}

TEST_SUITE("render_graph::recreatedBy")
{
    using detail::OutputResize;
    using detail::recreatedBy;
    using detail::ScopeResize;
    using detail::TextureResize;

    // Unscoped: a texture that follows the output, one of a fixed size and an array of a fixed size. A scope with an
    // extent of its own and one without, each with a texture that follows it.
    struct Graph
    {
        ResourceDeclarations declarations;
        std::vector<std::optional<Extent2D>> scopeExtents;

        Graph()
        {
            declarations.beginPass("Unscoped");
            declarations.addTexture("Output", access::colorAttachment, { .format = Format::RGBA8_UNORM });
            declarations.addTexture("Fixed", access::colorAttachment, { .format = Format::RGBA8_UNORM, .extent = { 64, 64 } });
            declarations.addTexture("Cascades", access::depthAttachment.onLayer(0), cascades);
            declarations.beginScope("Shadow", Extent2D{ 1024, 1024 });
            declarations.beginPass("Depth");
            declarations.addTexture("Depth", access::depthAttachment, { .format = Format::D32_SFLOAT });
            declarations.endScope();
            declarations.beginScope("View");
            declarations.beginPass("Scene");
            declarations.addTexture("Color", access::colorAttachment, { .format = Format::RGBA8_UNORM });
            declarations.endScope();
            for (const auto& scope : declarations.scopes())
                scopeExtents.push_back(scope.extent);
        }

        [[nodiscard]] auto entry(std::string_view name) const -> std::uint32_t { return declarations.find(name)->index; }
        [[nodiscard]] auto entries(std::initializer_list<std::string_view> names) const -> std::vector<std::uint32_t>
        {
            return std::ranges::to<std::vector>(names | std::views::transform([&](std::string_view name) { return entry(name); }));
        }
    };

    TEST_CASE("a texture resize recreates that texture alone")
    {
        const Graph graph;

        CHECK(recreatedBy(graph.declarations, TextureResize{ graph.entry("Cascades") }, graph.scopeExtents, {}) == graph.entries({ "Cascades" }));
        CHECK(recreatedBy(graph.declarations, TextureResize{ graph.entry("Output") }, graph.scopeExtents, {}) == graph.entries({ "Output" }));
    }

    TEST_CASE("an output resize recreates the textures that follow the output, and a scope resize those of the scope")
    {
        const Graph graph;
        const auto shadow = *graph.declarations.findScope("Shadow");

        CHECK(recreatedBy(graph.declarations, OutputResize{}, graph.scopeExtents, {}) == graph.entries({ "Output", "View/Color" }));
        CHECK(recreatedBy(graph.declarations, ScopeResize{ shadow }, graph.scopeExtents, {}) == graph.entries({ "Shadow/Depth" }));
    }

    TEST_CASE("a texture a texture resize sized keeps its extent through output and scope resizes")
    {
        const Graph graph;
        const auto resized = graph.entries({ "Output", "Shadow/Depth" });
        const auto shadow = *graph.declarations.findScope("Shadow");

        CHECK(recreatedBy(graph.declarations, OutputResize{}, graph.scopeExtents, resized) == graph.entries({ "View/Color" }));
        CHECK(recreatedBy(graph.declarations, ScopeResize{ shadow }, graph.scopeExtents, resized).empty());
        CHECK(recreatedBy(graph.declarations, TextureResize{ graph.entry("Output") }, graph.scopeExtents, resized) == graph.entries({ "Output" }));
    }
}
