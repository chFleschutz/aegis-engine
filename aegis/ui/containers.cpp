module aegis.ui;
import std;
import aegis.math;

namespace aegis::ui
{
namespace
{
// The axis a Row (0, x) or a Column (1, y) places its children along.
using Axis = std::size_t;
constexpr Axis Horizontal = 0;
constexpr Axis Vertical = 1;

auto visibleChildren(const Control& control) -> std::vector<Control*>
{
    std::vector<Control*> visible;
    for (const auto& child : control.children())
    {
        if (child->visible())
            visible.push_back(child.get());
    }
    return visible;
}

auto sizeFlags(const Control& control, Axis axis) -> const SizeFlags&
{
    return axis == Horizontal ? control.horizontalSizeFlags() : control.verticalSizeFlags();
}

// The space `count` items need between them
auto gaps(std::size_t count, float separation) -> float
{
    return count > 1 ? static_cast<float>(count - 1) * separation : 0.0f;
}

// A Row's or Column's minimum size: its children's along `axis` with the separations, and the largest across.
auto boxMinimumSize(const Control& box, Axis axis, float separation) -> math::Float2
{
    const Axis across = 1 - axis;
    const auto visible = visibleChildren(box);
    math::Float2 minimum;
    for (const Control* child : visible)
    {
        minimum[axis] += child->minimumSize()[axis];
        minimum[across] = std::max(minimum[across], child->minimumSize()[across]);
    }
    minimum[axis] += gaps(visible.size(), separation);
    return minimum;
}

// The slot of each of a Row's or Column's visible children, in pixels: its minimum length along `axis`, plus its
// share of the length left if it expands, and the box's whole extent across.
auto boxSlots(const Control& box, Axis axis, float separation, float scale) -> std::vector<std::pair<Control*, Rect>>
{
    const Axis across = 1 - axis;
    const Rect& rect = box.rect();
    const auto visible = visibleChildren(box);
    const float gap = separation * scale;

    float fixed = gaps(visible.size(), gap);
    float ratios = 0.0f;
    for (const Control* child : visible)
    {
        fixed += child->minimumSize()[axis] * scale;
        if (sizeFlags(*child, axis).expand)
            ratios += std::max(child->stretchRatio(), 0.0f);
    }
    const float left = std::max(rect.size[axis] - fixed, 0.0f);

    std::vector<std::pair<Control*, Rect>> slots;
    float cursor = rect.position[axis];
    for (Control* child : visible)
    {
        float length = child->minimumSize()[axis] * scale;
        if (sizeFlags(*child, axis).expand && ratios > 0.0f)
            length += left * std::max(child->stretchRatio(), 0.0f) / ratios;
        Rect slot;
        slot.position[axis] = cursor;
        slot.size[axis] = length;
        slot.position[across] = rect.position[across];
        slot.size[across] = rect.size[across];
        slots.emplace_back(child, slot);
        cursor += length + gap;
    }
    return slots;
}

// A Grid's columns and rows: each one's size in pixels at `scale` (its largest child's minimum) and whether it
// expands, for its visible children `visible` placed `columns` to a row.
struct GridLines
{
    std::vector<float> widths;
    std::vector<float> heights;
    std::vector<bool> expandColumns;
    std::vector<bool> expandRows;
};

auto gridLines(std::span<Control* const> visible, std::size_t columns, float scale) -> GridLines
{
    const std::size_t used = std::min(columns, visible.size());
    const std::size_t rows = used == 0 ? 0 : (visible.size() + columns - 1) / columns;
    GridLines lines{
        .widths = std::vector<float>(used, 0.0f),
        .heights = std::vector<float>(rows, 0.0f),
        .expandColumns = std::vector<bool>(used, false),
        .expandRows = std::vector<bool>(rows, false),
    };
    for (std::size_t i = 0; i < visible.size(); ++i)
    {
        const Control& child = *visible[i];
        const std::size_t column = i % columns;
        const std::size_t row = i / columns;
        lines.widths[column] = std::max(lines.widths[column], child.minimumSize().x * scale);
        lines.heights[row] = std::max(lines.heights[row], child.minimumSize().y * scale);
        if (child.horizontalSizeFlags().expand)
            lines.expandColumns[column] = true;
        if (child.verticalSizeFlags().expand)
            lines.expandRows[row] = true;
    }
    return lines;
}

// Shares `length` minus the sizes and gaps of `sizes` equally among the lines that expand, and returns where each
// line starts, from `start`.
auto distribute(std::vector<float>& sizes, const std::vector<bool>& expand, float start, float length, float gap) -> std::vector<float>
{
    const float used = std::ranges::fold_left(sizes, 0.0f, std::plus{}) + gaps(sizes.size(), gap);
    const auto expanding = std::ranges::count(expand, true);
    if (expanding > 0 && length > used)
    {
        const float share = (length - used) / static_cast<float>(expanding);
        for (std::size_t i = 0; i < sizes.size(); ++i)
        {
            if (expand[i])
                sizes[i] += share;
        }
    }
    std::vector<float> starts;
    float cursor = start;
    for (const float size : sizes)
    {
        starts.push_back(cursor);
        cursor += size + gap;
    }
    return starts;
}
}

auto Row::contentMinimumSize() const -> math::Float2
{
    return boxMinimumSize(*this, Horizontal, m_separation);
}

void Row::placeChildren(float scale)
{
    for (const auto& [child, slot] : boxSlots(*this, Horizontal, m_separation, scale))
        fitChild(*child, slot, scale);
}

auto Column::contentMinimumSize() const -> math::Float2
{
    return boxMinimumSize(*this, Vertical, m_separation);
}

void Column::placeChildren(float scale)
{
    for (const auto& [child, slot] : boxSlots(*this, Vertical, m_separation, scale))
        fitChild(*child, slot, scale);
}

auto Grid::contentMinimumSize() const -> math::Float2
{
    const auto visible = visibleChildren(*this);
    const GridLines lines = gridLines(visible, static_cast<std::size_t>(m_columns), 1.0f);
    return {
        std::ranges::fold_left(lines.widths, 0.0f, std::plus{}) + gaps(lines.widths.size(), m_horizontalSeparation),
        std::ranges::fold_left(lines.heights, 0.0f, std::plus{}) + gaps(lines.heights.size(), m_verticalSeparation),
    };
}

void Grid::placeChildren(float scale)
{
    const auto visible = visibleChildren(*this);
    const auto columns = static_cast<std::size_t>(m_columns);
    GridLines lines = gridLines(visible, columns, scale);
    const Rect& area = rect();
    const auto xs = distribute(lines.widths, lines.expandColumns, area.left(), area.size.x, m_horizontalSeparation * scale);
    const auto ys = distribute(lines.heights, lines.expandRows, area.top(), area.size.y, m_verticalSeparation * scale);
    for (std::size_t i = 0; i < visible.size(); ++i)
    {
        const std::size_t column = i % columns;
        const std::size_t row = i / columns;
        fitChild(*visible[i], Rect{ .position = { xs[column], ys[row] }, .size = { lines.widths[column], lines.heights[row] } }, scale);
    }
}

auto Margin::contentMinimumSize() const -> math::Float2
{
    math::Float2 minimum;
    for (const Control* child : visibleChildren(*this))
        minimum = math::max(minimum, child->minimumSize());
    return minimum + math::Float2{ m_margins.left + m_margins.right, m_margins.top + m_margins.bottom };
}

void Margin::placeChildren(float scale)
{
    const Rect& area = rect();
    const math::Float2 start = area.position + math::Float2{ m_margins.left, m_margins.top } * scale;
    const math::Float2 end = area.position + area.size - math::Float2{ m_margins.right, m_margins.bottom } * scale;
    const Rect slot{ .position = start, .size = math::max(end - start, math::Float2{}) };
    for (Control* child : visibleChildren(*this))
        fitChild(*child, slot, scale);
}

auto Center::contentMinimumSize() const -> math::Float2
{
    math::Float2 minimum;
    for (const Control* child : visibleChildren(*this))
        minimum = math::max(minimum, child->minimumSize());
    return minimum;
}

void Center::placeChildren(float scale)
{
    const Rect& area = rect();
    for (Control* child : visibleChildren(*this))
    {
        const math::Float2 size = child->minimumSize() * scale;
        setChildRect(*child, Rect{ .position = area.position + (area.size - size) * 0.5f, .size = size });
    }
}
}
