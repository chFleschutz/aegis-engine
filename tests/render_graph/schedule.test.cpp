#include <doctest/doctest.h>

import std;
import aegis.render_graph;

namespace
{
using aegis::render_graph::Access;
using aegis::render_graph::Lifetime;
using aegis::render_graph::Usage;
namespace access = aegis::render_graph::access;
using namespace aegis::render_graph::detail;

auto created() -> EntryDecl
{
    return {};
}

auto referenceTo(std::uint32_t entry) -> EntryDecl
{
    return EntryDecl{ .referenceTo = entry };
}
}

TEST_SUITE("render_graph::sortPasses")
{
    TEST_CASE("a pass reading a resource runs after the pass creating it, whatever the add order")
    {
        // Pass 0 reads entry 1 (a reference to entry 0), which pass 1 creates.
        const std::vector entries{ created(), referenceTo(0) };
        const std::vector<PassDecl> passes{ { .reads = { 1 } }, { .writes = { 0 } } };

        const auto order = sortPasses(passes, entries);
        REQUIRE(order.has_value());
        CHECK(*order == std::vector<std::uint32_t>{ 1, 0 });
    }

    TEST_CASE("writers through references chain in add order, and later readers follow the last one")
    {
        // 0 creates the resource; 1 and 2 write it through references; 3 reads it.
        const std::vector entries{ created(), referenceTo(0), referenceTo(0), referenceTo(0) };
        const std::vector<PassDecl> passes{
            { .writes = { 0 } }, // Creator
            { .writes = { 1 } },
            { .writes = { 2 } },
            { .reads = { 3 } },
        };

        const auto order = sortPasses(passes, entries);
        REQUIRE(order.has_value());
        CHECK(*order == std::vector<std::uint32_t>{ 0, 1, 2, 3 });
    }

    TEST_CASE("writers declared out of creation order still run after the creator")
    {
        const std::vector entries{ created(), referenceTo(0) };
        const std::vector<PassDecl> passes{ { .writes = { 1 } }, { .writes = { 0 } } };

        const auto order = sortPasses(passes, entries);
        REQUIRE(order.has_value());
        CHECK(*order == std::vector<std::uint32_t>{ 1, 0 });
    }

    TEST_CASE("independent passes keep their add order")
    {
        const std::vector entries{ created(), created(), created() };
        const std::vector<PassDecl> passes{ { .writes = { 0 } }, { .writes = { 1 } }, { .writes = { 2 } } };

        const auto order = sortPasses(passes, entries);
        REQUIRE(order.has_value());
        CHECK(*order == std::vector<std::uint32_t>{ 0, 1, 2 });
    }

    TEST_CASE("a reader declared before a writer runs before it")
    {
        // A (0) creates X, B (1) reads it, C (2) writes it in place.
        const std::vector entries{ created(), referenceTo(0), referenceTo(0) };
        const std::vector<PassDecl> passes{ { .writes = { 0 } }, { .reads = { 1 } }, { .writes = { 2 } } };

        const auto order = sortPasses(passes, entries);
        REQUIRE(order.has_value());
        CHECK(*order == std::vector<std::uint32_t>{ 0, 1, 2 });
    }

    TEST_CASE("a pass reading and writing a resource follows earlier readers and writers")
    {
        // 0 creates X; 1 reads it; 2 reads and writes it; 3 reads the result.
        const std::vector entries{ created(), referenceTo(0), referenceTo(0), referenceTo(0) };
        const std::vector<PassDecl> passes{
            { .reads = { 3 } },
            { .writes = { 0 } },
            { .reads = { 1 }, .writes = { 2 } },
            { .reads = { 3 } },
        };

        const auto order = sortPasses(passes, entries);
        REQUIRE(order.has_value());
        CHECK(*order == std::vector<std::uint32_t>{ 1, 0, 2, 3 });
    }

    TEST_CASE("reports a dependency cycle")
    {
        // Pass 0 creates entry 0 and reads entry 3 (pass 1's); pass 1 the other way round.
        const std::vector entries{ created(), referenceTo(0), created(), referenceTo(2) };
        const std::vector<PassDecl> passes{
            { .reads = { 3 }, .writes = { 0 } },
            { .reads = { 1 }, .writes = { 2 } },
        };
        CHECK(!sortPasses(passes, entries).has_value());
    }
}

