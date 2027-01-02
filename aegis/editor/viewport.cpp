module;

#include <cfloat>

#include <imgui.h>
#include <imgui_internal.h>
#include <ImGuizmo.h>

#include "aegis/editor/theme.h"

module aegis.editor;
import std;
import aegis.animation;
import aegis.audio;
import aegis.core;
import aegis.math;
import aegis.particles;
import aegis.reflect;
import aegis.render_passes;
import aegis.rhi;
import aegis.ui;
import aegis.world;
import :control_image;
import :edits;
import :statistics;
import :theme;
import :widgets;

namespace aegis::editor
{
namespace
{
// The entities' icons: their radius in pixels at 100%, which scaled is also how near a click has to be. Icons
// farther from the camera than iconFadeStart shrink and fade linearly until iconFadeEnd, from where on they keep
// these shares of their radius and opacity.
constexpr float iconRadius{ 9.0f };
constexpr float iconFadeStart{ 10.0f };
constexpr float iconFadeEnd{ 40.0f };
constexpr float iconMinScale{ 0.4f };
constexpr float iconMinAlpha{ 0.35f };
// The share of the camera speed's range (minCameraSpeed to maxCameraSpeed, covered logarithmically) a pixel of drag moves it.
constexpr float speedDragRate{ 0.002f };
// The navigation gizmo in frame heights: its radius to the axis ends and each end's disc. The negative ends' discs are
// dimmer: their fill keeps this share of the axis color's opacity.
constexpr float navigationRadius{ 1.8f };
constexpr float navigationDisc{ 0.42f };
constexpr float navigationNegativeAlpha{ 0.4f };
// What a focus frames around an entity without a mesh.
constexpr float pointFocusRadius{ 1.0f };
// A scene dropped into the view lands on the ground under the cursor if it is this near, else this far along the ray.
constexpr float dropMaxDistance{ 100.0f };
constexpr float dropFallbackDistance{ 5.0f };
// The brackets around the selected and hovered entities, in pixels at 100%: a box smaller than bracketMinSize grows to
// it, each arm is a quarter of its side but at most bracketMaxArm, and an icon's box is bracketIconGap outside its
// ring. The active entity's are the accent at full strength and wider; the other selected and the hovered entity's
// are fainter. Each sits on a dark outline so it reads on any scene.
constexpr float bracketMinSize{ 12.0f };
constexpr float bracketMaxArm{ 16.0f };
constexpr float bracketIconGap{ 3.0f };
constexpr float bracketActiveWidth{ 2.0f };
constexpr float bracketWidth{ 1.5f };
constexpr float bracketSelectedAlpha{ 0.7f };
constexpr float bracketHoverAlpha{ 0.45f };
constexpr float bracketOutlineAlpha{ 0.6f };
// The shapes drawShapes draws in the world. A directional light's arrow is directionalArrowLength meters long, an arrow's
// head a cone arrowHeadShare of its length and arrowHeadAngle wide. A camera's frustum is cut at cameraFrustumLength meters,
// or its far plane where that is nearer. A shape whose entity is not selected (shown "for all") keeps
// unselectedShapeAlpha of its color's alpha, a spot light's inner cone innerConeAlpha, and a selected entity's culling
// sphere that is not the active one's selectedBoundsAlpha. A spot light's cone is drawn at most maxConeAngle wide. A
// post-process volume's blend shell keeps blendShellAlpha of its box's alpha.
constexpr float directionalArrowLength{ 2.0f };
constexpr float arrowHeadShare{ 0.15f };
constexpr float arrowHeadAngle{ std::numbers::pi_v<float> / 8.0f };
constexpr float cameraFrustumLength{ 10.0f };
constexpr float unselectedShapeAlpha{ 0.35f };
constexpr float innerConeAlpha{ 0.5f };
constexpr float selectedBoundsAlpha{ 0.6f };
constexpr float maxConeAngle{ std::numbers::pi_v<float> * 0.5f * 0.99f };
constexpr float blendShellAlpha{ 0.4f };

// Where an entity without a mesh of its own shows: as a ViewModel draws it if it or something below it is drawn through
// one, else its global transform, where lights, cameras and particles stay.
auto shownLocation(const world::Registry& registry, world::Entity entity) -> math::Float3
{
    const bool drawn = std::ranges::any_of(registry.subtree(entity), [&](world::Entity below) {
        return registry.has<MeshRenderer>(below) || registry.has<animation::SkinnedMeshRenderer>(below) || registry.has<Billboard>(below);
    });
    return drawn ? viewModelTransform(registry, entity).location() : registry.get<GlobalTransform>(entity).location();
}

// Corner brackets around 'box' in the accent at 'alpha', over a dark outline, 'width' pixels wide at 100%.
void drawCornerBrackets(ImDrawList* drawList, ImRect box, float alpha, float width)
{
    const float scale = theme::scale();
    const ImVec2 center = box.GetCenter();
    const float halfMin = bracketMinSize * scale * 0.5f;
    box.Min = ImVec2{ std::min(box.Min.x, center.x - halfMin), std::min(box.Min.y, center.y - halfMin) };
    box.Max = ImVec2{ std::max(box.Max.x, center.x + halfMin), std::max(box.Max.y, center.y + halfMin) };
    const float armX = std::min(box.GetWidth() * 0.25f, bracketMaxArm * scale);
    const float armY = std::min(box.GetHeight() * 0.25f, bracketMaxArm * scale);

    ImVec4 color = theme::accent;
    color.w *= alpha;
    ImVec4 outline = theme::bgDeep;
    outline.w = bracketOutlineAlpha * alpha;
    // Each corner, and the directions its arms point in: into the box
    const std::array corners{
        std::pair{ box.Min, ImVec2{ 1.0f, 1.0f } },
        std::pair{ ImVec2{ box.Max.x, box.Min.y }, ImVec2{ -1.0f, 1.0f } },
        std::pair{ box.Max, ImVec2{ -1.0f, -1.0f } },
        std::pair{ ImVec2{ box.Min.x, box.Max.y }, ImVec2{ 1.0f, -1.0f } },
    };
    for (const bool shadow : { true, false })
    {
        for (const auto& [corner, inward] : corners)
        {
            const std::array points{ ImVec2{ corner.x, corner.y + inward.y * armY }, corner, ImVec2{ corner.x + inward.x * armX, corner.y } };
            drawList->AddPolyline(points.data(), static_cast<int>(points.size()), theme::packed(shadow ? outline : color), ImDrawFlags_None,
                (shadow ? width + 2.0f : width) * scale);
        }
    }
}

// An sRGB color (a theme token, iconTint) as the linear color DebugLines and GroundGrid draw with, its alpha times 'alpha'.
auto lineColor(math::Float3 srgb, float alpha) -> math::Float4
{
    return { srgbToLinear(srgb.x), srgbToLinear(srgb.y), srgbToLinear(srgb.z), alpha };
}

auto lineColor(const ImVec4& srgb, float alpha = 1.0f) -> math::Float4
{
    return lineColor(math::Float3{ srgb.x, srgb.y, srgb.z }, srgb.w * alpha);
}

// The cursor in the view's ndc (y up).
auto toNdc(const ImVec2& cursor, float x, float y, float width, float height) -> math::Float2
{
    return { (cursor.x - x) / width * 2.0f - 1.0f, 1.0f - (cursor.y - y) / height * 2.0f };
}
}

auto meshBounds(const world::Registry& registry, world::Entity entity) -> std::optional<Sphere>
{
    const auto placed = [](const auto* mesh, const GlobalTransform& transform) -> std::optional<Sphere> {
        if (!mesh)
            return std::nullopt;
        const auto& bounds = mesh->bounds();
        return transformSphere(Sphere{ .center = bounds.center, .radius = bounds.radius }, transform.matrix);
    };
    if (registry.has<MeshRenderer, GlobalTransform>(entity))
        return placed(registry.get<MeshRenderer>(entity).mesh.get(), viewModelTransform(registry, entity));
    if (!registry.has<animation::SkinnedMeshRenderer>(entity))
        return std::nullopt;
    // Drawn in the Pose entity's space, as the render bridge places it
    const auto& renderer = registry.get<animation::SkinnedMeshRenderer>(entity);
    const auto pose = registry.find(renderer.pose);
    if (!pose || !registry.has<GlobalTransform>(pose))
        return std::nullopt;
    const auto transform = viewModelTransform(registry, entity, registry.get<GlobalTransform>(pose));
    const auto* posed = registry.has<animation::Pose>(pose) ? &registry.get<animation::Pose>(pose) : nullptr;
    if (!renderer.mesh || !renderer.mesh->skinned() || !posed || !posed->builtFor || posed->matrices.size() != posed->builtFor->joints.size())
        return placed(renderer.mesh.get(), transform);

    // The joints can scale and move the vertices even in the bind pose. Two spheres hold them all: one around the mesh's as
    // each joint moves it, exact in the bind pose, and culling's around the joints, smaller in most others
    const auto& skeleton = *posed->builtFor;
    const auto& bounds = renderer.mesh->bounds();
    std::optional<Sphere> moved;
    for (std::size_t joint = 0; joint < skeleton.joints.size(); ++joint)
    {
        if (skeleton.joints[joint].radius <= 0.0f)
            continue; // It moves no vertex
        const auto sphere = transformSphere(Sphere{ .center = bounds.center, .radius = bounds.radius }, posed->matrices[joint] * skeleton.joints[joint].inverseBind);
        moved = moved ? enclose(*moved, sphere) : sphere;
    }
    const auto culled = render_passes::detail::skinnedBoundingSphere(render_passes::detail::jointPalette(posed->matrices, skeleton), skeleton);
    if (!moved || !culled)
        return placed(renderer.mesh.get(), transform);
    return transformSphere(culled->radius < moved->radius ? Sphere{ .center = culled->center, .radius = culled->radius } : *moved, transform.matrix);
}

auto Viewport::aspect() const -> float
{
    const auto extent = m_extent.current();
    return extent ? static_cast<float>(extent->width) / static_cast<float>(extent->height) : 1.0f;
}

auto Viewport::snapping() const -> bool
{
    return m_snap != ImGui::GetIO().KeyCtrl;
}

auto Viewport::renderView() const -> std::optional<RenderView>
{
    const auto extent = m_extent.current();
    if (!extent)
        return std::nullopt;
    return viewAt(*extent);
}

auto Viewport::firstView(PixelSize fallback) -> RenderView
{
    m_extent.start(m_extent.saved().value_or(fallback));
    return viewAt(*m_extent.current());
}

auto Viewport::viewAt(PixelSize extent) const -> RenderView
{
    if (m_gameView)
        return RenderView{ .camera = std::nullopt, .extent = rhi::Extent2D{ extent.width, extent.height } };
    const float aspect = static_cast<float>(extent.width) / static_cast<float>(std::max(extent.height, 1u));
    return RenderView{
        .camera = RenderView::Camera{ .view = m_camera.view(), .projection = m_camera.projection(aspect), .position = m_camera.position() },
        .extent = rhi::Extent2D{ extent.width, extent.height },
    };
}

void Viewport::draw(ActionRegistry& actions, EditorContext& editor, FrameContext& frame, const std::function<void()>& bar, const std::function<void()>& topBar)
{
    const bool focusRequested = editor.takeFocusRequest(); // Taken even while the viewport can't show it
    if (focusRequested)
        m_hoverCurrent = false; // The camera moves under the cursor
    if (!m_cameraPlaced)
        placeCamera(frame.world);

    // Alone in its dock node the viewport has no tab bar; it can't be closed, only undocked
    ImGuiWindowClass windowClass;
    windowClass.DockNodeFlagsOverrideSet = ImGuiDockNodeFlags_AutoHideTabBar;
    ImGui::SetNextWindowClass(&windowClass);
    ImGui::SetNextWindowSize(ImVec2{ 960.0f * theme::scale(), 540.0f * theme::scale() }, ImGuiCond_FirstUseEver);
    if (!m_fullWindow && std::exchange(m_moveFocus, false))
        ImGui::SetNextWindowFocus();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{ 0.0f, 0.0f });
    bool visible = ImGui::Begin("Viewport", nullptr, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar();
    if (m_fullWindow)
    {
        // Submitted but empty, so its dock node and the layout stay; the image goes into the window over the display
        ImGui::End();
        visible = beginFullWindow();
    }
    bool gizmo = false;
    if (visible)
    {
        if (bar)
            drawBar(bar);
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const ImVec2 size = ImGui::GetContentRegionAvail();
        const Rect rect{ .x = origin.x, .y = origin.y, .width = std::max(size.x, 1.0f), .height = std::max(size.y, 1.0f) };
        m_imageRect = rect;
        m_extent.update({ static_cast<std::uint32_t>(rect.width), static_cast<std::uint32_t>(rect.height) });

        // Not an item: ImGuizmo only starts a drag while no item is hovered (windows move by their title bar only)
        const ImVec2 cursor = ImGui::GetIO().MousePos;
        m_hovered = ImGui::IsWindowHovered() && cursor.x >= rect.x && cursor.y >= rect.y && cursor.x < rect.x + rect.width && cursor.y < rect.y + rect.height;
        m_focused = ImGui::IsWindowFocused();

        // The graph renders into the view the viewport asked for last frame, always the first (EditorShell::reply);
        // until then the scene renders onto the window. While a new size settles, the image stretches to the panel.
        if (!frame.views.empty())
        {
            if (const auto texture = frame.presentation.uiTexture(frame.frameGraph.pool().texture(frame.views.front().final).view))
                ImGui::GetWindowDrawList()->AddImage(ImTextureRef{ texture }, origin, ImVec2{ rect.x + rect.width, rect.y + rect.height });
        }
        if (editor.playing())
        {
            // The play world is not the edit world: a frame inside the image says so
            const float thickness = ImGui::GetFontSize() * 0.25f;
            const float inset = thickness * 0.5f;
            ImGui::GetWindowDrawList()->AddRect(ImVec2{ rect.x + inset, rect.y + inset }, ImVec2{ rect.x + rect.width - inset, rect.y + rect.height - inset }, theme::packed(theme::playFrame), 0.0f, 0, thickness);
        }
        int cornerRow = 0;
        if (givesInputToGame() && !m_releaseHint.empty())
            drawCornerLabel(rect, m_releaseHint, cornerRow++);
        // Every main view of the shown world shows the mode, so a screenshot of any says what it shows
        if (const auto* lighting = lightingSettings(frame.frameGraph.describePasses()); lighting && lighting->viewMode != render_passes::LightingViewMode::SceneColor)
            drawCornerLabel(rect, std::format("View mode: {}", viewModeLabel(lighting->viewMode)), cornerRow);
        if (topBar)
            drawTopBar(rect, topBar);

        if (!m_gameView)
        {
            updateCamera(editor, frame.deltaSeconds);
            if (focusRequested)
                focusSelection(editor);
            // UI mode edits the controls on its canvas instead of entities: no icons, brackets, gizmo or entity picking
            const auto* canvas = uiCanvas(editor); // Leaves UI mode when the canvas is gone
            const auto* tree = canvas ? canvas->tree() : nullptr;
            const bool outlines = laidOut(tree) && !frame.views.empty();
            // The canvases lay out at the extent of the view the image shows
            ControlImage image{ .tree = tree, .rect = { .position = { rect.x, rect.y }, .size = { rect.width, rect.height } }, .viewSize = { 1.0f, 1.0f } };
            if (!frame.views.empty())
                image.viewSize = { static_cast<float>(frame.views.front().extent.x), static_cast<float>(frame.views.front().extent.y) };
            std::vector<PickIcon> icons;
            if (m_uiMode)
            {
                if (outlines)
                    drawControlOutlines(editor, image);
            }
            else
            {
                updateGizmoMode();
                icons = drawIcons(editor, rect);
                drawBrackets(editor, rect, icons);
                gizmo = drawGizmo(editor, rect);
            }
            drawToolbar(editor, frame, rect);
            drawOverlayCluster(editor, frame, rect);
            if (m_uiMode && outlines)
                editControls(editor, image);
            else if (m_uiMode)
            {
                // A drag outlasts a frame whose canvas tree is not laid out (rebuilt, not drawn yet)
                m_hoveredControl.reset();
                if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
                    endControlDrag(editor);
            }
            else
            {
                updateHover(editor, rect, icons, gizmo);
                pick(editor, rect, icons, gizmo);
                openContextMenu(editor, rect, icons);
            }
            acceptDrop(editor, frame, rect);
        }
        drawContextMenus(actions, editor, frame);

        // Mapped onto the view the image shows (stretched while a new size settles), whose pixels the canvases lay out in
        m_viewCursor.reset();
        if (m_hovered && !ImGui::IsAnyItemHovered() && !frame.views.empty())
        {
            const auto extent = frame.views.front().extent;
            m_viewCursor = cursorInView({ cursor.x, cursor.y }, { rect.x, rect.y }, { rect.width, rect.height },
                { static_cast<float>(extent.x), static_cast<float>(extent.y) });
        }
    }
    else
    {
        m_imageRect.reset();
        m_viewCursor.reset();
        m_hovered = false;
        m_focused = false;
        m_flying = m_orbiting = m_panning = false;
        m_hoveredId.reset();
        m_hoverCurrent = false;
    }
    // The drag ends when the gizmo is released, or no longer drawn (the selection changed under it)
    if (!gizmo || !ImGuizmo::IsUsing())
        endGizmoDrag(editor);
    if (!gizmo)
        ImGuizmo::Enable(false); // Ends its drag too, which only Manipulate does otherwise; drawGizmo enables it again
    ImGui::End();
}

void Viewport::setFullWindow(bool fullWindow)
{
    if (fullWindow == m_fullWindow)
        return;
    m_fullWindow = fullWindow;
    m_moveFocus = m_focused;
    m_flying = m_orbiting = m_panning = false; // The image moves under the cursor
    m_hoverCurrent = false;
}

auto Viewport::beginFullWindow() -> bool
{
    const ImGuiViewport* display = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(display->Pos);
    ImGui::SetNextWindowSize(display->Size);
    ImGui::SetNextWindowViewport(display->ID);
    if (std::exchange(m_moveFocus, false))
        ImGui::SetNextWindowFocus();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{ 0.0f, 0.0f });
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    // Over the docked panels, which are still drawn below it. It comes to the front as it appears, not on focus,
    // so the drawer, which takes the focus when it opens, shows over it.
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                   ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoFocusOnAppearing;
    const bool visible = ImGui::Begin("##FullViewport", nullptr, flags);
    ImGui::PopStyleVar(3);
    if (ImGui::IsWindowAppearing())
        ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
    return visible;
}

