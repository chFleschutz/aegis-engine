// What several scene checks share (helpers.cpp): placing things in the test scene, reading back what the passes drew, and the
// checks that others are variants of.
export module aegis.test:scene_helpers;

import std;
import aegis.assets;
import aegis.engine;
import aegis.math;
import aegis.render_graph;
import aegis.render_passes;
import aegis.rhi;
import aegis.world;
import :scene_check;

namespace aegis::test
{
// 'root' and its descendants.
auto subtree(world::Registry& registry, world::Entity root) -> std::vector<world::Entity>;
// An instance of the model 'model', or of the model file 'path' in the sample project, as a root entity, with its entities at
// once: the model is loaded first, so its scene loads at once instead of in the background (serialize::PendingInstance), and
// a check can edit them in the frame it adds it.
auto instantiateLoaded(AssetLibrary& library, world::World& world, assets::AssetId model) -> std::expected<world::Entity, AssetLibraryError>;
auto instantiateModel(AssetLibrary& library, world::World& world, std::string_view path) -> std::expected<world::Entity, std::string>;

// Gives the main camera, unless it has a PostProcess, one that is darker than the sky needs, with bloom from the brightest
// colors alone, so the bloom of a glow shows (verifyGlow).
auto addSpriteSettings(world::World& world) -> void;
// The color of the unlit things the checks add. Pure channels survive tone mapping and gamma exactly where they are 0, so
// any light on them shows as red.
inline constexpr math::Float3 unlitColor{ 0.0f, 1.0f, 1.0f };
// The main camera's PostProcess turns bloom off and tone maps with Reinhard at exposure 1, so unlitColor reaches the last
// frame as unlitPixels expects.
auto showUnlitColor(world::World& world) -> std::expected<void, std::string>;
// How many of 'pixels' (RGBA8) show unlitColor as it is: Reinhard maps 1 to 0.5, which gamma 2.2 or an sRGB target encodes as
// about 186 to 188, and 0 stays exactly 0 in red.
auto unlitPixels(std::span<const std::byte> pixels) -> std::size_t;
// The bloom around 'what', an orange square ("billboards") or the front of a cube over the helmet's visor, is a glow, not a
// flat veil: over the dark visor above it, red is much brighter right at its edge than a few percent of the frame's height
// further up. Measured on the dev GPU: about 65 apart for the square, and 9 while bloom kept only its smallest mip; 43 for
// the cube, and no brighter at the edge with an emissiveStrength of 1 or an "Emissive" target of 8 bits.
auto verifyGlow(std::span<const std::byte> pixels, rhi::Extent2D extent, std::string_view what) -> std::expected<void, std::string>;

// The static entities of 'registry' a geometry pass draws: those with a mesh and a material.
auto drawableStatic(world::Registry& registry) -> std::uint32_t;
// The static instances the instance pass wrote in the last frame; none on the CPU-driven path, which has no such pass.
auto writtenStatic(const render_graph::FrameGraph& frameGraph) -> std::optional<std::uint32_t>;
// Whether the G-buffer pass of 'frameGraph' holds the G-buffer pipeline of 'variant': GpuDrivenGeometryPass on the
// GPU-driven path, GeometryPass's StaticMeshRenderSystem (counter-clockwise front faces) on the CPU-driven one.
auto hasGeometryPipeline(const render_graph::FrameGraph& frameGraph, const assets::MaterialVariant& variant) -> bool;
// Whether the forward pass of 'frameGraph' holds the forward pipelines of 'variant', for both front faces (mirrored
// instances draw with the clockwise one): ForwardPass's StaticMeshRenderSystem, on both geometry paths.
auto hasForwardPipeline(const render_graph::FrameGraph& frameGraph, const assets::MaterialVariant& variant) -> bool;
// The sprites the forward pass drew in the frame before.
auto drawnSprites(const render_graph::FrameGraph& frameGraph) -> std::expected<std::span<const render_passes::SpriteData>, std::string>;

// "blend", and what its variants and "culling" start from: two overlapping cubes of half-transparent PBR materials between
// the camera and the helmet, an orange one and a blue one, added in that order. The blue one sits behind the orange one, or
// with 'swapped' in front of it, covering part of it, so the last frame shows the far cube through the near one and the
// helmet through both, composed correctly only if the far cube draws first. The forward pass draws them, lit, and the G-buffer
// pass does not.
class BlendedCubesCheck : public SceneCheck
{
public:
    explicit BlendedCubesCheck(assets::AlphaMode alphaMode = assets::AlphaMode::Blend, bool swapped = false);

    auto beforeUpdate(FrameContext& context, std::uint32_t frame) -> std::expected<void, std::string> override;
    void onShutdown() override;

private:
    auto addBlendedCubes(FrameContext& context) -> std::expected<void, std::string>;
    [[nodiscard]] auto verifyBlended(const FrameContext& context) const -> std::expected<void, std::string>;

    assets::AlphaMode m_alphaMode;
    bool m_swapped;
    std::shared_ptr<assets::Material> m_blended; // The first cube's material
};

// A second camera in the test scene, ahead and to the right of the main one, turned towards the helmet.
auto addViewCamera(world::World& world) -> world::Entity;
// The matrices of addViewCamera's camera for 'frame', once the update has given it them (from the second frame on).
auto viewCamera(world::World* world, world::Entity camera, std::uint32_t frame) -> std::optional<RenderView::Camera>;

// "view", and what "cascades" and "shadow-atlas" start from: the scene through a second camera into a view of its own size,
// shown in a window of the UI as an editor's viewport shows it. Halfway the view is resized, so the graph's
// resolution-dependent textures and the views passes derive from them are recreated under validation. The UI shows the view
// in every frame.
class SecondViewCheck : public SceneCheck
{
public:
    SecondViewCheck();

    auto setUp(world::World& world, AssetLibrary& assets) -> std::expected<void, std::string> override;
    auto afterUpdate(FrameContext& context, std::uint32_t frame) -> std::expected<void, std::string> override;
    [[nodiscard]] auto views(std::uint32_t frame) const -> std::vector<RenderView> override;
    auto afterRun() -> std::expected<void, std::string> override;

private:
    world::World* m_world{ nullptr };
    world::Entity m_camera;
    rhi::Extent2D m_extent;
    std::uint32_t m_shown{ 0 }; // The frames whose UI showed the view (Presentation::uiTexture)
};

// Settings far enough from the defaults that a frame rendered with the defaults fails the reference.
auto postProcessSettings() -> PostProcess;

// "post-process", and what its variants start from: the main camera's PostProcess, in a view for the first half of the frames
// and then on the target, so the frame graph is rebuilt halfway and the last frame shows whether the settings survived it.
class PostProcessCheck : public SceneCheck
{
public:
    // 'colorLut': the settings' lookup table, by its path in the project's content or else the engine's; empty: none
    explicit PostProcessCheck(PostProcess settings = postProcessSettings(), std::string_view colorLut = {});

    auto setUp(world::World& world, AssetLibrary& assets) -> std::expected<void, std::string> override;
    [[nodiscard]] auto views(std::uint32_t frame) const -> std::vector<RenderView> override;

private:
    PostProcess m_settings;
    std::string_view m_colorLut;
};
}
