module aegis.ui;
import std;
import aegis.math;

namespace aegis::ui
{
void Label::setText(std::string text)
{
    if (text == m_text)
        return;
    m_text = std::move(text);
    invalidate();
}

void Label::setFontSize(float size)
{
    if (size == m_fontSize)
        return;
    m_fontSize = size;
    invalidate();
}

void Label::setHorizontalTextAlign(HorizontalAlign align)
{
    if (align == m_horizontalTextAlign)
        return;
    m_horizontalTextAlign = align;
    m_layout.reset();
}

void Label::setVerticalTextAlign(VerticalAlign align)
{
    if (align == m_verticalTextAlign)
        return;
    m_verticalTextAlign = align;
    m_layout.reset();
}

void Label::setWrap(bool wrap)
{
    if (wrap == m_wrap)
        return;
    m_wrap = wrap;
    invalidate();
}

void Label::setEllipsis(bool ellipsis)
{
    if (ellipsis == m_ellipsis)
        return;
    m_ellipsis = ellipsis;
    invalidate();
}

auto Label::textLayout() const -> const TextLayout&
{
    if (!m_layout)
    {
        const auto& font = ControlTree::defaultFont();
        m_layout = font ? TextLayout::create(*font, desc(m_box)) : TextLayout{};
    }
    return *m_layout;
}

auto Label::contentMinimumSize() const -> math::Float2
{
    if (!m_measured)
    {
        const auto& font = ControlTree::defaultFont();
        if (!font)
        {
            m_measured = math::Float2{};
        }
        else if (m_ellipsis)
        {
            m_measured = math::Float2{ 0.0f, font->lineHeight() * m_fontSize };
        }
        else if (m_wrap)
        {
            const TextLayoutDesc wrapped = desc({ m_box.x, 0.0f });
            m_measured = math::Float2{ 0.0f, TextLayout::create(*font, wrapped).size.y };
        }
        else
        {
            m_measured = TextLayout::create(*font, desc({})).size;
        }
    }
    return *m_measured;
}

void Label::placeChildren(float scale)
{
    const math::Float2 box = scale > 0.0f ? rect().size / scale : math::Float2{};
    if (box != m_box)
    {
        m_box = box;
        m_layout.reset();
        // A wrapping label's height follows its width
        if (m_wrap)
            m_measured.reset();
    }
    Control::placeChildren(scale);
}

void Label::invalidate()
{
    m_layout.reset();
    m_measured.reset();
}

auto Label::desc(math::Float2 box) const -> TextLayoutDesc
{
    return {
        .text = m_text,
        .fontSize = m_fontSize,
        .box = box,
        .horizontalAlign = m_horizontalTextAlign,
        .verticalAlign = m_verticalTextAlign,
        .wrap = m_wrap,
        .ellipsis = m_ellipsis,
    };
}
}