void Viewport::drawTopBar(const Rect& rect, const std::function<void()>& topBar)
{
    // A child window: the cursor over it is not over the image, so it neither picks nor moves the camera
    const ImGuiStyle& style = ImGui::GetStyle();
    const ImVec2 cursor = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos(ImVec2{ std::round(rect.x + (rect.width - m_topBarWidth) * 0.5f), rect.y + style.ItemSpacing.y * 2.0f });
    ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::bgPopup);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, style.FrameRounding);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{ style.ItemSpacing.x, style.FramePadding.y });
    const ImGuiChildFlags childFlags = ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_AutoResizeX | ImGuiChildFlags_AutoResizeY |
                                       ImGuiChildFlags_AlwaysAutoResize;
    if (ImGui::BeginChild("##topBar", ImVec2{ 0.0f, 0.0f }, childFlags, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse))
        topBar();
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
    m_topBarWidth = ImGui::GetItemRectSize().x;
    ImGui::SetCursorScreenPos(cursor);
}

void Viewport::releaseInput()
{
    ImGui::SetWindowFocus(nullptr);
    m_focused = false;
}

void Viewport::setGameView(bool gameView)
{
    m_gameView = gameView;
    m_flying = m_orbiting = m_panning = false;
    m_hoveredId.reset();
    m_hoverCurrent = false;
    m_gizmoDrag.reset(); // A drag still going belongs to the world left behind: the shell records it first (endGizmoDrag)
    // ImGuizmo's own drag would go on in the first frame after Stop; drawGizmo enables it again
    ImGuizmo::Enable(false);
}

