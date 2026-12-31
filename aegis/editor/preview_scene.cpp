module;

#include <imgui.h>
#include <imgui_internal.h>

module aegis.editor;
import std;
import aegis.asset_library;
import aegis.assets;
import aegis.math;
import aegis.render_graph;
import aegis.rhi;
import aegis.world;
import :preview_scene;

namespace aegis::editor
{
namespace
{
// The camera's planes as shares of the contents' radius: near enough to look at a detail, and far enough that the contents
// stay in sight as the wheel dollies away.
constexpr float nearShare{ 0.01f };
constexpr float farShare{ 1000.0f };
// The preview's share of the window at most: of its height above the contents, of its width beside them.
constexpr float previewShare{ 0.45f };
// Where a preview's camera looks along at first: a little to the right and down, so a cube shows three of its sides. It
// comes from the side the preview sky's key light is on.
constexpr math::Float3 firstForward{ 0.45f, 1.0f, -0.45f };
// The preview sky's key light (tools/make-preview-assets.py), which the directional light sharpens: its elevation, its
// azimuth from +Y instead of the sky's +X, in degrees, and its color.
constexpr float keyElevation{ 42.0f };
constexpr float keyAzimuth{ 130.0f };
constexpr math::Float3 keyColor{ 1.0f, 0.9f, 0.78f };

// The previews' sky, which lights the world by its environment, and one directional light where its key light is.
void addLights(world::Registry& registry, AssetLibrary& assets)
{
    const auto sky = registry.create("Sky");
    registry.add<Sky>(sky).environment = assets.request<assets::Environment>(assets::engine::previewSky);
    registry.add<AmbientLight>(sky).intensity = 1.0f; // What the sky is made for
    const auto light = registry.create("Light", {}, math::Quat::fromEuler(math::radians(math::Float3{ keyElevation, 0.0f, keyAzimuth })));
    registry.add<DirectionalLight>(light).color = keyColor;
}
}

auto PreviewViews::add(PreviewScene& scene) -> PreviewViewPool::PreviewId
{
    const auto id = m_nextId++;
    m_scenes.emplace(id, &scene);
    return id;
}

void PreviewViews::remove(PreviewViewPool::PreviewId preview)
{
    m_pool.remove(preview);
    m_scenes.erase(preview);
}

void PreviewViews::endFrame(Engine& engine, bool covered)
{
    m_pool.endFrame(m_covered || covered);
    std::size_t free{ 0 };
    for (const auto& view : m_pool.views())
    {
        if (view.preview)
        {
            m_extents.insert_or_assign(view.name, m_scenes.at(*view.preview)->renderExtent());
            m_gaveView = true;
        }
        else if (++free > m_emptyWorlds.size())
            m_emptyWorlds.push_back(&engine.createWorld());
    }
}

auto PreviewViews::renderViews() const -> std::vector<RenderView>
{
    std::vector<RenderView> views;
    auto empty = m_emptyWorlds.begin();
    for (const auto& view : m_pool.views())
    {
        if (view.preview)
        {
            views.push_back(m_scenes.at(*view.preview)->renderView(view.name));
            continue;
        }
        const auto extent = m_extents.at(view.name);
        views.push_back({ .name = view.name, .camera = std::nullopt, .extent = { extent.width, extent.height }, .world = *empty++ });
    }
    return views;
}

auto PreviewViews::worlds() const -> std::vector<world::World*>
{
    std::vector<world::World*> worlds;
    for (const auto& [id, scene] : m_scenes)
        worlds.push_back(scene->m_world);
    return worlds;
}

PreviewScene::PreviewScene(PreviewViews& views, FrameContext& frame, const Desc& desc) :
    m_views{ views },
    m_id{ views.add(*this) },
    m_world{ &frame.engine.createWorld() },
    m_cameraInput{ desc.cameraInput },
    m_fixedExtent{ desc.extent }
{
    m_camera.lookAlong(-firstForward, firstForward);
    setBounds({ .center = {}, .radius = 1.0f });
    if (desc.lit)
        addLights(m_world->registry(), frame.assets);
}

PreviewScene::~PreviewScene()
{
    if (m_world)
        m_views.remove(m_id);
}

void PreviewScene::setBounds(const Sphere& bounds)
{
    updateBounds(bounds);
    m_camera.focus(bounds.center, bounds.radius);
}

void PreviewScene::updateBounds(const Sphere& bounds)
{
    m_bounds = bounds;
    const float radius = std::max(bounds.radius, EditorCamera::minDistance);
    m_camera.near = nearShare * radius;
    m_camera.far = farShare * radius;
}

auto PreviewScene::draw(FrameContext& frame, const math::Float2& size) -> bool
{
    m_shownExtent.reset();
    const ImVec2 imageSize{ std::max(size.x, 1.0f), std::max(size.y, 1.0f) };
    ImGui::SetNextItemAllowOverlap(); // The buttons its owner puts on it
    ImGui::InvisibleButton("##preview", imageSize, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle);
    const ImVec2 min = ImGui::GetItemRectMin();
    const ImVec2 max = ImGui::GetItemRectMax();
    // The window of a tab that comes to the front by code is begun in the same frame as the one still shown, but hidden
    if (ImGui::GetCurrentWindow()->Hidden || m_views.covered())
        return false;

    m_extent.update({ static_cast<std::uint32_t>(imageSize.x), static_cast<std::uint32_t>(imageSize.y) });
    if (m_cameraInput)
        moveCamera(frame.deltaSeconds);
    frame.update(*m_world, world::UpdateMode::Edit);
    m_views.m_pool.drawn(m_id);

    // The view it got at the end of an earlier frame, which this frame's graph renders its world into
    const auto* view = m_views.m_pool.viewOf(m_id);
    const auto target = view ? std::ranges::find(frame.views, view->name, &ViewTarget::name) : frame.views.end();
    if (target == frame.views.end())
        return false;
    const auto texture = frame.presentation.uiTexture(frame.frameGraph.pool().texture(target->final).view);
    if (!texture)
        return false;
    ImGui::GetWindowDrawList()->AddImage(ImTextureRef{ texture }, min, max);
    m_shownExtent = PixelSize{ target->extent.x, target->extent.y };
    return frame.instances(*m_world).instanceCount() > 0;
}

void PreviewScene::moveCamera(float deltaSeconds)
{
    const ImGuiIO& io = ImGui::GetIO();
    const bool hovered = ImGui::IsItemHovered();
    // The item stays active while the button that pressed it is held, also with the cursor off the image
    const bool active = ImGui::IsItemActive();
    const int button = ImGui::GetCurrentContext()->ActiveIdMouseButton;
    ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY); // The wheel over it doesn't scroll the window
    if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
        m_camera.focus(m_bounds.center, m_bounds.radius);
    m_camera.update({ .cursorDelta = { io.MouseDelta.x, io.MouseDelta.y },
                        .wheel = hovered || active ? io.MouseWheel : 0.0f,
                        .orbit = active && button == ImGuiMouseButton_Left,
                        .pan = active && button == ImGuiMouseButton_Middle },
        deltaSeconds);
}

