module aegis.ui;
import std;
import aegis.assets.data;
import aegis.math;

namespace aegis::ui
{
namespace
{
// `rect` (pixels) less `margins` (UI units) on each edge, never below a size of zero
auto inset(const Rect& rect, const Sides& margins, float scale) -> Rect
{
    const math::Float2 start{ rect.left() + margins.left * scale, rect.top() + margins.top * scale };
    const math::Float2 size{ rect.size.x - (margins.left + margins.right) * scale, rect.size.y - (margins.top + margins.bottom) * scale };
    return Rect{ .position = start, .size = math::max(size, math::Float2{}) };
}

auto marginsSize(const StyleBox* box) -> math::Float2
{
    if (!box)
        return {};
    const Sides& margins = contentMargins(*box);
    return { margins.left + margins.right, margins.top + margins.bottom };
}

// A square of `side` pixels, its left edge at `left` and its center at `centerY`
auto square(float left, float centerY, float side) -> Rect
{
    return Rect{ .position = { left, centerY - side * 0.5f }, .size = { side, side } };
}

void drawFocus(const Control& control, DrawList& list)
{
    if (!control.hasFocus())
        return;
    if (const StyleBox* focus = control.themeStyleBox("focus"))
        list.addStyleBox(control.rect(), *focus);
}
}

BaseButton::BaseButton()
{
    setMouseFilter(MouseFilter::Stop);
    setFocusMode(FocusMode::All);
}

BaseButton::BaseButton(std::string text) :
    BaseButton()
{
    m_text = std::move(text);
}

auto BaseButton::stateStyleBox() const -> const StyleBox*
{
    switch (themeState())
    {
    case ControlState::Disabled: return themeStyleBox("disabled");
    case ControlState::Pressed: return themeStyleBox("pressed");
    case ControlState::Hover: return themeStyleBox("hover");
    case ControlState::Normal:
    case ControlState::Focused: break;
    }
    return themeStyleBox("normal");
}

void BaseButton::drawText(DrawList& list, const Rect& area, bool centered, bool ellipsis) const
{
    if (m_text.empty() || list.scale() <= 0.0f)
        return;
    const assets::AssetRef<Font> font = themeFont();
    if (!font)
        return;
    const float fontSize = themeFontSize();
    const TextLayout& layout = m_drawnText.get(*font, {
                                                          .text = m_text,
                                                          .fontSize = fontSize,
                                                          .box = area.size / list.scale(),
                                                          .horizontalAlign = centered ? HorizontalAlign::Center : HorizontalAlign::Start,
                                                          .verticalAlign = VerticalAlign::Center,
                                                          .ellipsis = ellipsis,
                                                      });
    list.addText(area.position, layout, font, fontSize, themeColor("fontColor").value_or(math::Float4{ 1.0f, 1.0f, 1.0f, 1.0f }),
        themeColor("fontOutlineColor").value_or(math::Float4{}), themeConstant("outlineSize").value_or(0.0f));
}

auto BaseButton::textSize() const -> math::Float2
{
    const assets::AssetRef<Font> font = themeFont();
    return font ? m_measuredText.get(*font, { .text = m_text, .fontSize = themeFontSize() }).size : math::Float2{};
}

void Button::draw(DrawList& list) const
{
    const StyleBox* box = stateStyleBox();
    if (box)
        list.addStyleBox(rect(), *box);
    drawText(list, box ? inset(rect(), contentMargins(*box), list.scale()) : rect(), true);
    drawFocus(*this, list);
}

auto Button::contentMinimumSize() const -> math::Float2
{
    return textSize() + marginsSize(themeStyleBox("normal", ControlState::Normal));
}

void BaseButton::pointerPressed(math::Float2 position, std::uint32_t clicks, InputModifiers modifiers, InputResponse& response)
{
    static_cast<void>(position);
    static_cast<void>(clicks);
    static_cast<void>(modifiers);
    if (m_actionMode == ActionMode::Press)
        activate(response);
}

void BaseButton::pointerReleased(bool over, InputResponse& response)
{
    if (over && m_actionMode == ActionMode::Release)
        activate(response);
}

void BaseButton::keyPressed(InputKey key, InputModifiers modifiers, InputResponse& response)
{
    static_cast<void>(modifiers);
    if (key == InputKey::Enter || key == InputKey::Space)
        activate(response);
}

void Button::activate(InputResponse& response)
{
    emit(response, ControlEventKind::Pressed);
}

auto CheckBox::checkSize() const -> float
{
    return themeConstant("checkSize").value_or(16.0f);
}

auto CheckBox::separation() const -> float
{
    return themeConstant("separation").value_or(8.0f);
}

void CheckBox::draw(DrawList& list) const
{
    const float scale = list.scale();
    const StyleBox* box = stateStyleBox();
    if (box)
        list.addStyleBox(rect(), *box);
    const Rect area = box ? inset(rect(), contentMargins(*box), scale) : rect();

    const float side = checkSize() * scale;
    if (const StyleBox* mark = themeStyleBox(m_checked ? "checked" : "unchecked"))
        list.addStyleBox(square(area.left(), area.top() + area.size.y * 0.5f, side), *mark);
    const float textLeft = side + separation() * scale;
    drawText(list, Rect{ .position = { area.left() + textLeft, area.top() }, .size = { std::max(area.size.x - textLeft, 0.0f), area.size.y } }, false);
    drawFocus(*this, list);
}

auto CheckBox::contentMinimumSize() const -> math::Float2
{
    const math::Float2 text = textSize();
    const float side = checkSize();
    const math::Float2 content{ side + (text.x > 0.0f ? separation() + text.x : 0.0f), std::max(side, text.y) };
    return content + marginsSize(themeStyleBox("normal", ControlState::Normal));
}

void CheckBox::activate(InputResponse& response)
{
    m_checked = !m_checked;
    emit(response, ControlEventKind::ValueChanged, m_checked ? 1.0f : 0.0f);
}

Slider::Slider()
{
    setMouseFilter(MouseFilter::Stop);
    setFocusMode(FocusMode::All);
}

auto Slider::ratio() const -> float
{
    if (!(m_maximum > m_minimum))
        return 0.0f;
    return std::clamp((m_value - m_minimum) / (m_maximum - m_minimum), 0.0f, 1.0f);
}

auto Slider::grabberSize() const -> float
{
    return themeConstant("grabberSize").value_or(16.0f);
}

auto Slider::grabberX() const -> float
{
    const float grabber = grabberSize() * m_scale;
    const float travel = std::max(rect().size.x - grabber, 0.0f);
    return rect().left() + grabber * 0.5f + ratio() * travel;
}

auto Slider::valueAt(float x) const -> float
{
    const float grabber = grabberSize() * m_scale;
    const float travel = rect().size.x - grabber;
    if (travel <= 0.0f)
        return m_minimum;
    const float t = std::clamp((x - rect().left() - grabber * 0.5f) / travel, 0.0f, 1.0f);
    return m_minimum + t * (m_maximum - m_minimum);
}

void Slider::change(float value, InputResponse& response)
{
    if (m_step > 0.0f)
        value = m_minimum + std::round((value - m_minimum) / m_step) * m_step;
    value = m_maximum > m_minimum ? std::clamp(value, m_minimum, m_maximum) : m_minimum;
    if (value == m_value)
        return;
    m_value = value;
    emit(response, ControlEventKind::ValueChanged, value);
}

void Slider::pointerPressed(math::Float2 position, std::uint32_t clicks, InputModifiers modifiers, InputResponse& response)
{
    static_cast<void>(clicks);
    static_cast<void>(modifiers);
    const float center = grabberX();
    const bool onGrabber = std::abs(position.x - center) <= grabberSize() * m_scale * 0.5f;
    m_grabOffset = onGrabber ? position.x - center : 0.0f;
    m_dragX = position.x;
    if (!onGrabber)
        change(valueAt(position.x), response);
}

void Slider::pointerDragged(math::Float2 position, InputResponse& response)
{
    // Only a move changes the value: taking the grabber and holding it still keeps a value off the steps as it is
    if (position.x == m_dragX)
        return;
    m_dragX = position.x;
    change(valueAt(position.x - m_grabOffset), response);
}

void Slider::keyPressed(InputKey key, InputModifiers modifiers, InputResponse& response)
{
    static_cast<void>(modifiers);
    const float step = m_step > 0.0f ? m_step : (m_maximum - m_minimum) / 20.0f;
    if (key == InputKey::Left)
        change(m_value - step, response);
    else if (key == InputKey::Right)
        change(m_value + step, response);
}

void Slider::placeChildren(float scale)
{
    m_scale = scale;
    Control::placeChildren(scale);
}

void Slider::draw(DrawList& list) const
{
    const float scale = list.scale();
    const Rect& area = rect();
    const float centerY = area.top() + area.size.y * 0.5f;
    const float trackHeight = themeConstant("trackHeight").value_or(4.0f) * scale;
    const Rect track{ .position = { area.left(), centerY - trackHeight * 0.5f }, .size = { area.size.x, trackHeight } };
    if (const StyleBox* slider = themeStyleBox("slider"))
        list.addStyleBox(track, *slider);

    const float center = grabberX();
    if (const StyleBox* filled = themeStyleBox("grabberArea"); filled && center > area.left())
        list.addStyleBox(Rect{ .position = track.position, .size = { center - area.left(), trackHeight } }, *filled);
    const float grabber = grabberSize() * scale;
    if (const StyleBox* box = themeStyleBox("grabber"))
        list.addStyleBox(square(center - grabber * 0.5f, centerY, grabber), *box);
    drawFocus(*this, list);
}

auto Slider::contentMinimumSize() const -> math::Float2
{
    const float grabber = grabberSize();
    return { grabber * 2.0f, std::max(grabber, themeConstant("trackHeight").value_or(4.0f)) };
}
}
