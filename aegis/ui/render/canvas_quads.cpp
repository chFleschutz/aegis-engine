module aegis.ui.render;
import std;
import aegis.assets.data;
import aegis.math;
import aegis.rhi;
import aegis.ui;

namespace aegis::ui::detail
{
namespace
{
auto intersect(const Rect& a, const Rect& b) -> Rect
{
    const float left = std::max(a.left(), b.left());
    const float top = std::max(a.top(), b.top());
    const float right = std::min(a.right(), b.right());
    const float bottom = std::min(a.bottom(), b.bottom());
    return { .position = { left, top }, .size = { std::max(right - left, 0.0f), std::max(bottom - top, 0.0f) } };
}

auto flatQuad(const Rect& rect, const FlatStyleBox& box) -> CanvasQuad
{
    const Corners& radius = box.cornerRadius;
    return CanvasQuad{
        .position = rect.position,
        .size = rect.size,
        .color = box.fillColor,
        .secondColor = box.borderColor,
        .shadowColor = box.shadowColor,
        .corners = { radius.topLeft, radius.topRight, radius.bottomRight, radius.bottomLeft },
        .shadowOffset = box.shadowOffset,
        .borderWidth = box.borderWidth,
        .shadowSize = box.shadowSize,
        .kind = CanvasQuadKind::Flat,
    };
}

// A texture over 'rect', cut into nine slices at 'slices' (the texture's pixels from each edge), whose corners take
// 'scale' screen pixels per texture pixel. Margins wider or taller than the rectangle shrink to fit, keeping their ratio.
auto textureQuad(const Rect& rect, const CanvasTexture& texture, const Sides& slices, float scale, const math::Float4& tint) -> CanvasQuad
{
    const math::Float2 size{ std::max(texture.size.x, 1.0f), std::max(texture.size.y, 1.0f) };
    const auto fit = [](float first, float second, float length) {
        const float sum = first + second;
        return sum > length && sum > 0.0f ? length / sum : 1.0f;
    };
    const float fitX = fit(slices.left * scale, slices.right * scale, rect.size.x);
    const float fitY = fit(slices.top * scale, slices.bottom * scale, rect.size.y);
    return CanvasQuad{
        .position = rect.position,
        .size = rect.size,
        .color = tint,
        .corners = { slices.left * scale * fitX, slices.top * scale * fitY, slices.right * scale * fitX, slices.bottom * scale * fitY },
        .uv = { slices.left / size.x, slices.top / size.y, slices.right / size.x, slices.bottom / size.y },
        .kind = CanvasQuadKind::Texture,
        .image = texture.descriptor,
    };
}

auto findTexture(const std::unordered_map<const assets::Texture*, CanvasTexture>& textures, const assets::AssetRef<assets::Texture>& texture)
    -> const CanvasTexture*
{
    const auto found = textures.find(texture.get());
    return texture && found != textures.end() ? &found->second : nullptr;
}

// Packs one draw list's commands, appending draws as the clip changes.
class Packer
{
public:
    Packer(const std::unordered_map<const assets::Texture*, CanvasTexture>& textures, const AtlasLookup& atlases, CanvasQuads& out) :
        m_textures{ textures },
        m_atlases{ atlases },
        m_out{ out }
    {
    }

    auto pack(const DrawList& list) -> void
    {
        m_clips.clear();
        startDraw();
        for (const DrawCommand& command : list.commands())
            std::visit([&](const auto& value) { add(value, list.scale()); }, command);
    }

private:
    auto add(const DrawStyleBox& command, float scale) -> void
    {
        if (const auto* flat = std::get_if<FlatStyleBox>(&command.box))
        {
            push(flatQuad(command.rect, *flat));
            return;
        }
        const auto& box = std::get<TextureStyleBox>(command.box);
        if (const auto* texture = findTexture(m_textures, box.texture))
            push(textureQuad(command.rect, *texture, box.sliceMargins, scale, box.tint));
    }

    auto add(const DrawTexture& command, float /*scale*/) -> void
    {
        if (const auto* texture = findTexture(m_textures, command.texture))
            push(textureQuad(command.rect, *texture, {}, 1.0f, command.tint));
    }

