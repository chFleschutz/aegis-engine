export module aegis.ui:containers;
import std;
import aegis.math;
import :control;
import :geometry;

export namespace aegis::ui
{
// Places its visible children side by side, left to right. Each gets its minimum width, then the children whose
// horizontal size flags expand share the width left, by stretch ratio. Vertically each fills the row or keeps its
// minimum height at the top, center or bottom, by its vertical size flags.
class Row : public Control
{
public:
    // The space between two children, in UI units.
    [[nodiscard]] auto separation() const -> float { return m_separation; }
    void setSeparation(float separation) { m_separation = separation; }

    [[nodiscard]] auto placesChildren() const -> bool override { return true; }

protected:
    [[nodiscard]] auto contentMinimumSize() const -> math::Float2 override;
    void placeChildren(float scale) override;

private:
    float m_separation{ 0.0f };
};

// A Row turned on its side: its visible children stacked top to bottom, sharing the height by their vertical size
// flags and placed across by their horizontal ones.
class Column : public Control
{
public:
    // The space between two children, in UI units.
    [[nodiscard]] auto separation() const -> float { return m_separation; }
    void setSeparation(float separation) { m_separation = separation; }

    [[nodiscard]] auto placesChildren() const -> bool override { return true; }

protected:
    [[nodiscard]] auto contentMinimumSize() const -> math::Float2 override;
    void placeChildren(float scale) override;

private:
    float m_separation{ 0.0f };
};

// Places its visible children in cells, left to right and then top to bottom, `columns` to a row. A column is as wide
// as its widest child's minimum width and a row as tall as its tallest; the width left is shared equally by the
// columns with a child whose horizontal size flags expand, and the height left by the rows with one whose vertical
// flags do. Each child is placed in its cell by its size flags.
class Grid : public Control
{
public:
    // The number of cells per row, at least 1.
    [[nodiscard]] auto columns() const -> std::int32_t { return m_columns; }
    void setColumns(std::int32_t columns) { m_columns = std::max(columns, 1); }

    // The space between two columns and between two rows, in UI units.
    [[nodiscard]] auto horizontalSeparation() const -> float { return m_horizontalSeparation; }
    void setHorizontalSeparation(float separation) { m_horizontalSeparation = separation; }
    [[nodiscard]] auto verticalSeparation() const -> float { return m_verticalSeparation; }
    void setVerticalSeparation(float separation) { m_verticalSeparation = separation; }

    [[nodiscard]] auto placesChildren() const -> bool override { return true; }

protected:
    [[nodiscard]] auto contentMinimumSize() const -> math::Float2 override;
    void placeChildren(float scale) override;

private:
    std::int32_t m_columns{ 1 };
    float m_horizontalSeparation{ 0.0f };
    float m_verticalSeparation{ 0.0f };
};

// Places each visible child in its own rectangle inset by the margins, by the child's size flags.
class Margin : public Control
{
public:
    // The space kept free inside each edge, in UI units.
    [[nodiscard]] auto margins() const -> const Sides& { return m_margins; }
    void setMargins(const Sides& margins) { m_margins = margins; }

    [[nodiscard]] auto placesChildren() const -> bool override { return true; }

protected:
    [[nodiscard]] auto contentMinimumSize() const -> math::Float2 override;
    void placeChildren(float scale) override;

private:
    Sides m_margins;
};

// Places each visible child at its minimum size in the middle of its rectangle, whatever its size flags.
class Center : public Control
{
public:
    [[nodiscard]] auto placesChildren() const -> bool override { return true; }

protected:
    [[nodiscard]] auto contentMinimumSize() const -> math::Float2 override;
    void placeChildren(float scale) override;
};
}
