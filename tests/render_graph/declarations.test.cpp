#include <doctest/doctest.h>

import std;
import aegis.core;
import aegis.render_graph;
import aegis.rhi;

namespace
{
using namespace aegis::render_graph;
using aegis::rhi::Format;

constexpr TextureDesc color{ .format = Format::RGBA8_UNORM };
constexpr BufferDesc small{ .size = 64 };

// The message of a plan that must have failed with InvalidGraph.
auto messageOf(const std::expected<GraphPlan, Error>& plan) -> std::string
{
    REQUIRE_FALSE(plan.has_value());
    CHECK(plan.error().code == ErrorCode::InvalidGraph);
    return plan.error().message;
}
}

TEST_SUITE("render_graph::ResourceDeclarations")
{
    TEST_CASE("derives what a pass reads and writes from its declarations")
    {
        ResourceDeclarations declarations;
        declarations.beginPass("Producer");
        const auto image = declarations.addTexture("Image", access::colorAttachment, color);
        const auto uniforms = declarations.addBuffer("Uniforms", access::hostWrite, small);
        declarations.beginPass("Consumer");
        const auto sampled = declarations.addReference("Image", access::sampledFragment);
        const auto written = declarations.addReference("Uniforms", access::storageWriteCompute);
        const auto read = declarations.addReference("Uniforms", access::shaderRead);

        CHECK(declarations.passCount() == 2);
        CHECK(declarations.passName(1) == "Consumer");
        CHECK(declarations.reads(0).empty());
        CHECK(declarations.writes(0) == std::vector{ image, uniforms });
        CHECK(declarations.reads(1) == std::vector{ sampled, read });
        CHECK(declarations.writes(1) == std::vector{ written });
    }

    TEST_CASE("gives each pass its declarations as one range")
    {
        ResourceDeclarations declarations;
        declarations.beginPass("Producer");
        declarations.addTexture("Image", access::colorAttachment, color);
        declarations.addBuffer("Uniforms", access::hostWrite, small);
        declarations.beginPass("Empty");
        declarations.beginPass("Consumer");
        declarations.addReference("Image", access::sampledFragment);

        const auto names = [&](std::uint32_t pass) {
            return std::ranges::to<std::vector<std::string>>(declarations.entriesOf(pass) | std::views::transform(&ResourceDeclarations::Entry::name));
        };
        CHECK(names(0) == std::vector<std::string>{ "Image", "Uniforms" });
        CHECK(names(1).empty());
        CHECK(names(2) == std::vector<std::string>{ "Image" });
        CHECK(declarations.passFirstEntry(1) == 2);
        CHECK(declarations.passFirstEntry(2) == 2);
    }

    TEST_CASE("finds the declaration creating a resource, not a reference to it")
    {
        ResourceDeclarations declarations;
        declarations.beginPass("Consumer");
        declarations.addReference("Image", access::sampledFragment);
        declarations.beginPass("Producer");
        const auto image = declarations.addTexture("Image", access::colorAttachment, color);

        CHECK(declarations.find("Image") == image);
        CHECK_FALSE(declarations.find("Missing").has_value());
    }

    TEST_CASE("describes each created texture and buffer as declared, and imports as imported")
    {
        ResourceDeclarations declarations;
        declarations.beginPass("Producer");
        declarations.addTexture("Shadow", access::depthAttachment,
            { .format = Format::D32_SFLOAT, .extent = { 4096, 4096 }, .mipLevels = 3, .arrayLayers = 2, .lifetime = Lifetime::Persistent });
        declarations.addTexture("Half", access::colorAttachment, { .format = Format::RGBA16_SFLOAT, .outputScale = 0.5f, .lifetime = Lifetime::History });
        declarations.addBuffer("Uniforms", access::hostWrite, { .size = 256, .perFrame = true });
        declarations.importTexture("Target", access::colorAttachment, { .format = Format::RGBA8_UNORM, .after = access::colorAttachment });
        declarations.importBuffer("Lights", access::shaderRead, {});
        declarations.beginPass("Consumer");
        declarations.addReference("Shadow", access::sampledFragment);

        const auto described = declarations.describe();
        REQUIRE(described.size() == 6);

        const auto& shadow = described[0];
        CHECK(shadow.kind == ResourceDescription::Kind::Texture);
        REQUIRE(shadow.texture.has_value());
        CHECK(shadow.texture->format == Format::D32_SFLOAT);
        CHECK(shadow.texture->extent == aegis::rhi::Extent2D{ 4096, 4096 });
        CHECK(shadow.texture->mipLevels == 3);
        CHECK(shadow.texture->arrayLayers == 2);
        CHECK(shadow.texture->lifetime == Lifetime::Persistent);
        CHECK_FALSE(shadow.buffer.has_value());
        CHECK_FALSE(shadow.imported);

        const auto& half = described[1];
        REQUIRE(half.texture.has_value());
        CHECK(half.texture->extent == aegis::rhi::Extent2D{ 0, 0 });
        CHECK(half.texture->outputScale == 0.5f);
        CHECK(half.texture->lifetime == Lifetime::History);

        const auto& uniforms = described[2];
        CHECK(uniforms.kind == ResourceDescription::Kind::Buffer);
        REQUIRE(uniforms.buffer.has_value());
        CHECK(uniforms.buffer->size == 256);
        CHECK(uniforms.buffer->perFrame);
        CHECK_FALSE(uniforms.texture.has_value());
        CHECK_FALSE(uniforms.imported);

        const auto& target = described[3];
        CHECK(target.kind == ResourceDescription::Kind::Texture);
        CHECK(target.imported);
        CHECK(target.format == Format::RGBA8_UNORM);
        CHECK_FALSE(target.texture.has_value());

        const auto& lights = described[4];
        CHECK(lights.kind == ResourceDescription::Kind::Buffer);
        CHECK(lights.imported);
        CHECK_FALSE(lights.buffer.has_value());

        // A reference describes no resource of its own: the declaration creating it does.
        const auto& reference = described[5];
        CHECK(reference.kind == ResourceDescription::Kind::Reference);
        CHECK_FALSE(reference.texture.has_value());
        CHECK_FALSE(reference.buffer.has_value());
        CHECK_FALSE(reference.imported);
    }

    TEST_CASE("treats creating a resource as a write whatever its usage")
    {
        ResourceDeclarations declarations;
        declarations.beginPass("Producer");
        const auto image = declarations.addTexture("Image", access::sampledFragment, color);

        CHECK(declarations.reads(0).empty());
        CHECK(declarations.writes(0) == std::vector{ image });
    }
}

