export module aegis.render_passes:default_graph;
import std;
import aegis.render_passes.scene;
import :gpu_driven;
import :lighting_pass;
import :names;
import :pass_settings;
import :pipeline_library;
import :skinning_pass;
import aegis.render_graph;
import aegis.rhi;

export namespace aegis::render_passes
{
/// @brief What the passes of a view with a world of its own (ViewPlan::View::ownWorld) read in place of the shared scene
///        and settings.
struct OwnWorld
{
    const FrameSceneSource* scene; // Where they read that world's frame scene
    RenderSettings* settings;      // The pass settings they read
};

struct DefaultPassesDesc
{
    /// @brief Where the scene passes read the frame scene; it must outlive the graph. The engine's is bound to
    ///        each frame's scene; a game's passes that read the scene take it from here too.
    const FrameSceneSource& scene;
    /// @brief Where the passes take their pipelines and the BRDF lookup table from; it must outlive the graph. The
    ///        engine's outlives all its graphs, so every view and every rebuilt graph shares one set of pipelines.
    PipelineLibrary& pipelines;
    /// @brief The pass settings the passes read while recording; it must outlive the graph. The engine's outlives all
    ///        its graphs, so a rebuild keeps what the renderer panel set and every view reads the same, but for one with
    ///        a world of its own (ownWorlds).
    RenderSettings& settings;
    /// @brief The mesh-shader geometry path; needs rhi::Device::Capabilities::meshShaders.
    bool gpuDriven;
    /// @brief The format of the frame's target (renderer::Renderer::targetFormat()), names::target: the present pass
    ///        copies onto it, or the UI draws onto it (shownViews).
    rhi::Format targetFormat;
    /// @brief Draws ImGui over the frame: the draw data of the frame the caller ended (see UiPass).
    bool ui{ false };
    /// @brief Needed with ui to compile the graph: the UI pass records through it. It belongs to the caller and outlives
    ///        the graph; declaring the graph needs none.
    rhi::ImGuiBackend* uiBackend{ nullptr };
    /// @brief The views and the order their passes are declared in; the frame scene's views come from the same plan
    ///        (ViewPlan::sceneViews).
    ViewPlan views;
    /// @brief The pass writing the lights all views share (addSharedPasses), which the lighting passes read; none:
    ///        nothing is shared, and addScenePasses adds one of its own to the view, with gpuDriven an
    ///        InstanceUpdatePass too.
    const LightUpdatePass* lights{ nullptr };
    /// @brief Render the views into targets of their own, which the UI shows: the UI pass reads each view's "Final"
    ///        and draws onto the frame's target, and there is no present pass. Implies ui. Without it, the first
    ///        view's "Final" is presented.
    bool shownViews{ false };
    /// @brief What each view with a world of its own reads, by its index in 'views'; both of each must outlive the graph.
    std::map<std::uint32_t, OwnWorld> ownWorlds{};

    /// @brief Whether the frame's target encodes on write (an sRGB format), so post-processing leaves "Final" linear.
    [[nodiscard]] auto targetEncodes() const noexcept -> bool
    {
        return targetFormat == rhi::Format::BGRA8_SRGB || targetFormat == rhi::Format::RGBA8_SRGB;
    }
};

/// @brief The view whose scene passes are being declared, inside its scope (GraphBuilder::beginScope): what
///        addScenePasses, a game's graph hook and the shell's get for each view of DefaultPassesDesc::views.
struct ViewContext
{
    /// @brief Its index in the view plan (ViewPlan::views) and so in FrameScene::views, which the passes read its camera by.
    std::uint32_t index{ 0 };
    /// @brief Its name, which is its scope's: its resources are "<name>/Depth" and so on (scopedName).
    std::string_view name;
    /// @brief The extent its textures follow (the scope's); none: the output's.
    std::optional<rhi::Extent2D> extent;

