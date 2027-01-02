module aegis.test;

import std;
import aegis.assets;
import aegis.assets.data;
import aegis.math;
import aegis.render_graph;
import aegis.render_passes;
import aegis.renderer;
import aegis.rhi;
import aegis.ui;
import aegis.ui.render;

namespace aegis::test
{
namespace
{
using math::Float4;

// What "Final" is cleared to. The offscreen target is RGBA8_UNORM, which doesn't encode on write, so "Final" holds
// encoded values and the canvas pass encodes its colors before blending.
constexpr Float4 backgroundEncoded{ 0.10f, 0.12f, 0.16f, 1.0f };

// The fixed draw list, in pixels of the canvasExtent target.
constexpr ui::Rect flatRect{ .position = { 24.0f, 24.0f }, .size = { 200.0f, 120.0f } };
constexpr float flatRadius{ 24.0f };
constexpr float flatBorder{ 6.0f };
constexpr ui::Rect sliceRect{ .position = { 256.0f, 24.0f }, .size = { 200.0f, 120.0f } };
// A 32x32 texture: an 8-pixel green frame around magenta, cut at the frame
constexpr std::uint32_t sliceTextureSize{ 32 };
constexpr float sliceMargin{ 8.0f };
constexpr math::Float2 largeTextOrigin{ 24.0f, 176.0f };
constexpr float largeTextSize{ 48.0f };
constexpr math::Float2 smallTextOrigin{ 24.0f, 240.0f };
constexpr float smallTextSize{ 16.0f };
// A white box much larger than its clip: only the clip's part shows.
constexpr ui::Rect clipRect{ .position = { 340.0f, 200.0f }, .size = { 110.0f, 80.0f } };
constexpr ui::Rect clippedRect{ .position = { 320.0f, 180.0f }, .size = { 160.0f, 130.0f } };
// A line added halfway through the run, of glyphs outside Latin-1 (which the font renders when it's made), so the atlas
// changes after its image was uploaded.
constexpr std::string_view lateText{ "ĀĒĪŌŪ āēīōū" };
constexpr math::Float2 lateTextOrigin{ 24.0f, 270.0f };
constexpr float lateTextSize{ 32.0f };

auto sliceTexture(rhi::Device& device) -> std::expected<std::shared_ptr<assets::Texture>, std::string>
{
    std::vector<std::byte> pixels;
    for (std::uint32_t y = 0; y < sliceTextureSize; ++y)
    {
        for (std::uint32_t x = 0; x < sliceTextureSize; ++x)
        {
            const auto margin = static_cast<std::uint32_t>(sliceMargin);
            const bool frame = x < margin || y < margin || x >= sliceTextureSize - margin || y >= sliceTextureSize - margin;
            const std::array<std::uint8_t, 4> texel = frame ? std::array<std::uint8_t, 4>{ 0, 255, 0, 255 } : std::array<std::uint8_t, 4>{ 255, 0, 255, 255 };
            for (const auto channel : texel)
                pixels.push_back(std::byte{ channel });
        }
    }
    auto texture = assets::Texture::create(device,
        assets::Texture::Desc{
            .name = "CanvasSlices",
            .extent = { sliceTextureSize, sliceTextureSize, 1 },
            .format = rhi::Format::RGBA8_UNORM,
            .mipLevels = 1,
        },
        pixels);
    if (!texture)
        return std::unexpected{ std::format("Creating the nine-slice texture: {}", assets::describe(texture.error())) };
    return *texture;
}

auto fillDrawList(ui::DrawList& list, const assets::AssetRef<assets::Texture>& slices, const assets::AssetRef<ui::Font>& font) -> void
{
    list.addStyleBox(flatRect, ui::FlatStyleBox{
                                   .fillColor = { 0.05f, 0.20f, 0.60f, 1.0f },
                                   .cornerRadius = { flatRadius, flatRadius, flatRadius, flatRadius },
                                   .borderWidth = flatBorder,
                                   .borderColor = { 1.0f, 0.75f, 0.05f, 1.0f },
                                   .shadowColor = { 0.0f, 0.0f, 0.0f, 0.6f },
                                   .shadowSize = 8.0f,
                                   .shadowOffset = { 4.0f, 6.0f },
                               });
    list.addStyleBox(sliceRect, ui::TextureStyleBox{
                                    .texture = slices,
                                    .sliceMargins = { sliceMargin, sliceMargin, sliceMargin, sliceMargin },
                                });

    const Float4 white{ 1.0f, 1.0f, 1.0f, 1.0f };
    const auto large = ui::TextLayout::create(*font, { .text = "AVATAR To", .fontSize = largeTextSize });
    list.addText(largeTextOrigin, large, font, largeTextSize, white, { 0.0f, 0.0f, 0.0f, 1.0f }, 2.0f);
    const auto small = ui::TextLayout::create(*font, { .text = "Small text, kerned: AV To", .fontSize = smallTextSize });
    list.addText(smallTextOrigin, small, font, smallTextSize, white);

    list.pushClip(clipRect);
    list.addStyleBox(clippedRect, ui::FlatStyleBox{ .fillColor = white });
    list.popClip();
}

// The target of the frame slot 'frameIndex', read back as RGBA8.
auto readTarget(rhi::Device& device, const renderer::Renderer& renderer, std::uint32_t frameIndex) -> std::expected<std::vector<std::byte>, std::string>
{
    const auto& target = renderer.offscreenTarget(frameIndex);
    const auto extent = renderer.extent();
    const auto byteSize = std::size_t{ extent.x } * extent.y * 4;
    auto readback = device.createBuffer({
        .name = "CanvasReadback",
        .size = byteSize,
        .usage = rhi::BufferUsage::TransferDst,
        .memory = rhi::MemoryUsage::CpuRead,
    });
    if (!readback)
        return std::unexpected{ "failed to create the readback buffer" };
    auto pool = device.createCommandPool({ .name = "CanvasReadback", .queueFamily = device.graphicsQueue().family() });
    if (!pool)
        return std::unexpected{ "failed to create a command pool" };
    auto cmd = device.createCommandBuffer({ .name = "CanvasReadback", .pool = *pool });
    if (!cmd)
        return std::unexpected{ "failed to create a command buffer" };
    if (!cmd->begin(true))
        return std::unexpected{ "failed to begin the command buffer" };
    cmd->transitionImageLayout(target.view, rhi::ResourceState::colorAttachment, rhi::ResourceState::copySrc);
    const std::array regions{ rhi::BufferImageCopy{ .extent = rhi::Extent3D{ extent } } };
    cmd->copyImageToBuffer(target.image, device.get(*readback), regions);
    if (!cmd->end())
        return std::unexpected{ "failed to end the command buffer" };
    auto timeline = device.graphicsQueue().submit(*cmd);
    if (!timeline || !device.graphicsQueue().wait(*timeline))
        return std::unexpected{ "failed to submit or wait for the readback" };

    std::vector<std::byte> pixels(byteSize);
    device.get(*readback).read(pixels.data(), byteSize);
    device.free(*readback);
    return pixels;
}

struct Pixel
{
    int r{ 0 };
    int g{ 0 };
    int b{ 0 };
};

class Image
{
public:
    Image(std::span<const std::byte> pixels, rhi::Extent2D extent) :
        m_pixels{ pixels },
        m_extent{ extent }
    {
    }