TEST_SUITE("render_graph::planTransitions")
{
    const std::vector<PlannedResource> kinds{ { .kind = ResourceKind::Image }, { .kind = ResourceKind::Buffer } };
    constexpr std::uint32_t image{ 0 };
    constexpr std::uint32_t buffer{ 1 };

    TEST_CASE("an image's first use each frame transitions from undefined")
    {
        const std::vector<std::vector<PassAccess>> passes{ { { image, access::colorAttachment } } };
        const auto transitions = planTransitions(passes, kinds);
        REQUIRE(transitions[0].size() == 1);
        CHECK(transitions[0][0] == Transition{ image, std::nullopt, access::colorAttachment });
    }

    TEST_CASE("a read after a write gets a barrier")
    {
        const std::vector<std::vector<PassAccess>> passes{
            { { image, access::storageWriteCompute } },
            { { image, access::sampledFragment } },
        };
        const auto transitions = planTransitions(passes, kinds);
        REQUIRE(transitions[1].size() == 1);
        CHECK(transitions[1][0] == Transition{ image, access::storageWriteCompute, access::sampledFragment });
    }

    TEST_CASE("a read in the same state as the one before needs no barrier")
    {
        const std::vector<std::vector<PassAccess>> passes{
            { { image, access::colorAttachment } },
            { { image, access::sampledFragment } },
            { { image, access::sampledFragment } },
        };
        const auto transitions = planTransitions(passes, kinds);
        CHECK(transitions[2].empty());
    }

    TEST_CASE("a read by another stage needs a barrier, also in the same layout")
    {
        // The barrier before the fragment read made the write visible to fragment shaders only.
        const std::vector<std::vector<PassAccess>> passes{
            { { image, access::depthAttachment } },
            { { image, access::depthRead } },
            { { image, access::sampledCompute } },
            { { image, access::sampledFragment } },
        };
        const auto transitions = planTransitions(passes, kinds);
        CHECK(transitions[2] == std::vector<Transition>{ { image, access::depthRead, access::sampledCompute } });
        CHECK(transitions[3] == std::vector<Transition>{ { image, access::sampledCompute, access::sampledFragment } });
    }

    TEST_CASE("a read in another layout needs a barrier")
    {
        const std::vector<std::vector<PassAccess>> passes{
            { { image, access::colorAttachment } },
            { { image, access::sampledFragment } },
            { { image, access::sampledCompute } },
            { { image, access::storageReadCompute } }, // General layout
        };
        const auto transitions = planTransitions(passes, kinds);
        REQUIRE(transitions[3].size() == 1);
        CHECK(transitions[3][0] == Transition{ image, access::sampledCompute, access::storageReadCompute });
    }

    TEST_CASE("a read in a state an earlier barrier since the write made visible needs no barrier")
    {
        // The barrier before the first fragment read made the write visible to fragment shaders.
        const std::vector<std::vector<PassAccess>> passes{
            { { image, access::colorAttachment } },
            { { image, access::sampledFragment } },
            { { image, access::sampledCompute } },
            { { image, access::sampledFragment } },
        };
        const auto transitions = planTransitions(passes, kinds);
        CHECK(transitions[2] == std::vector<Transition>{ { image, access::sampledFragment, access::sampledCompute } });
        CHECK(transitions[3].empty());
    }

    TEST_CASE("a barrier after a read that skipped its own also waits for the reads since the last barrier")
    {
        // The write follows a fragment read, but the compute read before it was not followed by a barrier.
        const std::vector<std::vector<PassAccess>> passes{
            { { image, access::colorAttachment } },
            { { image, access::sampledFragment } },
            { { image, access::sampledCompute } },
            { { image, access::sampledFragment } },
            { { image, access::colorAttachment } },
        };
        const auto transitions = planTransitions(passes, kinds);
        CHECK(transitions[3].empty());
        CHECK(transitions[4] == std::vector<Transition>{ { .resource = image, .from = access::sampledFragment, .to = access::colorAttachment, .alsoAfter = { access::sampledCompute } } });
    }

    TEST_CASE("a write makes earlier reads' states visible no longer")
    {
        // A buffer, which has no layout to change.
        const std::vector<std::vector<PassAccess>> passes{
            { { buffer, access::storageWriteCompute } },
            { { buffer, access::indirectRead } },
            { { buffer, access::storageWriteCompute } },
            { { buffer, access::shaderRead } },
            { { buffer, access::indirectRead } },
        };
        const auto transitions = planTransitions(passes, kinds);
        CHECK(transitions[4] == std::vector<Transition>{ { buffer, access::shaderRead, access::indirectRead } });
    }

    TEST_CASE("a layout change makes earlier reads' states visible no longer")
    {
        // The transitions to the general layout and back write the image, visible to the compute read alone.
        const std::vector<std::vector<PassAccess>> passes{
            { { image, access::colorAttachment } },
            { { image, access::sampledFragment } },
            { { image, access::storageReadCompute } },
            { { image, access::sampledCompute } },
            { { image, access::sampledFragment } },
        };
        const auto transitions = planTransitions(passes, kinds);
        CHECK(transitions[3] == std::vector<Transition>{ { image, access::storageReadCompute, access::sampledCompute } });
        CHECK(transitions[4] == std::vector<Transition>{ { image, access::sampledCompute, access::sampledFragment } });
    }

    TEST_CASE("a buffer's first read needs no barrier when the previous frame made its state visible")
    {
        // The previous frame's write was made visible to indirect reads; the write then waits for both frames' reads.
        const std::vector<std::vector<PassAccess>> passes{
            { { buffer, access::indirectRead } },
            { { buffer, access::storageWriteCompute } },
            { { buffer, access::indirectRead } },
            { { buffer, access::shaderRead } },
        };
        const auto transitions = planTransitions(passes, kinds);
        CHECK(transitions[0].empty());
        CHECK(transitions[1] == std::vector<Transition>{ { .resource = buffer, .from = access::indirectRead, .to = access::storageWriteCompute, .alsoAfter = { access::shaderRead } } });
        CHECK(transitions[2] == std::vector<Transition>{ { buffer, access::storageWriteCompute, access::indirectRead } });
        CHECK(transitions[3] == std::vector<Transition>{ { buffer, access::indirectRead, access::shaderRead } });
    }

    TEST_CASE("a buffer only read, in several ways, needs no barrier")
    {
        // Nothing on the GPU writes it: the host's writes are visible to every read.
        const std::vector<std::vector<PassAccess>> passes{
            { { buffer, access::hostWrite } },
            { { buffer, access::shaderRead } },
            { { buffer, access::indirectRead } },
        };
        const auto transitions = planTransitions(passes, kinds);
        CHECK(transitions[1].empty());
        CHECK(transitions[2].empty());
    }

    TEST_CASE("a persistent texture's first barrier also waits for the previous frame's reads that skipped theirs")
    {
        const std::vector<PlannedResource> resources{ { .kind = ResourceKind::Image, .lifetime = Lifetime::Persistent } };
        const std::vector<std::vector<PassAccess>> passes{
            { { 0, access::storageWriteCompute } },
            { { 0, access::sampledCompute } },
            { { 0, access::sampledFragment } },
            { { 0, access::sampledCompute } },
        };
        const auto transitions = planTransitions(passes, resources);
        CHECK(transitions[0] == std::vector<Transition>{ { .resource = 0, .from = access::sampledCompute, .to = access::storageWriteCompute, .crossFrame = true, .alsoAfter = { access::sampledFragment } } });
        CHECK(transitions[3].empty());
    }

    TEST_CASE("the first barrier of a history pair's image also waits for the other image's reads that skipped theirs")
    {
        const std::vector<PlannedResource> resources{ { .kind = ResourceKind::Image, .lifetime = Lifetime::History } };
        const std::vector<std::vector<PassAccess>> passes{
            { { 0, access::sampledCompute, true }, { 0, access::colorAttachment } },
            { { 0, access::sampledFragment } },
            { { 0, access::sampledCompute } },
            { { 0, access::sampledFragment } },
        };
        const auto transitions = planTransitions(passes, resources);
        REQUIRE(transitions[0].size() == 2);
        CHECK(transitions[0][0] == Transition{ .resource = 0, .from = access::sampledFragment, .to = access::sampledCompute, .previous = true, .crossFrame = true, .alsoAfter = { access::sampledCompute } });
        CHECK(transitions[0][1] == Transition{ .resource = 0, .from = access::sampledCompute, .to = access::colorAttachment, .crossFrame = true });
        CHECK(transitions[3].empty());
    }

    TEST_CASE("an imported resource's first read needs no barrier in the state it is imported in")
    {
        const std::vector<PlannedResource> resources{ { .kind = ResourceKind::Image, .imported = true, .before = access::sampledFragment } };
        const std::vector<std::vector<PassAccess>> passes{
            { { 0, access::sampledFragment } },
            { { 0, access::sampledCompute } },
            { { 0, access::sampledFragment } },
            { { 0, access::colorAttachment } },
        };
        const auto transitions = planTransitions(passes, resources);
        CHECK(transitions[0].empty());
        CHECK(transitions[1] == std::vector<Transition>{ { 0, access::sampledFragment, access::sampledCompute } });
        CHECK(transitions[2].empty());
        CHECK(transitions[3] == std::vector<Transition>{ { .resource = 0, .from = access::sampledFragment, .to = access::colorAttachment, .alsoAfter = { access::sampledCompute } } });
    }

    TEST_CASE("a buffer's first use syncs with its last use of the previous frame")
    {
        const std::vector<std::vector<PassAccess>> passes{
            { { buffer, access::transferDst } },
            { { buffer, access::storageWriteCompute } },
            { { buffer, access::indirectRead } },
        };
        const auto transitions = planTransitions(passes, kinds);
        REQUIRE(transitions[0].size() == 1);
        CHECK(transitions[0][0] == Transition{ .resource = buffer, .from = access::indirectRead, .to = access::transferDst, .crossFrame = true });
        CHECK(transitions[1][0] == Transition{ buffer, access::transferDst, access::storageWriteCompute });
        CHECK(transitions[2][0] == Transition{ buffer, access::storageWriteCompute, access::indirectRead });
    }

    TEST_CASE("a buffer only ever read in one way needs no barrier")
    {
        const std::vector<std::vector<PassAccess>> passes{
            { { buffer, access::shaderRead } },
            { { buffer, access::shaderRead } },
        };
        const auto transitions = planTransitions(passes, kinds);
        CHECK(transitions[0].empty());
        CHECK(transitions[1].empty());
    }

    TEST_CASE("host writes are not GPU accesses")
    {
        const std::vector<std::vector<PassAccess>> passes{
            { { buffer, access::hostWrite } },
            { { buffer, access::shaderRead } },
        };
        const auto transitions = planTransitions(passes, kinds);
        CHECK(transitions[0].empty());
        CHECK(transitions[1].empty());
    }

    TEST_CASE("host reads are not GPU accesses: the next frame's first use syncs with the last GPU access")
    {
        const std::vector<std::vector<PassAccess>> passes{
            { { buffer, access::storageWriteCompute }, { buffer, access::hostRead } },
        };
        const auto transitions = planTransitions(passes, kinds);
        CHECK(transitions[0] == std::vector<Transition>{ { .resource = buffer, .from = access::storageWriteCompute, .to = access::storageWriteCompute, .crossFrame = true } });
    }

    TEST_CASE("a persistent texture's first use syncs with its last use of the previous frame")
    {
        const std::vector<PlannedResource> resources{ { .kind = ResourceKind::Image, .lifetime = Lifetime::Persistent } };
        const std::vector<std::vector<PassAccess>> passes{
            { { 0, access::sampledFragment } },
            { { 0, access::storageWriteCompute } },
        };
        const auto transitions = planTransitions(passes, resources);
        REQUIRE(transitions[0].size() == 1);
        CHECK(transitions[0][0] == Transition{ .resource = 0, .from = access::storageWriteCompute, .to = access::sampledFragment, .crossFrame = true });
        CHECK(transitions[1] == std::vector<Transition>{ { 0, access::sampledFragment, access::storageWriteCompute } });
    }

    TEST_CASE("a persistent texture only ever read still gets its first barrier, for the frame it is fresh in")
    {
        const std::vector<PlannedResource> resources{ { .kind = ResourceKind::Image, .lifetime = Lifetime::Persistent } };
        const std::vector<std::vector<PassAccess>> passes{ { { 0, access::sampledFragment } } };
        const auto transitions = planTransitions(passes, resources);
        CHECK(transitions[0] == std::vector<Transition>{ { .resource = 0, .from = access::sampledFragment, .to = access::sampledFragment, .crossFrame = true } });
    }

    TEST_CASE("the images of a history pair each sync with the other's last use")
    {
        const std::vector<PlannedResource> resources{ { .kind = ResourceKind::Image, .lifetime = Lifetime::History } };
        // One pass reads the previous frame's image and writes the current one; a second reads the current.
        const std::vector<std::vector<PassAccess>> passes{
            { { 0, access::sampledCompute, true }, { 0, access::storageWriteCompute } },
            { { 0, access::sampledFragment } },
        };
        const auto transitions = planTransitions(passes, resources);
        REQUIRE(transitions[0].size() == 2);
        // The previous frame's image was the current one a frame ago, last sampled by the second pass.
        CHECK(transitions[0][0] == Transition{ .resource = 0, .from = access::sampledFragment, .to = access::sampledCompute, .previous = true, .crossFrame = true });
        // The current image was the previous frame's a frame ago, last sampled by the first pass.
        CHECK(transitions[0][1] == Transition{ .resource = 0, .from = access::sampledCompute, .to = access::storageWriteCompute, .crossFrame = true });
        CHECK(transitions[1] == std::vector<Transition>{ { 0, access::storageWriteCompute, access::sampledFragment } });
    }

    TEST_CASE("a history pair nobody reads the previous frame of starts each frame undefined")
    {
        const std::vector<PlannedResource> resources{ { .kind = ResourceKind::Image, .lifetime = Lifetime::History } };
        const std::vector<std::vector<PassAccess>> passes{ { { 0, access::colorAttachment } } };
        const auto transitions = planTransitions(passes, resources);
        CHECK(transitions[0] == std::vector<Transition>{ { 0, std::nullopt, access::colorAttachment } });
    }

    TEST_CASE("an imported image's first use follows the state it is imported in")
    {
        const std::vector<PlannedResource> resources{
            { .kind = ResourceKind::Image, .imported = true, .before = access::colorAttachment, .after = access::colorAttachment },
            { .kind = ResourceKind::Image, .imported = true, .after = access::transferSrc },
            { .kind = ResourceKind::Image, .imported = true, .before = access::sampledFragment, .after = access::sampledFragment },
        };
        const std::vector<std::vector<PassAccess>> passes{
            { { 0, access::transferDst }, { 1, access::transferDst }, { 2, access::sampledCompute } },
        };
        const auto transitions = planTransitions(passes, resources);
        CHECK(transitions[0] == std::vector<Transition>{
                                    { 0, access::colorAttachment, access::transferDst },
                                    { 1, std::nullopt, access::transferDst },               // No state: its contents are discarded
                                    { 2, access::sampledFragment, access::sampledCompute }, // Ready for another stage
                                });
    }

    TEST_CASE("an imported buffer syncs with the access before the frame, if it has one")
    {
        const std::vector<PlannedResource> resources{
            { .kind = ResourceKind::Buffer, .imported = true, .before = access::transferDst },
            { .kind = ResourceKind::Buffer, .imported = true },
        };
        const std::vector<std::vector<PassAccess>> passes{ { { 0, access::shaderRead }, { 1, access::storageWriteCompute } } };
        const auto transitions = planTransitions(passes, resources);
        CHECK(transitions[0] == std::vector<Transition>{ { 0, access::transferDst, access::shaderRead } });
    }

    TEST_CASE("the barrier after a pass that leaves a texture in another access starts from that access")
    {
        const std::vector<std::vector<PassAccess>> passes{
            { { .resource = image, .access = access::storageWriteCompute, .leftAs = access::sampledCompute } },
            { { image, access::storageReadCompute } },
        };
        const auto transitions = planTransitions(passes, kinds);
        // The pass's own barrier still goes to the access it declared.
        CHECK(transitions[0] == std::vector<Transition>{ { image, std::nullopt, access::storageWriteCompute } });
        CHECK(transitions[1] == std::vector<Transition>{ { image, access::sampledCompute, access::storageReadCompute } });
    }

    TEST_CASE("a read in the access a pass leaves a texture in needs no barrier, a read by another stage does")
    {
        const std::vector<std::vector<PassAccess>> passes{
            { { .resource = image, .access = access::storageWriteCompute, .leftAs = access::sampledCompute } },
            { { image, access::sampledCompute } },
            { { image, access::sampledFragment } },
        };
        const auto transitions = planTransitions(passes, kinds);
        CHECK(transitions[1].empty());
        CHECK(transitions[2] == std::vector<Transition>{ { image, access::sampledCompute, access::sampledFragment } });
    }

    TEST_CASE("a persistent texture's first barrier starts from the access the frame's last pass left it in")
    {
        const std::vector<PlannedResource> resources{ { .kind = ResourceKind::Image, .lifetime = Lifetime::Persistent } };
        const std::vector<std::vector<PassAccess>> passes{
            { { 0, access::sampledFragment } },
            { { .resource = 0, .access = access::storageWriteCompute, .leftAs = access::sampledCompute } },
        };
        const auto transitions = planTransitions(passes, resources);
        CHECK(transitions[0] == std::vector<Transition>{ { .resource = 0, .from = access::sampledCompute, .to = access::sampledFragment, .crossFrame = true } });
    }
}

