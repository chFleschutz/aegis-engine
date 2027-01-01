#pragma once

#include <imgui.h>
#include <imgui_internal.h> // The last item's ID and ImGui's test hooks (nameItem)

// The editor's look as named tokens (docs/editor.md, "UI design"): colors and the fonts. The editor takes every color
// from here, never an inline value. The metrics, the style built from these and the icons are in :theme.
namespace aegis::editor::theme
{
// '0xRRGGBB' as the ImVec4 ImGui takes.
constexpr auto rgb(unsigned hex, float alpha = 1.0f) -> ImVec4
{
    return ImVec4{ static_cast<float>((hex >> 16) & 0xFF) / 255.0f, static_cast<float>((hex >> 8) & 0xFF) / 255.0f, static_cast<float>(hex & 0xFF) / 255.0f, alpha };
}

// Dark neutral grays, darkest first: the bars, the panels, the widgets, and the one border.
inline constexpr ImVec4 bgDeep = rgb(0x0E0E0E);
inline constexpr ImVec4 bgWindow = rgb(0x181818);
inline constexpr ImVec4 bgPopup = rgb(0x202020);
inline constexpr ImVec4 bgFrame = rgb(0x272727);
inline constexpr ImVec4 bgFrameHover = rgb(0x333333);
inline constexpr ImVec4 bgFrameActive = rgb(0x404040);
inline constexpr ImVec4 border = rgb(0x2B2B2B);

// The text colors, brightest first. Text reaches 4.5:1 (WCAG 2) on every background it is drawn on, at rest and
// hovered; the ratios are against the bars, the windows, the popups, the frames and a selected row (selection). A
// pressed control is passed over.
// Body text: 15.5, 14.2, 13.1, 12.0, 7.4 on a selected row; hovered 10.1 (frame), 10.9 (row), 5.7 (tab); 5.4 on
// accentFill, 6.7 on selected text.
inline constexpr ImVec4 text = rgb(0xE6E6E6);
// Labels and values that step back: 9.4, 8.7, 7.9, 7.3, 4.5 on a selected row; hovered 6.2 (frame), 6.6 (row).
inline constexpr ImVec4 textDim = rgb(0xB5B5B5);
// Secondary content, ImGui's TextDisabled with it: instance members, engine content, hints, menu shortcuts, a
// zero count. 7.4, 6.8, 6.2, 5.7, 4.8 on a hovered frame, 4.7 on a hovered menu item. A selected row is 3.5: draw
// it there with mutedText.
inline constexpr ImVec4 textMuted = rgb(0xA0A0A0);
// Disabled controls and neutral fills (the W strip, a dragged scrollbar), not text that must be read: 4.9, 4.5,
// 4.1, 3.8. ImGui dims a disabled control by DisabledAlpha instead.
inline constexpr ImVec4 textDisabled = rgb(0x808080);

// Lines, checkmarks, underlines and the active tab, and the tint of a hovered or pressed row. Text on it is 2.8: fill with accentFill.
// The play state has its own colors.
inline constexpr ImVec4 accent = rgb(0x4A8CD9);
inline constexpr ImVec4 accentHover = rgb(0x6AA3E4);
inline constexpr ImVec4 accentActive = rgb(0x3A74B8);

// The fill of a selected row (ImGui's Header: the hierarchy, the asset list, the selectables), drawn with slightly
// rounded corners where the editor draws it itself.
inline constexpr ImVec4 selection = rgb(0x2D4969);

// The fill of filled controls: the default button, active toggles and tools, and its hovered and pressed shades.
// Text on them: 5.4, 4.8, 6.7.
inline constexpr ImVec4 accentFill = rgb(0x2A5D9C);
inline constexpr ImVec4 accentFillHover = rgb(0x3164A4);
inline constexpr ImVec4 accentFillActive = rgb(0x224E85);

// The warning and error text and icons: 13.4 and 7.0 on the bars, 12.3 and 6.4 on the windows, 11.3 and 5.9 on
// the popups.
inline constexpr ImVec4 warning = rgb(0xFFD24D);
inline constexpr ImVec4 error = rgb(0xFF6B6B);

// The tint mixed into the windows while a play session runs, and the frame around the viewport, which also fills
// the Stop button and colors the play state's label (7.3 on the bar); the button's hovered and pressed fills. The
// Stop button's icon is bgDeep: 7.3, 9.1, 5.3.
inline constexpr ImVec4 playTint = rgb(0x733813);
inline constexpr ImVec4 playFrame = rgb(0xE8873A);
inline constexpr ImVec4 playHover = rgb(0xF0A060);
inline constexpr ImVec4 playActive = rgb(0xC96E28);

// The axes' lines, and the inspector's strips along a vector's fields (marks, not text; W's strip is textDisabled).
inline constexpr ImVec4 axisX = rgb(0xE5534B);
inline constexpr ImVec4 axisY = rgb(0x6CC24A);
inline constexpr ImVec4 axisZ = rgb(0x4A8CD9);

// The viewport's grid on the ground (lines in the world, not text): its lines, and every tenth line brighter. The X and Y
// axes through the origin take axisX and axisY.
inline constexpr ImVec4 gridMinor = rgb(0x808080, 0.22f);
inline constexpr ImVec4 gridMajor = rgb(0xA0A0A0, 0.45f);

// The Profiler panel's graph on bgFrame: the frame, CPU and GPU times' lines (7.3, 5.7 and 6.7), and the 60 and 30 fps
// levels (3.8; lines, not text).
inline constexpr ImVec4 plotFrame = textDim;
inline constexpr ImVec4 plotCpu = accentHover;
inline constexpr ImVec4 plotGpu = axisY;
inline constexpr ImVec4 plotLevel = textDisabled;

// The light and camera icons in the hierarchy: 14.2 and 10.0 on the window, 7.4 and 5.2 on a selected row. In the
// viewport a light's icon takes the light's color, on the backdrop (14.4 for lightIcon over black); iconSelected is
// the ring around a selected icon, a line, not text.
inline constexpr ImVec4 lightIcon = rgb(0xFFE678);
inline constexpr ImVec4 cameraIcon = rgb(0x8CC8FF);
// The mesh and scene instance icons in the hierarchy and the inspector: 8.2 and 9.3 on the window, 4.3 and 4.9 on a
// selected row (icons are graphics: 3:1 is their minimum). The mesh's steel blue is darker and grayer than the camera's. The sky and the ambient light take
// lightIcon; scripted, group and empty entities textDim.
inline constexpr ImVec4 meshIcon = rgb(0x7EB6E6);
inline constexpr ImVec4 instanceIcon = rgb(0xC3B1FF);
// The content browser's and the asset slots' icons by asset kind (meshes take meshIcon, models instanceIcon, environments
// lightIcon, other files textDim): folders, materials, textures and scene files. 4.8, 4.4, 5.1 and 4.2 on a selected
// row, above 8 on the window.
inline constexpr ImVec4 folderIcon = rgb(0xD9B56E);
inline constexpr ImVec4 materialIcon = rgb(0xF0A070);
inline constexpr ImVec4 textureIcon = rgb(0x8CCF8C);
inline constexpr ImVec4 sceneIcon = rgb(0xE79AC4);
inline constexpr ImVec4 iconBackdrop = rgb(0x1E1E1E, 0.78f);
inline constexpr ImVec4 iconSelected = rgb(0xFFA028);
// The checkerboard behind a texture's transparent parts (the texture editor).
inline constexpr ImVec4 checkerDark = rgb(0x4A4A4A);
inline constexpr ImVec4 checkerLight = rgb(0x6E6E6E);
// A post-process volume's box in the viewport (a line in the world, not text).
inline constexpr ImVec4 postProcessVolume = rgb(0x5CD6B8);
// The icons of particle emitters, decals, billboards and audio sources in the viewport, on the backdrop over black:
// 8.8, 7.7, 10.8 and 10.4. A decal's box and arrow take its icon's color.
inline constexpr ImVec4 particlesIcon = rgb(0xFF9E5E);
inline constexpr ImVec4 decalIcon = rgb(0xE58AE0);
inline constexpr ImVec4 billboardIcon = rgb(0x9BD97C);
inline constexpr ImVec4 audioIcon = rgb(0x6FD3E8);

// The color of secondary content on a row: textMuted, or textDim on a selected row, where textMuted falls below 4.5:1.
// Read-only rows carry the lock icon as well, so the state shows without the color.
constexpr auto mutedText(bool selected) -> ImVec4
{
    return selected ? textDim : textMuted;
}

// The packed color a draw list takes.
inline auto packed(const ImVec4& color) -> ImU32
{
    return ImGui::ColorConvertFloat4ToU32(color);
}

// The factor the metrics are multiplied by: the monitor's content scale times the user's UI scale, as of the last
// applyStyle (1 before it). Anything that draws in pixels, or sizes a window or widget by a number, multiplies by it;
// sizes taken from the style or the font (GetFrameHeight, GetFontSize) already include it.
inline auto scale() -> float
{
    const ImGuiStyle& style = ImGui::GetStyle();
    return style.FontScaleDpi * style.FontScaleMain;
}

// The monitor's part of scale(): the window's content scale as of the last applyStyle.
inline auto contentScale() -> float
{
    return ImGui::GetStyle().FontScaleDpi;
}

// The font families. They stay null (ImGui's default font) until loadFonts found the files.
struct Fonts
{
    ImFont* ui{ nullptr };
    ImFont* mono{ nullptr };
};

inline auto fonts() -> Fonts&
{
    static Fonts instance;
    return instance;
}

// The console's and the IDs' font until it goes out of scope; the size stays the current one.
class MonospaceScope
{
public:
    MonospaceScope() { ImGui::PushFont(fonts().mono, 0.0f); }
    MonospaceScope(const MonospaceScope&) = delete;
    auto operator=(const MonospaceScope&) -> MonospaceScope& = delete;
    ~MonospaceScope() { ImGui::PopFont(); }
};

// The accent fill on the buttons drawn until it goes out of scope: the default button, an active toggle or tool. With
// 'filled' false it leaves them as they are.
class AccentFillScope
{
public:
    explicit AccentFillScope(bool filled = true) :
        m_filled{ filled }
    {
        if (!m_filled)
            return;
        ImGui::PushStyleColor(ImGuiCol_Button, accentFill);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, accentFillHover);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, accentFillActive);
    }
    AccentFillScope(const AccentFillScope&) = delete;
    auto operator=(const AccentFillScope&) -> AccentFillScope& = delete;
    ~AccentFillScope()
    {
        if (m_filled)
            ImGui::PopStyleColor(3);
    }

