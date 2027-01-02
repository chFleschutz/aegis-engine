#include <doctest/doctest.h>

#include <cstddef>

import std;
import aegis.assets;
import aegis.render_passes;
import aegis.rhi;
import aegis.math;

namespace math = aegis::math;

// The expected numbers are the byte layout of the Slang twin of each struct (scalar layout: every member
// aligned to its component type, a float3 takes 12 bytes, a pointer or DeviceAddress 8 aligned to 8). They
// are written out by hand, so a reordered or retyped member on either side fails here instead of rendering
// wrong data without a validation error. The Slang structs say which C++ struct mirrors them.

namespace
{
using namespace aegis::render_passes;

auto equal(const math::Float3& v, float x, float y, float z) -> bool
{
    return v.x == x && v.y == y && v.z == z;
}

auto equal(const math::Float4& v, float x, float y, float z, float w) -> bool
{
    return v.x == x && v.y == y && v.z == z && v.w == w;
}
}

TEST_SUITE("render_passes::gpu_types")
{
    TEST_CASE("CameraData matches common::Camera")
    {
        // Seven row-major 4x4 matrices, the six frustum planes, a float3 position and a float2 jitter (no padding).
        CHECK(offsetof(CameraData, view) == 0);
        CHECK(offsetof(CameraData, projection) == 64);
        CHECK(offsetof(CameraData, viewProjection) == 128);
        CHECK(offsetof(CameraData, jitteredProjection) == 192);
        CHECK(offsetof(CameraData, jitteredViewProjection) == 256);
        CHECK(offsetof(CameraData, previousViewProjection) == 320);
        CHECK(offsetof(CameraData, inverseJitteredProjection) == 384);
        CHECK(offsetof(CameraData, frustum) == 448);
        CHECK(offsetof(CameraData, position) == 544);
        CHECK(offsetof(CameraData, jitter) == 556);
        CHECK(sizeof(CameraData) == 564);
        CHECK(sizeof(aegis::render_graph::Frustum) == 96);
    }

    TEST_CASE("InstanceData matches indirectDraw::Instance with a 168 byte stride")
    {
        CHECK(offsetof(InstanceData, model) == 0);
        CHECK(offsetof(InstanceData, normalRow0) == 48);
        CHECK(offsetof(InstanceData, normalRow1) == 60);
        CHECK(offsetof(InstanceData, normalRow2) == 72);
        CHECK(offsetof(InstanceData, batchSlot) == 84); // Fills the gap before the pointer's alignment
        CHECK(offsetof(InstanceData, mesh) == 88);
        CHECK(offsetof(InstanceData, material) == 96);
        CHECK(offsetof(InstanceData, drawBatch) == 104);
        CHECK(offsetof(InstanceData, flags) == 108);
        CHECK(offsetof(InstanceData, previousModel) == 112);
        CHECK(offsetof(InstanceData, tint) == 160);
        CHECK(sizeof(InstanceData) == 168);
    }

    TEST_CASE("DrawBatchData matches indirectDraw::DrawBatch")
    {
        CHECK(offsetof(DrawBatchData, offset) == 0);
        CHECK(offsetof(DrawBatchData, count) == 4);
        CHECK(offsetof(DrawBatchData, drawsGeometry) == 8);
        CHECK(sizeof(DrawBatchData) == 12);
    }

    TEST_CASE("CullCountsData matches indirectDraw::CullCounts")
    {
        CHECK(offsetof(CullCountsData, drawn) == 0);
        CHECK(offsetof(CullCountsData, culled) == 4);
        CHECK(offsetof(CullCountsData, occluded) == 8);
        CHECK(sizeof(CullCountsData) == 12);
    }

    TEST_CASE("LightingUniforms matches lighting::Lighting")
    {
        CHECK(offsetof(LightingUniforms, cameraPosition) == 0);
        CHECK(offsetof(LightingUniforms, ambientColor) == 16);
        CHECK(offsetof(LightingUniforms, directionalDirection) == 32);
        CHECK(offsetof(LightingUniforms, directionalColor) == 48);
        CHECK(offsetof(LightingUniforms, lights) == 64);
        CHECK(offsetof(LightingUniforms, pointLightCount) == 72);
        CHECK(offsetof(LightingUniforms, spotLightCount) == 76);
        CHECK(offsetof(LightingUniforms, ambientOcclusionFactor) == 80);
        CHECK(offsetof(LightingUniforms, viewMode) == 84);
        CHECK(offsetof(LightingUniforms, cameraForward) == 88);
        CHECK(offsetof(LightingUniforms, shadowCascades) == 104);
        CHECK(offsetof(LightingUniforms, shadowBias) == 392);
        CHECK(offsetof(LightingUniforms, shadowCascadeBlend) == 396);
        CHECK(offsetof(LightingUniforms, shadowCascadeCount) == 400);
        CHECK(offsetof(LightingUniforms, directionalShadowMap) == 404);
        CHECK(offsetof(LightingUniforms, shadowAtlas) == 412);
        CHECK(offsetof(LightingUniforms, atlasShadows) == 420);
        CHECK(offsetof(LightingUniforms, pointShadows) == 424);
        CHECK(offsetof(LightingUniforms, irradiance) == 1400); // lighting::Environment
        CHECK(offsetof(LightingUniforms, prefiltered) == 1408);
        CHECK(offsetof(LightingUniforms, brdfLut) == 1416);
        CHECK(offsetof(LightingUniforms, lightClusters) == 1424);
        CHECK(offsetof(LightingUniforms, lightIndices) == 1432);
        CHECK(offsetof(LightingUniforms, clusterExtent) == 1440);
        CHECK(offsetof(LightingUniforms, clusterNear) == 1448);
        CHECK(offsetof(LightingUniforms, clusterFar) == 1452);
        CHECK(offsetof(LightingUniforms, fogColor) == 1456); // lighting::Fog
        CHECK(offsetof(LightingUniforms, fogDensity) == 1468);
        CHECK(offsetof(LightingUniforms, fogHeight) == 1472);
        CHECK(offsetof(LightingUniforms, fogHeightFalloff) == 1476);
        CHECK(offsetof(LightingUniforms, fogStartDistance) == 1480);
        CHECK(offsetof(LightingUniforms, fogMaxOpacity) == 1484);
        CHECK(offsetof(LightingUniforms, fogSunColor) == 1488);
        CHECK(offsetof(LightingUniforms, fogSunIntensity) == 1500);
        CHECK(offsetof(LightingUniforms, fogSunExponent) == 1504);
        CHECK(offsetof(LightingUniforms, fogSkyDistance) == 1508);
        CHECK(offsetof(LightingUniforms, fogEnabled) == 1512);
        CHECK(sizeof(LightingUniforms) == 1520); // 1516 rounded up to the device addresses' alignment
    }

    TEST_CASE("PointShadowData matches lighting::PointShadow")
    {
        CHECK(offsetof(PointShadowData, faceViewProjections) == 0);
        CHECK(offsetof(PointShadowData, faceRegions) == 384);
        CHECK(offsetof(PointShadowData, bias) == 480);
        CHECK(offsetof(PointShadowData, texelSize) == 484);
        CHECK(sizeof(PointShadowData) == 488);
        CHECK(maxShadowedPointLights == 2);  // lighting::MAX_SHADOWED_POINT_LIGHTS
        CHECK(pointShadowFaces == 6);        // lighting::POINT_SHADOW_FACES
        CHECK(noPointShadow == 0xffffffffu); // lighting::NO_POINT_SHADOW
    }

    TEST_CASE("LightClusterData matches lighting::LightCluster")
    {
        CHECK(offsetof(LightClusterData, offset) == 0);
        CHECK(offsetof(LightClusterData, count) == 4);
        CHECK(sizeof(LightClusterData) == 8);
    }

    TEST_CASE("the light clusters' constants match modules/lighting.slang")
    {
        CHECK(lightClusterTilesX == 16);
        CHECK(lightClusterTilesY == 9);
        CHECK(lightClusterSlices == 24);
        CHECK(lightClusterCount == 3456);
        CHECK(maxClusterLights == 256);
        CHECK(lightCullingGroupSize == 64);
    }

    TEST_CASE("ShadowCascadeData matches lighting::ShadowCascade")
    {
        CHECK(offsetof(ShadowCascadeData, viewProjection) == 0);
        CHECK(offsetof(ShadowCascadeData, texelSize) == 64);
        CHECK(offsetof(ShadowCascadeData, splitFar) == 68);
        CHECK(sizeof(ShadowCascadeData) == 72);
    }

    TEST_CASE("LightData matches lighting::Light")
    {
        CHECK(offsetof(LightData, position) == 0);
        CHECK(offsetof(LightData, range) == 12);
        CHECK(offsetof(LightData, color) == 16);
        CHECK(offsetof(LightData, intensity) == 28);
        CHECK(offsetof(LightData, direction) == 32);
        CHECK(offsetof(LightData, coneScale) == 44);
        CHECK(offsetof(LightData, coneOffset) == 48);
        CHECK(offsetof(LightData, shadowBias) == 52);
        CHECK(offsetof(LightData, shadowTexelSize) == 56);
        CHECK(offsetof(LightData, shadowRegion) == 60);
        CHECK(offsetof(LightData, shadowViewProjection) == 76);
        CHECK(offsetof(LightData, pointShadow) == 140);
        CHECK(sizeof(LightData) == 144);
    }

    TEST_CASE("the enums have the values the shaders switch on")
    {
        CHECK(static_cast<int>(LightingViewMode::SceneColor) == 0);
        CHECK(static_cast<int>(LightingViewMode::Albedo) == 1);
        CHECK(static_cast<int>(LightingViewMode::AmbientOcclusion) == 2);
        CHECK(static_cast<int>(LightingViewMode::Roughness) == 3);
        CHECK(static_cast<int>(LightingViewMode::Metallic) == 4);
        CHECK(static_cast<int>(LightingViewMode::Emissive) == 5);
        CHECK(static_cast<int>(LightingViewMode::ShadowCascades) == 6);
        CHECK(static_cast<int>(LightingViewMode::LightClusters) == 7);
        CHECK(static_cast<int>(LightingViewMode::Normal) == 8);
        CHECK(static_cast<int>(ToneMapping::Reinhard) == 0);
        CHECK(static_cast<int>(ToneMapping::Aces) == 1);
        CHECK(sizeof(LightingViewMode) == 4);
        CHECK(sizeof(ToneMapping) == 4);
        CHECK(static_cast<std::uint32_t>(InstanceFlags::Mirrored) == 1); // common.slang's INSTANCE_MIRRORED
        CHECK(static_cast<std::uint32_t>(InstanceFlags::Skinned) == 2);  // common.slang's INSTANCE_SKINNED
        CHECK(sizeof(InstanceFlags) == 4);
        // indirect_draw.slang's GEOMETRY_* and CULL_PHASE_*
        CHECK(static_cast<std::uint32_t>(GeometryFlags::CullBackFacing) == 1);
        CHECK(static_cast<std::uint32_t>(GeometryFlags::Occlusion) == 2);
        CHECK(static_cast<std::uint32_t>(OcclusionPhase::None) == 0);
        CHECK(static_cast<std::uint32_t>(OcclusionPhase::First) == 1);
        CHECK(static_cast<std::uint32_t>(OcclusionPhase::Second) == 2);
        CHECK(sizeof(OcclusionPhase) == 4);
    }

    TEST_CASE("LightCullingConstants matches light_culling.slang")
    {
        CHECK(offsetof(LightCullingConstants, inverseProjection) == 0);
        CHECK(offsetof(LightCullingConstants, camera) == 64);
        CHECK(offsetof(LightCullingConstants, lights) == 72);
        CHECK(offsetof(LightCullingConstants, clusters) == 80);
        CHECK(offsetof(LightCullingConstants, indices) == 88);
        CHECK(offsetof(LightCullingConstants, lightCount) == 96);
        CHECK(offsetof(LightCullingConstants, near) == 100);
        CHECK(offsetof(LightCullingConstants, far) == 104);
        CHECK(sizeof(LightCullingConstants) == 112); // The shader's block ends at 108; C++ pads to the pointers' alignment
    }

    TEST_CASE("CullingConstants matches culling.slang")
    {
        CHECK(offsetof(CullingConstants, camera) == 0);
        CHECK(offsetof(CullingConstants, staticInstances) == 8);
        CHECK(offsetof(CullingConstants, dynamicInstances) == 16);
        CHECK(offsetof(CullingConstants, drawBatches) == 24);
        CHECK(offsetof(CullingConstants, visibility) == 32);
        CHECK(offsetof(CullingConstants, commands) == 40);
        CHECK(offsetof(CullingConstants, counts) == 48);
        CHECK(offsetof(CullingConstants, visibleLastFrame) == 56);
        CHECK(offsetof(CullingConstants, staticCount) == 64);
        CHECK(offsetof(CullingConstants, dynamicCount) == 68);
        CHECK(offsetof(CullingConstants, phase) == 72);
        CHECK(offsetof(CullingConstants, occlusion) == 76);
        CHECK(offsetof(CullingConstants, pyramid) == 80);
        CHECK(offsetof(CullingConstants, depthSize) == 84);
        CHECK(sizeof(CullingConstants) == 96); // The shader's 92, rounded up to the pointers' alignment
    }

    TEST_CASE("SkinningConstants matches skinning.slang")
    {
        CHECK(offsetof(SkinningConstants, sourceVertices) == 0);
        CHECK(offsetof(SkinningConstants, skinWeights) == 8);
        CHECK(offsetof(SkinningConstants, palette) == 16);
        CHECK(offsetof(SkinningConstants, vertices) == 24);
        CHECK(offsetof(SkinningConstants, previousVertices) == 32);
        CHECK(offsetof(SkinningConstants, vertexCount) == 40);
        CHECK(offsetof(SkinningConstants, jointCount) == 44);
        CHECK(sizeof(SkinningConstants) == 48);
    }

    TEST_CASE("SkinnedMeshGpuData matches common::SkinnedMesh and ends before the palette")
    {
        using aegis::render_passes::detail::SkinnedMeshGpuData;
        CHECK(offsetof(SkinnedMeshGpuData, mesh) == 0);
        CHECK(offsetof(SkinnedMeshGpuData, previousVertices) == 72); // common::Mesh's 68 bytes, aligned to the pointer's 8
        CHECK(sizeof(SkinnedMeshGpuData) <= aegis::render_passes::detail::skinPaletteOffset);
    }

    TEST_CASE("CullCountsClearConstants matches cull_counts_clear.slang")
    {
        CHECK(offsetof(CullCountsClearConstants, counts) == 0);
        CHECK(sizeof(CullCountsClearConstants) == 8);
    }

    TEST_CASE("DepthPyramidConstants matches depth_pyramid.slang")
    {
        CHECK(offsetof(DepthPyramidConstants, output) == 0);
        CHECK(offsetof(DepthPyramidConstants, input) == 4);
        CHECK(sizeof(DepthPyramidConstants) == 8);
    }

    TEST_CASE("CompactionConstants matches compaction.slang")
    {
        CHECK(offsetof(CompactionConstants, drawBatches) == 0);
        CHECK(offsetof(CompactionConstants, visibility) == 8);
        CHECK(offsetof(CompactionConstants, commands) == 16);
        CHECK(offsetof(CompactionConstants, counts) == 24);
        CHECK(sizeof(CompactionConstants) == 32);
    }

    TEST_CASE("GpuDrivenGeometryConstants matches indirectDraw::GeometryConstants")
    {
        CHECK(offsetof(GpuDrivenGeometryConstants, camera) == 0);
        CHECK(offsetof(GpuDrivenGeometryConstants, staticInstances) == 8);
        CHECK(offsetof(GpuDrivenGeometryConstants, dynamicInstances) == 16);
        CHECK(offsetof(GpuDrivenGeometryConstants, visibility) == 24);
        CHECK(offsetof(GpuDrivenGeometryConstants, batchFirst) == 32);
        CHECK(offsetof(GpuDrivenGeometryConstants, batchSize) == 36);
        CHECK(offsetof(GpuDrivenGeometryConstants, staticCount) == 40);
        CHECK(offsetof(GpuDrivenGeometryConstants, dynamicCount) == 44);
        CHECK(offsetof(GpuDrivenGeometryConstants, flags) == 48);
        CHECK(offsetof(GpuDrivenGeometryConstants, pyramid) == 52);
        CHECK(offsetof(GpuDrivenGeometryConstants, depthSize) == 56);
        CHECK(sizeof(GpuDrivenGeometryConstants) == 64);
    }

    TEST_CASE("only a batch whose pipeline culls back faces culls its meshlets facing away")
    {
        using aegis::rhi::CullMode;
        CHECK(geometryFlags(PipelineState{ .cullMode = CullMode::Back }) == GeometryFlags::CullBackFacing);
        CHECK(geometryFlags(PipelineState{ .cullMode = CullMode::None }) == GeometryFlags::None);
        CHECK(geometryFlags(PipelineState{ .cullMode = CullMode::Front }) == GeometryFlags::None);
    }

    TEST_CASE("a double-sided variant's G-buffer and depth batches keep their meshlets facing away")
    {
        auto key = PipelineKey{ .variant = aegis::assets::MaterialVariant{ .cullMode = aegis::rhi::CullMode::None }, .path = GeometryPath::GpuDriven };
        CHECK(geometryFlags(pipelineState(key)) == GeometryFlags::None);
        key.technique = Technique::Depth;
        CHECK(geometryFlags(pipelineState(key)) == GeometryFlags::None);
        key.variant.cullMode = aegis::rhi::CullMode::Back;
        CHECK(geometryFlags(pipelineState(key)) == GeometryFlags::CullBackFacing);
    }

    TEST_CASE("StaticMeshConstants matches cpu_driven/geometry.slang")
    {
        CHECK(offsetof(StaticMeshConstants, model) == 0);
        CHECK(offsetof(StaticMeshConstants, normalRow0) == 48);
        CHECK(offsetof(StaticMeshConstants, normalRow1) == 60);
        CHECK(offsetof(StaticMeshConstants, normalRow2) == 72);
        CHECK(offsetof(StaticMeshConstants, flags) == 84);
        CHECK(offsetof(StaticMeshConstants, camera) == 88);
        CHECK(offsetof(StaticMeshConstants, mesh) == 96);
        CHECK(offsetof(StaticMeshConstants, material) == 104);
        CHECK(offsetof(StaticMeshConstants, previousModel) == 112);
        CHECK(offsetof(StaticMeshConstants, tint) == 120);
        CHECK(sizeof(StaticMeshConstants) == 128);
    }

    TEST_CASE("ForwardConstants matches cpu_driven/forward.slang")
    {
        CHECK(offsetof(ForwardConstants, model) == 0);
        CHECK(offsetof(ForwardConstants, normalRow0) == 48);
        CHECK(offsetof(ForwardConstants, normalRow1) == 60);
        CHECK(offsetof(ForwardConstants, normalRow2) == 72);
        CHECK(offsetof(ForwardConstants, flags) == 84);
        CHECK(offsetof(ForwardConstants, camera) == 88);
        CHECK(offsetof(ForwardConstants, mesh) == 96);
        CHECK(offsetof(ForwardConstants, material) == 104);
        CHECK(offsetof(ForwardConstants, lighting) == 112);
        CHECK(offsetof(ForwardConstants, tint) == 120);
        CHECK(sizeof(ForwardConstants) == 128);
        CHECK(std::to_underlying(aegis::assets::AlphaMode::Additive) == 3);      // ALPHA_MODE_ADDITIVE
        CHECK(std::to_underlying(aegis::assets::AlphaMode::Premultiplied) == 4); // ALPHA_MODE_PREMULTIPLIED
    }

    TEST_CASE("the forward flags hold the instance's flags below the alpha mode, as forward.slang reads them")
    {
        using aegis::assets::AlphaMode;
        constexpr auto all = InstanceFlags::Mirrored | InstanceFlags::Skinned;
        static_assert(static_cast<std::uint32_t>(all) < 1u << alphaModeShift);
        CHECK(alphaModeShift == 8); // ALPHA_MODE_SHIFT
        CHECK(forwardFlags(InstanceFlags::None, AlphaMode::Additive) == 3u << 8);
        CHECK(forwardFlags(all, AlphaMode::Premultiplied) == (4u << 8 | 3u));
        CHECK(ForwardConstants{}.flags == forwardFlags(InstanceFlags::None, AlphaMode::Blend));
    }

    TEST_CASE("InstanceTint matches surface.slang: the color, then the emissive")
    {
        CHECK(offsetof(InstanceTint, color) == 0);
        CHECK(offsetof(InstanceTint, emissive) == 4);
        CHECK(sizeof(InstanceTint) == 8);
    }

    TEST_CASE("LightingConstants matches lighting.slang")
    {
        CHECK(offsetof(LightingConstants, lighting) == 0);
        CHECK(offsetof(LightingConstants, camera) == 8);
        CHECK(offsetof(LightingConstants, sceneColor) == 16);
        CHECK(offsetof(LightingConstants, depth) == 20);
        CHECK(offsetof(LightingConstants, gBuffer) == 24); // Normal, albedo, ARM, emissive
        CHECK(offsetof(LightingConstants, ambientOcclusion) == 40);
        CHECK(offsetof(LightingConstants, screenOcclusion) == 44);
        CHECK(sizeof(LightingConstants) == 48);
    }

    TEST_CASE("AmbientOcclusionConstants matches ambient_occlusion/horizons.slang")
    {
        CHECK(offsetof(AmbientOcclusionConstants, camera) == 0);
        CHECK(offsetof(AmbientOcclusionConstants, output) == 8);
        CHECK(offsetof(AmbientOcclusionConstants, depth) == 12);
        CHECK(offsetof(AmbientOcclusionConstants, normal) == 16);
        CHECK(offsetof(AmbientOcclusionConstants, radius) == 20);
        CHECK(offsetof(AmbientOcclusionConstants, intensity) == 24);
        CHECK(offsetof(AmbientOcclusionConstants, sliceCount) == 28);
        CHECK(offsetof(AmbientOcclusionConstants, frame) == 32);
        CHECK(sizeof(AmbientOcclusionConstants) == 40); // The shader's block ends at 36; C++ pads to the pointer's alignment
    }

    TEST_CASE("AmbientOcclusionDenoiseConstants matches ambient_occlusion/denoise.slang")
    {
        CHECK(offsetof(AmbientOcclusionDenoiseConstants, camera) == 0);
        CHECK(offsetof(AmbientOcclusionDenoiseConstants, output) == 8);
        CHECK(offsetof(AmbientOcclusionDenoiseConstants, input) == 12);
        CHECK(offsetof(AmbientOcclusionDenoiseConstants, depth) == 16);
        CHECK(offsetof(AmbientOcclusionDenoiseConstants, normal) == 20);
        CHECK(sizeof(AmbientOcclusionDenoiseConstants) == 24);
    }

    TEST_CASE("DecalConstants matches decal.slang")
    {
        CHECK(offsetof(DecalConstants, model) == 0);
        CHECK(offsetof(DecalConstants, inverseModel) == 48);
        CHECK(offsetof(DecalConstants, camera) == 96);
        CHECK(offsetof(DecalConstants, material) == 104);
        CHECK(offsetof(DecalConstants, depth) == 112);
        CHECK(offsetof(DecalConstants, opacity) == 116);
        CHECK(offsetof(DecalConstants, fadeCosine) == 120);
        CHECK(sizeof(DecalConstants) == 128); // 124 in Slang, padded to the addresses' alignment
    }

    TEST_CASE("DebugLineConstants matches debug_lines.slang")
    {
        CHECK(offsetof(DebugLineConstants, segments) == 0);
        CHECK(offsetof(DebugLineConstants, camera) == 8);
        CHECK(offsetof(DebugLineConstants, depth) == 16);
        CHECK(offsetof(DebugLineConstants, viewSize) == 20);
        CHECK(offsetof(DebugLineConstants, width) == 28);
        CHECK(offsetof(DebugLineConstants, hiddenAlpha) == 32);
        CHECK(offsetof(DebugLineConstants, depthBias) == 36);
        CHECK(offsetof(DebugLineConstants, encodeSrgb) == 40);
        CHECK(sizeof(DebugLineConstants) == 48); // 44 in Slang, padded to the addresses' alignment
    }

    TEST_CASE("DebugLines::Segment matches debug_lines.slang's Segment with a 40 byte stride")
    {
        CHECK(offsetof(DebugLines::Segment, from) == 0);
        CHECK(offsetof(DebugLines::Segment, to) == 12);
        CHECK(offsetof(DebugLines::Segment, color) == 24);
        CHECK(sizeof(DebugLines::Segment) == 40);
    }

    TEST_CASE("GroundGridConstants matches ground_grid.slang")
    {
        CHECK(offsetof(GroundGridConstants, camera) == 0);
        CHECK(offsetof(GroundGridConstants, depth) == 8);
        CHECK(offsetof(GroundGridConstants, viewSize) == 12);
        CHECK(offsetof(GroundGridConstants, minorColor) == 20);
        CHECK(offsetof(GroundGridConstants, majorColor) == 36);
        CHECK(offsetof(GroundGridConstants, axisXColor) == 52);
        CHECK(offsetof(GroundGridConstants, axisYColor) == 68);
        CHECK(offsetof(GroundGridConstants, width) == 84);
        CHECK(offsetof(GroundGridConstants, hiddenAlpha) == 88);
        CHECK(offsetof(GroundGridConstants, depthBias) == 92);
        CHECK(offsetof(GroundGridConstants, encodeSrgb) == 96);
        CHECK(sizeof(GroundGridConstants) == 104); // 100 in Slang, padded to the address's alignment
    }

    TEST_CASE("TextureInspectConstants matches texture_inspect.slang")
    {
        CHECK(offsetof(TextureInspectConstants, output) == 0);
        CHECK(offsetof(TextureInspectConstants, source) == 4);
        CHECK(offsetof(TextureInspectConstants, mip) == 8);
        CHECK(offsetof(TextureInspectConstants, layer) == 12);
        CHECK(offsetof(TextureInspectConstants, channels) == 16);
        CHECK(offsetof(TextureInspectConstants, rangeMin) == 20);
        CHECK(offsetof(TextureInspectConstants, rangeMax) == 24);
        CHECK(sizeof(TextureInspectConstants) == 28);
    }

    TEST_CASE("LinearImageConstants matches ui/linear_image.slang")
    {
        CHECK(offsetof(LinearImageConstants, rect) == 0);
        CHECK(offsetof(LinearImageConstants, image) == 16);
        CHECK(offsetof(LinearImageConstants, sampler) == 20);
        CHECK(sizeof(LinearImageConstants) == 24);
    }

    TEST_CASE("SkyBoxConstants matches sky_box.slang")
    {
        CHECK(offsetof(SkyBoxConstants, viewProjection) == 0);
        CHECK(offsetof(SkyBoxConstants, skybox) == 64);
        CHECK(offsetof(SkyBoxConstants, lighting) == 72);
        CHECK(sizeof(SkyBoxConstants) == 80);
    }

    TEST_CASE("PostProcessConstants matches post_process.slang")
    {
        CHECK(offsetof(PostProcessConstants, final) == 0);
        CHECK(offsetof(PostProcessConstants, color) == 4);
        CHECK(offsetof(PostProcessConstants, bloom) == 8);
        CHECK(offsetof(PostProcessConstants, toneMapping) == 12);
        CHECK(offsetof(PostProcessConstants, bloomIntensity) == 16);
        CHECK(offsetof(PostProcessConstants, exposure) == 20);
        CHECK(offsetof(PostProcessConstants, gamma) == 24);
        CHECK(offsetof(PostProcessConstants, exposureImage) == 28);
        CHECK(offsetof(PostProcessConstants, autoExposure) == 32);
        CHECK(offsetof(PostProcessConstants, viewChannel) == 36);
        CHECK(offsetof(PostProcessConstants, whiteBalance) == 40); // float3x3, 36 bytes in the scalar layout
        CHECK(offsetof(PostProcessConstants, contrast) == 76);
        CHECK(offsetof(PostProcessConstants, saturation) == 80);
        CHECK(offsetof(PostProcessConstants, vignetteIntensity) == 84);
        CHECK(offsetof(PostProcessConstants, vignetteSmoothness) == 88);
        CHECK(offsetof(PostProcessConstants, grading) == 92);
        CHECK(offsetof(PostProcessConstants, colorLut) == 96);
        CHECK(offsetof(PostProcessConstants, colorLutSize) == 104);
        CHECK(offsetof(PostProcessConstants, colorLutIntensity) == 108);
        CHECK(sizeof(PostProcessConstants) == 112);
    }

    TEST_CASE("the auto exposure constants match auto_exposure/*.slang")
    {
        CHECK(offsetof(ExposureClearConstants, histogram) == 0);
        CHECK(sizeof(ExposureClearConstants) == 8);

        CHECK(offsetof(ExposureHistogramConstants, histogram) == 0);
        CHECK(offsetof(ExposureHistogramConstants, color) == 8);
        CHECK(offsetof(ExposureHistogramConstants, minExposure) == 12);
        CHECK(offsetof(ExposureHistogramConstants, maxExposure) == 16);
        CHECK(sizeof(ExposureHistogramConstants) == 24); // 20 rounded up to the pointer's alignment

        CHECK(offsetof(ExposureAverageConstants, histogram) == 0);
        CHECK(offsetof(ExposureAverageConstants, exposure) == 8);
        CHECK(offsetof(ExposureAverageConstants, minExposure) == 12);
        CHECK(offsetof(ExposureAverageConstants, maxExposure) == 16);
        CHECK(offsetof(ExposureAverageConstants, compensation) == 20);
        CHECK(offsetof(ExposureAverageConstants, brighter) == 24);
        CHECK(offsetof(ExposureAverageConstants, darker) == 28);
        CHECK(sizeof(ExposureAverageConstants) == 32);
    }

    TEST_CASE("TemporalAaConstants matches temporal_aa.slang")
    {
        CHECK(offsetof(TemporalAaConstants, camera) == 0);
        CHECK(offsetof(TemporalAaConstants, output) == 8);
        CHECK(offsetof(TemporalAaConstants, sceneColor) == 12);
        CHECK(offsetof(TemporalAaConstants, depth) == 16);
        CHECK(offsetof(TemporalAaConstants, motion) == 20);
        CHECK(offsetof(TemporalAaConstants, history) == 24);
        CHECK(offsetof(TemporalAaConstants, historyWeight) == 32);
        CHECK(sizeof(TemporalAaConstants) == 40); // The shader's block ends at 36; C++ pads to the pointer's alignment
    }

    TEST_CASE("SpriteData and SpriteConstants match sprite.slang")
    {
        CHECK(offsetof(SpriteData, position) == 0);
        CHECK(offsetof(SpriteData, axis) == 12);
        CHECK(offsetof(SpriteData, size) == 24);
        CHECK(offsetof(SpriteData, color) == 32);
        CHECK(offsetof(SpriteData, uvRect) == 48);
        CHECK(offsetof(SpriteData, texture) == 64);
        CHECK(offsetof(SpriteData, textured) == 72);
        CHECK(offsetof(SpriteData, blend) == 76);
        CHECK(sizeof(SpriteData) == 80);
        CHECK(std::to_underlying(SpriteBlend::Alpha) == 0);         // BLEND_ALPHA
        CHECK(std::to_underlying(SpriteBlend::Additive) == 1);      // BLEND_ADDITIVE
        CHECK(std::to_underlying(SpriteBlend::Premultiplied) == 2); // BLEND_PREMULTIPLIED

        CHECK(offsetof(SpriteConstants, sprites) == 0);
        CHECK(offsetof(SpriteConstants, camera) == 8);
        CHECK(offsetof(SpriteConstants, lighting) == 16);
        CHECK(sizeof(SpriteConstants) == 24);
    }

    TEST_CASE("the bloom constants match bloom/*.slang")
    {
        CHECK(offsetof(BloomThresholdConstants, input) == 0);
        CHECK(offsetof(BloomThresholdConstants, output) == 4);
        CHECK(offsetof(BloomThresholdConstants, threshold) == 8);
        CHECK(offsetof(BloomThresholdConstants, softThreshold) == 12);
        CHECK(sizeof(BloomThresholdConstants) == 16);

        CHECK(offsetof(BloomDownsampleConstants, output) == 0);
        CHECK(offsetof(BloomDownsampleConstants, input) == 4);
        CHECK(offsetof(BloomDownsampleConstants, mipLevel) == 12);
        CHECK(offsetof(BloomDownsampleConstants, filterScale) == 16);
        CHECK(sizeof(BloomDownsampleConstants) == 20);

        CHECK(offsetof(BloomUpsampleConstants, output) == 0);
        CHECK(offsetof(BloomUpsampleConstants, input) == 4);
        CHECK(offsetof(BloomUpsampleConstants, filterScale) == 12);
        CHECK(offsetof(BloomUpsampleConstants, share) == 16);
        CHECK(sizeof(BloomUpsampleConstants) == 20);
    }

    TEST_CASE("the IBL constants match ibl/*.slang")
    {
        CHECK(offsetof(EquirectToCubeConstants, equirect) == 0);
        CHECK(offsetof(EquirectToCubeConstants, cube) == 8);
        CHECK(sizeof(EquirectToCubeConstants) == 12);

        CHECK(offsetof(IrradianceConstants, environment) == 0);
        CHECK(offsetof(IrradianceConstants, irradiance) == 8);
        CHECK(sizeof(IrradianceConstants) == 12);

        CHECK(offsetof(PrefilterConstants, environment) == 0);
        CHECK(offsetof(PrefilterConstants, prefiltered) == 8);
        CHECK(offsetof(PrefilterConstants, roughness) == 12);
        CHECK(offsetof(PrefilterConstants, envResolution) == 16);
        CHECK(sizeof(PrefilterConstants) == 20);

        CHECK(sizeof(BrdfLutConstants) == 4);
    }

    TEST_CASE("every push constant block fits the 128 bytes of the shared pipeline layout")
    {
        constexpr auto limit = aegis::rhi::CommandBuffer::maxPushConstantSize;
        CHECK(sizeof(CullingConstants) <= limit);
        CHECK(sizeof(SkinningConstants) <= limit);
        CHECK(sizeof(CompactionConstants) <= limit);
        CHECK(sizeof(GpuDrivenGeometryConstants) <= limit);
        CHECK(sizeof(StaticMeshConstants) <= limit);
        CHECK(sizeof(ForwardConstants) <= limit);
        CHECK(sizeof(LightingConstants) <= limit);
        CHECK(sizeof(AmbientOcclusionConstants) <= limit);
        CHECK(sizeof(AmbientOcclusionDenoiseConstants) <= limit);
        CHECK(sizeof(LightCullingConstants) <= limit);
        CHECK(sizeof(SkyBoxConstants) <= limit);
        CHECK(sizeof(PostProcessConstants) <= limit);
        CHECK(sizeof(TemporalAaConstants) <= limit);
        CHECK(sizeof(ExposureClearConstants) <= limit);
        CHECK(sizeof(ExposureHistogramConstants) <= limit);
        CHECK(sizeof(ExposureAverageConstants) <= limit);
        CHECK(sizeof(SpriteConstants) <= limit);
        CHECK(sizeof(DecalConstants) <= limit);
        CHECK(sizeof(BloomThresholdConstants) <= limit);
        CHECK(sizeof(BloomDownsampleConstants) <= limit);
        CHECK(sizeof(BloomUpsampleConstants) <= limit);
        CHECK(sizeof(EquirectToCubeConstants) <= limit);
        CHECK(sizeof(IrradianceConstants) <= limit);
        CHECK(sizeof(PrefilterConstants) <= limit);
        CHECK(sizeof(BrdfLutConstants) <= limit);
    }
}