TEST_SUITE("render_graph::planEndOfFrame")
{
    TEST_CASE("leaves each imported resource the frame accessed ready for its next access")
    {
        const std::vector<PlannedResource> resources{
            { .kind = ResourceKind::Image, .imported = true, .before = access::colorAttachment, .after = access::colorAttachment },
            { .kind = ResourceKind::Image, .imported = true, .after = access::sampledCompute },
            { .kind = ResourceKind::Buffer, .imported = true, .after = access::shaderRead },
            { .kind = ResourceKind::Buffer, .imported = true },                              // Nothing follows the frame
            { .kind = ResourceKind::Image, .imported = true, .after = access::transferSrc }, // Never accessed
            { .kind = ResourceKind::Image, .lifetime = Lifetime::Persistent },               // Not imported
        };
        const std::vector<std::vector<PassAccess>> passes{
            { { 0, access::transferDst }, { 1, access::sampledCompute }, { 2, access::storageWriteCompute }, { 3, access::storageWriteCompute }, { 5, access::storageWriteCompute } },
        };
        CHECK(planEndOfFrame(passes, resources) == std::vector<Transition>{
                                                       { 0, access::transferDst, access::colorAttachment },
                                                       // Resource 1 is already ready for compute reads
                                                       { 2, access::storageWriteCompute, access::shaderRead },
                                                   });
    }

    TEST_CASE("the barrier leaving an imported resource ready also waits for the reads that skipped theirs")
    {
        const std::vector<PlannedResource> resources{ { .kind = ResourceKind::Image, .imported = true, .after = access::colorAttachment } };
        const std::vector<std::vector<PassAccess>> passes{
            { { 0, access::colorAttachment } },
            { { 0, access::sampledFragment } },
            { { 0, access::sampledCompute } },
            { { 0, access::sampledFragment } },
        };
        CHECK(planEndOfFrame(passes, resources) == std::vector<Transition>{ { .resource = 0, .from = access::sampledFragment, .to = access::colorAttachment, .alsoAfter = { access::sampledCompute } } });
    }

    TEST_CASE("an imported resource already in its 'after' state still waits for the reads that skipped their barrier")
    {
        const std::vector<PlannedResource> resources{ { .kind = ResourceKind::Image, .imported = true, .after = access::sampledFragment } };
        const std::vector<std::vector<PassAccess>> passes{
            { { 0, access::colorAttachment } },
            { { 0, access::sampledFragment } },
            { { 0, access::sampledCompute } },
            { { 0, access::sampledFragment } },
        };
        CHECK(planEndOfFrame(passes, resources) == std::vector<Transition>{ { .resource = 0, .from = access::sampledFragment, .to = access::sampledFragment, .alsoAfter = { access::sampledCompute } } });
    }

    TEST_CASE("makes a buffer read from the host visible after its last GPU access")
    {
        const std::vector<PlannedResource> resources{
            { .kind = ResourceKind::Buffer },
            { .kind = ResourceKind::Buffer }, // Not read from the host
            { .kind = ResourceKind::Buffer }, // Read from the host, never accessed by the GPU
        };
        // The pass reading buffer 0 from the host also writes it; a later pass (declared earlier) reads it on the GPU.
        const std::vector<std::vector<PassAccess>> passes{
            { { 0, access::storageWriteCompute }, { 0, access::hostRead }, { 1, access::storageWriteCompute }, { 2, access::hostRead } },
            { { 0, access::indirectRead } },
        };
        CHECK(planEndOfFrame(passes, resources) == std::vector<Transition>{ { 0, access::indirectRead, access::hostRead } });
    }

    TEST_CASE("the end-of-frame barrier starts from the access the last pass left an imported texture in")
    {
        const std::vector<PlannedResource> resources{
            { .kind = ResourceKind::Image, .imported = true, .after = access::storageReadCompute },
            { .kind = ResourceKind::Image, .imported = true, .after = access::sampledCompute }, // Left as it is needed
        };
        const std::vector<std::vector<PassAccess>> passes{
            { { .resource = 0, .access = access::transferDst, .leftAs = access::sampledCompute },
                { .resource = 1, .access = access::transferDst, .leftAs = access::sampledCompute } },
        };
        CHECK(planEndOfFrame(passes, resources) == std::vector<Transition>{ { 0, access::sampledCompute, access::storageReadCompute } });
    }
}