TEST_SUITE("render_graph::compilePlan")
{
    using aegis::render_graph::detail::compilePlan;

    TEST_CASE("rejects two passes creating the same name, naming both passes")
    {
        ResourceDeclarations declarations;
        declarations.beginPass("First");
        declarations.addTexture("Shared", access::colorAttachment, color);
        declarations.beginPass("Second");
        declarations.addTexture("Shared", access::colorAttachment, color);

        const auto message = messageOf(compilePlan(declarations));
        CHECK(message.contains("'Shared'"));
        CHECK(message.contains("'First'"));
        CHECK(message.contains("'Second'"));
    }

    TEST_CASE("rejects a reference to a resource nobody creates, naming the pass")
    {
        ResourceDeclarations declarations;
        declarations.beginPass("Reader");
        declarations.addReference("Missing", access::sampledFragment);

        const auto message = messageOf(compilePlan(declarations));
        CHECK(message.contains("'Missing'"));
        CHECK(message.contains("'Reader'"));
    }

    TEST_CASE("resolves a reference to the pass creating the resource")
    {
        ResourceDeclarations declarations;
        declarations.beginPass("Reader");
        declarations.addReference("Image", access::sampledFragment); // Entry 0, declared before its creator
        declarations.beginPass("Producer");
        declarations.addTexture("Other", access::colorAttachment, color);
        declarations.addTexture("Image", access::colorAttachment, color); // Entry 2

        const auto plan = compilePlan(declarations);
        REQUIRE(plan.has_value());
        CHECK(std::ranges::to<std::vector>(plan->entries | std::views::transform(&PlannedEntry::target)) == std::vector<std::uint32_t>{ 2, 1, 2 });
        CHECK(plan->order == std::vector<std::uint32_t>{ 1, 0 });
    }

    TEST_CASE("rejects a buffer usage on a texture and a texture usage on a buffer")
    {
        ResourceDeclarations onTexture;
        onTexture.beginPass("Producer");
        onTexture.addTexture("Image", access::colorAttachment, color);
        onTexture.beginPass("Reader");
        onTexture.addReference("Image", access::shaderRead);
        const auto textureMessage = messageOf(compilePlan(onTexture));
        CHECK(textureMessage.contains("'Reader'"));
        CHECK(textureMessage.contains("'Image'"));
        CHECK(textureMessage.contains("ShaderRead"));

        ResourceDeclarations onBuffer;
        onBuffer.beginPass("Producer");
        onBuffer.addBuffer("Data", access::storageWriteCompute, small);
        onBuffer.beginPass("Writer");
        onBuffer.addReference("Data", access::colorAttachment);
        const auto bufferMessage = messageOf(compilePlan(onBuffer));
        CHECK(bufferMessage.contains("'Writer'"));
        CHECK(bufferMessage.contains("'Data'"));
        CHECK(bufferMessage.contains("ColorAttachment"));
    }

    TEST_CASE("rejects a pass accessing one texture in two layouts")
    {
        ResourceDeclarations declarations;
        declarations.beginPass("Producer");
        declarations.addTexture("Image", access::colorAttachment, color);
        declarations.beginPass("Blur");
        declarations.addReference("Image", access::sampledCompute);
        declarations.addReference("Image", access::storageWriteCompute);

        const auto message = messageOf(compilePlan(declarations));
        CHECK(message.contains("'Blur'"));
        CHECK(message.contains("'Image'"));
    }

    TEST_CASE("merges a pass's storage read and write of one texture into one barrier")
    {
        ResourceDeclarations declarations;
        declarations.beginPass("Producer");
        declarations.addTexture("Image", access::storageWriteCompute, color);
        declarations.beginPass("InPlace");
        declarations.addReference("Image", access::storageReadCompute);
        declarations.addReference("Image", access::storageWriteCompute);

        const auto plan = compilePlan(declarations);
        REQUIRE(plan.has_value());
        CHECK(plan->transitions[1] == std::vector<detail::Transition>{ { 0, access::storageWriteCompute, access::storageWriteCompute } });
    }

    TEST_CASE("rejects a pass reading one resource in two ways")
    {
        ResourceDeclarations declarations;
        declarations.beginPass("Producer");
        declarations.addTexture("Depth", access::depthAttachment, { .format = Format::D32_SFLOAT });
        declarations.beginPass("Fog");
        declarations.addReference("Depth", access::depthRead);
        declarations.addReference("Depth", access::sampledFragment);

        const auto message = messageOf(compilePlan(declarations));
        CHECK(message.contains("'Fog'"));
        CHECK(message.contains("DepthRead"));
        CHECK(message.contains("Sampled(Fragment)"));
    }

    TEST_CASE("reports a dependency cycle")
    {
        ResourceDeclarations declarations;
        declarations.beginPass("A");
        declarations.addTexture("FromA", access::colorAttachment, color);
        declarations.addReference("FromB", access::sampledFragment);
        declarations.beginPass("B");
        declarations.addTexture("FromB", access::colorAttachment, color);
        declarations.addReference("FromA", access::sampledFragment);

        const auto message = messageOf(compilePlan(declarations));
        CHECK(message.contains("cycle"));
    }

    TEST_CASE("runs a reader declared before the next writer ahead of it")
    {
        ResourceDeclarations declarations;
        declarations.beginPass("Producer"); // 0
        declarations.addTexture("Image", access::storageWriteCompute, color);
        declarations.beginPass("Reader"); // 1, declared before the overwriter
        declarations.addReference("Image", access::sampledCompute);
        declarations.beginPass("Overwriter"); // 2
        declarations.addReference("Image", access::storageWriteCompute);

        const auto plan = compilePlan(declarations);
        REQUIRE(plan.has_value());
        CHECK(plan->order == std::vector<std::uint32_t>{ 0, 1, 2 });
    }

    TEST_CASE("merges the usage flags of every access into the resource")
    {
        using aegis::core::hasFlag;
        using aegis::rhi::BufferUsage;
        using aegis::rhi::ImageUsage;

        ResourceDeclarations declarations;
        declarations.beginPass("Producer");
        declarations.addTexture("Image", access::colorAttachment, { .format = Format::RGBA8_UNORM, .usage = ImageUsage::TransferSrc }); // Entry 0
        declarations.addBuffer("Uniforms", access::hostWrite, small);                                                                   // Entry 1
        declarations.beginPass("Consumer");
        declarations.addReference("Image", access::sampledFragment); // Entry 2
        declarations.addReference("Uniforms", access::indirectRead); // Entry 3

        const auto plan = compilePlan(declarations);
        REQUIRE(plan.has_value());
        CHECK(hasFlag(plan->entries[0].imageUsage, ImageUsage::ColorAttachment));
        CHECK(hasFlag(plan->entries[0].imageUsage, ImageUsage::Sampled));
        CHECK(hasFlag(plan->entries[0].imageUsage, ImageUsage::TransferSrc));
        CHECK_FALSE(hasFlag(plan->entries[0].imageUsage, ImageUsage::Storage));
        CHECK(hasFlag(plan->entries[1].bufferUsage, BufferUsage::Indirect));
        CHECK(plan->entries[1].hostWritten);
        CHECK_FALSE(plan->entries[0].hostWritten);
    }

    TEST_CASE("rejects a buffer left in another access and a texture left in a buffer usage")
    {
        ResourceDeclarations onBuffer;
        onBuffer.beginPass("Producer");
        onBuffer.addBuffer("Data", access::storageWriteCompute, small);
        onBuffer.beginPass("Writer");
        onBuffer.addReference("Data", access::storageWriteCompute, access::shaderRead);
        const auto bufferMessage = messageOf(compilePlan(onBuffer));
        CHECK(bufferMessage.contains("'Writer'"));
        CHECK(bufferMessage.contains("'Data'"));
        CHECK(bufferMessage.contains("ShaderRead"));

        ResourceDeclarations onTexture;
        onTexture.beginPass("Producer");
        onTexture.addTexture("Image", access::storageWriteCompute, color, access::indirectRead);
        const auto textureMessage = messageOf(compilePlan(onTexture));
        CHECK(textureMessage.contains("'Producer'"));
        CHECK(textureMessage.contains("'Image'"));
        CHECK(textureMessage.contains("IndirectRead"));
    }

    TEST_CASE("rejects a pass leaving one texture in two accesses")
    {
        ResourceDeclarations declarations;
        declarations.beginPass("Producer");
        declarations.addTexture("Image", access::storageWriteCompute, color, access::sampledCompute);
        declarations.addReference("Image", access::storageReadCompute, access::sampledFragment);
        const auto message = messageOf(compilePlan(declarations));
        CHECK(message.contains("'Producer'"));
        CHECK(message.contains("'Image'"));
    }

    TEST_CASE("a texture left in another access gets that access's usage flags")
    {
        using aegis::core::hasFlag;
        using aegis::rhi::ImageUsage;

        ResourceDeclarations declarations;
        declarations.beginPass("Producer");
        declarations.addTexture("Image", access::storageWriteCompute, color, access::sampledCompute);

        const auto plan = compilePlan(declarations);
        REQUIRE(plan.has_value());
        CHECK(hasFlag(plan->entries[0].imageUsage, ImageUsage::Storage));
        CHECK(hasFlag(plan->entries[0].imageUsage, ImageUsage::Sampled));
    }

    TEST_CASE("plans the barriers between the passes from the declared usages")
    {
        using aegis::render_graph::detail::Transition;

        ResourceDeclarations declarations;
        declarations.beginPass("Producer");
        declarations.addTexture("Image", access::colorAttachment, color);
        declarations.beginPass("Reader");
        declarations.addReference("Image", access::sampledFragment);

        const auto plan = compilePlan(declarations);
        REQUIRE(plan.has_value());
        REQUIRE(plan->transitions.size() == 2);
        CHECK(plan->transitions[0] == std::vector<Transition>{ { 0, std::nullopt, access::colorAttachment } });
        CHECK(plan->transitions[1] == std::vector<Transition>{ { 0, access::colorAttachment, access::sampledFragment } });
    }

    TEST_CASE("reads a per-frame buffer from the host after its last GPU access")
    {
        using aegis::render_graph::detail::Transition;

        ResourceDeclarations declarations;
        declarations.beginPass("Count");
        declarations.addBuffer("Counts", access::storageWriteCompute, { .size = 16, .perFrame = true }); // Entry 0
        declarations.addReference("Counts", access::hostRead);

        const auto plan = compilePlan(declarations);
        REQUIRE(plan.has_value());
        CHECK(plan->entries[0].hostRead);
        CHECK_FALSE(plan->entries[0].hostWritten);
        CHECK(plan->transitions[0] == std::vector<Transition>{ { .resource = 0, .from = access::storageWriteCompute, .to = access::storageWriteCompute, .crossFrame = true } });
        CHECK(plan->endOfFrame == std::vector<Transition>{ { 0, access::storageWriteCompute, access::hostRead } });
    }

    TEST_CASE("rejects a host read of a buffer that is not per-frame, naming the pass and the buffer")
    {
        ResourceDeclarations created;
        created.beginPass("Count");
        created.addBuffer("Counts", access::storageWriteCompute, small);
        created.addReference("Counts", access::hostRead);
        const auto createdMessage = messageOf(compilePlan(created));
        CHECK(createdMessage.contains("'Count'"));
        CHECK(createdMessage.contains("'Counts'"));
        CHECK(createdMessage.contains("per-frame"));

        ResourceDeclarations imported;
        imported.beginPass("Count");
        imported.importBuffer("Counts", access::storageWriteCompute, {});
        imported.addReference("Counts", access::hostRead);
        const auto importedMessage = messageOf(compilePlan(imported));
        CHECK(importedMessage.contains("'Counts'"));
        CHECK(importedMessage.contains("per-frame"));
    }

    TEST_CASE("rejects a buffer both written and read from the host, naming both passes")
    {
        ResourceDeclarations declarations;
        declarations.beginPass("Upload");
        declarations.addBuffer("Counts", access::hostWrite, { .size = 16, .perFrame = true });
        declarations.beginPass("Count");
        declarations.addReference("Counts", access::storageWriteCompute);
        declarations.addReference("Counts", access::hostRead);

        const auto message = messageOf(compilePlan(declarations));
        CHECK(message.contains("'Counts'"));
        CHECK(message.contains("'Upload'"));
        CHECK(message.contains("'Count'"));
    }

    TEST_CASE("rejects a GPU access declared after a host read, naming both passes")
    {
        ResourceDeclarations declarations;
        declarations.beginPass("Count");
        declarations.addBuffer("Counts", access::storageWriteCompute, { .size = 16, .perFrame = true });
        declarations.addReference("Counts", access::hostRead);
        declarations.beginPass("Draw");
        declarations.addReference("Counts", access::indirectRead);

        const auto message = messageOf(compilePlan(declarations));
        CHECK(message.contains("'Counts'"));
        CHECK(message.contains("'Count'"));
        CHECK(message.contains("'Draw'"));
        CHECK(message.contains("IndirectRead"));
    }

    TEST_CASE("rejects a history reference to a texture that is no history pair")
    {
        ResourceDeclarations declarations;
        declarations.beginPass("Producer");
        declarations.addTexture("Image", access::colorAttachment, { .format = Format::RGBA8_UNORM, .lifetime = Lifetime::Persistent });
        declarations.beginPass("Reader");
        declarations.addHistoryReference("Image", access::sampledFragment);

        const auto message = messageOf(compilePlan(declarations));
        CHECK(message.contains("'Reader'"));
        CHECK(message.contains("'Image'"));
        CHECK(message.contains("Lifetime::History"));
    }

    TEST_CASE("rejects a history reference that writes")
    {
        ResourceDeclarations declarations;
        declarations.beginPass("Producer");
        declarations.addTexture("Image", access::colorAttachment, { .format = Format::RGBA8_UNORM, .lifetime = Lifetime::History });
        declarations.addHistoryReference("Image", access::storageWriteCompute);

        const auto message = messageOf(compilePlan(declarations));
        CHECK(message.contains("'Producer'"));
        CHECK(message.contains("StorageWrite"));
    }

    TEST_CASE("a history reference orders no pass and merges its usage into the pair")
    {
        using aegis::core::hasFlag;
        using aegis::rhi::ImageUsage;

        // The reader is added first and reads the previous frame's image: it stays first.
        ResourceDeclarations declarations;
        declarations.beginPass("Reader");
        declarations.addHistoryReference("Image", access::sampledFragment);
        declarations.beginPass("Producer");
        declarations.addTexture("Image", access::colorAttachment, { .format = Format::RGBA8_UNORM, .lifetime = Lifetime::History });

        const auto plan = compilePlan(declarations);
        REQUIRE(plan.has_value());
        CHECK(plan->order == std::vector<std::uint32_t>{ 0, 1 });
        CHECK(std::ranges::to<std::vector>(plan->entries | std::views::transform(&PlannedEntry::previous)) == std::vector{ true, false });
        CHECK(hasFlag(plan->entries[1].imageUsage, ImageUsage::Sampled));
        CHECK(hasFlag(plan->entries[1].imageUsage, ImageUsage::ColorAttachment));
    }

    TEST_CASE("one pass may write a history pair's current image and read the previous frame's in another layout")
    {
        ResourceDeclarations declarations;
        declarations.beginPass("Accumulate");
        declarations.addTexture("Image", access::colorAttachment, { .format = Format::RGBA8_UNORM, .lifetime = Lifetime::History });
        declarations.addHistoryReference("Image", access::sampledFragment);

        CHECK(compilePlan(declarations).has_value());
    }

    TEST_CASE("an imported texture or buffer is found by name and checked like a created one")
    {
        ResourceDeclarations declarations;
        declarations.beginPass("Importer");
        declarations.importTexture("Target", access::colorAttachment, { .format = Format::RGBA8_UNORM, .after = access::colorAttachment });
        declarations.importBuffer("Lights", access::shaderRead, {});
        declarations.beginPass("Reader");
        declarations.addReference("Target", access::sampledFragment);

        CHECK(declarations.find("Target") == ResourceId{ 0 });
        const auto plan = compilePlan(declarations);
        REQUIRE(plan.has_value());
        CHECK(plan->order == std::vector<std::uint32_t>{ 0, 1 });
        CHECK(plan->entries[1].kind == aegis::render_graph::detail::ResourceKind::Buffer);

        declarations.beginPass("Wrong");
        declarations.addReference("Lights", access::sampledFragment);
        CHECK(messageOf(compilePlan(declarations)).contains("'Lights'"));
    }

    TEST_CASE("the frame target is imported by the first pass declaring it and referenced by the others")
    {
        ResourceDeclarations declarations;
        declarations.beginPass("Present");
        const auto imported = declareFrameTarget(declarations, access::transferDst, Format::BGRA8_SRGB);
        declarations.beginPass("UI");
        const auto drawn = declareFrameTarget(declarations, access::colorAttachment, Format::BGRA8_SRGB);

        CHECK(declarations.find(frameTarget) == imported);
        const auto entries = declarations.entries();
        const auto* desc = std::get_if<ImportedTextureDesc>(&entries[imported.index].info);
        REQUIRE(desc != nullptr);
        CHECK(desc->format == Format::BGRA8_SRGB);
        CHECK(desc->before == access::colorAttachment); // The renderer's contract, both ways
        CHECK(desc->after == access::colorAttachment);
        CHECK(std::holds_alternative<ResourceDeclarations::Reference>(entries[drawn.index].info));
        CHECK(compilePlan(declarations).has_value());
    }
}