    auto add(const DrawGlyphs& command, float /*scale*/) -> void
    {
        const Font* font = command.font.get();
        if (!font)
            return;
        const auto atlas = m_atlases ? m_atlases(*font) : std::nullopt;
        if (!atlas || atlas->width <= 0 || atlas->height <= 0)
            return;
        const math::Float2 atlasSize{ static_cast<float>(atlas->width), static_cast<float>(atlas->height) };
        for (const GlyphQuad& glyph : command.glyphs)
        {
            if (glyph.atlasRect.isEmpty())
                continue;
            const math::Float2 topLeft{ static_cast<float>(glyph.atlasRect.x), static_cast<float>(glyph.atlasRect.y) };
            const math::Float2 extent{ static_cast<float>(glyph.atlasRect.width), static_cast<float>(glyph.atlasRect.height) };
            const math::Float2 uvMin = topLeft / atlasSize;
            const math::Float2 uvMax = (topLeft + extent) / atlasSize;
            push(CanvasQuad{
                .position = glyph.rect.position,
                .size = glyph.rect.size,
                .color = command.color,
                .secondColor = command.outlineColor,
                .uv = { uvMin.x, uvMin.y, uvMax.x, uvMax.y },
                .borderWidth = command.outlineSize,
                .kind = CanvasQuadKind::Glyph,
                .image = atlas->descriptor,
            });
        }
    }

    auto add(const PushClip& command, float /*scale*/) -> void
    {
        m_clips.push_back(m_clips.empty() ? command.rect : intersect(m_clips.back(), command.rect));
        startDraw();
    }

    auto add(const PopClip& /*command*/, float /*scale*/) -> void
    {
        if (m_clips.empty())
            return;
        m_clips.pop_back();
        startDraw();
    }

    auto clip() const -> std::optional<Rect>
    {
        return m_clips.empty() ? std::nullopt : std::optional{ m_clips.back() };
    }

    // Starts a draw under the current clip. A draw that got no quads is dropped, and a draw under the same clip as the
    // one before (a push and its pop with nothing between) carries on with that one.
    auto startDraw() -> void
    {
        if (!m_out.draws.empty() && m_out.draws.back().quadCount == 0)
            m_out.draws.pop_back();
        if (!m_out.draws.empty() && m_out.draws.back().clip == clip())
            return;
        m_out.draws.push_back(CanvasDraw{ .firstQuad = static_cast<std::uint32_t>(m_out.quads.size()), .clip = clip() });
    }

    // Appends `quad` to the current draw, or to a new one under the same clip when its vertex count differs
    auto push(const CanvasQuad& quad) -> void
    {
        const std::uint32_t vertices = verticesPerQuad(quad.kind);
        if (CanvasDraw& draw = m_out.draws.back(); draw.quadCount == 0)
        {
            draw.verticesPerQuad = vertices;
        }
        else if (draw.verticesPerQuad != vertices)
        {
            m_out.draws.push_back(CanvasDraw{ .firstQuad = static_cast<std::uint32_t>(m_out.quads.size()), .verticesPerQuad = vertices, .clip = draw.clip });
        }
        m_out.quads.push_back(quad);
        ++m_out.draws.back().quadCount;
    }

    const std::unordered_map<const assets::Texture*, CanvasTexture>& m_textures;
    const AtlasLookup& m_atlases;
    CanvasQuads& m_out;
    std::vector<Rect> m_clips;
};
}

auto packCanvasQuads(std::span<const DrawList* const> drawLists, const std::unordered_map<const assets::Texture*, CanvasTexture>& textures,
    const AtlasLookup& atlases, CanvasQuads& out) -> void
{
    out.clear();
    Packer packer{ textures, atlases, out };
    for (const DrawList* list : drawLists)
    {
        if (list)
            packer.pack(*list);
    }
    // A draw started last that got no quads draws nothing.
    if (!out.draws.empty() && out.draws.back().quadCount == 0)
        out.draws.pop_back();
}

auto scissorRect(const std::optional<Rect>& clip, rhi::Extent2D extent) -> rhi::Rect2D
{
    if (!clip)
        return { .extent = extent };
    const auto edge = [](float value, std::uint32_t limit) {
        return static_cast<std::uint32_t>(std::clamp(value, 0.0f, static_cast<float>(limit)));
    };
    const std::uint32_t left = edge(std::floor(clip->left()), extent.x);
    const std::uint32_t top = edge(std::floor(clip->top()), extent.y);
    const std::uint32_t right = edge(std::ceil(clip->right()), extent.x);
    const std::uint32_t bottom = edge(std::ceil(clip->bottom()), extent.y);
    if (right <= left || bottom <= top || clip->size.x <= 0.0f || clip->size.y <= 0.0f)
        return { .x = left, .y = top, .extent = { 0, 0 } };
    return { .x = left, .y = top, .extent = { right - left, bottom - top } };
}
}
