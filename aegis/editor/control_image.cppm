module aegis.editor:control_image;
import std;
import aegis.editor.core;
import aegis.math;
import aegis.ui;

// A UI document's canvas seen in an image on screen: where its controls are there, and the outlines of the hovered and the
// selected ones. The viewport's UI mode and the UI document editor draw and pick with it.
namespace aegis::editor
{
/// @brief The controls of a canvas in the image of the view that laid them out.
struct ControlImage
{
    const ui::ControlTree* tree;
    ui::Rect rect;         ///< The image, in screen pixels
    math::Float2 viewSize; ///< The view's extent, the space of the tree's rectangles, which the image shows stretched over it
};

/// @brief The cursor in the view's pixels (cursorInView); none off the image.
[[nodiscard]] auto cursorOnImage(const ControlImage& image) -> std::optional<math::Float2>;

/// @brief The rectangle the control 'id' has on screen, if the last layout gave it one: none for a control that is not in
///        the tree or that layout skips (an invisible one, or one below an invisible ancestor).
[[nodiscard]] auto controlOnImage(const ControlImage& image, ui::ControlId id) -> std::optional<ui::Rect>;

/// @brief Outlines 'box' (on screen) in the window's draw list, 'width' pixels wide at 100% in 'color' (an ImU32), over a
///        dark outline so it reads on any scene.
void drawControlOutline(const ui::Rect& box, std::uint32_t color, float width);

/// @brief Outlines the control 'hovered' and, over it, the controls of 'document' that 'selection' holds, the active one
///        strongest and on top.
void drawSelectionOutlines(const ControlImage& image, const ControlSelection& selection, std::uint64_t document, std::optional<ui::ControlId> hovered);
}
