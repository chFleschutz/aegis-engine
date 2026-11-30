module;
#include "aegis/core/flags.h"

export module aegis.render_passes:gpu_types;
import std;
import :frame_scene;
import :instance_store;
import :pipeline_cache;
import :shadows;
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
///        post_process.slang, bloom/*.slang and ibl/*.slang.
inline constexpr std::uint32_t computeGroupSize{ 16 };
/// @brief Threads per workgroup of the culling shader: [numthreads(64, 1, 1)] in gpu_driven/culling.slang.
inline constexpr std::uint32_t cullingGroupSize{ 64 };
/// @brief Threads per workgroup of the draw compaction shader: GROUP_SIZE in gpu_driven/compaction.slang. Each
///        workgroup packs one draw batch.
inline constexpr std::uint32_t compactionGroupSize{ 64 };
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

/// @brief lighting.slang's view modes (the 'viewMode' switch).
enum class LightingViewMode : std::int32_t
{
    SceneColor = 0,
    Albedo = 1,
    AmbientOcclusion = 2,
    Roughness = 3,
    Metallic = 4,
    Emissive = 5,
    ShadowCascades = 6, // Each cascade of the directional light's shadow tinted, darker where shadowed
};

/// @brief indirect_draw.slang's INSTANCE_* bits: InstanceData::flags.
enum class InstanceFlags : std::uint32_t
{
    None = 0,
    Mirrored = 1 << 0, // The model matrix has a negative determinant: its triangles wind the other way
};
AEGIS_FLAGS(InstanceFlags)

/// @brief indirect_draw.slang's GEOMETRY_* bits: GpuDrivenGeometryConstants::flags.
enum class GeometryFlags : std::uint32_t
{
    None = 0,
    CullBackFacing = 1 << 0, // The task stage culls the meshlets whose normal cone faces away from the camera
};
AEGIS_FLAGS(GeometryFlags)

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
};

/// @brief indirectDraw::DrawBatch: where a draw batch's instances live in the visibility and indirect
///        command buffers.
struct DrawBatchData
{
    std::uint32_t offset;
    std::uint32_t count;
};

/// @brief lighting::Light (modules/lighting.slang): a point or spot light in the frame's light buffer ("Lights"),
///        which holds the point lights first, then the spot lights. Both shade alike: a point light is a spot light
///        whose cone lets everything through (coneScale 0, coneOffset 1). A spot light with a spot shadow view this
///        frame carries its matrix and its tile of "SpotShadowAtlas".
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
    math::Float4 shadowRegion{ 0.0f };                                // Its tile of "SpotShadowAtlas" in uv: offset xy, size zw; zero: unshadowed
    math::Float4x4 shadowViewProjection = math::Float4x4::identity(); // Row-major: its spot shadow view's
};

/// @brief lighting::ShadowCascade (modules/lighting.slang): one cascade of the directional light's shadow, the
///        "Depth" of one of a main view's shadow views.
struct ShadowCascadeData
{
    math::Float4x4 viewProjection = math::Float4x4::identity(); // Row-major: the shadow view's
    rhi::TextureDescriptor map{};                               // Its "Depth", with a comparison sampler
    float texelSize{ 0.0f };                                    // Meters a shadow-map texel spans
    float splitFar{ 0.0f };                                     // Meters along the main view's camera axis where the cascade ends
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
    float shadowBias{ 0.0f };                 // Texels of its cascade a shaded point moves along its normal
    float shadowCascadeBlend{ 0.0f };         // The fraction of each cascade blended into the next (shadowCascadeBlend)
    std::uint32_t shadowCascadeCount{ 0 };    // 0: the directional light is unshadowed
    rhi::TextureDescriptor spotShadowAtlas{}; // "SpotShadowAtlas", with a comparison sampler
    std::uint32_t spotShadows{ 0 };           // 0: the spot lights are unshadowed, whatever their records say
    // lighting::Environment: the maps the ambient light reflects
    rhi::TextureDescriptor irradiance{};  // Cube, the scene environment's
    rhi::TextureDescriptor prefiltered{}; // Cube, the scene environment's
    rhi::TextureDescriptor brdfLut{};     // The lighting pass's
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
    std::uint32_t staticCount;
    std::uint32_t dynamicCount;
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
};

