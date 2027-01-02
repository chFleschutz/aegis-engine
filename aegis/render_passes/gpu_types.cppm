module;
#include "aegis/core/flags.h"

export module aegis.render_passes:gpu_types;
import std;
import aegis.render_passes.scene;
import aegis.assets;
import :pipeline_cache;
import aegis.render_graph;
import aegis.rhi;
import aegis.math;

// The C++ side of the CPU/GPU contract of the render graph's shaders: every struct a shader reads
// through a push constant or a buffer address, and the values both sides must agree on. Each struct is
// named after its Slang twin and mirrors it member for member in scalar layout (shaders/modules/README.md);
// tests/render_passes/gpu_types.test.cpp pins sizes and offsets. Change a struct here and its Slang twin
// together.
//
// Mirrors of the asset types (assets::Vertex, assets::Meshlet, ...) live in aegis.assets:gpu_types.

export namespace aegis::render_passes
{
/// @brief Threads per workgroup side of the 2D compute passes: [numthreads(16, 16, 1)] in lighting.slang,
///        post_process.slang, ambient_occlusion/*.slang, bloom/*.slang and ibl/*.slang.
inline constexpr std::uint32_t computeGroupSize{ 16 };
/// @brief Threads per workgroup of the culling shader: [numthreads(64, 1, 1)] in gpu_driven/culling.slang.
inline constexpr std::uint32_t cullingGroupSize{ 64 };
/// @brief Threads per workgroup of the skinning shader, a vertex each: [numthreads(64, 1, 1)] in skinning.slang.
inline constexpr std::uint32_t skinningGroupSize{ 64 };
/// @brief BIN_COUNT in auto_exposure/*.slang: the bins of "ExposureHistogram", which span the log2 luminance from
///        FrameScene::PostProcess::minExposure to maxExposure. Also the threads of the clear and average workgroup.
inline constexpr std::uint32_t exposureHistogramBins{ 256 };
/// @brief TRIM in auto_exposure/average.slang: the share of the darkest and of the brightest pixels the metered
///        average leaves out.
inline constexpr float exposureHistogramTrim{ 0.05f };
/// @brief MIDDLE_GREY in auto_exposure/average.slang: the luminance auto exposure maps the metered average to.
inline constexpr float middleGrey{ 0.18f };
/// @brief MAX_REFLECTION_LOD in modules/lighting.slang: the last mip of the prefiltered environment map (checked
///        against Ibl::prefilteredMipLevels).
inline constexpr float maxReflectionLod{ 4.0f };

// The light clusters of a main view (LightCullingPass): its frustum split into screen tiles and depth slices, each
// cluster listing the point and spot lights that reach into it. CLUSTER_* in modules/lighting.slang.

/// @brief CLUSTER_TILES_X: the screen tiles across the view.
inline constexpr std::uint32_t lightClusterTilesX{ 16 };
/// @brief CLUSTER_TILES_Y: the screen tiles down the view.
inline constexpr std::uint32_t lightClusterTilesY{ 9 };
/// @brief CLUSTER_SLICES: the depth slices, exponential from the camera's near plane to lightClusterFar.
inline constexpr std::uint32_t lightClusterSlices{ 24 };
/// @brief CLUSTER_COUNT: the clusters of a view, the entries of "LightClusters".
inline constexpr std::uint32_t lightClusterCount{ lightClusterTilesX * lightClusterTilesY * lightClusterSlices };
/// @brief MAX_CLUSTER_LIGHTS: the lights a cluster holds; past them, the later lights in the light buffer are left out.
inline constexpr std::uint32_t maxClusterLights{ 256 };
/// @brief The farthest the depth slices reach, in meters along the camera's axis: they end at the camera's far plane
///        or here, whichever is nearer, and pixels past that use the last slice.
inline constexpr float lightClusterFar{ 1000.0f };
/// @brief Threads per workgroup of the light culling shader, a cluster each: [numthreads(64, 1, 1)] in light_culling.slang.
inline constexpr std::uint32_t lightCullingGroupSize{ 64 };

/// @brief lighting.slang's view modes (the 'viewMode' switch). Every mode but SceneColor shows a channel of the G-buffer
///        alone: the forward pass draws nothing, PostProcessingPass writes it without bloom, exposure or tone mapping,
///        and where nothing opaque drew it is black.
enum class LightingViewMode : std::int32_t
{
    SceneColor = 0,
    Albedo = 1,
    AmbientOcclusion = 2,
    Roughness = 3,
    Metallic = 4,
    Emissive = 5,
    ShadowCascades = 6, // Each cascade of the directional light's shadow tinted, darker where shadowed
    LightClusters = 7,  // Each pixel's cluster light count as a heat map: black for none, red for a full cluster
    Normal = 8,         // The world-space normal as normal * 0.5 + 0.5
};

/// @brief post_process.slang's GRADE_* bits: the color grading steps PostProcessConstants::grading runs, each only while
///        its settings differ from their neutral values (colorGradingSteps), so a frame without grading stays as it was.
enum class ColorGradingSteps : std::uint32_t
{
    None = 0,
    WhiteBalance = 1 << 0, // The white balance and the color filter: PostProcessConstants::whiteBalance
    Contrast = 1 << 1,
    Saturation = 1 << 2,
    Vignette = 1 << 3,
    ColorLut = 1 << 4, // After tone mapping: PostProcessConstants::colorLut
};
AEGIS_FLAGS(ColorGradingSteps)

/// @brief indirect_draw.slang's GEOMETRY_* bits: GpuDrivenGeometryConstants::flags.
enum class GeometryFlags : std::uint32_t
{
    None = 0,
    CullBackFacing = 1 << 0, // The task stage culls the meshlets whose normal cone faces away from the camera
    Occlusion = 1 << 1,      // The task stage culls the meshlets the depth pyramid hides (phase 2's, occlusion on)
};
AEGIS_FLAGS(GeometryFlags)

/// @brief indirect_draw.slang's CULL_PHASE_*: which step of a view's culling a GPU-driven pass belongs to. A main view
///        culls in two (two-phase occlusion culling); a shadow view in one.
enum class OcclusionPhase : std::uint32_t
{
    None = 0,   // Frustum culling only, in one step: a shadow view's
    First = 1,  // Draws the instances visible last frame that are inside the frustum now, clearing the G-buffer
    Second = 2, // Tests the frustum-visible instances against the depth pyramid built from phase 1's depth, draws those
                // that pass and phase 1 didn't draw, loading the G-buffer, and records what is visible for next frame
};

/// @brief The GEOMETRY_* bits of a draw batch drawn with a pipeline of 'state'. Its meshlets facing away from the
///        camera are culled only if the pipeline culls back faces: one that culls nothing (a double-sided material)
///        draws their back faces, and one that culls front faces draws nothing but them.
[[nodiscard]] constexpr auto geometryFlags(const PipelineState& state) noexcept -> GeometryFlags
{
    return state.cullMode == rhi::CullMode::Back ? GeometryFlags::CullBackFacing : GeometryFlags::None;
}

// Buffers ---------------------------------------------------------------------------------------------

/// @brief common::Camera: a view's camera, written by its scene update pass once per frame. Matrices are
///        row-major. Rasterization uses the jittered ones; everything else (culling, reprojection, lighting) the
///        unjittered ones.
struct CameraData
{
    math::Float4x4 view = math::Float4x4::zero();
    math::Float4x4 projection = math::Float4x4::zero();
    math::Float4x4 viewProjection = math::Float4x4::zero();
    math::Float4x4 jitteredProjection = math::Float4x4::zero();     // 'projection' moved by 'jitter'
    math::Float4x4 jitteredViewProjection = math::Float4x4::zero(); // 'viewProjection' moved by 'jitter'
    /// @brief Last frame's unjittered view-projection; this frame's on a view's first frame and after a camera cut.
    math::Float4x4 previousViewProjection = math::Float4x4::zero();
    /// @brief 'jitteredProjection' inverted: takes a pixel's normalized device coordinates and its "Depth", as the
    ///        geometry pass drew them, back to view space; the view's rotation and 'position' carry on to world space
    ///        (modules/depth.slang).
    math::Float4x4 inverseJitteredProjection = math::Float4x4::zero();
    render_graph::Frustum frustum; // Of the unjittered view-projection
    math::Float3 position;
    math::Float2 jitter; // This frame's sub-pixel offset in normalized device coordinates; zero when not jittering
};

/// @brief indirectDraw::Instance: one drawable instance as the GPU-driven shaders read it.
struct InstanceData
{
    math::Float3x4 model = math::Float3x4::zero(); // Top three rows of the model matrix
    math::Float3 normalRow0;
    math::Float3 normalRow1;
    math::Float3 normalRow2;
    std::uint32_t batchSlot;     // Instance::batchSlot, in the gap before the pointer's alignment
    rhi::DeviceAddress mesh;     // assets::MeshGpuData
    rhi::DeviceAddress material; // assets::Material parameter block (MaterialAddress in the shaders)
    std::uint32_t drawBatch;
    InstanceFlags flags;
    math::Float3x4 previousModel = math::Float3x4::zero(); // Instance::previousModel: where its motion vectors start
    InstanceTint tint;                                     // Instance::tint
};

/// @brief indirectDraw::DrawBatch: where a draw batch's instances live in the visibility and indirect
///        command buffers, and whether the views' geometry passes draw it.
struct DrawBatchData
{
    std::uint32_t offset;
    std::uint32_t count;
    /// @brief 1 when the G-buffer and depth techniques draw the batch (drawsInGBuffer), else 0 (a blended batch, which
    ///        ForwardPass draws): culling counts only the instances of a batch with 1 (CullCountsData).
    std::uint32_t drawsGeometry;
};

/// @brief indirectDraw::CullCounts: "CullCounts", per view and frame in flight: the instances of the batches its
///        geometry passes draw (DrawBatchData::drawsGeometry) that they drew, that culling found outside the view's
///        frustum, and that phase 2 found hidden behind others (and phase 1 didn't draw). Zeroed on the GPU before
///        culling adds to it (gpu_driven/cull_counts_clear.slang).
struct CullCountsData
{
    std::uint32_t drawn;
    std::uint32_t culled;
    std::uint32_t occluded;
};

/// @brief lighting::NO_POINT_SHADOW (modules/lighting.slang): LightData::pointShadow of a light without point shadow
///        views.
inline constexpr std::uint32_t noPointShadow{ 0xffffffffu };

/// @brief lighting::Light (modules/lighting.slang): a point or spot light in the frame's light buffer ("Lights"),
///        which holds the point lights first, then the spot lights. Both shade alike: a point light is a spot light
///        whose cone lets everything through (coneScale 0, coneOffset 1). A spot light with a spot shadow view this
///        frame carries its matrix and its tile of "ShadowAtlas"; a point light with point shadow views, the index of
///        their entry in LightingUniforms::pointShadows.
struct LightData
{
    math::Float3 position;
    float range; // Meters; the light fades to zero there (detail::distanceAttenuation)
    math::Float3 color;
    float intensity;
    math::Float3 direction;                                           // World space, normalized: where a spot light's cone points; zero for a point light
    float coneScale;                                                  // The cone's falloff (detail::coneAttenuation): 1 / (cos inner - cos outer)
    float coneOffset;                                                 // -cos outer * coneScale
    float shadowBias{ 0.0f };                                         // Texels of its tile a shaded point moves along its normal
    float shadowTexelSize{ 0.0f };                                    // Meters a texel of its tile spans per meter along its axis
    math::Float4 shadowRegion{ 0.0f };                                // Its tile of "ShadowAtlas" in uv: offset xy, size zw; zero: unshadowed
    math::Float4x4 shadowViewProjection = math::Float4x4::identity(); // Row-major: its spot shadow view's
    std::uint32_t pointShadow{ noPointShadow };                       // A point light's entry in LightingUniforms::pointShadows; noPointShadow: none
};

/// @brief lighting::PointShadow (modules/lighting.slang): the shadow of a point light, drawn by its six point shadow
///        views (fitPointShadow), one per cube face, into their tiles of "ShadowAtlas".
struct PointShadowData
{
    // Row-major: each face's shadow view's, in pointShadowFaceDirection's order
    std::array<math::Float4x4, pointShadowFaces> faceViewProjections{
        math::Float4x4::identity(),
        math::Float4x4::identity(),
        math::Float4x4::identity(),
        math::Float4x4::identity(),
        math::Float4x4::identity(),
        math::Float4x4::identity(),
    };
    std::array<math::Float4, pointShadowFaces> faceRegions{}; // Each face's tile of "ShadowAtlas" in uv: offset xy, size zw
    float bias{ 0.0f };                                       // Texels of its tiles a shaded point moves along its normal
    float texelSize{ 0.0f };                                  // Meters a texel of a tile spans per meter along its face's axis
};

/// @brief lighting::ShadowCascade (modules/lighting.slang): one cascade of the directional light's shadow, drawn by one
///        of a main view's shadow views into its layer of "DirectionalShadowMap" (the cascade's index).
struct ShadowCascadeData
{
    math::Float4x4 viewProjection = math::Float4x4::identity(); // Row-major: the shadow view's
    float texelSize{ 0.0f };                                    // Meters a shadow-map texel spans
    float splitFar{ 0.0f };                                     // Meters along the main view's camera axis where the cascade ends
};

/// @brief lighting::LightCluster (modules/lighting.slang): an entry of "LightClusters", which LightCullingPass writes on
///        the GPU, one per cluster of a main view (detail::clusterIndex). Its lights are 'count' indices into the light
///        buffer, from 'offset' in "LightIndices", in the light buffer's order.
struct LightClusterData
{
    std::uint32_t offset; // The cluster's index times maxClusterLights
    std::uint32_t count;  // At most maxClusterLights
};

/// @brief lighting::Lighting (modules/lighting.slang), one per view and frame in flight.
struct LightingUniforms
{
    math::Float4 cameraPosition{ 0.0f };
    math::Float4 ambientColor{ 0.0f }; // rgb, intensity
    math::Float4 directionalDirection{ 0.0f, 0.0f, 1.0f, 0.0f };
    math::Float4 directionalColor{ 0.0f }; // rgb, intensity
    rhi::DeviceAddress lights{ 0 };        // LightData[pointLightCount + spotLightCount]
    std::uint32_t pointLightCount{ 0 };
    std::uint32_t spotLightCount{ 0 }; // After the point lights
    float ambientOcclusionFactor{ 1.0f };
    LightingViewMode viewMode{ LightingViewMode::SceneColor };
    math::Float4 cameraForward{ 0.0f, 0.0f, -1.0f, 0.0f }; // World space: the axis the cascades split along
    std::array<ShadowCascadeData, maxShadowCascades> shadowCascades{};
    float shadowBias{ 0.0f };                                           // Texels of its cascade a shaded point moves along its normal
    float shadowCascadeBlend{ 0.0f };                                   // The fraction of each cascade blended into the next (shadowCascadeBlend)
    std::uint32_t shadowCascadeCount{ 0 };                              // 0: the directional light is unshadowed
    rhi::TextureDescriptor directionalShadowMap{};                      // "DirectionalShadowMap", a layer per cascade, with a comparison sampler
    rhi::TextureDescriptor shadowAtlas{};                               // "ShadowAtlas", with a comparison sampler
    std::uint32_t atlasShadows{ 0 };                                    // 0: the spot and point lights are unshadowed, whatever their records say
    std::array<PointShadowData, maxShadowedPointLights> pointShadows{}; // The shadowed point lights' (their records' pointShadow)
    // lighting::Environment: the maps the ambient light reflects
    rhi::TextureDescriptor irradiance{};  // Cube, the scene environment's
    rhi::TextureDescriptor prefiltered{}; // Cube, the scene environment's
    rhi::TextureDescriptor brdfLut{};     // The lighting pass's
    // The view's light clusters (LightCullingPass); a zero 'lightClusters': lighting::shade loops over every light
    rhi::DeviceAddress lightClusters{ 0 }; // LightClusterData[lightClusterCount]
    rhi::DeviceAddress lightIndices{ 0 };  // std::uint32_t[lightClusterCount * maxClusterLights]
    math::Float2 clusterExtent{ 0.0f };    // The view's size in pixels, which its tiles divide
    float clusterNear{ 0.0f };             // Meters along the camera's axis where the first slice starts (detail::clusterDepthRange)
    float clusterFar{ 0.0f };              // Meters along the camera's axis the slices are spread to (detail::clusterDepthRange)
    // lighting::Fog: the view's height fog (FrameScene::fog), which fog::apply (modules/fog.slang) applies
    math::Float3 fogColor{ 0.0f };
    float fogDensity{ 0.0f };       // Per meter, at fogHeight
    float fogHeight{ 0.0f };        // World Z, meters
    float fogHeightFalloff{ 0.0f }; // Per meter above fogHeight
    float fogStartDistance{ 0.0f }; // Meters from the camera with no fog
    float fogMaxOpacity{ 0.0f };
    math::Float3 fogSunColor{ 0.0f };
    float fogSunIntensity{ 0.0f }; // 0 without a directional light, whose direction is directionalDirection's
    float fogSunExponent{ 0.0f };
    float fogSkyDistance{ 0.0f };  // Meters from the camera the sky is fogged at: the view's far plane (detail::viewFarDistance)
    std::uint32_t fogEnabled{ 0 }; // 0: no fog
};

// Push constants --------------------------------------------------------------------------------------
// Each is the PushConstants struct of the shader named in its comment. At most
// rhi::CommandBuffer::maxPushConstantSize bytes, which CommandBuffer::pushConstants checks.

/// @brief gpu_driven/culling.slang
struct CullingConstants
{
    rhi::DeviceAddress camera;
    rhi::DeviceAddress staticInstances;
    rhi::DeviceAddress dynamicInstances;
    rhi::DeviceAddress drawBatches;
    rhi::DeviceAddress visibility;
    rhi::DeviceAddress commands;
    rhi::DeviceAddress counts;           // CullCountsData
    rhi::DeviceAddress visibleLastFrame; // "VisibleLastFrame": one std::uint32_t per instance ID; phases 1 and 2 only
    std::uint32_t staticCount;
    std::uint32_t dynamicCount;
    OcclusionPhase phase;
    std::uint32_t occlusion;             // Phase 2: 1 to test against 'pyramid', 0 for frustum culling only
    rhi::SampledImageDescriptor pyramid; // Phase 2: the view's "DepthPyramid"
    math::Uint2 depthSize;               // Phase 2: the extent of the view's "Depth", which the pyramid reduces
};

/// @brief skinning.slang: one skinned instance (SkinningTarget).
struct SkinningConstants
{
    rhi::DeviceAddress sourceVertices;        // assets::Vertex[vertexCount], the bind pose
    rhi::DeviceAddress skinWeights;           // assets::SkinWeights[vertexCount]
    rhi::DeviceAddress palette;               // math::Float3x4 per joint
    rhi::DeviceAddress vertices;              // assets::Vertex[vertexCount], written
    rhi::DeviceAddress previousVertices{ 0 }; // assets::Vertex[vertexCount], written the same as 'vertices'; 0: not written
    std::uint32_t vertexCount;
    std::uint32_t jointCount; // The palette's matrices; a weight naming a joint past them is left out
};

/// @brief gpu_driven/cull_counts_clear.slang
struct CullCountsClearConstants
{
    rhi::DeviceAddress counts; // CullCountsData
};

/// @brief gpu_driven/depth_pyramid.slang
struct DepthPyramidConstants
{
    rhi::StorageImageDescriptor output; // The mip it writes
    rhi::SampledImageDescriptor input;  // The mip above, or "Depth" for mip 0
};

/// @brief gpu_driven/compaction.slang
struct CompactionConstants
{
    rhi::DeviceAddress drawBatches;
    rhi::DeviceAddress visibility;
    rhi::DeviceAddress commands;
    rhi::DeviceAddress counts;
};

/// @brief indirectDraw::GeometryConstants (gpu_driven/task.slang and geometry.slang)
struct GpuDrivenGeometryConstants
{
    rhi::DeviceAddress camera;
    rhi::DeviceAddress staticInstances;
    rhi::DeviceAddress dynamicInstances;
    rhi::DeviceAddress visibility; // Visible instance IDs, grouped by draw batch
    std::uint32_t batchFirst;
    std::uint32_t batchSize;
    std::uint32_t staticCount;
    std::uint32_t dynamicCount;
    GeometryFlags flags;
    rhi::SampledImageDescriptor pyramid; // With GeometryFlags::Occlusion: the view's "DepthPyramid"
    math::Uint2 depthSize;               // With GeometryFlags::Occlusion: the extent of the view's "Depth"
};

/// @brief cpu_driven/geometry.slang
struct StaticMeshConstants
{
    math::Float3x4 model = math::Float3x4::zero(); // Top three rows
    math::Float3 normalRow0;
    math::Float3 normalRow1;
    math::Float3 normalRow2;
    InstanceFlags flags{ InstanceFlags::None }; // GpuTransform::flags: Mirrored flips the bitangent
    rhi::DeviceAddress camera;
    rhi::DeviceAddress mesh;
    rhi::DeviceAddress material;
    rhi::DeviceAddress previousModel{ 0 }; // math::Float3x4, the instance's entry of "PreviousModels"; 0: 'model' (no motion)
    InstanceTint tint;                     // Instance::tint
};

/// @brief cpu_driven/forward.slang's ALPHA_MODE_SHIFT: where the alpha mode starts in ForwardConstants::flags, above every
///        InstanceFlags bit.
inline constexpr std::uint32_t alphaModeShift{ 8 };

/// @brief ForwardConstants::flags: 'flags' with the alpha mode of the instance's variant above them.
[[nodiscard]] constexpr auto forwardFlags(InstanceFlags flags, assets::AlphaMode alphaMode) noexcept -> std::uint32_t
{
    return static_cast<std::uint32_t>(flags) | static_cast<std::uint32_t>(alphaMode) << alphaModeShift;
}

/// @brief cpu_driven/forward.slang: an instance's constants, as StaticMeshConstants, with the view's lighting block and
///        the alpha mode its pipeline blends by.
struct ForwardConstants
{
    math::Float3x4 model = math::Float3x4::zero(); // Top three rows
    math::Float3 normalRow0;
    math::Float3 normalRow1;
    math::Float3 normalRow2;
    // forwardFlags: Mirrored flips the bitangent, the alpha mode decides how the fog applies
    std::uint32_t flags{ forwardFlags(InstanceFlags::None, assets::AlphaMode::Blend) };
    rhi::DeviceAddress camera;
    rhi::DeviceAddress mesh;
    rhi::DeviceAddress material;
    rhi::DeviceAddress lighting; // LightingUniforms
    InstanceTint tint;           // Instance::tint
};

/// @brief light_culling.slang
struct LightCullingConstants
{
    math::Float4x4 inverseProjection = math::Float4x4::zero(); // The view camera's unjittered projection, inverted
    rhi::DeviceAddress camera;                                 // CameraData, for its view matrix
    rhi::DeviceAddress lights;                                 // "Lights": LightData[lightCount]
    rhi::DeviceAddress clusters;                               // "LightClusters"
    rhi::DeviceAddress indices;                                // "LightIndices"
    std::uint32_t lightCount;
    float near; // detail::clusterDepthRange
    float far;
};

/// @brief lighting.slang
struct LightingConstants
{
    rhi::DeviceAddress lighting; // LightingUniforms
    rhi::DeviceAddress camera;   // CameraData, which unprojects "Depth"
    rhi::StorageImageDescriptor sceneColor;
    rhi::SampledImageDescriptor depth;
    std::array<rhi::StorageImageDescriptor, 4> gBuffer; // Normal, Albedo, ARM, Emissive
    rhi::StorageImageDescriptor ambientOcclusion{};     // "AmbientOcclusion", read if screenOcclusion
    std::uint32_t screenOcclusion{ 0 };                 // 0: the material's ambient occlusion alone (no AmbientOcclusionPass ran)
};

/// @brief ambient_occlusion/horizons.slang
struct AmbientOcclusionConstants
{
    rhi::DeviceAddress camera;          // CameraData, which unprojects "Depth"
    rhi::StorageImageDescriptor output; // "NoisyAmbientOcclusion"
    rhi::SampledImageDescriptor depth;  // "Depth"
    rhi::StorageImageDescriptor normal; // The G-buffer's "Normal", world space
    float radius;                       // Meters: the farthest a surface occludes from
    float intensity;                    // The power the visibility is raised to
    std::uint32_t sliceCount;           // Screen-space directions searched per pixel
    std::uint32_t frame;                // Where the view is in its jitter sequence: rotates the noise while it jitters
};

/// @brief ambient_occlusion/denoise.slang
struct AmbientOcclusionDenoiseConstants
{
    rhi::DeviceAddress camera;          // CameraData, which unprojects "Depth"
    rhi::StorageImageDescriptor output; // "AmbientOcclusion"
    rhi::SampledImageDescriptor input;  // "NoisyAmbientOcclusion"
    rhi::SampledImageDescriptor depth;  // "Depth"
    rhi::StorageImageDescriptor normal; // The G-buffer's "Normal", world space
};

/// @brief decal.slang (DecalPass)
struct DecalConstants
{
    math::Float3x4 model;              // The box in the world (detail::toModelRows)
    math::Float3x4 inverseModel;       // The world in the box
    rhi::DeviceAddress camera;         // The view's CameraData
    rhi::DeviceAddress material;       // The material's parameter block (InstanceStore::parameterAddress)
    rhi::SampledImageDescriptor depth; // The view's "Depth"
    float opacity;                     // 0 to 1
    float fadeCosine;                  // detail::decalFadeCosine
};

/// @brief debug_lines.slang (DebugLinePass)
struct DebugLineConstants
{
    rhi::DeviceAddress segments;       // DebugLines::Segment[], one per instance
    rhi::DeviceAddress camera;         // The view's CameraData: its unjittered viewProjection, and "Depth" unprojected
    rhi::SampledImageDescriptor depth; // The view's "Depth"
    math::Float2 viewSize;             // "Final"'s extent in pixels
    float width;                       // debugLineWidth
    float hiddenAlpha;                 // debugLineHiddenAlpha
    float depthBias;                   // debugLineDepthBias
    std::uint32_t encodeSrgb;          // 1: "Final" holds encoded values, so the colors are encoded before blending
};

/// @brief ground_grid.slang (GroundGridPass)
struct GroundGridConstants
{
    rhi::DeviceAddress camera;         // The view's CameraData, which gives each pixel its ray and unprojects "Depth"
    rhi::SampledImageDescriptor depth; // The view's "Depth"
    math::Float2 viewSize;             // "Final"'s extent in pixels
    math::Float4 minorColor;           // GroundGrid's colors
    math::Float4 majorColor;
    math::Float4 axisXColor;
    math::Float4 axisYColor;
    float width;              // debugLineWidth
    float hiddenAlpha;        // debugLineHiddenAlpha
    float depthBias;          // debugLineDepthBias
    std::uint32_t encodeSrgb; // 1: "Final" holds encoded values, so the colors are encoded before blending
};

/// @brief texture_inspect.slang (TextureInspectPass)
struct TextureInspectConstants
{
    rhi::StorageImageDescriptor output; // "Inspect"
    rhi::SampledImageDescriptor source; // The inspected texture's view: every mip and layer
    std::uint32_t mip;                  // Below the source's mip count
    std::uint32_t layer;                // Below the source's layer count; inspectArray only
    std::uint32_t channels;             // InspectChannels
    float rangeMin;                     // Shown as black
    float rangeMax;                     // Shown as white
};

/// @brief ui/linear_image.slang (Presentation::drawLinearImage)
struct LinearImageConstants
{
    math::Float4 rect; // Left, top, right and bottom in normalized device coordinates
    rhi::SampledImageDescriptor image;
    rhi::SamplerDescriptor sampler;
};

/// @brief sky_box.slang
struct SkyBoxConstants
{
    math::Float4x4 viewProjection = math::Float4x4::zero();
    rhi::TextureDescriptor skybox;
    rhi::DeviceAddress lighting; // LightingUniforms: the view's, for its fog
};

/// @brief post_process.slang
struct PostProcessConstants
{
    rhi::StorageImageDescriptor final;
    rhi::StorageImageDescriptor color; // "TemporalColor"
    rhi::StorageImageDescriptor bloom;
    ToneMapping toneMapping; // FrameScene's
    float bloomIntensity;
    float exposure; // Unless autoExposure
    float gamma;
    rhi::StorageImageDescriptor exposureImage; // "Exposure" (texel 0, 0) instead of 'exposure', if autoExposure
    std::uint32_t autoExposure;
    std::uint32_t viewChannel; // 1: 'color' holds a lighting view mode's channel, written without bloom, exposure or tone mapping
    // Color grading, after exposure and before tone mapping: the steps in 'grading' only
    math::Float3x3 whiteBalance = math::Float3x3::identity(); // whiteBalance() with the color filter folded in
    float contrast;
    float saturation;
    float vignetteIntensity;
    float vignetteSmoothness;
    ColorGradingSteps grading;
    // The color lookup table, after tone mapping (ColorGradingSteps::ColorLut)
    rhi::TextureDescriptor colorLut;
    std::uint32_t colorLutSize; // Its N: an N×N×N table in an N²×N image
    float colorLutIntensity;
};

/// @brief auto_exposure/clear.slang
struct ExposureClearConstants
{
    rhi::DeviceAddress histogram; // "ExposureHistogram": exposureHistogramBins 32-bit counts
};

/// @brief auto_exposure/histogram.slang
struct ExposureHistogramConstants
{
    rhi::DeviceAddress histogram;      // "ExposureHistogram"
    rhi::StorageImageDescriptor color; // "TemporalColor"
    float minExposure;                 // EV: the low end of the first bin
    float maxExposure;                 // EV: the high end of the last bin
};

/// @brief auto_exposure/average.slang
struct ExposureAverageConstants
{
    rhi::DeviceAddress histogram;         // "ExposureHistogram"
    rhi::StorageImageDescriptor exposure; // "Exposure": read as the last frame's, written as this frame's
    float minExposure;
    float maxExposure;
    float compensation;
    float brighter; // detail::ExposureAdaptation
    float darker;
};

/// @brief sprite.slang's Sprite: one entry of "Sprites".
struct SpriteData
{
    math::Float3 position;
    math::Float3 axis; // Zero: facing the camera
    math::Float2 size;
    math::Float4 color;
    math::Float4 uvRect;            // Offset, scale
    rhi::TextureDescriptor texture; // Read only when 'textured' is not 0
    std::uint32_t textured;
    SpriteBlend blend;
};

/// @brief sprite.slang
struct SpriteConstants
{
    rhi::DeviceAddress sprites; // SpriteData
    rhi::DeviceAddress camera;
    rhi::DeviceAddress lighting; // LightingUniforms: the view's, for its fog
};

/// @brief bloom/threshold.slang
struct BloomThresholdConstants
{
    rhi::StorageImageDescriptor input;
    rhi::StorageImageDescriptor output;
    float threshold;
    float softThreshold;
};

/// @brief temporal_aa.slang
struct TemporalAaConstants
{
    rhi::DeviceAddress camera;          // CameraData: the camera's turn moves the sky (detail::skyMotion)
    rhi::StorageImageDescriptor output; // This frame's "TemporalColor"
    rhi::StorageImageDescriptor sceneColor;
    rhi::SampledImageDescriptor depth;
    rhi::SampledImageDescriptor motion; // "MotionVectors"
    rhi::TextureDescriptor history;     // The previous frame's "TemporalColor", bilinear and clamped
    float historyWeight;                // detail::historyWeight
};

/// @brief bloom/downsample.slang
struct BloomDownsampleConstants
{
    rhi::StorageImageDescriptor output;
    rhi::TextureDescriptor input;
    std::int32_t mipLevel;
    float filterScale;
};

/// @brief bloom/upsample.slang
struct BloomUpsampleConstants
{
    rhi::StorageImageDescriptor output;
    rhi::TextureDescriptor input;
    float filterScale;
    float share; // detail::bloomUpsampleShare
};

/// @brief ibl/equirect_to_cube.slang
struct EquirectToCubeConstants
{
    rhi::TextureDescriptor equirect;
    rhi::StorageImageDescriptor cube;
};

/// @brief ibl/irradiance_convolution.slang
struct IrradianceConstants
{
    rhi::TextureDescriptor environment;
    rhi::StorageImageDescriptor irradiance;
};

/// @brief ibl/prefilter_environment.slang
struct PrefilterConstants
{
    rhi::TextureDescriptor environment;
    rhi::StorageImageDescriptor prefiltered;
    float roughness;
    float envResolution;
};

/// @brief ibl/brdf_lut.slang
struct BrdfLutConstants
{
    rhi::StorageImageDescriptor lut;
};
}