void Viewport::placeCamera(world::World& world)
{
    m_cameraPlaced = true;
    auto& registry = world.registry();
    const auto camera = world.mainCamera();
    if (!registry.has<Transform>(camera))
        return; // Null, or not placed: the default view
    // Before the first update the global transform may not be derived yet; a root camera's local one is its global
    const auto parent = registry.parent(camera);
    const bool root = !parent || !registry.has<GlobalTransform>(camera);
    const auto location = root ? registry.get<Transform>(camera).location : registry.get<GlobalTransform>(camera).location();
    const auto forward = root ? registry.get<Transform>(camera).forward() : registry.get<GlobalTransform>(camera).forward();
    m_camera.lookAlong(location, forward);
}

void Viewport::updateCamera(EditorContext& editor, float deltaSeconds)
{
    const ImGuiIO& io = ImGui::GetIO();
    // A drag starts in the viewport, not on an overlay (the tool buttons, the gizmo, ...), and lasts while its button is
    // held, even when the cursor leaves the panel. The overlays come later in the frame: this asks about the last one's.
    const bool canStart = m_hovered && !ImGui::IsAnyItemHovered();
    if (canStart && ImGui::IsMouseClicked(ImGuiMouseButton_Right))
    {
        m_flying = true;
        m_flyClick.press({ io.MousePos.x, io.MousePos.y });
    }
    if (canStart && io.KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
        m_orbiting = true;
    if (canStart && ImGui::IsMouseClicked(ImGuiMouseButton_Middle))
        m_panning = true;
    const bool released = m_flying && !ImGui::IsMouseDown(ImGuiMouseButton_Right);
    m_flying = m_flying && ImGui::IsMouseDown(ImGuiMouseButton_Right);
    m_orbiting = m_orbiting && ImGui::IsMouseDown(ImGuiMouseButton_Left);
    m_panning = m_panning && ImGui::IsMouseDown(ImGuiMouseButton_Middle);

    CameraInput input{
        .cursorDelta = { io.MouseDelta.x, io.MouseDelta.y },
        .wheel = m_hovered || m_flying ? io.MouseWheel : 0.0f,
        .fly = m_flying,
        .orbit = m_orbiting,
        .pan = m_panning,
    };
    if (m_flying)
    {
        const auto axis = [](ImGuiKey positive, ImGuiKey negative) {
            return (ImGui::IsKeyDown(positive) ? 1.0f : 0.0f) - (ImGui::IsKeyDown(negative) ? 1.0f : 0.0f);
        };
        input.move = { axis(ImGuiKey_D, ImGuiKey_A), axis(ImGuiKey_W, ImGuiKey_S), axis(ImGuiKey_E, ImGuiKey_Q) };
    }
    // The release frame's movement counts too: the menu opens where the button was let go. Its wheel dollies, not flies
    if (m_flying || released)
        m_flyClick.hold({ io.MousePos.x, io.MousePos.y }, m_flying ? input : CameraInput{});
    // A release that neither dragged past ImGui's threshold nor flew is a click, which opens a menu
    m_rightClicked = released && m_flyClick.release(io.MouseDragThreshold);

    auto& preferences = editor.preferences();
    const float speed = preferences.cameraSpeed;
    m_camera.setSpeed(speed);
    m_camera.update(input, deltaSeconds);
    // The wheel changes the speed while flying; the speed field shows it
    preferences.cameraSpeed = std::clamp(m_camera.speed(), minCameraSpeed, maxCameraSpeed);
}

void Viewport::focusSelection(const EditorContext& editor)
{
    auto* world = editor.world();
    if (!world)
        return;
    // The union of the selected roots' bounds: their meshes, or a point's sphere for one without
    auto& registry = world->registry();
    std::optional<Sphere> framed;
    for (const auto root : selectedRoots(registry, editor.selection()))
    {
        auto bounds = meshBounds(registry, root);
        if (!bounds && registry.has<GlobalTransform>(root))
            bounds = Sphere{ .center = shownLocation(registry, root), .radius = pointFocusRadius };
        if (bounds)
            framed = framed ? enclose(*framed, *bounds) : *bounds;
    }
    if (framed)
        m_camera.focus(framed->center, framed->radius);
}

void Viewport::updateGizmoMode()
{
    // Only with the viewport focused, and not while flying (WASD/QE move the camera) or typing
    const ImGuiIO& io = ImGui::GetIO();
    if (!m_focused || m_flying || io.WantTextInput || io.KeyCtrl || ImGuizmo::IsUsing())
        return;

    if (ImGui::IsKeyPressed(ImGuiKey_Q, false))
        m_gizmoMode = GizmoMode::None;
    else if (ImGui::IsKeyPressed(ImGuiKey_W, false))
        m_gizmoMode = GizmoMode::Translate;
    else if (ImGui::IsKeyPressed(ImGuiKey_E, false))
        m_gizmoMode = GizmoMode::Rotate;
    else if (ImGui::IsKeyPressed(ImGuiKey_R, false))
        m_gizmoMode = GizmoMode::Scale;
}

auto Viewport::drawGizmo(EditorContext& editor, const Rect& rect) -> bool
{
    auto* world = editor.world();
    const auto selected = editor.selectedEntity();
    if (m_gizmoMode == GizmoMode::None || !world)
        return false;
    auto& registry = world->registry();
    if (!registry.valid(selected) || !registry.has<Transform, GlobalTransform>(selected))
        return false;

    ImGuizmo::SetOrthographic(false);
    ImGuizmo::SetDrawlist();
    ImGuizmo::SetRect(rect.x, rect.y, rect.width, rect.height);
    ImGuizmo::Enable(!cameraDragged());

    const math::Float4x4 view = m_camera.view();
    math::Float4x4 projection = m_camera.projection(aspect());
    projection[1, 1] *= -1.0f; // ImGuizmo expects y up

    // The gizmo works in world space; the result is converted back to the local transforms
    math::Float4x4 matrix = registry.get<GlobalTransform>(selected).matrix;

    auto operation = ImGuizmo::OPERATION::TRANSLATE;
    const auto& preferences = editor.preferences();
    float snapValue = preferences.snapTranslate;
    if (m_gizmoMode == GizmoMode::Rotate)
    {
        operation = ImGuizmo::OPERATION::ROTATE;
        snapValue = preferences.snapRotate;
    }
    else if (m_gizmoMode == GizmoMode::Scale)
    {
        operation = ImGuizmo::OPERATION::SCALE;
        snapValue = preferences.snapScale;
    }
    const std::array snapValues{ snapValue, snapValue, snapValue };
    // Scaling is always along the entity's own axes
    const auto mode = m_gizmoSpace == GizmoSpace::World && m_gizmoMode != GizmoMode::Scale ? ImGuizmo::MODE::WORLD : ImGuizmo::MODE::LOCAL;

    // ImGuizmo is column-major: it reads and writes the transposes
    using Floats = std::array<float, 16>;
    const auto gizmoView = std::bit_cast<Floats>(math::transpose(view));
    const auto gizmoProjection = std::bit_cast<Floats>(math::transpose(projection));
    auto gizmoMatrix = std::bit_cast<Floats>(math::transpose(matrix));
    const math::Float4x4 before = matrix;
    const bool changed = ImGuizmo::Manipulate(gizmoView.data(), gizmoProjection.data(), operation, mode, gizmoMatrix.data(), nullptr,
        snapping() ? snapValues.data() : nullptr);
    matrix = math::transpose(std::bit_cast<math::Float4x4>(gizmoMatrix));
    if ((changed || ImGuizmo::IsUsing()) && !m_gizmoDrag)
        beginGizmoDrag(editor, before);
    if (!changed || !m_gizmoDrag)
        return true;

    // The change of the active entity's world matrix since the drag began, applied to every root's
    const math::Float4x4 delta = matrix * math::inverse(m_gizmoDrag->start);
    const auto active = registry.get<StableId>(selected);
    const auto edits = editor.edits();
    for (const auto& root : m_gizmoDrag->roots)
    {
        const auto entity = registry.find(root.id);
        const auto start = m_gizmoDrag->transforms.start(root.id);
        if (!entity || !start || !registry.has<Transform>(entity))
            continue;
        GlobalTransform parentGlobal{};
        const auto parent = registry.parent(entity);
        if (parent && registry.has<GlobalTransform>(parent))
            parentGlobal = registry.get<GlobalTransform>(parent);
        const Transform moved = draggedTransform(m_gizmoDrag->kind, *start, parentGlobal, root.id == active ? matrix : delta * root.start);
        if (auto written = m_gizmoDrag->transforms.update(edits, entity, moved); !written)
            log::warn("Cannot move the entity: {}", describe(written.error()));
    }
    return true;
}

void Viewport::beginGizmoDrag(EditorContext& editor, const math::Float4x4& start)
{
    auto& registry = editor.world()->registry();
    // The mode stays as it is until the drag ends (updateGizmoMode)
    const auto [kind, verb] = m_gizmoMode == GizmoMode::Rotate  ? std::pair{ DragKind::Rotate, "Rotate" }
                              : m_gizmoMode == GizmoMode::Scale ? std::pair{ DragKind::Scale, "Scale" }
                                                                : std::pair{ DragKind::Move, "Move" };
    std::vector<world::Entity> entities;
    std::vector<GizmoRoot> roots;
    for (const auto root : selectedRoots(registry, editor.selection()))
    {
        // The drag leaves out what it cannot record (an entity of a nested scene instance)
        if (!registry.has<Transform, GlobalTransform>(root) || entityAccess(registry, root) == EntityAccess::Locked)
            continue;
        entities.push_back(root);
        roots.push_back({ .id = registry.get<StableId>(root), .start = registry.get<GlobalTransform>(root).matrix });
    }
    m_gizmoDrag.emplace(start, kind, std::move(roots), TransformDrag{ editor.edits(), entities, verb });
}

void Viewport::endGizmoDrag(EditorContext& editor)
{
    if (!m_gizmoDrag)
        return;
    auto drag = std::move(*m_gizmoDrag);
    m_gizmoDrag.reset();
    if (editor.world())
        drag.transforms.end(editor.edits(), editor.undoStack());
}

void Viewport::drawToolbar(EditorContext& editor, FrameContext& frame, const Rect& rect)
{
    const ImGuiStyle& style = ImGui::GetStyle();
    ImGui::SetCursorScreenPos(ImVec2{ rect.x + style.ItemSpacing.x, rect.y + style.ItemSpacing.y });

    // UI mode's button first; in UI mode the document and its scale take the place of the gizmo's buttons
    drawUiModeButton(editor);
    ImGui::SameLine(0.0f, style.ItemSpacing.x * 2.0f);
    if (m_uiMode)
    {
        drawUiModeLabel(editor);
        ImGui::SameLine(0.0f, style.ItemSpacing.x * 2.0f);
        drawAnchorsButton(editor, frame);
        ImGui::SameLine();
    }
    else
    {
        const auto modeButton = [this](const char* icon, const char* id, GizmoMode mode, const char* tooltip) {
            if (theme::iconButton(icon, id, m_gizmoMode == mode))
                m_gizmoMode = mode;
            ImGui::SetItemTooltip("%s", tooltip);
            ImGui::SameLine();
        };
        modeButton(theme::icons::select, "select", GizmoMode::None, "Select (Q)");
        modeButton(theme::icons::move, "move", GizmoMode::Translate, "Move (W)");
        modeButton(theme::icons::rotate, "rotate", GizmoMode::Rotate, "Rotate (E)");
        modeButton(theme::icons::scale, "scale", GizmoMode::Scale, "Scale (R)");

        ImGui::SameLine(0.0f, style.ItemSpacing.x * 2.0f);
        const bool local = m_gizmoSpace == GizmoSpace::Local;
        if (theme::iconButton(local ? theme::icons::local : theme::icons::world, "space"))
            m_gizmoSpace = local ? GizmoSpace::World : GizmoSpace::Local;
        ImGui::SetItemTooltip("%s axes: the entity's own or the world's, click to switch (scaling always uses the entity's)", local ? "Local" : "World");
        ImGui::SameLine();
    }
    // Lit while snapping is in effect, so holding Ctrl flips it
    const bool snap = snapping();
    if (theme::iconButton(theme::icons::snap, "snap", snap))
        m_snap = !m_snap;
    if (m_uiMode)
        ImGui::SetItemTooltip("Snap %s%s, click to turn it %s; holding Ctrl inverts it. Moved edges snap to %.3g UI units", snap ? "on" : "off",
            ImGui::GetIO().KeyCtrl ? " (Ctrl held)" : "", snap ? "off" : "on", controlSnapStep);
    else
        ImGui::SetItemTooltip("Snap %s%s, click to turn it %s; holding Ctrl inverts it. Steps: %.3g units, %.3g degrees, %.3g scale", snap ? "on" : "off",
            ImGui::GetIO().KeyCtrl ? " (Ctrl held)" : "", snap ? "off" : "on", editor.preferences().snapTranslate, editor.preferences().snapRotate,
            editor.preferences().snapScale);
    ImGui::SameLine();
    drawShowMenu(editor);
    ImGui::SameLine();
    drawViewModeMenu(frame);
    ImGui::SameLine();
    if (theme::iconButton(theme::icons::canvases, "canvases", m_showCanvases))
    {
        m_showCanvases = !m_showCanvases;
        if (!m_showCanvases)
            leaveUiMode(editor); // It edits what a canvas shows
    }
    ImGui::SetItemTooltip("Show UI: the game's canvases are %s in edit mode, click to %s them%s. Play mode always shows them.", m_showCanvases ? "shown" : "hidden",
        m_showCanvases ? "hide" : "show", m_uiMode ? " and leave UI mode" : "");
}

void Viewport::drawShowMenu(EditorContext& editor)
{
    auto& preferences = editor.preferences();
    const bool any = preferences.showIcons || preferences.showGrid || preferences.showBounds || preferences.showLightRanges || preferences.showCameraFrusta ||
                     preferences.showPostProcessVolumes || preferences.showDecalBoxes;
    if (theme::iconButton(theme::icons::shown, "show", any))
        ImGui::OpenPopup("##show");
    ImGui::SetItemTooltip("Show: the icons, the grid, and the culling bounds, light ranges, camera frusta, post-process volumes and decal boxes in the scene");
    if (!ImGui::BeginPopup("##show"))
        return;
    // A click toggles an entry and leaves the menu open, to toggle another
    ImGui::PushItemFlag(ImGuiItemFlags_AutoClosePopups, false);
    const auto entry = [](const char* label, bool& shown, const char* tooltip) {
        ImGui::MenuItem(label, nullptr, &shown);
        ImGui::SetItemTooltip("%s", tooltip);
    };
    // Whether an entry shows its shapes for the selected entities or for every one, under it
    const auto scope = [](const char* id, bool& forAll, bool enabled) {
        ImGui::PushID(id);
        ImGui::BeginDisabled(!enabled);
        ImGui::Indent();
        if (ImGui::RadioButton("For the selection", !forAll))
            forAll = false;
        ImGui::SameLine();
        if (ImGui::RadioButton("For all", forAll))
            forAll = true;
        ImGui::Unindent();
        ImGui::EndDisabled();
        ImGui::PopID();
    };
    entry("Icons", preferences.showIcons, "The icons of lights, cameras, emitters, decals, billboards and audio sources; hidden ones can't be clicked");
    entry("Grid", preferences.showGrid, "Lines on the ground (Z = 0), every tenth one brighter, and the X and Y axes; the spacing follows the distance, from 1 cm up");
    entry("Culling bounds", preferences.showBounds, "The bounding sphere of each selected mesh, which culling tests");
    entry("Light ranges", preferences.showLightRanges, "A point light's range, a spot light's cones out to its range, a directional light's direction");
    scope("lights", preferences.showLightRangesForAll, preferences.showLightRanges);
    entry("Camera frusta", preferences.showCameraFrusta, "A camera's view at the viewport's aspect, from its near plane out to its far plane or 10 m");
    scope("cameras", preferences.showCameraFrustaForAll, preferences.showCameraFrusta);
    entry("Post-process volumes", preferences.showPostProcessVolumes, "A bounded post-process volume's box, and dimmer the box its blend distance reaches out to");
    scope("volumes", preferences.showPostProcessVolumesForAll, preferences.showPostProcessVolumes);
    entry("Decal boxes", preferences.showDecalBoxes, "The box a decal covers the surfaces in, and an arrow along its projection");
    scope("decals", preferences.showDecalBoxesForAll, preferences.showDecalBoxes);
    ImGui::PopItemFlag();
    ImGui::EndPopup();
}

void Viewport::drawViewModeMenu(FrameContext& frame)
{
    // A pass setting, not a preference: the lighting passes of every main view of the shown world read it, in play too, until the editor exits
    auto* lighting = lightingSettings(frame.frameGraph.describePasses());
    const auto mode = lighting ? lighting->viewMode : render_passes::LightingViewMode::SceneColor;
    // A graph without a lighting pass (one a game built itself) has no mode to pick
    ImGui::BeginDisabled(!lighting);
    if (theme::iconButton(theme::icons::viewMode, "viewMode", mode != render_passes::LightingViewMode::SceneColor))
        ImGui::OpenPopup("##viewMode");
    ImGui::EndDisabled();
    const std::string label{ viewModeLabel(mode) };
    if (lighting)
        ImGui::SetItemTooltip("View mode: %s. A channel shows the G-buffer alone, as it is: no exposure, bloom or tone mapping, "
                              "and no sky or blended surfaces, which aren't in the G-buffer",
            label.c_str());
    if (!lighting || !ImGui::BeginPopup("##viewMode"))
        return;
    for (const auto& entry : viewModeNames)
    {
        const std::string name{ entry.label };
        if (ImGui::MenuItem(name.c_str(), nullptr, entry.mode == lighting->viewMode))
            lighting->viewMode = entry.mode;
    }
    ImGui::EndPopup();
}

auto Viewport::groundGrid(const EditorContext& editor) const -> render_passes::GroundGrid
{
    return {
        .visible = showsShapes(editor) && editor.preferences().showGrid,
        .minorColor = lineColor(theme::gridMinor),
        .majorColor = lineColor(theme::gridMajor),
        .axisXColor = lineColor(theme::axisX),
        .axisYColor = lineColor(theme::axisY),
    };
}

auto Viewport::showsShapes(const EditorContext& editor) const -> bool
{
    return !m_gameView && !m_uiMode && editor.world();
}

void Viewport::drawShapes(const EditorContext& editor, render_passes::DebugLines& lines) const
{
    lines.clear();
    if (!showsShapes(editor))
        return;
    auto* world = editor.world();
    const auto& preferences = editor.preferences();

    auto& registry = world->registry();
    const auto& selection = editor.selection();
    if (preferences.showBounds)
    {
        for (const auto id : selection.ids())
        {
            const auto entity = registry.find(id);
            // Static meshes only: a skinned one's sphere follows its pose, not the entity's axes
            const auto bounds = entity && registry.has<MeshRenderer>(entity) ? meshBounds(registry, entity) : std::nullopt;
            if (!bounds)
                continue;
            // The world sphere culling tests, drawn in the entity's own axes
            const auto axes = math::transformMatrix(bounds->center, registry.get<GlobalTransform>(entity).rotation(), math::Float3{ 1.0f });
            lines.sphere(math::Float3{ 0.0f }, bounds->radius, axes, lineColor(theme::iconSelected, id == selection.active() ? 1.0f : selectedBoundsAlpha));
        }
    }

    // The alpha of an entity's shape: full when selected, dimmer when shown for all, none otherwise
    const auto shapeAlpha = [&](entt::entity handle, bool forAll) -> std::optional<float> {
        const world::Entity entity{ handle };
        if (!registry.has<GlobalTransform>(entity))
            return std::nullopt;
        if (editor.isSelected(entity))
            return 1.0f;
        return forAll ? std::optional{ unselectedShapeAlpha } : std::nullopt;
    };
    const auto arrow = [&](math::Float3 tip, math::Float3 direction, float length, math::Float4 color) {
        lines.line(tip - direction * length, tip, color);
        lines.cone(tip, -direction, length * arrowHeadShare, arrowHeadAngle, color);
    };
    if (preferences.showLightRanges)
    {
        // At the light's world position and rotation, its range unscaled, as render_bridge extracts lights
        const bool forAll = preferences.showLightRangesForAll;
        for (const auto handle : registry.view<PointLight>())
        {
            const auto& light = registry.get<PointLight>(world::Entity{ handle });
            if (const auto alpha = shapeAlpha(handle, forAll); alpha && light.range > 0.0f)
                lines.sphere(registry.get<GlobalTransform>(world::Entity{ handle }).location(), light.range, math::Float4x4::identity(),
                    lineColor(iconTint(light.color), *alpha));
        }
        for (const auto handle : registry.view<SpotLight>())
        {
            const auto& light = registry.get<SpotLight>(world::Entity{ handle });
            const auto alpha = shapeAlpha(handle, forAll);
            if (!alpha || light.range <= 0.0f)
                continue;
            const auto& transform = registry.get<GlobalTransform>(world::Entity{ handle });
            const auto color = lineColor(iconTint(light.color), *alpha);
            // Each cone's sides are the range long, so its rim lies where the light ends
            const auto cone = [&](float angle, math::Float4 coneColor) {
                angle = std::clamp(angle, 0.0f, maxConeAngle);
                lines.cone(transform.location(), transform.forward(), light.range * std::cos(angle), angle, coneColor);
            };
            cone(light.outerConeAngle, color);
            if (light.innerConeAngle > 0.0f && light.innerConeAngle < light.outerConeAngle)
                cone(light.innerConeAngle, math::Float4{ color.x, color.y, color.z, color.w * innerConeAlpha });
        }
        for (const auto handle : registry.view<DirectionalLight>())
        {
            const auto alpha = shapeAlpha(handle, forAll);
            if (!alpha)
                continue;
            const auto& transform = registry.get<GlobalTransform>(world::Entity{ handle });
            const auto color = lineColor(iconTint(registry.get<DirectionalLight>(world::Entity{ handle }).color), *alpha);
            arrow(transform.location() + transform.forward() * directionalArrowLength, transform.forward(), directionalArrowLength, color);
        }
    }

    if (preferences.showCameraFrusta)
    {
        for (const auto handle : registry.view<Camera>())
        {
            const auto alpha = shapeAlpha(handle, preferences.showCameraFrustaForAll);
            const auto& camera = registry.get<Camera>(world::Entity{ handle });
            const float cut = std::min(camera.far, cameraFrustumLength);
            // A lens the projection can't be built from draws nothing
            if (!alpha || !(camera.near > 0.0f) || !(cut > camera.near) || !(camera.fov > 0.0f && camera.fov < std::numbers::pi_v<float>))
                continue;
            // As CameraSystem builds its matrices, at the aspect the play view would have
            const auto& transform = registry.get<GlobalTransform>(world::Entity{ handle });
            const auto view = math::viewMatrix(transform.location(), transform.forward(), transform.up());
            const auto projection = math::perspective(camera.fov, aspect(), camera.near, cut);
            lines.frustum(math::inverse(projection * view), lineColor(theme::cameraIcon, *alpha));
        }
    }

    if (preferences.showPostProcessVolumes)
    {
        for (const auto handle : registry.view<PostProcessVolume>())
        {
            const auto& volume = registry.get<PostProcessVolume>(world::Entity{ handle });
            const auto alpha = shapeAlpha(handle, preferences.showPostProcessVolumesForAll);
            if (!alpha || volume.unbounded)
                continue;
            // The box resolvePostProcess weighs by: the unit box placed by the transform
            const auto& matrix = registry.get<GlobalTransform>(world::Entity{ handle }).matrix;
            const auto color = lineColor(theme::postProcessVolume, *alpha);
            lines.box(math::Float3{ -0.5f }, math::Float3{ 0.5f }, matrix, color);
            if (!(volume.blendDistance > 0.0f))
                continue;
            // Where the weight reaches 0 along each face: the box grown by the blend distance in meters, whatever the
            // scale. Its corners reach further than the weight does, which falls off rounded there.
            const auto parts = math::decomposeTRS(matrix);
            const auto half = math::abs(parts.scale) * 0.5f + math::Float3{ volume.blendDistance };
            lines.box(-half, half, math::transformMatrix(parts.location, parts.rotation, math::Float3{ 1.0f }),
                math::Float4{ color.x, color.y, color.z, color.w * blendShellAlpha });
        }
    }

    if (preferences.showDecalBoxes)
    {
        for (const auto handle : registry.view<Decal>())
        {
            const auto alpha = shapeAlpha(handle, preferences.showDecalBoxesForAll);
            if (!alpha)
                continue;
            // The box render_bridge extracts: a ViewModel above doesn't move it
            const auto& transform = registry.get<GlobalTransform>(world::Entity{ handle });
            const auto color = lineColor(theme::decalIcon, *alpha);
            lines.box(math::Float3{ -0.5f }, math::Float3{ 0.5f }, transform.matrix, color);
            // As long as the longest side and half of it before the center: on the side the image is seen from, clear of
            // the icon and the surface however shallow the box is. A box without depth has no projection to show.
            const auto side = [&](std::size_t axis) { return math::length(math::Float3{ transform.matrix.column(axis) }); };
            if (side(1) > 0.0f)
            {
                const float length = std::max({ side(0), side(1), side(2) });
                arrow(transform.location() - transform.forward() * (length * 0.5f), transform.forward(), length, color);
            }
        }
    }
}

void Viewport::drawOverlayCluster(EditorContext& editor, const FrameContext& frame, const Rect& rect)
{
    // Items, as the tool buttons are: a click on one neither picks nor starts a camera drag, and the viewport keeps the focus
    const ImGuiStyle& style = ImGui::GetStyle();
    const float frameHeight = ImGui::GetFrameHeight();
    // The camera speed's field: the speed icon and the value, to three figures, with its unit. Its width fits the
    // widest value, so the field doesn't change size as the speed does.
    auto& preferences = editor.preferences();
    // 99.95 and above would round to "100.0", wider than the samples
    const auto decimals = [](float value) { return value < 1.0f ? 2 : value < 99.95f ? 1
                                                                                     : 0; };
    const auto format = std::format("{} %.{}f m/s", theme::icons::speed, decimals(preferences.cameraSpeed));
    // Each sample is the widest value one number of decimals shows, written as the field writes it
    float labelWidth = 0.0f;
    for (const float widest : { 1000.0f, 88.8f, 0.88f })
    {
        const auto label = std::format("{} {:.{}f} m/s", theme::icons::speed, widest, decimals(widest));
        labelWidth = std::max(labelWidth, ImGui::CalcTextSize(label.c_str()).x);
    }
    const float speedWidth = labelWidth + 2.0f * style.FramePadding.x;
    const float right = rect.x + rect.width - style.ItemSpacing.x;
    const float top = rect.y + style.ItemSpacing.y;
    ImGui::SetCursorScreenPos(ImVec2{ right - frameHeight - style.ItemSpacing.x - speedWidth, top });

    // A drag changes the speed, a click without moving types it (the number alone)
    ImGui::PushStyleColor(ImGuiCol_FrameBg, theme::iconBackdrop);
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, theme::bgFrameHover);
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, theme::bgFrameActive);
    ImGuiIO& io = ImGui::GetIO();
    const bool clickToInput = std::exchange(io.ConfigDragClickToInputText, true); // For this widget only
    ImGui::SetNextItemWidth(speedWidth);
    // A logarithmic drag divides its speed by the range: this undoes that, so a pixel moves speedDragRate of it
    ImGui::DragFloat("##cameraSpeed", &preferences.cameraSpeed, speedDragRate * (maxCameraSpeed - minCameraSpeed), minCameraSpeed, maxCameraSpeed, format.c_str(),
        ImGuiSliderFlags_Logarithmic | ImGuiSliderFlags_AlwaysClamp);
    io.ConfigDragClickToInputText = clickToInput;
    ImGui::PopStyleColor(3);
    ImGui::SetItemTooltip("Camera speed while flying (right mouse button + WASD/QE), in units per second: drag to change it, click to "
                          "type it. The wheel changes it while flying.");

    ImGui::SameLine();
    bool& showStats = preferences.showStats;
    if (theme::iconButton(theme::icons::stats, "stats", showStats))
        showStats = !showStats;
    ImGui::SetItemTooltip("Stats: %s, click to %s them", showStats ? "shown" : "hidden", showStats ? "hide" : "show");

    // The gizmo below the row, which stays put; the stats box below the gizmo, at least as wide as the row
    const float gizmoTop = top + frameHeight + style.ItemSpacing.y;
    const float gizmoSize = 2.0f * (navigationRadius + navigationDisc) * frameHeight;
    drawNavigationGizmo({ right, gizmoTop }, gizmoSize);
    if (showStats)
        drawStatsOverlay(editor, frame, { right, gizmoTop + gizmoSize + style.ItemSpacing.y }, speedWidth + style.ItemSpacing.x + frameHeight);
}

