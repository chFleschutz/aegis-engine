module;
#include <cassert>

module aegis.ui.render;
import std;
import aegis.render_graph;
import aegis.rhi;
import aegis.ui;

namespace aegis::ui
{
namespace
{
// Queues an upload through 'queue'. When the staging ring is full, submits what it holds, which frees space once the
// GPU is done, and tries once more.
auto queueUpload(rhi::Device& device, std::invocable auto queue) -> std::expected<void, rhi::Error>
{
    auto queued = queue();
    if (queued || queued.error().code != rhi::ErrorCode::NotReady)
        return queued;
    if (auto flushed = device.flushUploads(); !flushed)
        return std::unexpected{ flushed.error() };
    return queue();
}

constexpr auto atlasState = rhi::ResourceState::shaderRead(rhi::ShaderStage::Fragment);
}

GlyphAtlasImages::~GlyphAtlasImages()
{
    for (auto& [font, entry] : m_images)
        free(entry);
}

auto GlyphAtlasImages::update(rhi::Device& device, std::span<const DrawList* const> drawLists) -> std::expected<void, render_graph::Error>
{
    assert((!m_device || m_device == &device) && "GlyphAtlasImages serves one device");
    m_device = &device;

    // A freed font's image goes, before a new font at its address could take it for its own.
    std::erase_if(m_images, [this](auto& item) {
        if (!item.second.font.expired())
            return false;
        free(item.second);
        return true;
    });

    bool uploaded{ false };
    for (const DrawList* list : drawLists)
    {
        if (!list)
            continue;
        for (const DrawCommand& command : list->commands())
        {
            const auto* glyphs = std::get_if<DrawGlyphs>(&command);
            if (!glyphs)
                continue;
            const auto font = glyphs->font.shared();
            if (!font)
                continue;
            auto [found, added] = m_images.try_emplace(font.get());
            Entry& entry = found->second;
            GlyphAtlas& atlas = font->atlas();
            if (added)
                entry.font = font;
            // A new image holds the whole atlas, so what changed before it doesn't matter.
            const auto changed = atlas.takeChangedRegion();
            const bool grew = atlas.width() != entry.image.width || atlas.height() != entry.image.height;
            if (added || grew)
            {
                if (auto done = upload(*font, entry); !done)
                    return done;
            }
            else if (changed && !changed->isEmpty())
            {
                if (auto done = uploadRegion(*font, entry, *changed); !done)
                    return done;
            }
            else
            {
                continue;
            }
            uploaded = true;
        }
    }

    if (uploaded)
    {
        if (auto flushed = device.flushUploads(); !flushed)
            return render_graph::makeError(flushed.error(), "Submitting the glyph atlases' uploads");
    }
    return {};
}

auto GlyphAtlasImages::find(const Font& font) const -> std::optional<AtlasImage>
{
    const auto found = m_images.find(&font);
    if (found == m_images.end() || found->second.font.expired())
        return std::nullopt;
    return found->second.image;
}

auto GlyphAtlasImages::upload(Font& font, Entry& entry) -> std::expected<void, render_graph::Error>
{
    const GlyphAtlas& atlas = font.atlas();
    const rhi::Extent3D extent{ static_cast<std::uint32_t>(atlas.width()), static_cast<std::uint32_t>(atlas.height()), 1 };
    auto texture = rhi::createTexture(*m_device, {
                                                     .name = "GlyphAtlas",
                                                     .extent = extent,
                                                     .format = rhi::Format::R8_UNORM,
                                                     .usage = rhi::ImageUsage::Sampled | rhi::ImageUsage::TransferDst,
                                                 });
    if (!texture)
        return render_graph::makeError(render_graph::ErrorCode::ResourceCreationFailed,
            std::format("The {}x{} image of a glyph atlas", atlas.width(), atlas.height()), texture.error());

    // The old image, if any, is freed once the GPU is done with it.
    const auto pixels = std::as_bytes(atlas.pixels());
    auto queued = queueUpload(*m_device, [&] { return m_device->upload(texture->image, pixels, false, atlasState); });
    if (!queued)
    {
        rhi::freeTexture(*m_device, *texture);
        return render_graph::makeError(render_graph::ErrorCode::ResourceCreationFailed,
            std::format("Uploading the {}x{} glyph atlas", atlas.width(), atlas.height()), queued.error());
    }

    const auto descriptor = m_device->get(texture->view).sampledDescriptor();
    assert(descriptor && "A sampled image has a sampled descriptor");
    free(entry);
    entry.texture = *texture;
    entry.image = AtlasImage{ .descriptor = *descriptor, .width = atlas.width(), .height = atlas.height() };
    return {};
}

auto GlyphAtlasImages::uploadRegion(const Font& font, const Entry& entry, const AtlasRect& region) -> std::expected<void, render_graph::Error>
{
    const GlyphAtlas& atlas = font.atlas();
    assert(region.x >= 0 && region.y >= 0 && region.x + region.width <= atlas.width() && region.y + region.height <= atlas.height() && "A changed region lies in its atlas");

    // The region's rows, tightly packed.
    const auto width = static_cast<std::size_t>(region.width);
    const auto stride = static_cast<std::size_t>(atlas.width());
    const auto pixels = std::as_bytes(atlas.pixels());
    std::vector<std::byte> texels;
    texels.reserve(width * static_cast<std::size_t>(region.height));
    for (std::int32_t row = region.y; row < region.y + region.height; ++row)
        std::ranges::copy(pixels.subspan(static_cast<std::size_t>(row) * stride + static_cast<std::size_t>(region.x), width), std::back_inserter(texels));

    // Into the live image: the transition from the fragment reads orders the copy after those of the frames in flight,
    // which went to the same queue before it, and the frame recorded next samples the new texels.
    const rhi::ImageRegion target{
        .offset = { static_cast<std::uint32_t>(region.x), static_cast<std::uint32_t>(region.y), 0 },
        .extent = { static_cast<std::uint32_t>(region.width), static_cast<std::uint32_t>(region.height), 1 },
    };
    auto queued = queueUpload(*m_device, [&] { return m_device->uploadRegion(entry.texture.image, target, texels, atlasState, atlasState); });
    if (!queued)
        return render_graph::makeError(render_graph::ErrorCode::ResourceCreationFailed,
            std::format("Uploading the {}x{} region at ({}, {}) of a glyph atlas", region.width, region.height, region.x, region.y), queued.error());
    return {};
}

auto GlyphAtlasImages::free(Entry& entry) -> void
{
    if (m_device && m_device->isAlive(entry.texture.image))
        rhi::freeTexture(*m_device, entry.texture);
    entry.texture = {};
    entry.image = {};
}
}