private:
    bool m_filled;
};

// What an editor script (tests/README.md, "Editor scripts") calls the last item, for one whose label doesn't say: 'name',
// or "name/part" with a 'part'. Does nothing while no script runs, and in Release and Shipping builds.
inline void nameItem(const char* name, const char* part = nullptr)
{
    ImGuiContext& g = *ImGui::GetCurrentContext(); // ImGui's macro reads this name
    if (!g.TestEngineHookItems)
        return;
    char label[256];
    ImFormatString(label, sizeof(label), "%s%s%s", name, part ? "/" : "", part ? part : "");
    IMGUI_TEST_ENGINE_ITEM_INFO(g.LastItemData.ID, label, g.LastItemData.StatusFlags);
}

// A square button showing one of 'icons'; 'id' is unique among the window's buttons, and the button's name in an editor
// script (nameItem). 'active' marks the chosen tool.
inline auto iconButton(const char* icon, const char* id, bool active = false) -> bool
{
    const AccentFillScope fill{ active };
    ImGui::PushID(id);
    const float side = ImGui::GetFrameHeight();
    // No padding: the icon is wider than the square less the frame padding, and ImGui would put it at the left padding
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2{ 0.0f, 0.0f });
    const bool pressed = ImGui::Button(icon, ImVec2{ side, side });
    nameItem(id);
    ImGui::PopStyleVar();
    ImGui::PopID();
    return pressed;
}
}