TEST_SUITE("render_graph::ResourceDeclarations scopes")
{
    using aegis::render_graph::detail::compilePlan;

    // The same producer and consumer, declared in a scope: what one view's scene passes do.
    auto declareView(ResourceDeclarations & declarations, std::string_view scope) -> void
    {
        declarations.beginScope(scope);
        declarations.beginPass("Producer");
        declarations.addTexture("Image", access::colorAttachment, color);
        declarations.beginPass("Consumer");
        declarations.addReference("Image", access::sampledFragment);
        declarations.addReference("Shared", access::shaderRead);
        declarations.endScope();
    }

    TEST_CASE("names what a scoped pass creates, and the pass, after the scope")
    {
        ResourceDeclarations declarations;
        declarations.beginPass("Shared");
        declarations.addBuffer("Shared", access::hostWrite, small);
        declareView(declarations, "Main");

        CHECK(declarations.passName(0) == "Shared");
        CHECK(declarations.passName(1) == "Main/Producer");
        CHECK(declarations.find("Main/Image") == ResourceId{ 1 });
        CHECK_FALSE(declarations.find("Image").has_value());
        CHECK(declarations.findScope("Main") == 0u);
        CHECK(scopedName("Main", "Image") == "Main/Image");
    }

    TEST_CASE("a scoped reference finds its scope's resource, then an unscoped one")
    {
        ResourceDeclarations declarations;
        declarations.beginPass("Shared");
        declarations.addBuffer("Shared", access::hostWrite, small);
        declarations.addTexture("Image", access::colorAttachment, color); // Unscoped: no scope's pass finds it
        declareView(declarations, "Main");
        declareView(declarations, "Play");

        const auto plan = compilePlan(declarations);
        REQUIRE_MESSAGE(plan.has_value(), plan.error().message);
        const auto entries = declarations.entries();
        // Main's consumer: its "Image" is Main's, its "Shared" the unscoped one.
        CHECK(entries[plan->entries[3].target].name == "Main/Image");
        CHECK(entries[plan->entries[4].target].name == "Shared");
        CHECK(entries[plan->entries[6].target].name == "Play/Image");
        CHECK(entries[plan->entries[7].target].name == "Shared");
        CHECK(plan->order.size() == 5);
    }

    TEST_CASE("a reference by full name finds that resource as written, from any scope or none")
    {
        ResourceDeclarations declarations;
        declarations.beginPass("Shared");
        declarations.addBuffer("Shared", access::hostWrite, small);
        declareView(declarations, "Shadow");
        declarations.beginScope("Main");
        declarations.beginPass("Decoy");
        declarations.addTexture("Shadow/Image", access::colorAttachment, color); // "Main/Shadow/Image", which a full name skips
        declarations.beginPass("Lighting");
        declarations.addReference("Shadow/Image", access::sampledFragment);
        declarations.addReference("Main/Shadow/Image", access::sampledFragment); // Its own scope's, in full
        declarations.endScope();
        declarations.beginPass("Present");
        declarations.addReference("Shadow/Image", access::sampledFragment);

        const auto plan = compilePlan(declarations);
        REQUIRE_MESSAGE(plan.has_value(), plan.error().message);
        const auto entries = declarations.entries();
        REQUIRE(entries[4].name == "Main/Shadow/Image");
        CHECK(entries[plan->entries[5].target].name == "Shadow/Image");
        CHECK(plan->entries[5].target == 1);
        CHECK(plan->entries[6].target == 4);
        CHECK(plan->entries[7].target == 1);
    }

    TEST_CASE("a reference by a full name no pass creates fails")
    {
        ResourceDeclarations declarations;
        declarations.beginPass("Shared");
        declarations.addBuffer("Shared", access::hostWrite, small);
        declareView(declarations, "Main");
        declarations.beginScope("Play");
        declarations.beginPass("Lighting");
        declarations.addReference("Shadow/Image", access::sampledFragment);
        declarations.endScope();

        CHECK(messageOf(compilePlan(declarations)).contains("'Shadow/Image' is referenced by pass 'Play/Lighting' but never created"));
    }

    TEST_CASE("a scoped reference to a resource no pass creates fails")
    {
        ResourceDeclarations declarations;
        declareView(declarations, "Main");

        CHECK(messageOf(compilePlan(declarations)).contains("'Shared' is referenced by pass 'Main/Consumer'"));
    }

    TEST_CASE("keeps a scope's extent, and the passes after endScope are unscoped")
    {
        ResourceDeclarations declarations;
        declarations.beginScope("Main");
        declarations.endScope();
        declarations.beginScope("Thumbnail", aegis::rhi::Extent2D{ 64, 32 });
        declarations.beginPass("Inside");
        declarations.endScope();
        declarations.beginPass("Outside");
        declarations.addTexture("Image", access::colorAttachment, color);

        REQUIRE(declarations.scopes().size() == 2);
        CHECK_FALSE(declarations.scopes()[0].extent.has_value());
        CHECK(declarations.scopes()[1].extent == aegis::rhi::Extent2D{ 64, 32 });
        CHECK(declarations.passName(0) == "Thumbnail/Inside");
        CHECK(declarations.passName(1) == "Outside");
        CHECK(declarations.find("Image").has_value());
        CHECK_FALSE(declarations.entries()[0].scope.has_value());
    }
}

