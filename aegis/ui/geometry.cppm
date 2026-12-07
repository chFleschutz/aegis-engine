export module aegis.ui:geometry;
import std;
import aegis.math;

export namespace aegis::ui
{
// A rectangle with its origin at the top left and y down: a control's rectangle in pixels, or a glyph's in UI units.
struct Rect
{
    math::Float2 position;
    math::Float2 size;

    [[nodiscard]] constexpr auto left() const -> float { return position.x; }
    [[nodiscard]] constexpr auto top() const -> float { return position.y; }
    [[nodiscard]] constexpr auto right() const -> float { return position.x + size.x; }
    [[nodiscard]] constexpr auto bottom() const -> float { return position.y + size.y; }
    friend constexpr auto operator==(const Rect&, const Rect&) -> bool = default;
};

// Four values, one per edge: a control's anchors (fractions of its parent's rectangle), its offsets (UI units) or a
// Margin's margins (UI units).
struct Sides
{
    float left{ 0.0f };
    float top{ 0.0f };
    float right{ 0.0f };
    float bottom{ 0.0f };
    friend constexpr auto operator==(const Sides&, const Sides&) -> bool = default;
};
}
