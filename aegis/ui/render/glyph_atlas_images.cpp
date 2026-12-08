module;
#include <cassert>

module aegis.ui.render;
import std;
import aegis.render_graph;
import aegis.rhi;
import aegis.ui;

namespace aegis::ui
{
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
            const bool changed = atlas.takeChangedRegion().has_value();
            const bool grew = atlas.width() != entry.image.width || atlas.height() != entry.image.height;
            if (!added && !changed && !grew)
                continue;
            if (auto done = upload(*font, entry); !done)
                return done;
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

    // A new image each time rather than an upload into the old one: a frame in flight may still sample that, and the
    // upload's copy would race it. The old one is freed once the GPU is done with it.
    const auto pixels = std::as_bytes(atlas.pixels());
    const auto finalState = rhi::ResourceState::shaderRead(rhi::ShaderStage::Fragment);
    auto queued = m_device->upload(texture->image, pixels, false, finalState);
    if (!queued && queued.error().code == rhi::ErrorCode::NotReady)
    {
        // The staging ring is full: submit what it holds, which frees space once the GPU is done, and try once more.
        if (auto flushed = m_device->flushUploads(); !flushed)
        {
            rhi::freeTexture(*m_device, *texture);
            return render_graph::makeError(flushed.error(), "Submitting uploads to make room for a glyph atlas");
        }
        queued = m_device->upload(texture->image, pixels, false, finalState);
    }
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

auto GlyphAtlasImages::free(Entry& entry) -> void
{
    if (m_device && m_device->isAlive(entry.texture.image))
        rhi::freeTexture(*m_device, entry.texture);
    entry.texture = {};
    entry.image = {};
}
}