export namespace aegis::render_passes::detail
{
/// @brief The C++ twin of common::motionVector (modules/common.slang), so tests can pin it: how far a point moved on
///        screen since the last frame, in uv (0 to 1 across the view, y down), from its unjittered clip position this
///        frame and last frame. Sampling last frame's image at uv - motion finds the point there.
[[nodiscard]] inline auto motionVector(const math::Float4& currentClip, const math::Float4& previousClip) -> math::Float2
{
    // Normalized device coordinates span 2 across the view, uv 1; both have y down (math::perspective flips it).
    const math::Float2 current{ currentClip.x / currentClip.w, currentClip.y / currentClip.w };
    const math::Float2 previous{ previousClip.x / previousClip.w, previousClip.y / previousClip.w };
    return (current - previous) * 0.5f;
}

/// @brief The C++ twin of temporal_aa.slang's skyMotion, so tests can pin it: how far the sky at 'ndc' (normalized
///        device coordinates: -1 to 1 across the view, y down) moved on screen since the last frame, as motionVector.
///        Only the camera's turn moves it, not its move; none if the direction was behind last frame's camera. An
///        orthographic camera's sky never moves. The shader compares the two clip positions first, so that a still
///        camera's sky has exactly no motion on every driver; here equal ones subtract to zero by themselves.
[[nodiscard]] inline auto skyMotion(const CameraData& camera, math::Float2 ndc) -> std::optional<math::Float2>
{
    if (camera.projection[3, 3] == 1.0f)
        return math::Float2{};

    // The direction through the pixel: in view space at z = -1, where w is 1, then through the view's rotation.
    const auto& projection = camera.projection;
    const math::Float3 viewDirection{ (ndc.x + projection[0, 2]) / projection[0, 0], (ndc.y + projection[1, 2]) / projection[1, 1], -1.0f };
    const math::Float4 direction{ math::transpose(math::Float3x3{ camera.view }) * viewDirection, 0.0f };

    const auto previousClip = camera.previousViewProjection * direction;
    if (previousClip.w <= 0.0f)
        return std::nullopt;
    return motionVector(camera.viewProjection * direction, previousClip);
}

// The C++ twins of the light falloff and the highlight in lighting::shade (PBR::distanceAttenuation, PBR::coneAttenuation
// and PBR::normalDistribution in modules/pbr.slang), so tests can pin them. Change them together.

/// @brief modules/constants.slang's EPSILON.
inline constexpr float lightEpsilon{ 1e-6f };

/// @brief The inverse-square falloff of a light at 'distance' from it, windowed to reach zero at 'range' (glTF's
///        KHR_lights_punctual): clamp(1 - (distance / range)^4, 0, 1)^2 / distance^2.
[[nodiscard]] inline auto distanceAttenuation(float distance, float range) -> float
{
    const float ratio = distance / std::max(range, lightEpsilon);
    const float window = std::clamp(1.0f - ratio * ratio * ratio * ratio, 0.0f, 1.0f);
    return window * window / std::max(distance * distance, lightEpsilon);
}

/// @brief The falloff of a light's cone for the direction 'toSurface' (normalized, from the light to the surface): 1
///        inside the inner cone, 0 outside the outer one, smooth between. Always 1 for a point light.
[[nodiscard]] inline auto coneAttenuation(const LightData& light, const math::Float3& toSurface) -> float
{
    const float factor = std::clamp(math::dot(light.direction, toSurface) * light.coneScale + light.coneOffset, 0.0f, 1.0f);
    return factor * factor;
}

/// @brief PBR::MIN_DIRECT_ROUGHNESS: the smallest roughness the directional, point and spot lights shade with.
inline constexpr float minDirectRoughness{ 0.089f };

/// @brief The share of a surface's microfacets that face a light's half vector (Trowbridge-Reitz GGX), which shapes the
///        light's highlight: 'nDotH' is the cosine between the normal and the half vector, 1 at the highlight's peak.
///        'roughness' is the material's, clamped as PBR::computeLighting clamps it.
[[nodiscard]] inline auto normalDistribution(float nDotH, float roughness) -> float
{
    const float clamped = std::max(roughness, minDirectRoughness);
    const float alpha = clamped * clamped;
    const float alpha2 = alpha * alpha;
    const float denominator = (nDotH * nDotH) * (alpha2 - 1.0f) + 1.0f;
    return alpha2 / (math::pi<float> * denominator * denominator);
}

/// @brief modules/fog.slang's LEVEL_RAY_EPSILON.
inline constexpr float fogLevelRayEpsilon{ 1e-4f };
/// @brief modules/fog.slang's MAX_EXPONENT.
inline constexpr float fogMaxExponent{ 80.0f };

/// @brief The C++ twin of fog::opticalDepth (modules/fog.slang), so tests can pin it: the optical depth of the height fog
///        in 'lighting' (its fog members) between the camera at 'cameraPosition' and 'worldPosition'. Change them together.
[[nodiscard]] inline auto fogOpticalDepth(const LightingUniforms& lighting, const math::Float3& cameraPosition, const math::Float3& worldPosition) -> float
{
    const auto ray = worldPosition - cameraPosition;
    const float distance = math::length(ray);
    const float rayLength = std::max(distance - lighting.fogStartDistance, 0.0f);
    if (rayLength <= 0.0f)
        return 0.0f;
    const auto direction = ray / distance;
    const float startZ = cameraPosition.z + direction.z * lighting.fogStartDistance;
    const float dz = direction.z * rayLength;
    const float falloffRise = lighting.fogHeightFalloff * dz;
    const float start = std::exp(std::clamp(-lighting.fogHeightFalloff * (startZ - lighting.fogHeight), -fogMaxExponent, fogMaxExponent));
    const float end = std::exp(std::clamp(-lighting.fogHeightFalloff * (startZ + dz - lighting.fogHeight), -fogMaxExponent, fogMaxExponent));
    if (std::abs(falloffRise) < fogLevelRayEpsilon || start == end)
        return lighting.fogDensity * start * rayLength;
    return lighting.fogDensity * rayLength * (start - end) / falloffRise;
}

/// @brief How much of the mip below goes into the mip BloomPass upsamples into (bloom/upsample.slang blends the two),
///        when the mip below already averages 'gathered' mips, itself included: 1 for the smallest mip. The own mip
///        then counts as much as each of those, so mip 0 ends as the plain average of all mips. A running average
///        stays within a half float where the sum of six very bright mips would not.
[[nodiscard]] constexpr auto bloomUpsampleShare(std::uint32_t gathered) -> float
{
    return static_cast<float>(gathered) / static_cast<float>(gathered + 1);
}
}