void Viewport::drawNavigationGizmo(const math::Float2& corner, float size)
{
    const float frameHeight = ImGui::GetFrameHeight();
    const float radius = navigationRadius * frameHeight;
    const float disc = navigationDisc * frameHeight;
    const ImVec2 min{ corner.x - size, corner.y };
    const ImVec2 center{ min.x + size * 0.5f, min.y + size * 0.5f };
    // One item over the whole circle, so a click between the ends doesn't pick either
    ImGui::SetCursorScreenPos(min);
    const bool clicked = ImGui::InvisibleButton("##navigation", ImVec2{ size, size });
    const bool hovered = ImGui::IsItemHovered();

    const auto axes = navigationAxes(m_camera);
    const ImVec2 cursor = ImGui::GetIO().MousePos;
    const auto underCursor = hovered ? pickNavigationAxis(axes, math::Float2{ cursor.x - center.x, cursor.y - center.y } / radius, disc / radius) : std::nullopt;
    const auto isUnderCursor = [&](const NavigationAxis& axis) {
        return underCursor && underCursor->axis == axis.axis && underCursor->positive == axis.positive;
    };

    ImDrawList* drawList = ImGui::GetWindowDrawList();
    ImVec4 backdrop = theme::iconBackdrop;
    backdrop.w *= hovered ? 1.0f : 0.5f;
    drawList->AddCircleFilled(center, size * 0.5f, theme::packed(backdrop));
    const std::array colors{ theme::axisX, theme::axisY, theme::axisZ };
    const std::array labels{ "X", "Y", "Z" };
    const float fontSize = ImGui::GetFontSize() * 0.8f;
    const float scale = theme::scale();
    for (const auto& axis : axes) // The farthest first
    {
        const ImVec2 end{ center.x + axis.offset.x * radius, center.y + axis.offset.y * radius };
        const ImVec4 color = colors[static_cast<std::size_t>(axis.axis)];
        ImVec4 fill = color;
        if (axis.positive)
            drawList->AddLine(center, end, theme::packed(color), 2.0f * scale);
        else
            fill.w *= navigationNegativeAlpha;
        drawList->AddCircleFilled(end, disc, theme::packed(fill));
        const bool highlighted = isUnderCursor(axis);
        drawList->AddCircle(end, disc, theme::packed(highlighted ? theme::text : color), 0, (highlighted ? 2.0f : 1.0f) * scale);
        // The positive ends' letters are bgDeep on the axis color. A negative end is an unlabelled ring, as in Blender,
        // until it is hovered: then its letter shows in the text color
        if (!axis.positive && !highlighted)
            continue;
        const char* label = labels[static_cast<std::size_t>(axis.axis)];
        const ImVec2 textSize = ImGui::GetFont()->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, label);
        drawList->AddText(ImGui::GetFont(), fontSize, ImVec2{ end.x - textSize.x * 0.5f, end.y - textSize.y * 0.5f },
            theme::packed(axis.positive ? theme::bgDeep : theme::text), label);
    }

    if (!underCursor)
        return;
    const char* label = labels[static_cast<std::size_t>(underCursor->axis)];
    ImGui::SetTooltip("View from %c%s, looking along %c%s", underCursor->positive ? '+' : '-', label, underCursor->positive ? '-' : '+', label);
    if (clicked)
    {
        // The clicked end then points at the viewer
        m_camera.orbitToward(-underCursor->direction);
        m_hoverCurrent = false; // The view moved under the cursor
    }
}

