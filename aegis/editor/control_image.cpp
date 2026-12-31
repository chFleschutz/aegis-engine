module;

#include <imgui.h>

#include "aegis/editor/theme.h"

module aegis.editor;
import std;
import aegis.math;
import aegis.ui;
import :control_image;
import :theme;

namespace aegis::editor
{
namespace
{
// The outlines in pixels at 100%: the hovered control's, the selected ones' and the active one's, each over a dark
// outline so it reads on any scene.
constexpr float hoverOutlineWidth{ 1.0f };
constexpr float hoverOutlineAlpha{ 0.6f };
constexpr float selectedOutlineWidth{ 1.5f };
constexpr float selectedOutlineAlpha{ 0.75f };
constexpr float activeOutlineWidth{ 2.0f };
constexpr float outlineShadowAlpha{ 0.6f };
}

auto cursorOnImage(const ControlImage& image) -> std::optional<math::Float2>
{
    const ImVec2 cursor = ImGui::GetIO().MousePos;
    return cursorInView({ cursor.x, cursor.y }, image.rect.position, image.rect.size, image.viewSize);
}

auto controlOnImage(const ControlImage& image, ui::ControlId id) -> std::optional<ui::Rect>
{
    const auto* control = image.tree->find(id);
    if (!control || !shownByLayout(*control))
        return std::nullopt;
    const auto& rect = control->rect();
    const math::Float2 scale = image.rect.size / image.viewSize;
    return ui::Rect{ .position = image.rect.position + rect.position * scale, .size = rect.size * scale };
}

void drawControlOutline(const ui::Rect& box, std::uint32_t color, float width)
{
    const float scale = theme::scale();
    ImVec4 shadow = theme::bgDeep;
    shadow.w = outlineShadowAlpha;
    const ImVec2 min{ box.left(), box.top() };
    const ImVec2 max{ box.right(), box.bottom() };
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    drawList->AddRect(min, max, theme::packed(shadow), 0.0f, 0, (width + 2.0f) * scale);
    drawList->AddRect(min, max, color, 0.0f, 0, width * scale);
}

void drawSelectionOutlines(const ControlImage& image, const ControlSelection& selection, std::uint64_t document, std::optional<ui::ControlId> hovered)
{
    const auto outline = [&image](ui::ControlId id, float alpha, float width) {
        ImVec4 color = theme::accent;
        color.w *= alpha;
        if (const auto box = controlOnImage(image, id))
            drawControlOutline(*box, theme::packed(color), width);
    };
    ImGui::PushClipRect(ImVec2{ image.rect.left(), image.rect.top() }, ImVec2{ image.rect.right(), image.rect.bottom() }, true);
    if (hovered && !selection.contains(document, *hovered))
        outline(*hovered, hoverOutlineAlpha, hoverOutlineWidth);
    if (selection.document() == document)
    {
        const auto active = selection.active();
        for (const auto id : selection.controls())
        {
            if (id != active)
                outline(id, selectedOutlineAlpha, selectedOutlineWidth);
        }
        if (active)
            outline(*active, 1.0f, activeOutlineWidth);
    }
    ImGui::PopClipRect();
}
}
