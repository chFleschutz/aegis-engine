module aegis.ui;
import std;
import aegis.assets.data;
import aegis.math;
import :drawing;
import :utf8;

namespace aegis::ui
{
namespace
{
// A run between whitespace is a word for two clicks: no word-break rules
auto isWhitespace(char32_t codepoint) -> bool
{
    return codepoint == U' ' || codepoint == U'\t' || codepoint == 0xA0 || codepoint == 0x1680 || (codepoint >= 0x2000 && codepoint <= 0x200A) || codepoint == 0x202F || codepoint == 0x205F || codepoint == 0x3000;
}

// What a text field keeps of typed or pasted text: none of its control characters (C0, DEL and C1, line breaks among
// them) or line and paragraph separators, a tab as a space, an invalid byte as U+FFFD; at most `room` codepoints
auto oneLine(std::string_view text, std::size_t room) -> std::string
{
    std::string kept;
    std::size_t count = 0;
    for (std::size_t i = 0; i < text.size() && count < room;)
    {
        const Utf8Unit unit = decodeUtf8At(text, i);
        i += unit.length;
        char32_t codepoint = unit.codepoint;
        if (codepoint == U'\t')
            codepoint = U' ';
        if (codepoint < 0x20 || (codepoint >= 0x7F && codepoint <= 0x9F) || codepoint == 0x2028 || codepoint == 0x2029)
            continue;
        appendUtf8(kept, codepoint);
        ++count;
    }
    return kept;
}
}

LineEdit::LineEdit()
{
    setMouseFilter(MouseFilter::Stop);
    setFocusMode(FocusMode::All);
}

LineEdit::LineEdit(std::string text) :
    LineEdit()
{
    setText(std::move(text));
}

void LineEdit::setText(std::string text)
{
    // One line, as input leaves it, but not cut: maxLength limits input only
    m_text = oneLine(text, std::numeric_limits<std::size_t>::max());
    textChanged();
    m_caret = m_text.size();
    m_anchor = m_caret;
}

void LineEdit::setCaret(std::size_t caret)
{
    // The last boundary at or before it
    const auto after = std::ranges::upper_bound(m_boundaries, std::min(caret, m_text.size()));
    moveCaret(*std::prev(after), false);
}

auto LineEdit::selection() const -> std::pair<std::size_t, std::size_t>
{
    return { std::min(m_caret, m_anchor), std::max(m_caret, m_anchor) };
}

void LineEdit::selectAll()
{
    m_anchor = 0;
    m_caret = m_text.size();
}

auto LineEdit::caretX(std::size_t index) const -> float
{
    const LaidOutText* laid = laidOut();
    if (!laid)
        return m_contentRect.left();
    const auto after = std::ranges::upper_bound(m_boundaries, std::min(index, m_text.size()));
    const auto boundary = static_cast<std::size_t>(std::prev(after) - m_boundaries.begin());
    return m_contentRect.left() + (laid->offsets[boundary] - m_scroll) * m_scale;
}

auto LineEdit::keysRead() const -> InputKey
{
    const InputKey moves = InputKey::Left | InputKey::Right | InputKey::Home | InputKey::End | InputKey::SelectAll | InputKey::Copy;
    return m_editable ? moves | InputKey::Backspace | InputKey::Delete | InputKey::Cut | InputKey::Enter : moves;
}

auto LineEdit::boundaryIndex(std::size_t byte) const -> std::size_t
{
    return static_cast<std::size_t>(std::ranges::lower_bound(m_boundaries, byte) - m_boundaries.begin());
}

auto LineEdit::laidOut() const -> const LaidOutText*
{
    const assets::AssetRef<Font> font = themeFont();
    if (!font)
        return nullptr;
    const float fontSize = themeFontSize();
    if (!m_laidOut || m_laidOut->font != font.get() || m_laidOut->fontSize != fontSize || m_laidOut->version != m_version)
    {
        m_laidOut = LaidOutText{
            .font = font.get(),
            .fontSize = fontSize,
            .version = m_version,
            .layout = TextLayout::create(*font, { .text = m_text, .fontSize = fontSize }),
            .offsets = caretOffsets(*font, m_text, fontSize),
        };
    }
    return &*m_laidOut;
}

auto LineEdit::boundaryAt(float x) const -> std::size_t
{
    const LaidOutText* laid = laidOut();
    if (!laid || m_scale <= 0.0f)
        return m_text.size();
    const float target = (x - m_contentRect.left()) / m_scale + m_scroll;
    std::size_t nearest = 0;
    for (std::size_t i = 1; i < laid->offsets.size(); ++i)
    {
        if (std::abs(laid->offsets[i] - target) < std::abs(laid->offsets[nearest] - target))
            nearest = i;
    }
    return m_boundaries[nearest];
}

auto LineEdit::caretWidth() const -> float
{
    return themeConstant("caretWidth").value_or(1.0f);
}

void LineEdit::moveCaret(std::size_t caret, bool extend)
{
    m_caret = caret;
    if (!extend)
        m_anchor = caret;
}

void LineEdit::selectWord(float x)
{
    const std::size_t count = length();
    if (count == 0)
        return;
    // The codepoint under the press: the last one without a ready font
    std::size_t under = count - 1;
    if (const LaidOutText* laid = laidOut(); laid && m_scale > 0.0f)
    {
        const float target = (x - m_contentRect.left()) / m_scale + m_scroll;
        under = 0;
        while (under + 1 < count && laid->offsets[under + 1] <= target)
            ++under;
    }
    const auto spaceAt = [this](std::size_t index) { return isWhitespace(decodeUtf8At(m_text, m_boundaries[index]).codepoint); };
    const bool space = spaceAt(under);
    std::size_t start = under;
    while (start > 0 && spaceAt(start - 1) == space)
        --start;
    std::size_t end = under + 1;
    while (end < count && spaceAt(end) == space)
        ++end;
    m_anchor = m_boundaries[start];
    m_caret = m_boundaries[end];
}

void LineEdit::insert(std::string_view text, InputResponse& response)
{
    if (!m_editable)
        return;
    const auto [start, end] = selection();
    std::size_t room = std::numeric_limits<std::size_t>::max();
    if (m_maxLength > 0)
    {
        const std::size_t kept = length() - (boundaryIndex(end) - boundaryIndex(start));
        const auto limit = static_cast<std::size_t>(m_maxLength);
        room = kept < limit ? limit - kept : 0;
    }
    const std::string added = oneLine(text, room);
    if (added.empty() && start == end)
        return;
    m_text.replace(start, end - start, added);
    textChanged();
    moveCaret(start + added.size(), false);
    emit(response, ControlEventKind::TextChanged, m_text);
}

void LineEdit::erase(std::size_t start, std::size_t end, InputResponse& response)
{
    if (start == end)
        return;
    m_text.erase(start, end - start);
    textChanged();
    moveCaret(start, false);
    emit(response, ControlEventKind::TextChanged, m_text);
}

void LineEdit::textChanged()
{
    m_boundaries.clear();
    for (std::size_t i = 0; i < m_text.size(); i += decodeUtf8At(m_text, i).length)
        m_boundaries.push_back(i);
    m_boundaries.push_back(m_text.size());
    ++m_version;
}

void LineEdit::keepCaretVisible()
{
    const LaidOutText* laid = laidOut();
    if (!laid || m_scale <= 0.0f)
    {
        m_scroll = 0.0f;
        return;
    }
    const float view = m_contentRect.size.x / m_scale;
    const float caret = laid->offsets[boundaryIndex(m_caret)];
    const float width = caretWidth();
    if (caret < m_scroll)
        m_scroll = caret;
    else if (caret + width > m_scroll + view)
        m_scroll = caret + width - view;
    // Text that got shorter pulls the scroll back, so no empty space shows after its end
    m_scroll = std::clamp(m_scroll, 0.0f, std::max(laid->offsets.back() + width - view, 0.0f));
}

auto LineEdit::contentMinimumSize() const -> math::Float2
{
    const assets::AssetRef<Font> font = themeFont();
    const float fontSize = themeFontSize();
    const math::Float2 content{ 4.0f * fontSize, font ? font->lineHeight() * fontSize : 0.0f };
    return content + marginsSize(themeStyleBox("normal", ControlState::Normal));
}

void LineEdit::placeChildren(float scale)
{
    m_scale = scale;
    const StyleBox* normal = themeStyleBox("normal", ControlState::Normal);
    m_contentRect = normal ? inset(rect(), contentMargins(*normal), scale) : rect();
    keepCaretVisible();
    Control::placeChildren(scale);
}

void LineEdit::pointerPressed(math::Float2 position, std::uint32_t clicks, InputModifiers modifiers, InputResponse& response)
{
    static_cast<void>(response);
    m_dragX.reset();
    if (clicks >= 3)
    {
        selectAll();
        return;
    }
    if (clicks == 2)
    {
        selectWord(position.x);
        return;
    }
    moveCaret(boundaryAt(position.x), modifiers.shift);
    m_dragX = position.x;
}

void LineEdit::pointerDragged(math::Float2 position, InputResponse& response)
{
    static_cast<void>(response);
    // Only a move drags: the press's own first drag, at the press, would undo a Shift+press's selection otherwise
    if (!m_dragX || position.x == *m_dragX)
        return;
    m_dragX = position.x;
    moveCaret(boundaryAt(position.x), true);
}

void LineEdit::keyPressed(InputKey key, InputModifiers modifiers, InputResponse& response)
{
    const auto [start, end] = selection();
    const bool selected = start != end;
    const std::size_t at = boundaryIndex(m_caret);
    switch (key)
    {
    case InputKey::Left:
        if (selected && !modifiers.shift)
            moveCaret(start, false);
        else
            moveCaret(m_boundaries[at > 0 ? at - 1 : 0], modifiers.shift);
        break;
    case InputKey::Right:
        if (selected && !modifiers.shift)
            moveCaret(end, false);
        else
            moveCaret(m_boundaries[std::min(at + 1, length())], modifiers.shift);
        break;
    case InputKey::Home: moveCaret(0, modifiers.shift); break;
    case InputKey::End: moveCaret(m_text.size(), modifiers.shift); break;
    case InputKey::Backspace:
        if (!m_editable)
            break;
        if (selected)
            erase(start, end, response);
        else if (at > 0)
            erase(m_boundaries[at - 1], m_caret, response);
        break;
    case InputKey::Delete:
        if (!m_editable)
            break;
        if (selected)
            erase(start, end, response);
        else if (at < length())
            erase(m_caret, m_boundaries[at + 1], response);
        break;
    case InputKey::SelectAll: selectAll(); break;
    case InputKey::Copy:
        if (selected)
            response.clipboard = m_text.substr(start, end - start);
        break;
    case InputKey::Cut:
        if (selected && m_editable)
        {
            response.clipboard = m_text.substr(start, end - start);
            erase(start, end, response);
        }
        break;
    case InputKey::Enter:
        if (m_editable)
            emit(response, ControlEventKind::TextSubmitted, m_text);
        break;
    default: break;
    }
}

void LineEdit::textEntered(std::string_view text, InputResponse& response)
{
    insert(text, response);
}

void LineEdit::pasted(std::string_view text, InputResponse& response)
{
    insert(text, response);
}

void LineEdit::draw(DrawList& list) const
{
    const float scale = list.scale();
    const std::string_view boxName = disabled() ? "disabled" : (m_editable ? "normal" : "readOnly");
    if (const StyleBox* box = themeStyleBox(boxName))
        list.addStyleBox(rect(), *box);

    const assets::AssetRef<Font> font = themeFont();
    const LaidOutText* laid = laidOut();
    if (font && laid && scale > 0.0f)
    {
        list.pushClip(m_contentRect);
        const float fontSize = themeFontSize();
        const float lineHeight = font->lineHeight() * fontSize * scale;
        const float top = m_contentRect.top() + (m_contentRect.size.y - lineHeight) * 0.5f;
        const float left = m_contentRect.left() - m_scroll * scale;
        const auto boundaryX = [&](std::size_t byte) { return left + laid->offsets[boundaryIndex(byte)] * scale; };
        const auto bar = [&](float from, float to, math::Float4 color) {
            list.addStyleBox(Rect{ .position = { from, top }, .size = { to - from, lineHeight } }, FlatStyleBox{ .fillColor = color });
        };

        if (const auto [start, end] = selection(); start != end)
        {
            if (const auto color = themeColor("selectionColor"))
                bar(boundaryX(start), boundaryX(end), *color);
        }

        const math::Float4 fontColor = themeColor("fontColor").value_or(math::Float4{ 1.0f, 1.0f, 1.0f, 1.0f });
        const math::Float4 outlineColor = themeColor("fontOutlineColor").value_or(math::Float4{});
        const float outlineSize = themeConstant("outlineSize").value_or(0.0f);
        if (!m_text.empty())
        {
            list.addText({ left, top }, laid->layout, font, fontSize, fontColor, outlineColor, outlineSize);
        }
        else if (!m_placeholder.empty())
        {
            const TextLayout& placeholder = m_placeholderText.get(*font, { .text = m_placeholder, .fontSize = fontSize });
            list.addText({ m_contentRect.left(), top }, placeholder, font, fontSize, themeColor("placeholderColor").value_or(fontColor), outlineColor, outlineSize);
        }

        if (hasFocus() && m_editable)
        {
            const float x = boundaryX(m_caret);
            bar(x, x + caretWidth() * scale, themeColor("caretColor").value_or(fontColor));
        }
        list.popClip();
    }
    drawFocus(*this, list);
}
}