void Viewport::drawStatsOverlay(const EditorContext& editor, const FrameContext& frame, const math::Float2& corner, float minWidth) const
{
    // On the icons' backdrop
    const ImGuiStyle& style = ImGui::GetStyle();
    const auto summary = statisticsSummary(editor, frame);
    const auto drawn = mainViewCounts(frame);
    const std::array rows{
        std::pair{ "Entities", std::format("{}", summary.entities) },
        std::pair{ "Draw batches", std::format("{}", summary.drawBatches) },
        std::pair{ "Instances", std::format("{}", summary.instances) },
        // The main view's drawn instances of its drawn, culled and occluded ones: all of the view's unblended instances
        std::pair{ "Drawn", drawn ? std::format("{} / {}", drawn->drawn, drawn->drawn + drawn->culled + drawn->occluded) : std::string{ "–" } },
    };
    float labelWidth = 0.0f;
    float valueWidth = 0.0f;
    for (const auto& [label, value] : rows)
    {
        labelWidth = std::max(labelWidth, ImGui::CalcTextSize(label).x);
        valueWidth = std::max(valueWidth, ImGui::CalcTextSize(value.c_str()).x);
    }
    const float lineHeight = ImGui::GetTextLineHeightWithSpacing();
    const ImVec2 padding = style.FramePadding;
    const ImVec2 size{ std::max(labelWidth + style.ItemSpacing.x * 2.0f + valueWidth + padding.x * 2.0f, minWidth),
        lineHeight * static_cast<float>(rows.size()) - style.ItemSpacing.y + padding.y * 2.0f };
    const ImVec2 min{ corner.x - size.x, corner.y };

    // An item, so a click on the box doesn't pick through it
    ImGui::SetCursorScreenPos(min);
    ImGui::InvisibleButton("##stats", size);
    ImGui::SetItemTooltip("Debug > Statistics has more");

    ImDrawList* drawList = ImGui::GetWindowDrawList();
    drawList->AddRectFilled(min, ImVec2{ min.x + size.x, min.y + size.y }, theme::packed(theme::iconBackdrop), style.FrameRounding);
    float y = min.y + padding.y;
    for (const auto& [label, value] : rows)
    {
        drawList->AddText(ImVec2{ min.x + padding.x, y }, theme::packed(theme::textDim), label);
        const float width = ImGui::CalcTextSize(value.c_str()).x;
        drawList->AddText(ImVec2{ min.x + size.x - padding.x - width, y }, theme::packed(theme::text), value.c_str());
        y += lineHeight;
    }
}