    /// @brief The view at 'index' of 'views'; it refers to the view's name, so it lives no longer than 'views'.
    [[nodiscard]] static auto of(const ViewPlan& views, std::uint32_t index) -> ViewContext
    {
        const auto& view = views.view(index);
        return { .index = index, .name = view.name, .extent = view.extent };
    }
};

/// @brief The passes addSharedPasses added, for the DefaultPassesDesc of the views' scene passes.
struct SharedPasses
{
    const LightUpdatePass* lights{ nullptr }; // For DefaultPassesDesc::lights
};

/// @brief Adds the passes all views share, outside any scope: the LightUpdatePass writing the frame's lights, the
///        "Shadow Atlas" pass creating "ShadowAtlas" when a view draws into it (ViewPlan::View::tile), with gpuDriven
///        the InstanceUpdatePass writing its instances and draw batches, and the SkinningPass deforming the skinned
///        instances. The views' passes share these instead of adding their own, but for a view with a world of its own.
auto addSharedPasses(render_graph::GraphBuilder& graph, const DefaultPassesDesc& desc) -> SharedPasses;

/// @brief Adds the passes that render 'view': for a main view, into "Final": skinning (when the graph has no
///        SkinningPass of desc.scene yet: without addSharedPasses), scene update, light update (without desc.lights), CPU- or GPU-driven geometry (GPU-driven with an instance update without desc.lights), decals, ambient occlusion, lighting (sampling its "DirectionalShadowMap", which
///        addDirectionalShadowMapPass must have added to its scope when it has shadow views), sky box,
///        forward (blended materials, CPU-driven on both paths), transparent (point lights), temporal
///        anti-aliasing, bloom and post-processing; for a shadow view, addShadowPasses. Its lighting samples
///        "ShadowAtlas" when its view has shadow views and a view draws into the atlas. Call it inside the
///        view's scope (GraphBuilder::beginScope). Passes added after a main view's and before addOutputPasses draw
///        onto "Final" before the frame shows it (a game's or the editor's overlays).
auto addScenePasses(render_graph::GraphBuilder& graph, const DefaultPassesDesc& desc, const ViewContext& view) -> void;

/// @brief Adds the passes that render the shadow view 'view''s shadow map: a cascade's layer of its main view's
///        "DirectionalShadowMap" (ViewPlan::cascadeOf), or a spot or point shadow view's tile of "ShadowAtlas"
///        (ViewPlan::View::tile): scene update, then the CPU-driven geometry pass or culling and the GPU-driven
///        geometry pass, with Technique::Depth. Call it inside the view's scope.
auto addShadowPasses(render_graph::GraphBuilder& graph, const DefaultPassesDesc& desc, const ViewContext& view) -> void;

/// @brief Adds the passes that show the main views' "Final", outside any scope: UI (if requested) and present (not with
///        shownViews). With shownViews the UI also samples each main view's "Inspect" its scope declares
///        (TextureInspectPass), so the UI can show it.
auto addOutputPasses(render_graph::GraphBuilder& graph, const DefaultPassesDesc& desc) -> void;

/// @brief Declares one main view's passes in place of addScenePasses: addDefaultPasses' 'mainView'.
using MainViewPasses = std::function<void(render_graph::GraphBuilder& graph, const DefaultPassesDesc& desc, const ViewContext& view)>;

/// @brief Adds the engine's standard passes: addSharedPasses, then in each view's scope (in
///        ViewPlan::declarationOrder: the shadow views first) addShadowPasses for a shadow view, and for a main view
///        addDirectionalShadowMapPass if it has shadow views, then addScenePasses; then addOutputPasses. 'mainView', if
///        set, declares a main view's passes in place of addScenePasses, inside the view's scope and after
///        addDirectionalShadowMapPass. It is called once per main view, in declaration order, during this call only;
///        shadow views never reach it. The desc it is handed is the caller's with lights set, so it passes that one on
///        to addScenePasses. For a view with a world of its own it has that world's scene and settings (ownWorlds) and no
///        lights instead, so the view's scope holds all that its passes read: its own "Lights", "StaticInstances",
///        "DynamicInstances" and "DrawBatches", and its skinning. Compile the graph afterwards (FrameGraph::create, or GraphBuilder::plan without a device).
auto addDefaultPasses(render_graph::GraphBuilder& graph, const DefaultPassesDesc& desc, const MainViewPasses& mainView = {}) -> void;
}