auto PreviewScene::renderExtent() const -> PixelSize
{
    return m_fixedExtent.value_or(m_extent.current().value_or(PixelSize{ 1, 1 }));
}

auto PreviewScene::renderView(const std::string& name) const -> RenderView
{
    const auto extent = renderExtent();
    const float aspect = static_cast<float>(extent.width) / static_cast<float>(std::max(extent.height, 1u));
    return RenderView{
        .name = name,
        .camera = RenderView::Camera{ .view = m_camera.view(), .projection = m_camera.projection(aspect), .position = m_camera.position() },
        .extent = rhi::Extent2D{ extent.width, extent.height },
        .world = m_world,
    };
}

void PreviewScene::close(FrameContext& frame)
{
    if (!m_world)
        return;
    m_views.remove(m_id);
    frame.engine.destroyWorld(*std::exchange(m_world, nullptr));
}

void layOutPreview(const std::function<void(float side)>& preview, const std::function<void()>& contents)
{
    const ImVec2 window = ImGui::GetWindowSize();
    const ImVec2 available = ImGui::GetContentRegionAvail();
    const bool beside = window.x > window.y;
    const float side = std::max(std::floor(beside ? std::min(available.y, previewShare * window.x) : std::min(available.x, previewShare * window.y)), 1.0f);
    if (!beside)
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::floor((available.x - side) * 0.5f));
    preview(side);
    if (beside)
        ImGui::SameLine();
    // Flattened, so Tab goes from the window to the contents
    if (ImGui::BeginChild("##settings", ImVec2{}, ImGuiChildFlags_NavFlattened))
        contents();
    ImGui::EndChild();
}
}