void Viewport::drawBar(const std::function<void()>& bar)
{
    const ImGuiStyle& style = ImGui::GetStyle();
    const ImVec2 start = ImGui::GetCursorScreenPos();
    const ImVec2 size{ ImGui::GetContentRegionAvail().x, ImGui::GetFrameHeight() + 2.0f * style.FramePadding.y };
    ImGui::GetWindowDrawList()->AddRectFilled(start, ImVec2{ start.x + size.x, start.y + size.y }, theme::packed(theme::bgPopup));
    ImGui::SetCursorScreenPos(ImVec2{ start.x + style.ItemSpacing.x, start.y + style.FramePadding.y });
    bar();
    // An item the size of the row moves the cursor below it, where the image starts
    ImGui::SetCursorScreenPos(start);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2{ 0.0f, 0.0f });
    ImGui::Dummy(size);
    ImGui::PopStyleVar();
}

void Viewport::drawCornerLabel(const Rect& rect, const std::string& text, int row) const
{
    // In the bottom left corner, inside the play frame, on the icons' backdrop so it reads over any scene; each row a
    // label's height and the spacing higher
    const ImGuiStyle& style = ImGui::GetStyle();
    const ImVec2 size = ImGui::CalcTextSize(text.c_str());
    const float rowHeight = size.y + style.FramePadding.y * 2.0f + style.ItemSpacing.y;
    const ImVec2 min{ rect.x + style.ItemSpacing.x * 2.0f,
        rect.y + rect.height - style.ItemSpacing.y * 2.0f - size.y - style.FramePadding.y * 2.0f - rowHeight * static_cast<float>(row) };
    const ImVec2 max{ min.x + size.x + style.FramePadding.x * 2.0f, min.y + size.y + style.FramePadding.y * 2.0f };
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    drawList->AddRectFilled(min, max, theme::packed(theme::iconBackdrop), style.FrameRounding);
    drawList->AddText(ImVec2{ min.x + style.FramePadding.x, min.y + style.FramePadding.y }, theme::packed(theme::textDim), text.c_str());
}

