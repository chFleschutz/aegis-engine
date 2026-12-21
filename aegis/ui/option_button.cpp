module aegis.ui;
import std;
import aegis.assets.data;
import aegis.math;

namespace aegis::ui
{
namespace
{
// U+25BC, a black down-pointing triangle: Inter lacks the smaller U+25BE, so this one is drawn smaller
constexpr std::string_view arrowGlyph{ "\xE2\x96\xBC" };
constexpr float arrowScale = 0.6f;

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

// The OptionButton's list: a single press on an item activates it, as a dropdown's choice is one-shot
class PickList : public ItemList
{
protected:
    void pointerPressed(math::Float2 position, std::uint32_t clicks, InputModifiers modifiers, InputResponse& response) override
    {
        static_cast<void>(clicks);
        // One click each: the list's own second click would activate the item twice
        ItemList::pointerPressed(position, 1, modifiers, response);
        if (const std::int32_t row = itemAt(position); row >= 0)
            emit(response, ControlEventKind::ItemActivated, static_cast<float>(row));
    }
};
}

OptionButton::OptionButton()
{
    setActionMode(ActionMode::Press);
    m_popup = &addInternalChild(std::make_unique<Popup>());
    m_list = &m_popup->addChild(std::make_unique<PickList>());
    m_list->setAnchors(AnchorPreset::FullRect);
}

auto OptionButton::items() const -> std::span<const std::string>
{
    return m_list->items();
}

void OptionButton::setItems(std::vector<std::string> items)
{
    m_list->setItems(std::move(items));
    updateText();
}

auto OptionButton::itemsText() const -> std::string
{
    return m_list->itemsText();
}

void OptionButton::setItemsText(std::string_view text)
{
    m_list->setItemsText(text);
    updateText();
}

void OptionButton::setSelected(std::int32_t index)
{
    m_selected = index;
    updateText();
}

auto OptionButton::themeTypes() const -> std::span<const std::string_view>
{
    // Its own type first: a game's class derived from it, styled as its own type, falls back to Button too
    m_themeTypes = { themeType(), "Button" };
    return m_themeTypes;
}

auto OptionButton::keysRead() const -> InputKey
{
    return InputKey::Up | InputKey::Down | InputKey::Enter | InputKey::Space;
}

auto OptionButton::count() const -> std::int32_t
{
    return static_cast<std::int32_t>(m_list->items().size());
}

void OptionButton::updateText()
{
    setText(m_selected >= 0 && m_selected < count() ? m_list->items()[static_cast<std::size_t>(m_selected)] : std::string{});
}

void OptionButton::pick(std::int32_t index, InputResponse& response)
{
    m_popup->close();
    if (index == m_selected)
        return;
    m_selected = index;
    updateText();
    emit(response, ControlEventKind::ValueChanged, static_cast<float>(index));
}

auto OptionButton::arrow() const -> const TextLayout*
{
    const assets::AssetRef<Font> font = themeFont();
    if (!font)
        return nullptr;
    return &m_arrowText.get(*font, { .text = arrowGlyph, .fontSize = themeFontSize() * arrowScale });
}

auto OptionButton::contentMinimumSize() const -> math::Float2
{
    const assets::AssetRef<Font> font = themeFont();
    const float line = font ? font->lineHeight() * themeFontSize() : 0.0f;
    const TextLayout* layout = arrow();
    const math::Float2 content{ layout ? layout->size.x : 0.0f, std::max(line, layout ? layout->size.y : 0.0f) };
    const StyleBox* normal = themeStyleBox("normal", ControlState::Normal);
    const Sides margins = normal ? contentMargins(*normal) : Sides{};
    return content + math::Float2{ margins.left + margins.right, margins.top + margins.bottom };
}

void OptionButton::placeChildren(float scale)
{
    if (m_selected < -1 || m_selected >= count())
        m_selected = -1;
    updateText();
    BaseButton::placeChildren(scale);
}

void OptionButton::activate(InputResponse& response)
{
    static_cast<void>(response);
    if (m_popup->isOpen())
    {
        m_popup->close();
        return;
    }
    const std::int32_t items = count();
    if (items == 0)
        return;

    const std::int32_t selected = m_selected >= 0 && m_selected < items ? m_selected : -1;
    m_list->setSelected(selected);
    // As many rows as fit `maxVisibleItems`, inside the list's panel
    const auto rows = std::clamp(static_cast<std::int32_t>(themeConstant("maxVisibleItems").value_or(10.0f)), 1, items);
    const StyleBox* panel = m_list->themeStyleBox("panel", ControlState::Normal);
    const Sides margins = panel ? contentMargins(*panel) : Sides{};
    m_list->setCustomMinimumSize({ 0.0f, static_cast<float>(rows) * m_list->rowHeight() + margins.top + margins.bottom });
    m_popup->open(rect());
    m_list->ensureVisible(selected);
}

void OptionButton::pointerPressed(math::Float2 position, std::uint32_t clicks, InputModifiers modifiers, InputResponse& response)
{
    const bool wasOpen = m_popup->isOpen();
    BaseButton::pointerPressed(position, clicks, modifiers, response);
    m_openingPress = !wasOpen && m_popup->isOpen();
    m_pressPosition = position;
    m_pointer = position;
    m_draggedIntoList = false;
}

void OptionButton::pointerDragged(math::Float2 position, InputResponse& response)
{
    BaseButton::pointerDragged(position, response);
    m_pointer = position;
    // The press's own frame comes first, at the press's place, before the tree has placed the popup: only a move counts
    if (m_openingPress && m_popup->isOpen() && position != m_pressPosition && inside(m_list->rect(), position))
        m_draggedIntoList = true;
}

void OptionButton::pointerReleased(bool over, InputResponse& response)
{
    if (!m_openingPress)
    {
        BaseButton::pointerReleased(over, response);
        return;
    }
    m_openingPress = false;
    if (!m_popup->isOpen() || !m_draggedIntoList)
        return;
    if (const std::int32_t row = m_list->itemAt(m_pointer); row >= 0)
        pick(row, response);
}

void OptionButton::keyPressed(InputKey key, InputModifiers modifiers, InputResponse& response)
{
    if (key != InputKey::Up && key != InputKey::Down)
    {
        BaseButton::keyPressed(key, modifiers, response);
        return;
    }
    const std::int32_t items = count();
    if (items == 0)
        return;
    const std::int32_t current = m_selected >= 0 && m_selected < items ? m_selected : -1;
    const std::int32_t next = std::clamp(current + (key == InputKey::Up ? -1 : 1), 0, items - 1);
    if (next == m_selected)
        return;
    m_selected = next;
    updateText();
    emit(response, ControlEventKind::ValueChanged, static_cast<float>(next));
}

void OptionButton::internalEvent(const ControlEvent& event, InputResponse& response)
{
    // The list's ValueChanged (Up and Down in it) only moves its highlight: Enter or a press picks
    if (event.kind == ControlEventKind::ItemActivated)
        pick(static_cast<std::int32_t>(event.value), response);
}

void OptionButton::draw(DrawList& list) const
{
    const float scale = list.scale();
    const StyleBox* box = stateStyleBox();
    if (box)
        list.addStyleBox(rect(), *box);
    const Rect area = box ? inset(rect(), contentMargins(*box), scale) : rect();

    float arrowLeft = area.right();
    if (const TextLayout* layout = arrow(); layout && scale > 0.0f)
    {
        const StyleBox* normal = themeStyleBox("normal", ControlState::Normal);
        const float right = rect().right() - (normal ? contentMargins(*normal).right : 0.0f) * scale;
        arrowLeft = right - layout->size.x * scale;
        const math::Float2 position{ arrowLeft, rect().top() + (rect().size.y - layout->size.y * scale) * 0.5f };
        list.addText(position, *layout, themeFont(), themeFontSize() * arrowScale, themeColor("fontColor").value_or(math::Float4{ 1.0f, 1.0f, 1.0f, 1.0f }),
            themeColor("fontOutlineColor").value_or(math::Float4{}), themeConstant("outlineSize").value_or(0.0f));
    }
    drawText(list, Rect{ .position = area.position, .size = { std::max(arrowLeft - area.left(), 0.0f), area.size.y } }, false, true);

    if (hasFocus())
    {
        if (const StyleBox* focus = themeStyleBox("focus"))
            list.addStyleBox(rect(), *focus);
    }
}
}