TEST_SUITE("render_passes::detail::motionVector")
{
    using aegis::render_passes::detail::motionVector;

    TEST_CASE("a point that stays put has no motion")
    {
        const aegis::math::Float4 clip{ 0.3f, -0.2f, 0.5f, 2.0f };
        CHECK(motionVector(clip, clip) == aegis::math::Float2{ 0.0f, 0.0f });
    }

    TEST_CASE("the motion is half the move in normalized device coordinates, after the divide by w")
    {
        // From ndc (-0.5, 0.25) to (0.5, -0.25): half the view right and a quarter of it up (y down).
        const auto motion = motionVector({ 1.0f, -0.5f, 0.5f, 2.0f }, { -2.0f, 1.0f, 0.5f, 4.0f });
        CHECK(motion.x == doctest::Approx(0.5f));
        CHECK(motion.y == doctest::Approx(-0.25f));
    }
}

TEST_SUITE("render_passes::detail::skyMotion")
{
    using aegis::render_passes::FrameScene;
    using aegis::render_passes::detail::makeCameraData;
    using aegis::render_passes::detail::motionVector;
    using aegis::render_passes::detail::skyMotion;

    const auto perspective = math::perspective(math::radians(60.0f), 1.5f, 0.1f, 100.0f);
    const math::Float3 position{ 3.0f, -2.0f, 1.0f };
    const math::Float3 forward = math::normalize(math::Float3{ 0.2f, 1.0f, 0.1f });

    auto cameraAt(const math::Float3& location, const math::Float3& direction, const math::Float4x4& projection) -> FrameScene::Camera
    {
        return { .view = math::viewMatrix(location, direction), .projection = projection, .position = location };
    }

    // The CameraData of a frame through 'camera' after one through 'previous', jittered as while anti-aliasing runs.
    auto frameAfter(const FrameScene::Camera& previous, const FrameScene::Camera& camera)
    {
        return makeCameraData(camera, { 0.001f, -0.002f }, previous.projection * previous.view);
    }

    TEST_CASE("a turn moves the sky as it moves a very distant point")
    {
        const auto previous = cameraAt(position, forward, perspective);
        // Off-centre too, as a view whose frustum isn't symmetric
        auto offCentre = perspective;
        offCentre[0, 2] = 0.2f;
        offCentre[1, 2] = -0.1f;
        for (const auto& projection : { perspective, offCentre })
        {
            const auto camera = cameraAt(position, math::normalize(forward + math::Float3{ 0.05f, 0.0f, -0.03f }), projection);
            const auto data = frameAfter(previous, camera);
            for (const math::Float2 ndc : { math::Float2{ 0.0f, 0.0f }, math::Float2{ -0.8f, -0.6f }, math::Float2{ 0.8f, 0.4f } })
            {
                // The world direction seen at 'ndc': back through the whole view-projection, from a depth in front.
                const auto unprojected = math::inverse(data.viewProjection) * math::Float4{ ndc, 0.5f, 1.0f };
                const auto direction = math::normalize(math::Float3{ unprojected } / unprojected.w - position);
                const math::Float4 distant{ position + direction * 1.0e6f, 1.0f };
                const auto expected = motionVector(data.viewProjection * distant, data.previousViewProjection * distant);

                const auto motion = skyMotion(data, ndc);
                REQUIRE(motion.has_value());
                CHECK(math::length(expected) > 0.01f);
                CHECK(motion->x == doctest::Approx(expected.x).epsilon(1e-3));
                CHECK(motion->y == doctest::Approx(expected.y).epsilon(1e-3));
            }
        }
    }

    TEST_CASE("a move alone, a still camera and a cut give no motion")
    {
        const auto camera = cameraAt(position, forward, perspective);
        const auto moved = frameAfter(cameraAt(position - math::Float3{ 5.0f, 1.0f, 2.0f }, forward, perspective), camera);
        const auto still = frameAfter(camera, camera);
        const auto cut = makeCameraData(camera, { 0.001f, -0.002f });
        for (const math::Float2 ndc : { math::Float2{ 0.0f, 0.0f }, math::Float2{ -1.0f, 1.0f }, math::Float2{ 0.6f, -0.4f } })
        {
            for (const auto& data : { moved, still, cut })
                CHECK(skyMotion(data, ndc) == math::Float2{ 0.0f, 0.0f });
        }
    }

    TEST_CASE("a direction behind last frame's camera has no history")
    {
        const auto data = frameAfter(cameraAt(position, math::Float3{} - forward, perspective), cameraAt(position, forward, perspective));
        CHECK_FALSE(skyMotion(data, { 0.0f, 0.0f }).has_value());
        CHECK_FALSE(skyMotion(data, { -0.6f, 0.8f }).has_value());
    }

    TEST_CASE("an orthographic camera's sky has no motion")
    {
        const auto orthographic = math::orthographic(4.0f, 3.0f, 0.1f, 100.0f);
        const auto data = frameAfter(cameraAt(position, { 1.0f, 0.0f, 0.0f }, orthographic), cameraAt(position, forward, orthographic));
        CHECK(skyMotion(data, { -0.4f, 0.2f }) == math::Float2{ 0.0f, 0.0f });
    }
}

