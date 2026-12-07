module aegis.ui;
import std;
import aegis.math;

namespace aegis::ui
{
void Box::draw(DrawList& list) const
{
    if (const StyleBox* panel = themeStyleBox("panel"))
        list.addStyleBox(rect(), *panel);
}

void TextureRect::draw(DrawList& list) const
{
    const Rect& area = rect();
    if (m_stretch == TextureStretch::Stretch)
    {
        list.addTexture(area, m_texture, m_tint);
        return;
    }
    const std::optional<math::Float2> size = list.textureSize(m_texture);
    if (!size || size->x <= 0.0f || size->y <= 0.0f)
        return;
    math::Float2 drawn = *size * list.scale();
    if (m_stretch == TextureStretch::KeepAspect)
        drawn = *size * std::min(area.size.x / size->x, area.size.y / size->y);
    list.addTexture(Rect{ .position = area.position + (area.size - drawn) * 0.5f, .size = drawn }, m_texture, m_tint);
}

auto ProgressBar::ratio() const -> float
{
    if (!(m_maximum > m_minimum))
        return 0.0f;
    return std::clamp((m_value - m_minimum) / (m_maximum - m_minimum), 0.0f, 1.0f);
}

void ProgressBar::draw(DrawList& list) const
{
    const Rect& area = rect();
    if (const StyleBox* background = themeStyleBox("background"))
        list.addStyleBox(area, *background);
    const float filled = ratio();
    if (const StyleBox* fill = themeStyleBox("fill"); fill && filled > 0.0f)
        list.addStyleBox(Rect{ .position = area.position, .size = { area.size.x * filled, area.size.y } }, *fill);

    if (!m_showPercentage || list.scale() <= 0.0f)
        return;
    const assets::AssetRef<Font> font = themeFont();
    if (!font)
        return;
    const float fontSize = themeFontSize();
    const std::string text = std::format("{}%", static_cast<int>(std::round(filled * 100.0f)));
    const TextLayout layout = TextLayout::create(*font, {
                                                            .text = text,
                                                            .fontSize = fontSize,
                                                            .box = area.size / list.scale(),
                                                            .horizontalAlign = HorizontalAlign::Center,
                                                            .verticalAlign = VerticalAlign::Center,
                                                        });
    list.addText(area.position, layout, font, fontSize, themeColor("fontColor").value_or(math::Float4{ 1.0f, 1.0f, 1.0f, 1.0f }),
        themeColor("fontOutlineColor").value_or(math::Float4{}), themeConstant("outlineSize").value_or(0.0f));
}

auto ProgressBar::contentMinimumSize() const -> math::Float2
{
    if (!m_showPercentage)
        return {};
    const assets::AssetRef<Font> font = themeFont();
    return font ? math::Float2{ 0.0f, font->lineHeight() * themeFontSize() } : math::Float2{};
}
}
