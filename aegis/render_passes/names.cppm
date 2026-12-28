export module aegis.render_passes:names;
import std;
import aegis.render_graph;

/// The names of the graph resources more than one pass declares: one pass creates the resource, the others
/// reference it by name. Using the constant instead of a literal turns a typo into a compile error. A view's scene
/// passes declare them in the view's scope, where they become "<view>/<name>".
export namespace aegis::render_passes::names
{
// The renderer's target for the frame, imported by the first pass that declares it (declareFrameTarget) and bound by
// FrameGraph::execute.
inline constexpr std::string_view target{ render_graph::frameTarget };

// G-buffer, created by the geometry pass. Positions come from "Depth" (modules/depth.slang).
inline constexpr std::string_view normal{ "Normal" };
inline constexpr std::string_view albedo{ "Albedo" };
inline constexpr std::string_view arm{ "ARM" }; // Ambient occlusion, roughness, metallic
inline constexpr std::string_view emissive{ "Emissive" };
inline constexpr std::string_view motionVectors{ "MotionVectors" }; // Screen uv moved since the last frame (common::motionVector)
inline constexpr std::string_view depth{ "Depth" };
inline constexpr std::string_view shadowAtlas{ "ShadowAtlas" };                   // Unscoped: every spot and point shadow view's tile
inline constexpr std::string_view directionalShadowMap{ "DirectionalShadowMap" }; // A main view's: a layer per cascade

// Scene data the CPU writes every frame
inline constexpr std::string_view previousModels{ "PreviousModels" }; // CPU-driven G-buffer: Instance::previousModel rows
inline constexpr std::string_view sprites{ "Sprites" };               // A main view's, in drawing order: SpriteData
inline constexpr std::string_view cameraData{ "CameraData" };
inline constexpr std::string_view lightingUniforms{ "LightingUniforms" };
inline constexpr std::string_view lights{ "Lights" }; // The point and spot lights, LightData

// A main view's light clusters, written on the GPU by its light culling pass
inline constexpr std::string_view lightClusters{ "LightClusters" }; // LightClusterData per cluster
inline constexpr std::string_view lightIndices{ "LightIndices" };   // Indices into "Lights", maxClusterLights per cluster

// GPU-driven path
inline constexpr std::string_view staticInstances{ "StaticInstances" };
inline constexpr std::string_view dynamicInstances{ "DynamicInstances" };
inline constexpr std::string_view drawBatches{ "DrawBatches" };
inline constexpr std::string_view visibleInstances{ "VisibleInstances" };
inline constexpr std::string_view indirectDrawCommands{ "IndirectDrawCommands" };
inline constexpr std::string_view indirectDrawCounts{ "IndirectDrawCounts" };
inline constexpr std::string_view cullCounts{ "CullCounts" };             // A view's instances drawn, culled and occluded (CullCountsData)
inline constexpr std::string_view depthPyramid{ "DepthPyramid" };         // A main view's "Depth" reduced to the farthest depth per mip
inline constexpr std::string_view visibleLastFrame{ "VisibleLastFrame" }; // A main view's: 1 per instance ID phase 2 found visible

// A main view's ambient occlusion, written by its ambient occlusion pass: visibility, 1 where nothing occludes
inline constexpr std::string_view noisyAmbientOcclusion{ "NoisyAmbientOcclusion" }; // Before the denoise
inline constexpr std::string_view ambientOcclusion{ "AmbientOcclusion" };

// Lit and post-processed images
inline constexpr std::string_view sceneColor{ "SceneColor" };
inline constexpr std::string_view temporalColor{ "TemporalColor" };         // A history pair: "SceneColor" anti-aliased over time
inline constexpr std::string_view exposureHistogram{ "ExposureHistogram" }; // Auto exposure's luminance histogram
inline constexpr std::string_view exposure{ "Exposure" };                   // A persistent texture: auto exposure's adapted multiplier
inline constexpr std::string_view bloom{ "Bloom" };
inline constexpr std::string_view finalImage{ "Final" };

// A main view's preview of another texture, written by its TextureInspectPass for a UI to show
inline constexpr std::string_view inspect{ "Inspect" };
}