/// @brief cpu_driven/geometry.slang
struct StaticMeshConstants
{
    math::Float3x4 model = math::Float3x4::zero(); // Top three rows
    math::Float3 normalRow0;
    math::Float3 normalRow1;
    math::Float3 normalRow2;
    rhi::DeviceAddress camera;
    rhi::DeviceAddress mesh;
    rhi::DeviceAddress material;
    rhi::DeviceAddress previousModel{ 0 }; // math::Float3x4, the instance's entry of "PreviousModels"; 0: 'model' (no motion)
};

/// @brief cpu_driven/forward.slang: StaticMeshConstants and the view's lighting block.
struct ForwardConstants
{
    math::Float3x4 model = math::Float3x4::zero(); // Top three rows
    math::Float3 normalRow0;
    math::Float3 normalRow1;
    math::Float3 normalRow2;
    rhi::DeviceAddress camera;
    rhi::DeviceAddress mesh;
    rhi::DeviceAddress material;
    rhi::DeviceAddress lighting; // LightingUniforms
};

/// @brief lighting.slang
struct LightingConstants
{
    rhi::DeviceAddress lighting; // LightingUniforms
    rhi::StorageImageDescriptor sceneColor;
    std::array<rhi::StorageImageDescriptor, 5> gBuffer; // Position, Normal, Albedo, ARM, Emissive
};

/// @brief sky_box.slang
struct SkyBoxConstants
{
    math::Float4x4 viewProjection = math::Float4x4::zero();
    rhi::TextureDescriptor skybox;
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

/// @brief point_light.slang
struct PointLightConstants
{
    math::Float4 worldPosition;
    math::Float4 color;
    float radius;
    rhi::DeviceAddress camera;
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
/// @brief A model matrix as shaders read it: its top three rows, the rows of its normal matrix, and
///        whether it mirrors. Copy the members into InstanceData or StaticMeshConstants; the CPU-driven
///        path has no flags in its constants and picks a pipeline with the other front face instead.
struct GpuTransform
{
    math::Float3x4 model = math::Float3x4::zero(); // Row r of the model matrix is model.row(r), translation in .w
    math::Float3 normalRow0;
    math::Float3 normalRow1;
    math::Float3 normalRow2;
    InstanceFlags flags{ InstanceFlags::None };
};

/// @brief The GpuTransform of a model matrix given by its top three rows (toModelRows). The normal matrix is
///        the inverse transpose of the upper 3x3; its rows are the columns of the inverse. A negative
///        determinant (a mirror, e.g. a scale of -1 on one axis) sets InstanceFlags::Mirrored.
[[nodiscard]] inline auto toGpuTransform(const math::Float3x4& rows) -> GpuTransform
{
    const math::Float3x3 linear{ rows };
    const auto normalMatrix = math::inverse(linear);
    return {
        .model = rows,
        .normalRow0 = normalMatrix.column(0),
        .normalRow1 = normalMatrix.column(1),
        .normalRow2 = normalMatrix.column(2),
        .flags = math::determinant(linear) < 0.0f ? InstanceFlags::Mirrored : InstanceFlags::None,
    };
}

/// @brief The row-major form of 'model' for shaders (see the overload taking its rows).
[[nodiscard]] inline auto toGpuTransform(const math::Float4x4& model) -> GpuTransform
{
    return toGpuTransform(toModelRows(model));
}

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

// The C++ twins of the light falloff in lighting::shade (PBR::distanceAttenuation and PBR::coneAttenuation in
// modules/pbr.slang), so tests can pin it. Change them together.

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
}