TEST_SUITE("render_passes::detail::toGpuTransform")
{
    using aegis::render_passes::detail::toGpuTransform;

    TEST_CASE("an identity matrix gives identity rows")
    {
        const auto transform = toGpuTransform(math::Float4x4::identity());
        for (int row = 0; row < 3; ++row)
        {
            for (int column = 0; column < 4; ++column)
                CHECK(transform.model[row, column] == (row == column ? 1.0f : 0.0f));
        }
        CHECK(equal(transform.normalRow0, 1.0f, 0.0f, 0.0f));
        CHECK(equal(transform.normalRow1, 0.0f, 1.0f, 0.0f));
        CHECK(equal(transform.normalRow2, 0.0f, 0.0f, 1.0f));
    }

    TEST_CASE("the model rows hold the translation in w, and the normal rows are the inverse transpose")
    {
        // Scale (2, 4, 8) after translation (10, 20, 30).
        const auto model = math::Float4x4::fromRows(
            math::Float4{ 2.0f, 0.0f, 0.0f, 10.0f },
            math::Float4{ 0.0f, 4.0f, 0.0f, 20.0f },
            math::Float4{ 0.0f, 0.0f, 8.0f, 30.0f },
            math::Float4{ 0.0f, 0.0f, 0.0f, 1.0f });

        const auto transform = toGpuTransform(model);
        CHECK(equal(transform.model.row(0), 2.0f, 0.0f, 0.0f, 10.0f));
        CHECK(equal(transform.model.row(1), 0.0f, 4.0f, 0.0f, 20.0f));
        CHECK(equal(transform.model.row(2), 0.0f, 0.0f, 8.0f, 30.0f));
        CHECK(equal(transform.normalRow0, 0.5f, 0.0f, 0.0f));
        CHECK(equal(transform.normalRow1, 0.0f, 0.25f, 0.0f));
        CHECK(equal(transform.normalRow2, 0.0f, 0.0f, 0.125f));
    }

    TEST_CASE("a shear shows which way the normal rows are stored")
    {
        // x' = x + 2y (a shear along x). The inverse is x = x' - 2y', so the inverse's column 1 is
        // (-2, 1, 0); as a row of the inverse transpose it is row 1.
        math::Float4x4 model = math::Float4x4::identity();
        model[0, 1] = 2.0f;
        const auto transform = toGpuTransform(model);
        CHECK(equal(transform.model.row(0), 1.0f, 2.0f, 0.0f, 0.0f));
        CHECK(equal(transform.normalRow0, 1.0f, 0.0f, 0.0f));
        CHECK(equal(transform.normalRow1, -2.0f, 1.0f, 0.0f));
        CHECK(equal(transform.normalRow2, 0.0f, 0.0f, 1.0f));
    }

    TEST_CASE("a plain transform is not flagged as mirrored")
    {
        // Rotated, scaled and moved, but with a positive determinant.
        const auto model = math::Float4x4::fromColumns(
            math::Float4{ 0.0f, 2.0f, 0.0f, 0.0f },
            math::Float4{ -3.0f, 0.0f, 0.0f, 0.0f },
            math::Float4{ 0.0f, 0.0f, 1.0f, 0.0f },
            math::Float4{ 5.0f, 6.0f, 7.0f, 1.0f });
        CHECK(toGpuTransform(math::Float4x4::identity()).flags == InstanceFlags::None);
        CHECK(toGpuTransform(model).flags == InstanceFlags::None);
    }

    TEST_CASE("a negative scale on one or three axes is flagged as mirrored")
    {
        math::Float4x4 oneAxis = math::Float4x4::identity();
        oneAxis[0, 0] = -1.0f;
        const auto threeAxes = math::Float4x4::fromRows(
            math::Float4{ -2.0f, 0.0f, 0.0f, 1.0f },
            math::Float4{ 0.0f, -1.0f, 0.0f, 2.0f },
            math::Float4{ 0.0f, 0.0f, -0.5f, 3.0f },
            math::Float4{ 0.0f, 0.0f, 0.0f, 1.0f });
        CHECK(toGpuTransform(oneAxis).flags == InstanceFlags::Mirrored);
        CHECK(toGpuTransform(threeAxes).flags == InstanceFlags::Mirrored);
    }

    TEST_CASE("a negative scale on two axes is a rotation, not a mirror")
    {
        math::Float4x4 model = math::Float4x4::identity();
        model[0, 0] = -1.0f;
        model[1, 1] = -1.0f;
        CHECK(toGpuTransform(model).flags == InstanceFlags::None);
    }
}

TEST_SUITE("render_passes::bloom")
{
    using aegis::render_passes::detail::bloomUpsampleShare;

    TEST_CASE("every bloom mip weighs the same in mip 0")
    {
        for (const std::uint32_t mipCount : { 1u, 2u, 6u })
        {
            CAPTURE(mipCount);
            // As BloomPass goes back up: the mip above keeps the rest of the share, everything gathered so far gets it.
            std::vector<float> weights(mipCount, 0.0f);
            weights.back() = 1.0f;
            for (auto mip = mipCount - 1; mip > 0; --mip)
            {
                const float share = bloomUpsampleShare(mipCount - mip);
                for (auto& weight : weights)
                    weight *= share;
                weights[mip - 1] += 1.0f - share;
            }
            for (const float weight : weights)
                CHECK(weight == doctest::Approx(1.0f / static_cast<float>(mipCount)));
        }
    }
}
