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
}