auto Viewport::drawIcons(const EditorContext& editor, const Rect& rect) -> std::vector<PickIcon>
{
    std::vector<PickIcon> icons;
    auto* world = editor.world();
    if (!world || !editor.preferences().showIcons)
        return icons; // Hidden icons can't be clicked either
    auto& registry = world->registry();

    // The Lucide glyph in the merged font; the letter without it
    const bool glyphs = theme::fonts().ui != nullptr;
    struct Icon
    {
        PickIcon pick;
        const char* label{ nullptr };
        ImVec4 tint;
        float scale{ 1.0f }; // Of the radius and the glyph
        bool selected{ false };
    };
    std::vector<Icon> shown;
    const auto addIcon = [&](entt::entity handle, const char* glyph, const char* letter, ImVec4 tint) {
        const world::Entity entity{ handle };
        if (!registry.has<GlobalTransform, StableId>(entity))
            return;
        const math::Float3 location = registry.get<GlobalTransform>(entity).location();
        const auto ndc = m_camera.project(location, aspect());
        if (!ndc || std::abs(ndc->x) > 1.0f || std::abs(ndc->y) > 1.0f)
            return;
        const math::Float2 center{ rect.x + (ndc->x + 1.0f) * 0.5f * rect.width, rect.y + (1.0f - ndc->y) * 0.5f * rect.height };
        const float fade = std::clamp((math::length(location - m_camera.position()) - iconFadeStart) / (iconFadeEnd - iconFadeStart), 0.0f, 1.0f);
        const float scale = std::lerp(1.0f, iconMinScale, fade);
        const bool selected = editor.isSelected(entity);
        tint.w *= selected ? 1.0f : std::lerp(1.0f, iconMinAlpha, fade); // The selection never fades
        shown.push_back({
            .pick = { .id = registry.get<StableId>(entity), .position = center, .radius = iconRadius * theme::scale() * scale },
            .label = glyphs ? glyph : letter,
            .tint = tint,
            .scale = scale,
            .selected = selected,
        });
    };
    const auto lightTint = [](const math::Float3& color) {
        const math::Float3 tint = iconTint(color);
        return ImVec4{ tint.x, tint.y, tint.z, 1.0f };
    };
    for (const auto entity : registry.view<PointLight>())
        addIcon(entity, theme::icons::light, "P", lightTint(registry.get<PointLight>(world::Entity{ entity }).color));
    for (const auto entity : registry.view<SpotLight>())
        addIcon(entity, theme::icons::spotLight, "S", lightTint(registry.get<SpotLight>(world::Entity{ entity }).color));
    for (const auto entity : registry.view<DirectionalLight>())
        addIcon(entity, theme::icons::sun, "D", lightTint(registry.get<DirectionalLight>(world::Entity{ entity }).color));
    for (const auto entity : registry.view<Camera>())
        addIcon(entity, theme::icons::camera, "C", theme::cameraIcon);
    for (const auto entity : registry.view<particles::ParticleEmitter>())
        addIcon(entity, theme::icons::particles, "E", theme::particlesIcon);
    for (const auto entity : registry.view<Decal>())
        addIcon(entity, theme::icons::decal, "K", theme::decalIcon);
    for (const auto entity : registry.view<Billboard>())
        addIcon(entity, theme::icons::billboard, "B", theme::billboardIcon);
    for (const auto entity : registry.view<audio::AudioSource>())
        addIcon(entity, theme::icons::audio, "A", theme::audioIcon);
    // The selected icon draws last, on top
    std::ranges::stable_partition(shown, [](const Icon& icon) { return !icon.selected; });

    ImDrawList* drawList = ImGui::GetWindowDrawList();
    drawList->PushClipRect(ImVec2{ rect.x, rect.y }, ImVec2{ rect.x + rect.width, rect.y + rect.height }, true);
    for (const auto& icon : shown)
    {
        const ImVec2 center{ icon.pick.position.x, icon.pick.position.y };
        const ImU32 color = theme::packed(icon.tint);
        ImVec4 backdrop = theme::iconBackdrop;
        backdrop.w *= icon.tint.w;
        drawList->AddCircleFilled(center, icon.pick.radius, theme::packed(backdrop));
        drawList->AddCircle(center, icon.pick.radius, icon.selected ? theme::packed(theme::iconSelected) : color, 0, (icon.selected ? 2.5f : 1.5f) * theme::scale());
        const ImVec2 textSize = ImGui::CalcTextSize(icon.label);
        drawList->AddText(ImGui::GetFont(), ImGui::GetFontSize() * icon.scale, ImVec2{ center.x - textSize.x * icon.scale * 0.5f, center.y - textSize.y * icon.scale * 0.5f }, color, icon.label);
        icons.push_back(icon.pick);
    }
    drawList->PopClipRect();
    return icons;
}

