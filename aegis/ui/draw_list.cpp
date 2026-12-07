module aegis.ui;
import std;
import aegis.assets.data;
import aegis.math;

namespace aegis::ui
{
namespace
{
auto scaled(const Sides& sides, float scale) -> Sides
{
    return { sides.left * scale, sides.top * scale, sides.right * scale, sides.bottom * scale };
}

auto intersect(const Rect& a, const Rect& b) -> Rect
{
    const float left = std::max(a.left(), b.left());
    const float top = std::max(a.top(), b.top());
    const float right = std::min(a.right(), b.right());
    const float bottom = std::min(a.bottom(), b.bottom());
    return { .position = { left, top }, .size = { std::max(right - left, 0.0f), std::max(bottom - top, 0.0f) } };
}
}

void DrawList::clear()
{
    m_commands.clear();
    m_clips.clear();
}

auto DrawList::textureSize(const assets::AssetRef<assets::Texture>& texture) const -> std::optional<math::Float2>
{
    return m_textureSize ? m_textureSize(texture) : std::nullopt;
}

void DrawList::addStyleBox(const Rect& rect, const StyleBox& box)
{
    if (const auto* flat = std::get_if<FlatStyleBox>(&box))
    {
        FlatStyleBox pixels = *flat;
        const Corners& radius = flat->cornerRadius;
        pixels.cornerRadius = { radius.topLeft * m_scale, radius.topRight * m_scale, radius.bottomRight * m_scale, radius.bottomLeft * m_scale };
        pixels.borderWidth *= m_scale;
        pixels.shadowSize *= m_scale;
        pixels.shadowOffset = pixels.shadowOffset * m_scale;
        pixels.contentMargins = scaled(flat->contentMargins, m_scale);
        m_commands.emplace_back(DrawStyleBox{ .rect = rect, .box = pixels });
        return;
    }
    const auto& texture = std::get<TextureStyleBox>(box);
    if (texture.texture.state() == assets::AssetState::Pending)
        return;
    TextureStyleBox pixels = texture;
    pixels.contentMargins = scaled(texture.contentMargins, m_scale);
    m_commands.emplace_back(DrawStyleBox{ .rect = rect, .box = std::move(pixels) });
}

void DrawList::addTexture(const Rect& rect, const assets::AssetRef<assets::Texture>& texture, const math::Float4& tint)
{
    if (texture.state() == assets::AssetState::Pending)
        return;
    m_commands.emplace_back(DrawTexture{ .rect = rect, .texture = texture, .tint = tint });
}

void DrawList::addText(math::Float2 origin, const TextLayout& layout, const assets::AssetRef<Font>& font, float fontSize, const math::Float4& color,
    const math::Float4& outlineColor, float outlineSize)
{
    if (!font || layout.glyphs.empty())
        return;
    DrawGlyphs glyphs{ .font = font, .fontSize = fontSize * m_scale, .color = color, .outlineColor = outlineColor, .outlineSize = outlineSize * m_scale };
    glyphs.glyphs.reserve(layout.glyphs.size());
    for (const GlyphQuad& quad : layout.glyphs)
    {
        GlyphQuad placed = quad;
        placed.rect = Rect{ .position = origin + quad.rect.position * m_scale, .size = quad.rect.size * m_scale };
        glyphs.glyphs.push_back(placed);
    }
    m_commands.emplace_back(std::move(glyphs));
}

void DrawList::pushClip(const Rect& rect)
{
    const Rect clip = m_clips.empty() ? rect : intersect(m_clips.back(), rect);
    m_clips.push_back(clip);
    m_commands.emplace_back(PushClip{ .rect = clip });
}

void DrawList::popClip()
{
    if (m_clips.empty())
        return;
    m_clips.pop_back();
    m_commands.emplace_back(PopClip{});
}
}
