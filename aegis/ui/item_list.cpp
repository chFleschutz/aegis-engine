module aegis.ui;
import std;
import aegis.assets.data;
import aegis.math;

namespace aegis::ui
{
namespace
{
// Content that is larger than the viewport by less than this many pixels fits, as in a ScrollContainer
constexpr float fitTolerance = 0.5f;

// `rect` (pixels) less `margins` (UI units) on each edge, never below a size of zero
auto inset(const Rect& rect, const Sides& margins, float scale) -> Rect
{
    const math::Float2 start{ rect.left() + margins.left * scale, rect.top() + margins.top * scale };
    const math::Float2 size{ rect.size.x - (margins.left + margins.right) * scale, rect.size.y - (margins.top + margins.bottom) * scale };
    return Rect{ .position = start, .size = math::max(size, math::Float2{}) };
}

auto inside(const Rect& rect, math::Float2 point) -> bool
{
    return point.x >= rect.left() && point.x < rect.right() && point.y >= rect.top() && point.y < rect.bottom();
}
}

ItemList::ItemList()
{
    setMouseFilter(MouseFilter::Stop);
    setFocusMode(FocusMode::All);
}

void ItemList::setItems(std::vector<std::string> items)
{
    m_items = std::move(items);
    m_rowTexts.clear();
    m_pressedRow = -1;
}

auto ItemList::itemsText() const -> std::string
{
    std::string text;
    for (std::size_t i = 0; i < m_items.size(); ++i)
    {
        if (i > 0)
            text += '\n';
        text += m_items[i];
    }
    return text;
}

void ItemList::setItemsText(std::string_view text)
{
    std::vector<std::string> items;
    while (!text.empty())
    {
        const std::size_t end = text.find('\n');
        items.emplace_back(text.substr(0, end));
        text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
    }
    setItems(std::move(items));
}

void ItemList::ensureVisible(std::int32_t index)
{
    if (index < 0 || index >= count())
        return;
    const float rowHeight = m_rowHeight > 0.0f ? m_rowHeight : this->rowHeight();
    const float viewport = m_bar.viewportSize();
    const float start = static_cast<float>(static_cast<double>(index) * rowHeight);
    const float end = start + rowHeight;
    // Between these offsets the row is whole in the viewport or, when it is the larger, covers it
    const float low = std::min(start, end - viewport);
    const float high = std::max(start, end - viewport);
    m_bar.setOffset(std::clamp(m_bar.offset(), low, high));
}

auto ItemList::rowHeight() const -> float
{
    const assets::AssetRef<Font> font = themeFont();
    const float line = font ? font->lineHeight() * themeFontSize() : 0.0f;
    return line + 2.0f * itemMargin();
}

auto ItemList::visibleRows() const -> std::pair<std::int32_t, std::int32_t>
{
    if (m_rowHeight <= 0.0f || m_scale <= 0.0f || m_items.empty())
        return { 0, 0 };
    const double offset = std::max(m_bar.offset(), 0.0f);
    const double viewport = m_rowsRect.size.y / m_scale;
    const double rows = static_cast<double>(m_items.size());
    const double first = std::clamp(std::floor(offset / m_rowHeight), 0.0, rows);
    const double end = std::clamp(std::ceil((offset + viewport) / m_rowHeight), first, rows);
    return { static_cast<std::int32_t>(first), static_cast<std::int32_t>(end) };
}

auto ItemList::itemAt(math::Float2 position) const -> std::int32_t
{
    if (m_rowHeight <= 0.0f || m_scale <= 0.0f || !inside(m_rowsRect, position))
        return -1;
    const double content = (position.y - m_rowsRect.top()) / m_scale + std::max(m_bar.offset(), 0.0f);
    const double row = std::floor(content / m_rowHeight);
    return row < static_cast<double>(m_items.size()) ? static_cast<std::int32_t>(row) : -1;
}

auto ItemList::keysRead() const -> InputKey
{
    return InputKey::Up | InputKey::Down | InputKey::Home | InputKey::End | InputKey::PageUp | InputKey::PageDown | InputKey::Enter;
}

auto ItemList::itemMargin() const -> float
{
    return themeConstant("itemMargin").value_or(4.0f);
}

auto ItemList::pageRows() const -> std::int32_t
{
    if (m_rowHeight <= 0.0f)
        return 1;
    return std::max(static_cast<std::int32_t>(m_bar.viewportSize() / m_rowHeight), 1);
}

void ItemList::select(std::int32_t index, InputResponse& response)
{
    if (index != m_selected)
    {
        m_selected = index;
        emit(response, ControlEventKind::ValueChanged, static_cast<float>(index));
    }
    ensureVisible(index);
}

auto ItemList::contentMinimumSize() const -> math::Float2
{
    const StyleBox* panel = themeStyleBox("panel", ControlState::Normal);
    const Sides margins = panel ? contentMargins(*panel) : Sides{};
    return {
        4.0f * themeFontSize() + ScrollBar::width(*this) + margins.left + margins.right,
        rowHeight() + margins.top + margins.bottom,
    };
}

void ItemList::placeChildren(float scale)
{
    m_scale = scale;
    if (m_selected < -1 || m_selected >= count())
        m_selected = -1;

    const StyleBox* panel = themeStyleBox("panel", ControlState::Normal);
    m_contentRect = panel ? inset(rect(), contentMargins(*panel), scale) : rect();
    m_rowHeight = rowHeight();

    const float content = static_cast<float>(static_cast<double>(m_items.size()) * m_rowHeight);
    const float viewport = scale > 0.0f ? m_contentRect.size.y / scale : 0.0f;
    const bool overflows = content * scale > m_contentRect.size.y + fitTolerance;
    m_bar.setRange(overflows ? content : 0.0f, viewport);

    m_rowsRect = m_contentRect;
    if (overflows)
    {
        const float bar = std::min(ScrollBar::width(*this) * scale, m_contentRect.size.x);
        m_rowsRect.size.x -= bar;
        m_bar.show(Rect{ .position = { m_rowsRect.right(), m_contentRect.top() }, .size = { bar, m_contentRect.size.y } });
    }
    else
    {
        m_bar.hide();
    }
    Control::placeChildren(scale);
}

void ItemList::pointerPressed(math::Float2 position, std::uint32_t clicks, InputModifiers modifiers, InputResponse& response)
{
    static_cast<void>(modifiers);
    m_pointer = position;
    if (m_bar.pointerPressed(position))
    {
        m_pressedRow = -1;
        return;
    }
    const std::int32_t row = itemAt(position);
    const bool again = clicks >= 2 && row >= 0 && row == m_pressedRow;
    m_pressedRow = row;
    if (row < 0)
        return;
    select(row, response);
    if (again)
        emit(response, ControlEventKind::ItemActivated, static_cast<float>(row));
}

void ItemList::pointerDragged(math::Float2 position, InputResponse& response)
{
    static_cast<void>(response);
    m_pointer = position;
    m_bar.pointerDragged(position);
}

void ItemList::pointerReleased(bool over, InputResponse& response)
{
    static_cast<void>(over);
    static_cast<void>(response);
    m_bar.pointerReleased();
}

void ItemList::pointerMoved(math::Float2 position)
{
    m_pointer = position;
    m_bar.pointerMoved(position);
}

auto ItemList::wheelMoved(math::Float2 steps, InputModifiers modifiers) -> bool
{
    // Shift turns the wheel sideways, which the list doesn't scroll: a container around it may
    if (modifiers.shift || steps.y == 0.0f)
        return false;
    // A wheel turned away from the user (positive y) scrolls up, towards a smaller offset
    return m_bar.scrollBy(-steps.y * ScrollBar::step(*this));
}

void ItemList::keyPressed(InputKey key, InputModifiers modifiers, InputResponse& response)
{
    static_cast<void>(modifiers);
    const std::int32_t items = count();
    if (items == 0)
        return;
    // A selection past the items (set since the last layout) counts as none
    const std::int32_t current = m_selected >= 0 && m_selected < items ? m_selected : -1;
    const auto moveBy = [&](std::int32_t rows) { select(std::clamp(current + rows, 0, items - 1), response); };
    switch (key)
    {
    case InputKey::Up: moveBy(-1); break;
    case InputKey::Down: moveBy(1); break;
    case InputKey::PageUp: moveBy(-pageRows()); break;
    case InputKey::PageDown: moveBy(pageRows()); break;
    case InputKey::Home: select(0, response); break;
    case InputKey::End: select(items - 1, response); break;
    case InputKey::Enter:
        if (current >= 0)
            emit(response, ControlEventKind::ItemActivated, static_cast<float>(current));
        break;
    default: break;
    }
}

void ItemList::layOutRowTexts(std::int32_t first, std::int32_t end, float width) const
{
    const assets::AssetRef<Font> font = themeFont();
    const float fontSize = themeFontSize();
    if (font.get() != m_textFont || fontSize != m_textFontSize || width != m_textWidth)
    {
        m_rowTexts.clear();
        m_textFont = font.get();
        m_textFontSize = fontSize;
        m_textWidth = width;
    }
    if (!font)
    {
        m_rowTexts.clear();
        return;
    }

    // The rows the last draw laid out are consecutive: a row still in view is found by its distance from the first
    std::vector<RowText> previous = std::exchange(m_rowTexts, {});
    const std::int32_t previousFirst = previous.empty() ? 0 : previous.front().index;
    m_rowTexts.reserve(static_cast<std::size_t>(end - first));
    for (std::int32_t index = first; index < end; ++index)
    {
        const std::int32_t at = index - previousFirst;
        if (at >= 0 && at < static_cast<std::int32_t>(previous.size()) && previous[static_cast<std::size_t>(at)].index == index)
        {
            m_rowTexts.push_back(std::move(previous[static_cast<std::size_t>(at)]));
            continue;
        }
        const TextLayoutDesc desc{
            .text = m_items[static_cast<std::size_t>(index)],
            .fontSize = fontSize,
            .box = { width, 0.0f },
            .ellipsis = true,
        };
        m_rowTexts.push_back(RowText{ .index = index, .layout = TextLayout::create(*font, desc) });
    }
}

void ItemList::draw(DrawList& list) const
{
    const float scale = list.scale();
    if (const StyleBox* panel = themeStyleBox("panel"))
        list.addStyleBox(rect(), *panel);

    const auto [first, end] = visibleRows();
    if (first < end && scale > 0.0f)
    {
        list.pushClip(m_rowsRect);
        const float margin = itemMargin();
        const float textWidth = m_rowsRect.size.x / scale - margin;
        if (textWidth > 0.0f)
            layOutRowTexts(first, end, textWidth);
        else
            m_rowTexts.clear();

        const assets::AssetRef<Font> font = themeFont();
        const float fontSize = themeFontSize();
        const math::Float4 white{ 1.0f, 1.0f, 1.0f, 1.0f };
        const math::Float4 fontColor = themeColor("fontColor").value_or(white);
        const math::Float4 selectedColor = themeColor("fontSelectedColor").value_or(fontColor);
        const math::Float4 outlineColor = themeColor("fontOutlineColor").value_or(math::Float4{});
        const float outlineSize = themeConstant("outlineSize").value_or(0.0f);
        const StyleBox* hoveredBox = themeStyleBox("hovered");
        const StyleBox* selectedBox = themeStyleBox("selected");
        const std::int32_t hovered = isHovered() && m_pointer ? itemAt(*m_pointer) : -1;

        const double offset = std::max(m_bar.offset(), 0.0f);
        for (std::int32_t index = first; index < end; ++index)
        {
            // In double: far down a long list a row's place is a large number less another
            const float top = m_rowsRect.top() + static_cast<float>((static_cast<double>(index) * m_rowHeight - offset) * scale);
            const Rect row{ .position = { m_rowsRect.left(), top }, .size = { m_rowsRect.size.x, m_rowHeight * scale } };
            if (index == m_selected && selectedBox)
                list.addStyleBox(row, *selectedBox);
            if (index == hovered && hoveredBox)
                list.addStyleBox(row, *hoveredBox);
            if (m_rowTexts.empty())
                continue;
            const TextLayout& text = m_rowTexts[static_cast<std::size_t>(index - first)].layout;
            list.addText({ row.left() + margin * scale, row.top() + margin * scale }, text, font, fontSize, index == m_selected ? selectedColor : fontColor,
                outlineColor, outlineSize);
        }
        list.popClip();
    }

    m_bar.draw(*this, list);
    if (hasFocus())
    {
        if (const StyleBox* focus = themeStyleBox("focus"))
            list.addStyleBox(rect(), *focus);
    }
}
}
