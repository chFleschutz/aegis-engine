export module aegis.ui:label;
import std;
import aegis.math;
import :control;
import :draw_list;
import :font;
import :text_layout;

export namespace aegis::ui
{
// A control that shows text, laid out in its rectangle, in its theme's font, `fontColor` and outline (`fontOutlineColor`,
// `outlineSize`), at its own font size or else the theme's.
// Its minimum size is its text's measured size: without wrapping or ellipsis all of it; when it wraps, the height its
// text wraps to at the width the last layout gave it (unwrapped before the first) and no width; with ellipsis, one
// line's height and no width, since the ellipsis cuts what does not fit. An empty label is one line high.
class Label : public Control
{
public:
    Label() = default;
    explicit Label(std::string text) :
        m_text{ std::move(text) }
    {
    }

    // UTF-8; '\n' starts a new line.
    [[nodiscard]] auto text() const -> const std::string& { return m_text; }
    void setText(std::string text);

    // The em size, in UI units; 0 (the default) takes the theme's.
    [[nodiscard]] auto fontSize() const -> float { return m_fontSize; }
    void setFontSize(float size);

    // Where the lines sit across and down the label. (Its size flags place the label itself in a container.)
    [[nodiscard]] auto horizontalTextAlign() const -> HorizontalAlign { return m_horizontalTextAlign; }
    void setHorizontalTextAlign(HorizontalAlign align);
    [[nodiscard]] auto verticalTextAlign() const -> VerticalAlign { return m_verticalTextAlign; }
    void setVerticalTextAlign(VerticalAlign align);

    // Breaks lines at spaces to the label's width.
    [[nodiscard]] auto wrap() const -> bool { return m_wrap; }
    void setWrap(bool wrap);

    // Ends text that overflows the label's rectangle with "…".
    [[nodiscard]] auto ellipsis() const -> bool { return m_ellipsis; }
    void setEllipsis(bool ellipsis);

    // The text laid out in the rectangle the last layout gave the label, in UI units from its top left: what the canvas
    // draws. It is laid out again only after the text, a field or that size changed. Empty without a font.
    [[nodiscard]] auto textLayout() const -> const TextLayout&;

    // The em size the text is laid out at, in UI units: fontSize(), or the theme's when that is 0.
    [[nodiscard]] auto effectiveFontSize() const -> float;

    [[nodiscard]] auto themeType() const -> std::string_view override { return "Label"; }
    void draw(DrawList& list) const override;

protected:
    [[nodiscard]] auto contentMinimumSize() const -> math::Float2 override;
    void placeChildren(float scale) override;

private:
    // Forgets the cached layout and measured size
    void invalidate();
    // Forgets them too when the theme's font or font size changed since they were made
    void checkThemeChanged() const;
    [[nodiscard]] auto desc(math::Float2 box) const -> TextLayoutDesc;

    std::string m_text;
    float m_fontSize{ 0.0f };
    HorizontalAlign m_horizontalTextAlign{ HorizontalAlign::Start };
    VerticalAlign m_verticalTextAlign{ VerticalAlign::Top };
    bool m_wrap{ false };
    bool m_ellipsis{ false };

    // The label's size in UI units as the last layout placed it
    math::Float2 m_box;
    mutable std::optional<TextLayout> m_layout;
    mutable std::optional<math::Float2> m_measured;
    // The font and em size they were made with
    mutable const Font* m_cachedFont{ nullptr };
    mutable float m_cachedFontSize{ 0.0f };
};
}