    [[nodiscard]] auto at(float x, float y) const -> Pixel
    {
        const auto index = (static_cast<std::size_t>(y) * m_extent.x + static_cast<std::size_t>(x)) * 4;
        return { std::to_integer<int>(m_pixels[index]), std::to_integer<int>(m_pixels[index + 1]), std::to_integer<int>(m_pixels[index + 2]) };
    }

    // The pixels in [x0, x1) x [y0, y1) whose every channel is at least 'level'.
    [[nodiscard]] auto countBright(float x0, float y0, float x1, float y1, int level) const -> int
    {
        int count{ 0 };
        for (auto y = static_cast<std::uint32_t>(y0); y < static_cast<std::uint32_t>(y1); ++y)
        {
            for (auto x = static_cast<std::uint32_t>(x0); x < static_cast<std::uint32_t>(x1); ++x)
            {
                const Pixel pixel = at(static_cast<float>(x), static_cast<float>(y));
                count += pixel.r >= level && pixel.g >= level && pixel.b >= level;
            }
        }
        return count;
    }

private:
    std::span<const std::byte> m_pixels;
    rhi::Extent2D m_extent;
};

auto near(const Pixel& pixel, int r, int g, int b, int tolerance) -> bool
{
    return std::abs(pixel.r - r) <= tolerance && std::abs(pixel.g - g) <= tolerance && std::abs(pixel.b - b) <= tolerance;
}

auto describePixel(std::string_view what, float x, float y, const Pixel& pixel) -> std::string
{
    return std::format("{} at ({}, {}) is ({}, {}, {})", what, x, y, pixel.r, pixel.g, pixel.b);
}

// Pixel checks at positions well inside each shape, so a driver's rasterization or filtering differences don't reach them.
auto checkPixels(std::span<const std::byte> pixels, rhi::Extent2D extent) -> std::expected<void, std::string>
{
    const Image image{ pixels, extent };
    const auto background = [](const Pixel& pixel) { return near(pixel, 26, 31, 41, 3); }; // backgroundEncoded
    const auto check = [&](bool ok, std::string_view what, float x, float y) -> std::expected<void, std::string> {
        if (ok)
            return {};
        return std::unexpected{ describePixel(what, x, y, image.at(x, y)) };
    };

    // The rounded box: blue fill in its middle, yellow border on its left edge, background past its rounded corner and
    // the shadow below its bottom edge.
    const float flatCentreX = flatRect.position.x + flatRect.size.x * 0.5f;
    const float flatCentreY = flatRect.position.y + flatRect.size.y * 0.5f;
    if (auto ok = check(near(image.at(flatCentreX, flatCentreY), 63, 124, 203, 6), "The flat box's fill", flatCentreX, flatCentreY); !ok)
        return ok;
    const float borderX = flatRect.position.x + flatBorder * 0.5f;
    if (auto ok = check(near(image.at(borderX, flatCentreY), 255, 225, 63, 6), "The flat box's border", borderX, flatCentreY); !ok)
        return ok;
    const float cornerX = flatRect.position.x + 2.0f;
    const float cornerY = flatRect.position.y + 2.0f;
    if (auto ok = check(background(image.at(cornerX, cornerY)), "The flat box's rounded corner (background)", cornerX, cornerY); !ok)
        return ok;
    const float shadowY = flatRect.bottom() + 4.0f;
    const Pixel shadow = image.at(flatCentreX, shadowY);
    if (auto ok = check(shadow.r < 26 && shadow.g < 31 && shadow.b < 41, "The flat box's shadow (darker than the background)", flatCentreX, shadowY); !ok)
        return ok;

    // The nine-slice box: the stretched middle is magenta, its frame green, kept 8 pixels wide.
    const float sliceCentreX = sliceRect.position.x + sliceRect.size.x * 0.5f;
    const float sliceCentreY = sliceRect.position.y + sliceRect.size.y * 0.5f;
    if (auto ok = check(near(image.at(sliceCentreX, sliceCentreY), 255, 0, 255, 2), "The nine-slice box's middle", sliceCentreX, sliceCentreY); !ok)
        return ok;
    const float frameX = sliceRect.position.x + 1.0f;
    if (auto ok = check(near(image.at(frameX, sliceCentreY), 0, 255, 0, 2), "The nine-slice box's left edge", frameX, sliceCentreY); !ok)
        return ok;
    const float frameY = sliceRect.bottom() - 1.0f;
    if (auto ok = check(near(image.at(sliceCentreX, frameY), 0, 255, 0, 2), "The nine-slice box's bottom edge", sliceCentreX, frameY); !ok)
        return ok;
    const float insideX = sliceRect.position.x + sliceMargin + 40.0f;
    if (auto ok = check(near(image.at(insideX, sliceCentreY), 255, 0, 255, 2), "The nine-slice box just inside its frame", insideX, sliceCentreY); !ok)
        return ok;

    // The text: white pixels in the boxes of both lines, more in the large one.
    const int large = image.countBright(largeTextOrigin.x, largeTextOrigin.y, largeTextOrigin.x + 300.0f, largeTextOrigin.y + largeTextSize * 1.3f, 220);
    const int small = image.countBright(smallTextOrigin.x, smallTextOrigin.y, smallTextOrigin.x + 200.0f, smallTextOrigin.y + smallTextSize * 1.3f, 220);
    if (large < 1500 || small < 150 || small >= large)
        return std::unexpected{ std::format("The text lines have {} (large) and {} (small) white pixels, want over 1500 and over 150, fewer in the small one", large, small) };

    // The late line, drawn from glyphs added to the atlas after its image was made.
    const int late = image.countBright(lateTextOrigin.x, lateTextOrigin.y, lateTextOrigin.x + 280.0f, lateTextOrigin.y + lateTextSize * 1.3f, 220);
    if (late < 300)
        return std::unexpected{ std::format("The late text line has {} white pixels, want over 300", late) };

    // The clipped box: white inside its clip, the background where the box reaches past it.
    const float clipX = clipRect.position.x + clipRect.size.x * 0.5f;
    const float clipY = clipRect.position.y + clipRect.size.y * 0.5f;
    if (auto ok = check(near(image.at(clipX, clipY), 255, 255, 255, 1), "The clipped box inside its clip", clipX, clipY); !ok)
        return ok;
    const float pastX = clipRect.right() + 4.0f;
    if (auto ok = check(background(image.at(pastX, clipY)), "The clipped box right of its clip (background)", pastX, clipY); !ok)
        return ok;
    const float aboveY = clipRect.top() - 4.0f;
    if (auto ok = check(background(image.at(clipX, aboveY)), "The clipped box above its clip (background)", clipX, aboveY); !ok)
        return ok;
    return {};
}
}

auto runCanvas(const Options& options) -> int
{
    auto context = rhi::Context::create({ .appName = "CanvasTest" });
    if (!context)
    {
        std::println("Failed to create the rhi context: {}", rhi::describe(context.error()));
        return 1;
    }
    auto device = (*context)->createDevice({});
    if (!device)
    {
        std::println("Failed to create the rhi device: {}", rhi::describe(device.error()));
        return 1;
    }
    auto rendererCreated = renderer::Renderer::create({ .context = **context, .device = **device, .offscreen = { .extent = canvasExtent } });
    if (!rendererCreated)
    {
        std::println("Failed to create the renderer: {}", renderer::describe(rendererCreated.error()));
        return 1;
    }
    auto& renderer = **rendererCreated;

    int result{ 0 };
    {
        // Everything holding GPU resources lives in this scope, so it goes before the device.
        auto texture = sliceTexture(**device);
        if (!texture)
        {
            std::println("{}", texture.error());
            return 1;
        }
        const auto slices = assets::AssetRef<assets::Texture>::ready(assets::AssetId{ 1 }, *texture);
        const auto font = assets::AssetRef<ui::Font>::ready(assets::AssetId{ 2 }, ui::ControlTree::defaultFont());

        ui::DrawList list;
        fillDrawList(list, slices, font);
        ui::CanvasFrame frame;
        frame.views[0] = { &list };
        frame.textures[slices.get()] = ui::CanvasTexture{
            .descriptor = (*texture)->sampledDescriptor(),
            .size = { static_cast<float>(sliceTextureSize), static_cast<float>(sliceTextureSize) },
        };

        ui::CanvasSource source;
        ui::GlyphAtlasImages atlases;
        render_passes::PipelineLibrary pipelines;
        render_graph::GraphBuilder builder;
        builder.beginScope(render_passes::names::mainView);
        builder.addPass("Canvas Background", [](render_graph::ResourceDeclarations& declarations) {
            const auto final = declarations.addTexture(render_passes::names::finalImage, render_graph::access::colorAttachment,
                { .format = rhi::Format::RGBA16_SFLOAT, .usage = rhi::ImageUsage::TransferSrc });
            return [final](render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) {
                const rhi::ClearColor clear{ backgroundEncoded.x, backgroundEncoded.y, backgroundEncoded.z, backgroundEncoded.w };
                std::array attachments{ rhi::Attachment::color(pool.texture(final).view, clear) };
                frameInfo.cmd.beginRendering({ .colorAttachments = attachments });
                frameInfo.cmd.endRendering();
            };
        });
        builder.add<ui::CanvasPass>(source, atlases, pipelines, ui::CanvasPass::Desc{ .view = 0, .targetEncodes = false });
        builder.endScope();
        builder.add<render_passes::PresentPass>(renderer.targetFormat(),
            render_graph::scopedName(render_passes::names::mainView, render_passes::names::finalImage));
        auto graph = render_graph::FrameGraph::create(**device, std::move(builder), renderer.extent(), renderer::Renderer::maxFramesInFlight);
        if (!graph)
        {
            std::println("Failed to compile the canvas graph: {}", render_graph::describe(graph.error()));
            return 1;
        }

        // Halfway through, a line of glyphs the atlas doesn't have yet: the atlas image must take only their region.
        const std::uint32_t lateFrame = options.frames / 2;
        const auto atlasBytes = static_cast<std::uint64_t>(font->atlas().width()) * static_cast<std::uint64_t>(font->atlas().height());
        std::optional<ui::AtlasImage> imageBefore;
        std::uint64_t bytesBefore{ 0 };

        std::uint32_t lastFrame{ 0 };
        for (std::uint32_t i = 0; i < options.frames; ++i)
        {
            if (auto flushed = (*device)->flushUploads(); !flushed)
            {
                std::println("Flushing uploads failed: {}", rhi::describe(flushed.error()));
                result = 1;
                break;
            }
            if (i == lateFrame)
            {
                imageBefore = atlases.find(*font);
                bytesBefore = (*device)->queuedUploadBytes();
                const auto late = ui::TextLayout::create(*font, { .text = std::string{ lateText }, .fontSize = lateTextSize });
                list.addText(lateTextOrigin, late, font, lateTextSize, { 1.0f, 1.0f, 1.0f, 1.0f });
            }
            const auto bound = source.bind(frame);
            if (auto prepared = (*graph)->prepare(); !prepared)
            {
                std::println("Preparing a frame failed: {}", render_graph::describe(prepared.error()));
                result = 1;
                break;
            }
            if (i == lateFrame)
            {
                const auto imageAfter = atlases.find(*font);
                const auto uploadedBytes = (*device)->queuedUploadBytes() - bytesBefore;
                if (!imageBefore || !imageAfter || imageAfter->descriptor.index != imageBefore->descriptor.index)
                {
                    std::println("Canvas check failed: adding glyphs to the atlas made it a new image, want the region uploaded into the old one");
                    result = 1;
                    break;
                }
                if (uploadedBytes == 0 || uploadedBytes >= atlasBytes)
                {
                    std::println("Canvas check failed: adding glyphs uploaded {} bytes of the {}-byte atlas, want only their region", uploadedBytes, atlasBytes);
                    result = 1;
                    break;
                }
            }
            auto rendered = renderer.renderFrame([&](const renderer::Renderer::FrameInfo& frameInfo) {
                lastFrame = frameInfo.frameIndex;
                (*graph)->execute(frameInfo.cmd, frameInfo.frameIndex, frameInfo.target);
            });
            if (!rendered)
            {
                std::println("Rendering a frame failed: {}", renderer::describe(rendered.error()));
                result = 1;
                break;
            }
        }
        (*device)->waitIdle();

        if (result == 0)
        {
            if (atlases.size() != 1)
            {
                std::println("Canvas check failed: {} glyph atlas images, want 1 (the default font's)", atlases.size());
                result = 1;
            }
            auto pixels = readTarget(**device, renderer, lastFrame);
            if (!pixels)
            {
                std::println("Reading the canvas back failed: {}", pixels.error());
                result = 1;
            }
            else
            {
                const auto extent = renderer.extent();
                if (!options.screenshot.empty())
                {
                    if (auto saved = savePng(options.screenshot, *pixels, extent); saved)
                    {
                        std::println("Screenshot saved: {}", options.screenshot);
                    }
                    else
                    {
                        std::println("{}", saved.error());
                        result = 1;
                    }
                }
                if (!options.compare.empty())
                {
                    if (auto matched = compareToReference(options, *pixels, extent, (*device)->isSoftware()); !matched)
                    {
                        std::println("Canvas check failed: {}", matched.error());
                        result = 1;
                    }
                }
                if (auto checked = checkPixels(*pixels, extent); !checked)
                {
                    std::println("Canvas check failed: {}", checked.error());
                    result = 1;
                }
                else
                {
                    std::println("Canvas verified: a rounded box with a border and a shadow, a nine-slice box, two text sizes, a line of glyphs added to the atlas as a region and a clipped box");
                }
            }
        }
    }

    if (const auto errors = rhi::Context::validationErrorCount(); errors > 0)
    {
        std::println("Validation failed: {} errors reported (see stderr)", errors);
        return 1;
    }
    return result;
}
}