void Viewport::acceptDrop(EditorContext& editor, FrameContext& frame, const Rect& rect)
{
    // The image is no item: its rectangle takes the drop
    const ImRect bounds{ rect.x, rect.y, rect.x + rect.width, rect.y + rect.height };
    if (!ImGui::BeginDragDropTargetCustom(bounds, ImGui::GetID("##drop")))
        return;
    if (m_uiMode)
        acceptControlDrop(editor, frame, { .position = { rect.x, rect.y }, .size = { rect.width, rect.height } });
    if (const auto dropped = acceptAssetPayload([](const AssetPayload& payload) { return canInstantiate(payload); }))
    {
        const auto ray = m_camera.ray(toNdc(ImGui::GetIO().MousePos, rect.x, rect.y, rect.width, rect.height), aspect());
        instantiateAsset(editor, frame, dropped->id, {}, dropPoint(ray, dropMaxDistance, dropFallbackDistance));
    }
    ImGui::EndDragDropTarget();
}

auto Viewport::canPick(bool gizmo) const -> bool
{
    return m_hovered && !ImGui::GetIO().KeyAlt && !(gizmo && ImGuizmo::IsOver()) && !ImGui::IsAnyItemHovered();
}

auto Viewport::pickAt(const EditorContext& editor, const Rect& rect, std::span<const PickIcon> icons, const math::Float2& cursor) const -> std::optional<StableId>
{
    auto* world = editor.world();
    if (!world)
        return std::nullopt;
    if (const auto icon = pickIcon(cursor, icons))
        return icon;
    auto& registry = world->registry();
    std::vector<PickTarget> targets;
    for (const auto entity : registry.view<MeshRenderer, GlobalTransform, StableId>())
    {
        if (const auto bounds = meshBounds(registry, world::Entity{ entity }))
            targets.push_back({ .id = registry.get<StableId>(world::Entity{ entity }), .bounds = *bounds });
    }
    return pickNearest(m_camera.ray(toNdc(ImVec2{ cursor.x, cursor.y }, rect.x, rect.y, rect.width, rect.height), aspect()), targets);
}

void Viewport::pick(EditorContext& editor, const Rect& rect, std::span<const PickIcon> icons, bool gizmo)
{
    // A plain left click on the image: not orbiting, not on this frame's gizmo or the toolbar
    const ImGuiIO& io = ImGui::GetIO();
    if (!canPick(gizmo) || !ImGui::IsMouseClicked(ImGuiMouseButton_Left) || !editor.world())
        return;
    const auto picked = pickAt(editor, rect, icons, { io.MousePos.x, io.MousePos.y });

    // Ctrl+click adds or removes the entity, and keeps the selection when it hits nothing
    auto& selection = editor.selection();
    if (picked && io.KeyCtrl)
        selection.toggle(*picked);
    else if (picked)
        selection.select(*picked);
    else if (!io.KeyCtrl)
        selection.clear();
}

void Viewport::openContextMenu(EditorContext& editor, const Rect& rect, std::span<const PickIcon> icons)
{
    if (!std::exchange(m_rightClicked, false) || !editor.world())
        return;
    const ImGuiIO& io = ImGui::GetIO();
    m_menuEntity = pickAt(editor, rect, icons, { io.MousePos.x, io.MousePos.y });
    if (!m_menuEntity)
    {
        ImGui::OpenPopup("CreateMenu");
        return;
    }
    // As a right click on its hierarchy row: one of several selected keeps them (the menu acts on all) and becomes the active one
    auto& selection = editor.selection();
    if (selection.contains(*m_menuEntity))
        selection.add(*m_menuEntity);
    else
        selection.select(*m_menuEntity);
    ImGui::OpenPopup("EntityMenu");
}

void Viewport::drawContextMenus(ActionRegistry& actions, EditorContext& editor, FrameContext& frame)
{
    if (ImGui::BeginPopup("EntityMenu"))
    {
        auto* world = editor.world();
        const auto entity = world && m_menuEntity ? world->registry().find(*m_menuEntity) : world::Entity{};
        if (entity)
            drawEntityMenu(actions, editor, frame, entity);
        else
            ImGui::CloseCurrentPopup(); // It is gone (an undo, a scene change, play)
        ImGui::EndPopup();
    }
    if (ImGui::BeginPopup("CreateMenu"))
    {
        if (editor.world())
        {
            ImGui::SeparatorText("Create");
            drawCreateMenu(editor, frame);
        }
        else
            ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

void Viewport::updateHover(const EditorContext& editor, const Rect& rect, std::span<const PickIcon> icons, bool gizmo)
{
    // Nothing is hovered where a click wouldn't pick, or while a button is held: that is a drag, not a click
    if (!canPick(gizmo) || ImGui::IsAnyMouseDown())
    {
        m_hoveredId.reset();
        m_hoverCurrent = false;
        return;
    }
    // The CPU pick runs when the cursor or the wheel (a dolly) moved, not every frame
    const ImGuiIO& io = ImGui::GetIO();
    if (m_hoverCurrent && io.MouseDelta.x == 0.0f && io.MouseDelta.y == 0.0f && io.MouseWheel == 0.0f)
        return;
    m_hoveredId = pickAt(editor, rect, icons, { io.MousePos.x, io.MousePos.y });
    m_hoverCurrent = true;
}

void Viewport::drawBrackets(const EditorContext& editor, const Rect& rect, std::span<const PickIcon> icons) const
{
    auto* world = editor.world();
    if (!world)
        return;
    auto& registry = world->registry();
    // What a click picks the entity by, on screen: its mesh's bounding sphere, else its icon. A skinned mesh, which a click
    // doesn't pick, has its sphere only without an icon. None while the sphere reaches behind the camera, or for an entity
    // with neither
    const auto box = [&](StableId id) -> std::optional<ImRect> {
        const auto entity = registry.find(id);
        if (!entity)
            return std::nullopt;
        const auto icon = std::ranges::find(icons, id, &PickIcon::id);
        const bool byMesh = registry.has<MeshRenderer>(entity) || icon == icons.end();
        if (const auto bounds = byMesh ? meshBounds(registry, entity) : std::nullopt)
        {
            const auto ndc = m_camera.projectSphere(*bounds, aspect());
            if (!ndc)
                return std::nullopt;
            return ImRect{ rect.x + (ndc->min.x + 1.0f) * 0.5f * rect.width, rect.y + (1.0f - ndc->max.y) * 0.5f * rect.height,
                rect.x + (ndc->max.x + 1.0f) * 0.5f * rect.width, rect.y + (1.0f - ndc->min.y) * 0.5f * rect.height };
        }
        if (icon == icons.end())
            return std::nullopt;
        const float extent = icon->radius + bracketIconGap * theme::scale();
        return ImRect{ icon->position.x - extent, icon->position.y - extent, icon->position.x + extent, icon->position.y + extent };
    };

    ImDrawList* drawList = ImGui::GetWindowDrawList();
    drawList->PushClipRect(ImVec2{ rect.x, rect.y }, ImVec2{ rect.x + rect.width, rect.y + rect.height }, true);
    // The hovered entity's below the selection's, the active entity's on top
    const auto& selection = editor.selection();
    const auto active = selection.active();
    if (m_hoveredId && !selection.contains(*m_hoveredId))
    {
        if (const auto hovered = box(*m_hoveredId))
            drawCornerBrackets(drawList, *hovered, bracketHoverAlpha, bracketWidth);
    }
    for (const auto id : selection.ids())
    {
        if (id == active)
            continue;
        if (const auto selected = box(id))
            drawCornerBrackets(drawList, *selected, bracketSelectedAlpha, bracketWidth);
    }
    if (active)
    {
        if (const auto selected = box(*active))
            drawCornerBrackets(drawList, *selected, 1.0f, bracketActiveWidth);
    }
    drawList->PopClipRect();
}
}