TEST_SUITE("render_graph::describePlan")
{
    using aegis::render_graph::detail::compilePlan;
    using aegis::render_graph::detail::describePlan;

    TEST_CASE("the plan of a persistent texture matches its snapshot")
    {
        ResourceDeclarations declarations;
        declarations.beginPass("Exposure");
        declarations.addReference("SceneColor", access::sampledCompute);
        declarations.addTexture("Luminance", access::storageWriteCompute, { .format = Format::R32_SFLOAT, .extent = { 1, 1 }, .lifetime = Lifetime::Persistent });
        declarations.beginPass("Scene");
        declarations.addTexture("SceneColor", access::colorAttachment, color);
        declarations.beginPass("Tonemap");
        declarations.addReference("Luminance", access::sampledFragment);
        declarations.addReference("SceneColor", access::colorAttachment);

        const auto plan = compilePlan(declarations);
        REQUIRE(plan.has_value());
        CHECK(describePlan(declarations, *plan) ==
              "1. Scene\n"
              "    create SceneColor ColorAttachment\n"
              "    barrier SceneColor: undefined -> ColorAttachment\n"
              "2. Exposure\n"
              "    use    SceneColor Sampled(Compute)\n"
              "    create Luminance StorageWrite(Compute)\n"
              "    barrier SceneColor: ColorAttachment -> Sampled(Compute)\n"
              "    barrier Luminance: last frame's Sampled(Fragment) -> StorageWrite(Compute)\n"
              "3. Tonemap\n"
              "    use    Luminance Sampled(Fragment)\n"
              "    use    SceneColor ColorAttachment\n"
              "    barrier Luminance: StorageWrite(Compute) -> Sampled(Fragment)\n"
              "    barrier SceneColor: Sampled(Compute) -> ColorAttachment\n"
              "resources\n"
              "    Luminance: texture R32_SFLOAT, persistent\n"
              "    SceneColor: texture RGBA8_UNORM\n");
    }

    TEST_CASE("the plan names the access a pass leaves a texture in, and the next barrier starts from it")
    {
        ResourceDeclarations declarations;
        declarations.beginPass("Bloom");
        declarations.addTexture("Bloom", access::storageWriteCompute, color, access::sampledCompute);
        declarations.beginPass("Post");
        declarations.addReference("Bloom", access::storageReadCompute);

        const auto plan = compilePlan(declarations);
        REQUIRE(plan.has_value());
        CHECK(describePlan(declarations, *plan) ==
              "1. Bloom\n"
              "    create Bloom StorageWrite(Compute), left as Sampled(Compute)\n"
              "    barrier Bloom: undefined -> StorageWrite(Compute)\n"
              "2. Post\n"
              "    use    Bloom StorageRead(Compute)\n"
              "    barrier Bloom: Sampled(Compute) -> StorageRead(Compute)\n"
              "resources\n"
              "    Bloom: texture RGBA8_UNORM\n");
    }

    TEST_CASE("the plan names the reads a barrier also waits for")
    {
        ResourceDeclarations declarations;
        declarations.beginPass("Scene");
        declarations.addTexture("SceneColor", access::colorAttachment, color);
        declarations.beginPass("Blur");
        declarations.addReference("SceneColor", access::sampledFragment);
        declarations.beginPass("Exposure");
        declarations.addReference("SceneColor", access::sampledCompute);
        declarations.beginPass("Composite");
        declarations.addReference("SceneColor", access::sampledFragment);
        declarations.beginPass("Overlay");
        declarations.addReference("SceneColor", access::colorAttachment);

        const auto plan = compilePlan(declarations);
        REQUIRE(plan.has_value());
        CHECK(describePlan(declarations, *plan) ==
              "1. Scene\n"
              "    create SceneColor ColorAttachment\n"
              "    barrier SceneColor: undefined -> ColorAttachment\n"
              "2. Blur\n"
              "    use    SceneColor Sampled(Fragment)\n"
              "    barrier SceneColor: ColorAttachment -> Sampled(Fragment)\n"
              "3. Exposure\n"
              "    use    SceneColor Sampled(Compute)\n"
              "    barrier SceneColor: Sampled(Fragment) -> Sampled(Compute)\n"
              "4. Composite\n"
              "    use    SceneColor Sampled(Fragment)\n"
              "5. Overlay\n"
              "    use    SceneColor ColorAttachment\n"
              "    barrier SceneColor: Sampled(Fragment) -> ColorAttachment (also after Sampled(Compute))\n"
              "resources\n"
              "    SceneColor: texture RGBA8_UNORM\n");
    }

    TEST_CASE("a pass declares a texture read by two stages in one access")
    {
        using aegis::rhi::ShaderStage;
        ResourceDeclarations declarations;
        declarations.beginPass("Scene");
        declarations.addTexture("SceneColor", access::colorAttachment, color);
        declarations.beginPass("Composite");
        declarations.addReference("SceneColor", Access{ Usage::Sampled, ShaderStage::Fragment | ShaderStage::Compute });
        declarations.beginPass("Overlay");
        declarations.addReference("SceneColor", access::colorAttachment);

        const auto plan = compilePlan(declarations);
        REQUIRE(plan.has_value());
        CHECK(describePlan(declarations, *plan) ==
              "1. Scene\n"
              "    create SceneColor ColorAttachment\n"
              "    barrier SceneColor: undefined -> ColorAttachment\n"
              "2. Composite\n"
              "    use    SceneColor Sampled(Fragment|Compute)\n"
              "    barrier SceneColor: ColorAttachment -> Sampled(Fragment|Compute)\n"
              "3. Overlay\n"
              "    use    SceneColor ColorAttachment\n"
              "    barrier SceneColor: Sampled(Fragment|Compute) -> ColorAttachment\n"
              "resources\n"
              "    SceneColor: texture RGBA8_UNORM\n");
    }

    TEST_CASE("one pass's accesses of one kind merge into one barrier with the stages of both")
    {
        using aegis::rhi::ShaderStage;
        ResourceDeclarations declarations;
        declarations.beginPass("Scene");
        declarations.addTexture("SceneColor", access::colorAttachment, color);
        declarations.addBuffer("Counts", access::storageWriteCompute, small);
        declarations.beginPass("Shade");
        declarations.addReference("SceneColor", access::sampledFragment);
        declarations.addReference("SceneColor", access::sampledCompute);
        declarations.addReference("Counts", Access{ Usage::StorageRead, ShaderStage::Fragment });
        declarations.addReference("Counts", access::storageWriteCompute);

        const auto plan = compilePlan(declarations);
        REQUIRE(plan.has_value());
        REQUIRE(plan->order == std::vector<std::uint32_t>{ 0, 1 });
        const auto& shade = plan->transitions[1];
        REQUIRE(shade.size() == 2);
        CHECK(shade[0].to == Access{ Usage::Sampled, ShaderStage::Fragment | ShaderStage::Compute });
        CHECK(shade[1].to == Access{ Usage::StorageWrite, ShaderStage::Fragment | ShaderStage::Compute });
    }

    TEST_CASE("the plan of a history pair matches its snapshot")
    {
        ResourceDeclarations declarations;
        declarations.beginPass("Scene");
        declarations.addTexture("SceneColor", access::colorAttachment, color);
        declarations.beginPass("Resolve");
        declarations.addReference("SceneColor", access::sampledFragment);
        declarations.addHistoryReference("Resolved", access::sampledFragment);
        declarations.addTexture("Resolved", access::colorAttachment, { .format = Format::RGBA8_UNORM, .lifetime = Lifetime::History });
        declarations.beginPass("Present");
        declarations.addReference("Resolved", access::transferSrc);

        const auto plan = compilePlan(declarations);
        REQUIRE(plan.has_value());
        CHECK(describePlan(declarations, *plan) ==
              "1. Scene\n"
              "    create SceneColor ColorAttachment\n"
              "    barrier SceneColor: undefined -> ColorAttachment\n"
              "2. Resolve\n"
              "    use    SceneColor Sampled(Fragment)\n"
              "    use    Resolved Sampled(Fragment) (previous frame)\n"
              "    create Resolved ColorAttachment\n"
              "    barrier SceneColor: ColorAttachment -> Sampled(Fragment)\n"
              "    barrier Resolved (previous frame): last frame's TransferSrc -> Sampled(Fragment)\n"
              "    barrier Resolved: last frame's Sampled(Fragment) -> ColorAttachment\n"
              "3. Present\n"
              "    use    Resolved TransferSrc\n"
              "    barrier Resolved: ColorAttachment -> TransferSrc\n"
              "resources\n"
              "    SceneColor: texture RGBA8_UNORM\n"
              "    Resolved: texture RGBA8_UNORM, history pair\n");
    }

    TEST_CASE("the plan of an imported image and buffer matches its snapshot")
    {
        ResourceDeclarations declarations;
        declarations.beginPass("Scene");
        declarations.importBuffer("Lights", access::shaderRead, { .before = access::transferDst });
        declarations.addTexture("SceneColor", access::colorAttachment, color);
        declarations.beginPass("Present");
        declarations.addReference("SceneColor", access::transferSrc);
        declarations.importTexture("Target", access::transferDst,
            { .format = Format::BGRA8_SRGB, .before = access::colorAttachment, .after = access::colorAttachment });
        declarations.beginPass("UI");
        declarations.addReference("Target", access::colorAttachment);
        declarations.beginPass("Capture");
        declarations.addReference("Target", access::transferSrc);
        declarations.importBuffer("Pixels", access::transferDst, { .after = access::transferSrc });

        const auto plan = compilePlan(declarations);
        REQUIRE(plan.has_value());
        CHECK(describePlan(declarations, *plan) ==
              "1. Scene\n"
              "    import Lights ShaderRead\n"
              "    create SceneColor ColorAttachment\n"
              "    barrier Lights: TransferDst -> ShaderRead\n"
              "    barrier SceneColor: undefined -> ColorAttachment\n"
              "2. Present\n"
              "    use    SceneColor TransferSrc\n"
              "    import Target TransferDst\n"
              "    barrier SceneColor: ColorAttachment -> TransferSrc\n"
              "    barrier Target: ColorAttachment -> TransferDst\n"
              "3. UI\n"
              "    use    Target ColorAttachment\n"
              "    barrier Target: TransferDst -> ColorAttachment\n"
              "4. Capture\n"
              "    use    Target TransferSrc\n"
              "    import Pixels TransferDst\n"
              "    barrier Target: ColorAttachment -> TransferSrc\n"
              "end of frame\n"
              "    barrier Target: TransferSrc -> ColorAttachment\n"
              "    barrier Pixels: TransferDst -> TransferSrc\n"
              "resources\n"
              "    Lights: imported buffer\n"
              "    SceneColor: texture RGBA8_UNORM\n"
              "    Target: imported texture BGRA8_SRGB\n"
              "    Pixels: imported buffer\n");
    }

    TEST_CASE("the plan of a buffer read from the host matches its snapshot")
    {
        ResourceDeclarations declarations;
        declarations.beginPass("Cull");
        declarations.addBuffer("Counts", access::storageWriteCompute, { .size = 16, .perFrame = true });
        declarations.beginPass("Draw");
        declarations.addReference("Counts", access::indirectRead);
        declarations.beginPass("Statistics");
        declarations.addReference("Counts", access::hostRead);

        const auto plan = compilePlan(declarations);
        REQUIRE(plan.has_value());
        CHECK(describePlan(declarations, *plan) ==
              "1. Cull\n"
              "    create Counts StorageWrite(Compute)\n"
              "    barrier Counts: last frame's IndirectRead -> StorageWrite(Compute)\n"
              "2. Draw\n"
              "    use    Counts IndirectRead\n"
              "    barrier Counts: StorageWrite(Compute) -> IndirectRead\n"
              "3. Statistics\n"
              "    use    Counts HostRead\n"
              "end of frame\n"
              "    barrier Counts: IndirectRead -> HostRead\n"
              "resources\n"
              "    Counts: buffer, host read\n");
    }
}

TEST_SUITE("render_graph::accessesAfterFrame")
{
    using aegis::render_graph::detail::accessesAfterFrame;
    using aegis::render_graph::detail::compilePlan;

    TEST_CASE("gives a texture its last access in execution order and a reference its resource's")
    {
        ResourceDeclarations declarations;
        declarations.beginPass("Reader");
        declarations.addReference("Image", access::sampledFragment); // Entry 0, runs after its producer
        declarations.beginPass("Producer");
        declarations.addTexture("Image", access::colorAttachment, color); // Entry 1

        const auto plan = compilePlan(declarations);
        REQUIRE(plan.has_value());
        const auto after = accessesAfterFrame(declarations, *plan);
        REQUIRE(after.size() == 2);
        CHECK(after[1] == access::sampledFragment);
        CHECK(after[0] == access::sampledFragment);
    }

    TEST_CASE("gives a texture a pass leaves in another access that access")
    {
        ResourceDeclarations declarations;
        declarations.beginPass("Chain");
        declarations.addTexture("Mips", access::storageWriteCompute, color, access::sampledCompute);

        const auto plan = compilePlan(declarations);
        REQUIRE(plan.has_value());
        CHECK(accessesAfterFrame(declarations, *plan)[0] == access::sampledCompute);
    }

    TEST_CASE("leaves out reads of a history pair's previous image and the host's accesses")
    {
        ResourceDeclarations declarations;
        declarations.beginPass("Accumulate");
        declarations.addTexture("History", access::storageWriteCompute, { .format = Format::RGBA16_SFLOAT, .lifetime = Lifetime::History });
        declarations.addHistoryReference("History", access::sampledCompute);
        declarations.addBuffer("Upload", access::hostWrite, { .size = 64, .perFrame = true });
        declarations.beginPass("Read");
        declarations.addReference("Upload", access::shaderRead);
        declarations.addBuffer("Written", access::hostWrite, small);

        const auto plan = compilePlan(declarations);
        REQUIRE(plan.has_value());
        const auto after = accessesAfterFrame(declarations, *plan);
        CHECK(after[0] == access::storageWriteCompute);
        CHECK(after[2] == access::shaderRead);
        CHECK_FALSE(after[4].has_value());
    }

    TEST_CASE("gives an imported texture its after access")
    {
        ResourceDeclarations declarations;
        declarations.beginPass("Draw");
        declarations.importTexture("Target", access::colorAttachment, { .format = Format::RGBA8_UNORM, .after = access::transferSrc });

        const auto plan = compilePlan(declarations);
        REQUIRE(plan.has_value());
        CHECK(accessesAfterFrame(declarations, *plan)[0] == access::transferSrc);
    }
}
