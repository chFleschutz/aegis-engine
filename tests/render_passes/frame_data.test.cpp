#include <doctest/doctest.h>

import std;
import aegis.math;
import aegis.render_passes;
import aegis.rhi;

namespace math = aegis::math;

namespace
{
using aegis::render_passes::FrameScene;
using aegis::render_passes::InstanceStore;
using aegis::render_passes::LightingUniforms;
using aegis::render_passes::noPointShadow;
using aegis::render_passes::pointShadowFaces;
using aegis::render_passes::pointShadowTile;
using aegis::render_passes::ViewPlan;

auto equal(const math::Float3& a, const math::Float3& b) -> bool
{
    return a.x == b.x && a.y == b.y && a.z == b.z;
}

auto equal(const math::Float4& a, const math::Float4& b) -> bool
{
    return a.x == b.x && a.y == b.y && a.z == b.z && a.w == b.w;
}

auto equal(const math::Float4x4& a, const math::Float4x4& b) -> bool
{
    for (int row = 0; row < 4; ++row)
    {
        for (int column = 0; column < 4; ++column)
        {
            if (a[row, column] != b[row, column])
                return false;
        }
    }
    return true;
}

// The lighting block of a view with a height fog at world Z 5
auto fogBlock(float density, float heightFalloff, float startDistance = 0.0f) -> LightingUniforms
{
    LightingUniforms lighting;
    lighting.fogDensity = density;
    lighting.fogHeight = 5.0f;
    lighting.fogHeightFalloff = heightFalloff;
    lighting.fogStartDistance = startDistance;
    return lighting;
}

// The share of a point's color the fog in front of it lets through, as fog::veil in modules/fog.slang computes it
auto fogTransmittance(float opticalDepth) -> float
{
    return std::exp(-opticalDepth);
}

// The fog's density summed in steps along the ray from 'camera' to 'point', from the fog's start distance on
auto summedFog(const LightingUniforms& lighting, const math::Float3& camera, const math::Float3& point) -> float
{
    constexpr int steps{ 10'000 };
    const double length = math::length(point - camera);
    const double step = (length - lighting.fogStartDistance) / steps;
    double sum = 0.0;
    for (int i = 0; i < steps; ++i)
    {
        const double distance = lighting.fogStartDistance + (i + 0.5) * step;
        const double z = camera.z + (point.z - camera.z) * distance / length;
        sum += lighting.fogDensity * std::exp(-lighting.fogHeightFalloff * (z - lighting.fogHeight)) * step;
    }
    return static_cast<float>(sum);
}
}

TEST_SUITE("render_passes::detail::makeCameraData")
{
    using aegis::render_passes::detail::makeCameraData;

    TEST_CASE("packs the matrices row-major and takes the camera position")
    {
        FrameScene::Camera camera{ .position = { 5.0f, 6.0f, 7.0f } };
        camera.view = math::Float4x4::fromRows(
            math::Float4{ 1.0f, 0.0f, 0.0f, 1.0f },
            math::Float4{ 0.0f, 1.0f, 0.0f, 2.0f },
            math::Float4{ 0.0f, 0.0f, 1.0f, 3.0f },
            math::Float4{ 0.0f, 0.0f, 0.0f, 1.0f });
        camera.projection[0, 0] = 2.0f;
        camera.projection[1, 1] = 3.0f;

        const auto data = makeCameraData(camera);
        CHECK(equal(data.position, math::Float3{ 5.0f, 6.0f, 7.0f }));
        CHECK(equal(data.view, camera.view));
        CHECK(equal(data.projection, camera.projection));
        CHECK(equal(data.viewProjection, camera.projection * camera.view));
        // Row-major: the translation sits in the last column of each row, i.e. in the w of the first three vectors.
        CHECK(data.view[0, 3] == 1.0f);
        CHECK(data.view[1, 3] == 2.0f);
        CHECK(data.view[2, 3] == 3.0f);
    }

    TEST_CASE("without jitter or history the jittered and previous matrices are this frame's")
    {
        FrameScene::Camera camera;
        camera.projection = math::perspective(math::radians(60.0f), 1.5f, 0.1f, 100.0f);
        camera.view = math::viewMatrix(math::Float3{ 1.0f, 2.0f, 3.0f }, math::Float3{ 0.0f, 1.0f, 0.0f });

        const auto data = makeCameraData(camera);
        CHECK(equal(data.jitteredProjection, data.projection));
        CHECK(equal(data.jitteredViewProjection, data.viewProjection));
        CHECK(equal(data.previousViewProjection, data.viewProjection));
        CHECK(data.jitter.x == 0.0f);
        CHECK(data.jitter.y == 0.0f);
    }

    TEST_CASE("the jitter moves only the jittered matrices and the previous view-projection carries over")
    {
        FrameScene::Camera camera;
        camera.projection = math::perspective(math::radians(60.0f), 1.5f, 0.1f, 100.0f);
        const auto previous = camera.projection * math::viewMatrix(math::Float3{ 4.0f, 5.0f, 6.0f }, math::Float3{ 1.0f, 0.0f, 0.0f });
        const math::Float2 jitter{ 0.01f, -0.02f };

        const auto data = makeCameraData(camera, jitter, previous);
        CHECK(equal(data.previousViewProjection, previous));
        CHECK(equal(data.projection, camera.projection));
        CHECK(equal(data.viewProjection, camera.projection * camera.view));
        CHECK(equal(data.frustum.planes[0], aegis::render_graph::Frustum::extractFrom(data.viewProjection).planes[0]));
        CHECK(equal(data.jitteredViewProjection, data.jitteredProjection * camera.view));
        CHECK(data.jitter.x == jitter.x);
        CHECK(data.jitter.y == jitter.y);
        CHECK_FALSE(equal(data.jitteredProjection, data.projection));
    }

    TEST_CASE("the inverse jittered projection unprojects a point up to 200 m away to within a millimeter, 500 m from the origin")
    {
        // modules/depth.slang's math: a point's normalized device coordinates and depth, as the geometry pass drew
        // them with the jittered matrix, back to view space, then through the view's rotation to the camera's
        // position. A half-float position there is off by up to 25 cm, and a depth of 0 near and 1 far puts the point
        // 200 m away off by about a centimeter (docs/adr/0022-depth-is-reversed.md).
        const auto unproject = [](const math::Float4x4& inverseProjection, const math::Float3& ndc) {
            const auto view = inverseProjection * math::Float4{ ndc, 1.0f };
            return math::Float3{ view } / view.w;
        };
        const math::Float3 location{ 300.0f, 400.0f, 2.0f }; // 500 m from the origin
        const auto forward = math::normalize(math::Float3{ 0.3f, 1.0f, -0.1f });
        FrameScene::Camera camera{ .position = location };
        camera.projection = math::perspective(math::radians(60.0f), 1.5f, 0.1f, 1000.0f);
        camera.view = math::viewMatrix(location, forward);
        const auto toWorld = [&](const math::Float3& view) {
            const auto rotation = math::Float3x3{ camera.view };
            return location + math::transpose(rotation) * view;
        };

        const auto data = makeCameraData(camera, math::Float2{ 0.0013f, -0.0021f });
        // The exact projection, in double, so only the unprojection's float error is measured: the float view-projection's
        // own rounding this far out (the geometry pass draws through it) is world-space rendering's, not this one's.
        const auto exactViewProjection = math::Matrix<double, 4, 4>{ data.jitteredProjection } * math::Matrix<double, 4, 4>{ camera.view };
        for (const float distance : { 2.0f, 8.0f, 20.0f, 50.0f, 200.0f })
        {
            const auto point = location + forward * distance + math::Float3{ 0.4f, -0.2f, 0.3f };
            const auto clip = exactViewProjection * math::Vector<double, 4>{ math::Vector<double, 3>{ point }, 1.0 };
            const auto back = toWorld(unproject(data.inverseJitteredProjection, math::Float3{ math::Vector<double, 3>{ clip } / clip.w }));
            CAPTURE(distance);
            CHECK(math::length(back - point) < 0.001f);
        }
        // The cleared depth (nothing drawn) unprojects to a finite point on the far plane, never NaN or infinity.
        const auto far = toWorld(unproject(data.inverseJitteredProjection, { 0.5f, -0.5f, math::farDepth }));
        CHECK(std::isfinite(far.x));
        CHECK(std::isfinite(far.y));
        CHECK(std::isfinite(far.z));
        CHECK(math::dot(far - location, forward) == doctest::Approx(1000.0f).epsilon(1e-3));
    }
}

TEST_SUITE("render_passes::detail::haltonJitter")
{
    using aegis::render_passes::jitterSequenceLength;
    using aegis::render_passes::detail::haltonJitter;

    TEST_CASE("starts at the Halton points of bases 2 and 3 after the first, centered on the pixel")
    {
        CHECK(haltonJitter(0).x == doctest::Approx(0.0f)); // 1/2 - 1/2
        CHECK(haltonJitter(0).y == doctest::Approx(1.0f / 3.0f - 0.5f));
        CHECK(haltonJitter(1).x == doctest::Approx(-0.25f)); // 1/4 - 1/2
        CHECK(haltonJitter(1).y == doctest::Approx(2.0f / 3.0f - 0.5f));
        CHECK(haltonJitter(2).x == doctest::Approx(0.25f)); // 3/4 - 1/2
        CHECK(haltonJitter(2).y == doctest::Approx(1.0f / 9.0f - 0.5f));
    }

    TEST_CASE("stays within half a pixel, differs every frame and repeats after the sequence length")
    {
        for (std::uint32_t frame = 0; frame < jitterSequenceLength; ++frame)
        {
            CAPTURE(frame);
            const auto jitter = haltonJitter(frame);
            CHECK(std::abs(jitter.x) <= 0.5f);
            CHECK(std::abs(jitter.y) <= 0.5f);
            const auto repeated = haltonJitter(frame + jitterSequenceLength);
            CHECK(repeated.x == jitter.x);
            CHECK(repeated.y == jitter.y);
            for (std::uint32_t other = 0; other < frame; ++other)
            {
                const auto earlier = haltonJitter(other);
                CHECK((earlier.x != jitter.x || earlier.y != jitter.y));
            }
        }
    }
}

TEST_SUITE("render_passes::detail::jitterProjection")
{
    using aegis::render_passes::detail::jitterOffset;
    using aegis::render_passes::detail::jitterProjection;

    TEST_CASE("a pixel offset is two over the extent in normalized device coordinates")
    {
        const auto offset = jitterOffset({ 0.5f, -0.25f }, { 200, 100 });
        CHECK(offset.x == doctest::Approx(0.005f));
        CHECK(offset.y == doctest::Approx(-0.005f));
        const auto none = jitterOffset({ 0.5f, 0.5f }, { 0, 0 });
        CHECK(none.x == 0.0f);
        CHECK(none.y == 0.0f);
    }

    TEST_CASE("moves every projected point by the offset after the divide, at any depth")
    {
        const math::Float2 offset{ 0.01f, -0.02f };
        for (const auto& projection : { math::perspective(math::radians(60.0f), 1.5f, 0.1f, 100.0f),
                 math::orthographic(10.0f, 5.0f, 0.1f, 100.0f) })
        {
            const auto jittered = jitterProjection(projection, offset);
            for (const auto& point : { math::Float4{ 0.0f, 0.0f, -1.0f, 1.0f }, math::Float4{ 3.0f, -2.0f, -50.0f, 1.0f } })
            {
                const auto clip = projection * point;
                const auto moved = jittered * point;
                CHECK(moved.w == doctest::Approx(clip.w));
                CHECK(moved.z == doctest::Approx(clip.z));
                CHECK(moved.x / moved.w == doctest::Approx(clip.x / clip.w + offset.x));
                CHECK(moved.y / moved.w == doctest::Approx(clip.y / clip.w + offset.y));
            }
        }
    }
}

TEST_SUITE("render_passes::detail::packLighting")
{
    using aegis::render_passes::LightingViewMode;
    using aegis::render_passes::detail::packLighting;

    TEST_CASE("an empty scene keeps the defaults and the given settings")
    {
        const auto uniforms = packLighting(FrameScene{ .instances = InstanceStore{} }, 0, 0, 16, 0.5f, LightingViewMode::Albedo);
        CHECK(uniforms.ambientOcclusionFactor == 0.5f);
        CHECK(uniforms.viewMode == LightingViewMode::Albedo);
        CHECK(uniforms.pointLightCount == 0);
        CHECK(uniforms.spotLightCount == 0);
        CHECK(equal(uniforms.cameraPosition, math::Float4{ 0.0f }));
        CHECK(equal(uniforms.ambientColor, math::Float4{ 0.0f }));
        CHECK(equal(uniforms.directionalColor, math::Float4{ 0.0f }));
        CHECK(equal(uniforms.directionalDirection, math::Float4{ 0.0f, 0.0f, 1.0f, 0.0f }));
    }

    TEST_CASE("packs camera, ambient and directional light")
    {
        const InstanceStore instances;
        const FrameScene scene{
            .instances = instances,
            .views = { { .name = "Main", .camera = FrameScene::Camera{ .position = { 1.0f, 2.0f, 3.0f } } } },
            .ambientLight = FrameScene::AmbientLight{ .color = { 0.1f, 0.2f, 0.3f }, .intensity = 0.5f },
            .directionalLight = FrameScene::DirectionalLight{
                .color = { 1.0f, 0.5f, 0.25f }, .intensity = 2.0f, .direction = { 0.0f, -1.0f, 0.0f } },
        };

        const auto uniforms = packLighting(scene, 0, 0, 16, 1.0f, LightingViewMode::SceneColor);
        CHECK(equal(uniforms.cameraPosition, math::Float4{ 1.0f, 2.0f, 3.0f, 1.0f }));
        CHECK(equal(uniforms.ambientColor, math::Float4{ 0.1f, 0.2f, 0.3f, 0.5f }));
        CHECK(equal(uniforms.directionalColor, math::Float4{ 1.0f, 0.5f, 0.25f, 2.0f }));
        CHECK(equal(uniforms.directionalDirection, math::Float4{ 0.0f, -1.0f, 0.0f, 0.0f }));
    }

    TEST_CASE("a scene without fog leaves the fog off")
    {
        const InstanceStore instances;
        const FrameScene scene{ .instances = instances, .views = { { .name = "Main", .camera = FrameScene::Camera{} } } };
        CHECK(packLighting(scene, 0, 0, 16, 1.0f, LightingViewMode::SceneColor).fogEnabled == 0);
    }

    TEST_CASE("packs the fog with the sky at the camera's far plane, and its sun only with a directional light")
    {
        const InstanceStore instances;
        FrameScene scene{
            .instances = instances,
            .views = {
                { .name = "Main", .camera = FrameScene::Camera{ .projection = math::perspective(math::radians(60.0f), 1.0f, 0.1f, 500.0f) } },
                { .name = "Empty" },
            },
            .directionalLight = FrameScene::DirectionalLight{},
            .fog = FrameScene::Fog{
                .color = { 0.1f, 0.2f, 0.3f },
                .density = 0.05f,
                .height = -2.0f,
                .heightFalloff = 0.5f,
                .startDistance = 10.0f,
                .maxOpacity = 0.75f,
                .sunColor = { 1.0f, 0.5f, 0.25f },
                .sunIntensity = 3.0f,
                .sunExponent = 16.0f,
            },
        };

        auto uniforms = packLighting(scene, 0, 0, 16, 1.0f, LightingViewMode::SceneColor);
        CHECK(uniforms.fogEnabled == 1);
        CHECK(equal(uniforms.fogColor, math::Float3{ 0.1f, 0.2f, 0.3f }));
        CHECK(uniforms.fogDensity == 0.05f);
        CHECK(uniforms.fogHeight == -2.0f);
        CHECK(uniforms.fogHeightFalloff == 0.5f);
        CHECK(uniforms.fogStartDistance == 10.0f);
        CHECK(uniforms.fogMaxOpacity == 0.75f);
        CHECK(equal(uniforms.fogSunColor, math::Float3{ 1.0f, 0.5f, 0.25f }));
        CHECK(uniforms.fogSunIntensity == 3.0f);
        CHECK(uniforms.fogSunExponent == 16.0f);
        CHECK(uniforms.fogSkyDistance == doctest::Approx(500.0f).epsilon(0.001));

        // A view without a camera sees no fog
        CHECK(packLighting(scene, 1, 0, 16, 1.0f, LightingViewMode::SceneColor).fogEnabled == 0);

        scene.directionalLight.reset();
        uniforms = packLighting(scene, 0, 0, 16, 1.0f, LightingViewMode::SceneColor);
        CHECK(uniforms.fogEnabled == 1);
        CHECK(uniforms.fogSunIntensity == 0.0f);
    }

    TEST_CASE("takes the camera of the view it lights")
    {
        const InstanceStore instances;
        const FrameScene scene{
            .instances = instances,
            .views = {
                { .name = "Main", .camera = FrameScene::Camera{ .position = { 1.0f, 2.0f, 3.0f } } },
                { .name = "Play", .camera = FrameScene::Camera{ .position = { 4.0f, 5.0f, 6.0f } } },
                { .name = "Empty" },
            },
        };

        CHECK(equal(packLighting(scene, 1, 0, 16, 1.0f, LightingViewMode::SceneColor).cameraPosition, math::Float4{ 4.0f, 5.0f, 6.0f, 1.0f }));
        CHECK(equal(packLighting(scene, 2, 0, 16, 1.0f, LightingViewMode::SceneColor).cameraPosition, math::Float4{ 0.0f }));
        CHECK(equal(packLighting(scene, 3, 0, 16, 1.0f, LightingViewMode::SceneColor).cameraPosition, math::Float4{ 0.0f }));
    }

    TEST_CASE("shadows the directional light by its cascades' maps")
    {
        const InstanceStore instances;
        const FrameScene::Camera camera{
            .view = aegis::math::viewMatrix(math::Float3{ 0.0f, 0.0f, 2.0f }, math::Float3{ 0.0f, 1.0f, 0.0f }),
            .projection = aegis::math::perspective(math::radians(60.0f), 1.0f, 0.1f, 1000.0f), // As aegis::CameraSystem builds it
            .position = { 0.0f, 0.0f, 2.0f },
        };
        FrameScene scene{
            .instances = instances,
            .views = ViewPlan::create({ .shadows = true }).sceneViews(),
            .directionalLight = FrameScene::DirectionalLight{ .direction = { 0.0f, 0.0f, 1.0f }, .shadowBias = 1.5f, .shadowCascades = 3 },
        };
        scene.views[0].camera = camera;
        aegis::render_passes::fitShadowViews(scene);
        const aegis::render_passes::detail::ShadowMapInput shadow{ .view = 1, .map = { { 7 }, { 3 } } };

        const auto uniforms = packLighting(scene, 0, 0, 16, 1.0f, LightingViewMode::SceneColor, shadow);
        REQUIRE(uniforms.shadowCascadeCount == 3);
        // One array texture, a layer per cascade.
        CHECK(uniforms.directionalShadowMap.image.index == 7);
        CHECK(uniforms.directionalShadowMap.sampler.index == 3);
        CHECK(uniforms.shadowBias == 1.5f);
        CHECK(uniforms.shadowCascadeBlend == aegis::render_passes::shadowCascadeBlend);
        // The axis the cascades split: the camera's forward.
        CHECK(equal(uniforms.cameraForward, math::Float4{ 0.0f, 1.0f, 0.0f, 0.0f }));
        const auto splits = aegis::render_passes::shadowCascadeSplits(*scene.directionalLight, camera.projection);
        for (std::uint32_t cascade = 0; cascade < 3; ++cascade)
        {
            CAPTURE(cascade);
            const auto& data = uniforms.shadowCascades[cascade];
            const auto& shadowCamera = *scene.views[1 + cascade].camera;
            CHECK(equal(data.viewProjection, shadowCamera.projection * shadowCamera.view));
            CHECK(data.splitFar == splits[cascade]);
            // The orthographic projection is 2 / projection[0, 0] meters across the map's texels.
            CHECK(data.texelSize == doctest::Approx(2.0f / (shadowCamera.projection[0, 0] * 2048.0f)));
        }
        // Each cascade is wider than the one before, so its texels are larger.
        CHECK(uniforms.shadowCascades[1].texelSize > uniforms.shadowCascades[0].texelSize);
        CHECK(uniforms.shadowCascades[2].texelSize > uniforms.shadowCascades[1].texelSize);
    }

    TEST_CASE("leaves the directional light unshadowed without shadow maps, a light or shadow cameras")
    {
        const InstanceStore instances;
        FrameScene scene{
            .instances = instances,
            .views = ViewPlan::create({ .shadows = true }).sceneViews(),
            .directionalLight = FrameScene::DirectionalLight{},
        };
        scene.views[0].camera = FrameScene::Camera{};
        aegis::render_passes::fitShadowViews(scene);
        const aegis::render_passes::detail::ShadowMapInput shadow{ .view = 1 };
        CHECK(packLighting(scene, 0, 0, 16, 1.0f, LightingViewMode::SceneColor).shadowCascadeCount == 0);

        auto unlit = scene;
        unlit.directionalLight.reset();
        CHECK(packLighting(unlit, 0, 0, 16, 1.0f, LightingViewMode::SceneColor, shadow).shadowCascadeCount == 0);

        auto noCamera = scene;
        noCamera.views[1].camera.reset();
        CHECK(packLighting(noCamera, 0, 0, 16, 1.0f, LightingViewMode::SceneColor, shadow).shadowCascadeCount == 0);

        // The cascades end at the first without a camera.
        auto twoCascades = scene;
        twoCascades.views[3].camera.reset();
        CHECK(packLighting(twoCascades, 0, 0, 16, 1.0f, LightingViewMode::SceneColor, shadow).shadowCascadeCount == 2);
    }

    TEST_CASE("shadows the spot lights through the atlas only when it is given")
    {
        const InstanceStore instances;
        FrameScene scene{ .instances = instances, .views = ViewPlan::create({ .shadows = true }).sceneViews() };
        scene.views[0].camera = FrameScene::Camera{};
        aegis::render_passes::fitShadowViews(scene);
        aegis::render_passes::detail::ShadowMapInput shadow{ .view = 1 };
        CHECK(packLighting(scene, 0, 0, 16, 1.0f, LightingViewMode::SceneColor, shadow).atlasShadows == 0);

        shadow.atlas = aegis::rhi::TextureDescriptor{ { 11 }, { 3 } };
        const auto uniforms = packLighting(scene, 0, 0, 16, 1.0f, LightingViewMode::SceneColor, shadow);
        CHECK(uniforms.atlasShadows == 1);
        CHECK(uniforms.shadowAtlas.image.index == 11);
        CHECK(uniforms.shadowAtlas.sampler.index == 3);
    }

    TEST_CASE("packs the scene environment's maps and the BRDF lookup table")
    {
        const InstanceStore instances;
        FrameScene scene{ .instances = instances };
        scene.environment.irradiance = aegis::rhi::TextureDescriptor{ { 4 }, { 1 } };
        scene.environment.prefiltered = aegis::rhi::TextureDescriptor{ { 5 }, { 2 } };
        const auto uniforms = packLighting(scene, 0, 0, 16, 1.0f, LightingViewMode::SceneColor, std::nullopt, { { 6 }, { 3 } });
        CHECK(uniforms.irradiance.image.index == 4);
        CHECK(uniforms.irradiance.sampler.index == 1);
        CHECK(uniforms.prefiltered.image.index == 5);
        CHECK(uniforms.prefiltered.sampler.index == 2);
        CHECK(uniforms.brdfLut.image.index == 6);
        CHECK(uniforms.brdfLut.sampler.index == 3);
    }

    TEST_CASE("a scene without an environment gets the black cube for its maps")
    {
        const InstanceStore instances;
        FrameScene scene{ .instances = instances };
        const aegis::rhi::TextureDescriptor blackCube{ { 7 }, { 8 } };
        const auto none = packLighting(scene, 0, 0, 16, 1.0f, LightingViewMode::SceneColor, std::nullopt, { { 6 }, { 3 } }, blackCube);
        CHECK(none.irradiance.image.index == 7);
        CHECK(none.irradiance.sampler.index == 8);
        CHECK(none.prefiltered.image.index == 7);
        CHECK(none.prefiltered.sampler.index == 8);
        CHECK(none.brdfLut.image.index == 6);

        scene.environment.irradiance = aegis::rhi::TextureDescriptor{ { 4 }, { 1 } };
        const auto half = packLighting(scene, 0, 0, 16, 1.0f, LightingViewMode::SceneColor, std::nullopt, {}, blackCube);
        CHECK(half.irradiance.image.index == 4);
        CHECK(half.prefiltered.image.index == 7);
    }

    TEST_CASE("points at the light buffer and counts the lights that fit, point lights first")
    {
        const InstanceStore instances;
        FrameScene scene{ .instances = instances };
        scene.pointLights.resize(3);
        scene.spotLights.resize(4);

        const auto all = packLighting(scene, 0, 0x1000, 16, 1.0f, LightingViewMode::SceneColor);
        CHECK(all.lights == 0x1000);
        CHECK(all.pointLightCount == 3);
        CHECK(all.spotLightCount == 4);

        const auto someSpots = packLighting(scene, 0, 0x1000, 5, 1.0f, LightingViewMode::SceneColor);
        CHECK(someSpots.pointLightCount == 3);
        CHECK(someSpots.spotLightCount == 2);

        const auto somePoints = packLighting(scene, 0, 0x1000, 2, 1.0f, LightingViewMode::SceneColor);
        CHECK(somePoints.pointLightCount == 2);
        CHECK(somePoints.spotLightCount == 0);
    }

    TEST_CASE("shades by cluster with the slices of the view's camera, given clusters, lights and a camera")
    {
        using aegis::render_passes::detail::LightClusterInput;
        const InstanceStore instances;
        const auto projection = math::perspective(math::radians(60.0f), 4.0f / 3.0f, 0.1f, 200.0f);
        FrameScene scene{
            .instances = instances,
            .views = { { .name = "Main", .camera = FrameScene::Camera{ .view = math::Float4x4::identity(), .projection = projection } } },
        };
        scene.pointLights.resize(2);
        const LightClusterInput clusters{ .clusters = 0x2000, .indices = 0x3000, .extent = { 800.0f, 600.0f } };

        const auto clustered = packLighting(scene, 0, 0x1000, 16, 1.0f, LightingViewMode::SceneColor, std::nullopt, {}, {}, clusters);
        CHECK(clustered.lightClusters == 0x2000);
        CHECK(clustered.lightIndices == 0x3000);
        CHECK(clustered.clusterExtent.x == 800.0f);
        CHECK(clustered.clusterExtent.y == 600.0f);
        CHECK(clustered.clusterNear == doctest::Approx(0.1f));
        CHECK(clustered.clusterFar == doctest::Approx(200.0f).epsilon(0.001));
        // The slices run along the camera's axis, -z for an identity view, also without a shadow.
        CHECK(equal(clustered.cameraForward, math::Float4{ 0.0f, 0.0f, -1.0f, 0.0f }));

        // Not given (the setting is off), no lights or no camera: a loop over every light.
        CHECK(packLighting(scene, 0, 0x1000, 16, 1.0f, LightingViewMode::SceneColor).lightClusters == 0);
        CHECK(packLighting(scene, 1, 0x1000, 16, 1.0f, LightingViewMode::SceneColor, std::nullopt, {}, {}, clusters).lightClusters == 0);
        CHECK(packLighting(scene, 0, 0x1000, 0, 1.0f, LightingViewMode::SceneColor, std::nullopt, {}, {}, clusters).lightClusters == 0);
        scene.pointLights.clear();
        CHECK(packLighting(scene, 0, 0x1000, 16, 1.0f, LightingViewMode::SceneColor, std::nullopt, {}, {}, clusters).lightClusters == 0);
    }

    TEST_CASE("the lights a view shades with are the point and spot lights that fit in the buffer")
    {
        using aegis::render_passes::detail::shadedLightCount;
        const InstanceStore instances;
        FrameScene scene{ .instances = instances };
        scene.pointLights.resize(3);
        scene.spotLights.resize(4);
        CHECK(shadedLightCount(scene, 16) == 7);
        CHECK(shadedLightCount(scene, 5) == 5);
        CHECK(shadedLightCount(scene, 0) == 0);
    }
}

TEST_SUITE("render_passes::detail::packLights")
{
    using aegis::render_passes::LightingViewMode;
    using aegis::render_passes::detail::coneAttenuation;
    using aegis::render_passes::detail::packLight;
    using aegis::render_passes::detail::packLighting;
    using aegis::render_passes::detail::packLights;

    TEST_CASE("packs the point lights, then the spot lights, each in the scene's order")
    {
        const InstanceStore instances;
        FrameScene scene{ .instances = instances };
        scene.spotLights.push_back({ .position = { 10.0f, 0.0f, 0.0f } });
        scene.pointLights.push_back({ .position = { 1.0f, 0.0f, 0.0f } });
        scene.pointLights.push_back({ .position = { 2.0f, 0.0f, 0.0f } });
        scene.spotLights.push_back({ .position = { 20.0f, 0.0f, 0.0f } });

        const auto lights = packLights(scene);
        REQUIRE(lights.size() == 4);
        CHECK(lights[0].position.x == 1.0f);
        CHECK(lights[1].position.x == 2.0f);
        CHECK(lights[2].position.x == 10.0f);
        CHECK(lights[3].position.x == 20.0f);
    }

    TEST_CASE("packs every light of a scene with more than the old fixed maximum of 128")
    {
        const InstanceStore instances;
        FrameScene scene{ .instances = instances };
        scene.pointLights.resize(1024);
        CHECK(packLights(scene).size() == 1024);
    }

    TEST_CASE("a point light keeps its values and a cone that lets everything through")
    {
        const FrameScene::PointLight light{
            .position = { 1.0f, 2.0f, 3.0f }, .color = { 0.5f, 0.25f, 1.0f }, .intensity = 7.0f, .range = 12.0f
        };

        const auto data = packLight(light);
        CHECK(equal(data.position, math::Float3{ 1.0f, 2.0f, 3.0f }));
        CHECK(equal(data.color, math::Float3{ 0.5f, 0.25f, 1.0f }));
        CHECK(data.intensity == 7.0f);
        CHECK(data.range == 12.0f);
        CHECK(data.coneScale == 0.0f);
        CHECK(data.coneOffset == 1.0f);
        for (const auto toSurface : { math::Float3{ 1.0f, 0.0f, 0.0f }, math::Float3{ 0.0f, -1.0f, 0.0f }, math::Float3{ 0.0f, 0.0f, 1.0f } })
            CHECK(coneAttenuation(data, toSurface) == 1.0f);
    }

    TEST_CASE("a spot light with a spot shadow view carries its matrix, its tile, its bias and its texel size")
    {
        const InstanceStore instances;
        FrameScene scene{
            .instances = instances,
            .views = ViewPlan::create({ .shadows = true }).sceneViews(),
        };
        scene.views[0].camera = FrameScene::Camera{};
        scene.spotLights = {
            { .position = { 0.0f, 0.0f, 3.0f }, .direction = { 0.0f, 0.0f, -1.0f }, .outerConeAngle = math::radians(45.0f), .castsShadows = true, .shadowBias = 2.0f },
            { .position = { 0.0f, 0.0f, 1.0f }, .direction = { 0.0f, 0.0f, -1.0f }, .castsShadows = true },
            { .position = { 0.0f, 0.0f, 2.0f }, .castsShadows = false },
        };
        scene.pointLights.resize(1);
        aegis::render_passes::fitShadowViews(scene);
        REQUIRE(scene.spotLights[0].shadowView.has_value());
        const auto lights = packLights(scene);
        REQUIRE(lights.size() == 4);

        // The light 3 m away is the second closest: the second tile, the second quarter of the atlas's top row.
        const auto& data = lights[1];
        const auto& camera = *scene.views[*scene.spotLights[0].shadowView].camera;
        CHECK(equal(data.shadowViewProjection, camera.projection * camera.view));
        CHECK(equal(data.shadowRegion, math::Float4{ 0.25f, 0.0f, 0.25f, 0.25f }));
        CHECK(data.shadowBias == 2.0f);
        // A 90 degree cone spans 2 m across the tile's 1024 texels one meter from the light.
        CHECK(data.shadowTexelSize == doctest::Approx(2.0f / 1024.0f));
        CHECK(equal(lights[2].shadowRegion, math::Float4{ 0.0f, 0.0f, 0.25f, 0.25f }));

        // The point light and the light that casts no shadow have no tile.
        CHECK(lights[0].shadowRegion.z == 0.0f);
        CHECK(lights[3].shadowRegion.z == 0.0f);

        // Nor does a light whose view lost its camera.
        auto noCamera = scene;
        noCamera.views[*scene.spotLights[0].shadowView].camera.reset();
        CHECK(packLights(noCamera)[1].shadowRegion.z == 0.0f);
    }

    TEST_CASE("a point light with point shadow views carries the index of its entry, which holds its faces")
    {
        const InstanceStore instances;
        FrameScene scene{
            .instances = instances,
            .views = ViewPlan::create({ .shadows = true }).sceneViews(),
        };
        scene.views[0].camera = FrameScene::Camera{};
        // Three casting lights, the closest two shadowed, and one that doesn't cast.
        scene.pointLights = {
            { .position = { 0.0f, 0.0f, 3.0f }, .castsShadows = true },
            { .position = { 0.0f, 0.0f, 1.0f }, .castsShadows = false },
            { .position = { 0.0f, 0.0f, 2.0f }, .castsShadows = true, .shadowBias = 2.0f },
            { .position = { 0.0f, 0.0f, 9.0f }, .castsShadows = true },
        };
        scene.spotLights.resize(1);
        aegis::render_passes::fitShadowViews(scene);
        const auto lights = packLights(scene);
        REQUIRE(lights.size() == 5);

        // Entries count the shadowed lights in the scene's order.
        CHECK(lights[0].pointShadow == 0u);
        CHECK(lights[1].pointShadow == noPointShadow);
        CHECK(lights[2].pointShadow == 1u);
        CHECK(lights[3].pointShadow == noPointShadow);
        CHECK(lights[4].pointShadow == noPointShadow); // The spot light
        for (const auto& light : lights)
            CHECK(light.shadowRegion.z == 0.0f);

        aegis::render_passes::detail::ShadowMapInput shadow{ .view = 1, .atlas = aegis::rhi::TextureDescriptor{ { 11 }, { 3 } } };
        const auto uniforms = packLighting(scene, 0, 0, 16, 1.0f, LightingViewMode::SceneColor, shadow);
        const auto& entry = uniforms.pointShadows[1];
        CHECK(entry.bias == 2.0f);
        // A 90 degree face spans 2 m across the tile's 1024 texels one meter from the light.
        CHECK(entry.texelSize == doctest::Approx(2.0f / 1024.0f));
        // The light 2 m away is the closest: the first point light's faces, the tiles after the spot shadow views'.
        for (std::uint32_t face = 0; face < pointShadowFaces; ++face)
        {
            CAPTURE(face);
            const auto& camera = *scene.views[*scene.pointLights[2].shadowView + face].camera;
            CHECK(equal(entry.faceViewProjections[face], camera.projection * camera.view));
            const auto tile = pointShadowTile(0, face);
            CHECK(equal(entry.faceRegions[face], math::Float4{ tile.x / 4096.0f, tile.y / 4096.0f, 0.25f, 0.25f }));
        }
        CHECK(uniforms.pointShadows[0].bias == 1.0f);

        // Without the atlas, the entries stay empty.
        shadow.atlas.reset();
        CHECK(packLighting(scene, 0, 0, 16, 1.0f, LightingViewMode::SceneColor, shadow).pointShadows[0].texelSize == 0.0f);

        // A light one of whose views lost its camera is unshadowed.
        auto noCamera = scene;
        noCamera.views[*scene.pointLights[2].shadowView + 3].camera.reset();
        const auto partial = packLights(noCamera);
        CHECK(partial[0].pointShadow == 0u);
        CHECK(partial[2].pointShadow == noPointShadow);
    }

    TEST_CASE("a spot light lights its inner cone fully, fades to its outer cone and lights nothing beyond")
    {
        const FrameScene::SpotLight light{
            .position = { 0.0f, 5.0f, 0.0f },
            .direction = { 0.0f, -1.0f, 0.0f },
            .range = 10.0f,
            .innerConeAngle = math::radians(20.0f),
            .outerConeAngle = math::radians(40.0f),
        };
        const auto data = packLight(light);
        CHECK(equal(data.direction, math::Float3{ 0.0f, -1.0f, 0.0f }));
        CHECK(data.range == 10.0f);

        // A direction at 'degrees' from the cone's axis.
        const auto at = [](float degrees) {
            const float angle = math::radians(degrees);
            return math::Float3{ std::sin(angle), -std::cos(angle), 0.0f };
        };
        CHECK(coneAttenuation(data, at(0.0f)) == doctest::Approx(1.0f));
        CHECK(coneAttenuation(data, at(19.0f)) == doctest::Approx(1.0f));
        const float between = coneAttenuation(data, at(30.0f));
        CHECK(between > 0.0f);
        CHECK(between < 1.0f);
        CHECK(coneAttenuation(data, at(41.0f)) == 0.0f);
        CHECK(coneAttenuation(data, at(90.0f)) == 0.0f);
        CHECK(coneAttenuation(data, at(180.0f)) == 0.0f);
    }

    TEST_CASE("a spot light whose outer cone is narrower than its inner one has a hard edge at the outer cone")
    {
        const FrameScene::SpotLight light{
            .direction = { 0.0f, 0.0f, 1.0f },
            .innerConeAngle = math::radians(30.0f),
            .outerConeAngle = math::radians(10.0f),
        };
        const auto data = packLight(light);
        CHECK(std::isfinite(data.coneScale));
        CHECK(coneAttenuation(data, { 0.0f, 0.0f, 1.0f }) == doctest::Approx(1.0f));
        const float angle = math::radians(20.0f);
        CHECK(coneAttenuation(data, { std::sin(angle), 0.0f, std::cos(angle) }) == 0.0f);
    }
}

TEST_SUITE("render_passes::detail::distanceAttenuation")
{
    using aegis::render_passes::detail::distanceAttenuation;

    TEST_CASE("falls off with the inverse square close to the light")
    {
        // Far inside the range the window is about 1.
        CHECK(distanceAttenuation(1.0f, 100.0f) == doctest::Approx(1.0f).epsilon(1e-4));
        CHECK(distanceAttenuation(2.0f, 100.0f) == doctest::Approx(0.25f).epsilon(1e-4));
    }

    TEST_CASE("reaches zero at the range and stays there")
    {
        CHECK(distanceAttenuation(20.0f, 20.0f) == 0.0f);
        CHECK(distanceAttenuation(25.0f, 20.0f) == 0.0f);
        CHECK(distanceAttenuation(19.0f, 20.0f) > 0.0f);
    }

    TEST_CASE("decreases with distance up to the range")
    {
        float previous = distanceAttenuation(0.5f, 20.0f);
        for (float distance = 1.0f; distance <= 20.0f; distance += 0.5f)
        {
            const float current = distanceAttenuation(distance, 20.0f);
            CHECK(current < previous);
            previous = current;
        }
    }

    TEST_CASE("windows the inverse square as glTF's KHR_lights_punctual does")
    {
        // At half the range: (1 - 0.5^4)^2 / 10^2.
        CHECK(distanceAttenuation(10.0f, 20.0f) == doctest::Approx((1.0f - 0.0625f) * (1.0f - 0.0625f) / 100.0f));
    }

    TEST_CASE("stays finite at the light and with a zero range")
    {
        CHECK(std::isfinite(distanceAttenuation(0.0f, 20.0f)));
        CHECK(distanceAttenuation(1.0f, 0.0f) == 0.0f);
    }
}

TEST_SUITE("render_passes::detail::normalDistribution")
{
    using aegis::render_passes::detail::minDirectRoughness;
    using aegis::render_passes::detail::normalDistribution;

    TEST_CASE("the highlight's peak never falls as the surface gets smoother")
    {
        float rougher = normalDistribution(1.0f, 1.0f);
        CHECK(rougher == doctest::Approx(1.0f / math::pi<float>));
        for (int step = 99; step >= 0; --step)
        {
            const float peak = normalDistribution(1.0f, static_cast<float>(step) / 100.0f);
            CHECK(peak >= rougher);
            rougher = peak;
        }
    }

    TEST_CASE("a mirror's highlight is finite, that of the smallest roughness direct light uses")
    {
        const float peak = normalDistribution(1.0f, 0.0f);
        CHECK(std::isfinite(peak));
        CHECK(peak == normalDistribution(1.0f, minDirectRoughness));
        CHECK(peak == doctest::Approx(5073.0f).epsilon(0.01));
    }

    TEST_CASE("a smoother surface's highlight is narrower")
    {
        // 5 degrees off the peak
        const float nDotH = std::cos(math::radians(5.0f));
        CHECK(normalDistribution(nDotH, 0.1f) < normalDistribution(nDotH, 0.3f));
    }
}

TEST_SUITE("render_passes::detail::fogOpticalDepth")
{
    using aegis::render_passes::detail::fogOpticalDepth;

    TEST_CASE("a ray inside the fog gathers the fog's density along it")
    {
        const math::Float3 below{ 1.0f, 2.0f, 3.0f };
        const math::Float3 above{ -20.0f, 30.0f, 12.0f };
        for (const float startDistance : { 0.0f, 10.0f })
        {
            const auto lighting = fogBlock(0.02f, 0.2f, startDistance);
            CHECK(fogOpticalDepth(lighting, below, above) == doctest::Approx(summedFog(lighting, below, above)).epsilon(1e-3));
            CHECK(fogOpticalDepth(lighting, above, below) == doctest::Approx(summedFog(lighting, above, below)).epsilon(1e-3));
        }
    }

    TEST_CASE("a level ray gathers the fog's density at its height over its length")
    {
        const auto lighting = fogBlock(0.02f, 0.2f, 10.0f);
        const float density = 0.02f * std::exp(-0.2f * (7.0f - 5.0f));
        const math::Float3 camera{ 0.0f, 0.0f, 7.0f };
        CHECK(fogOpticalDepth(lighting, camera, { 0.0f, 50.0f, 7.0f }) == doctest::Approx(density * 40.0f));
        // Not quite level: the general formula meets the level one.
        CHECK(fogOpticalDepth(lighting, camera, { 0.0f, 50.0f, 7.01f }) == doctest::Approx(density * 40.0f).epsilon(1e-2));
    }

    TEST_CASE("the fog stays opaque far below its height")
    {
        for (const float falloff : { 0.2f, 0.7f, 10.0f })
        {
            CAPTURE(falloff);
            const auto lighting = fogBlock(0.02f, falloff);
            // Below this the exponents are clamped.
            const float clampedZ = lighting.fogHeight - 80.0f / falloff;
            const math::Float3 camera{ 0.0f, 0.0f, clampedZ - 2.0f };
            // Both ends below it: a ray down, one up, and one to the sky at the far plane
            CHECK(fogTransmittance(fogOpticalDepth(lighting, camera, { 0.0f, 3.0f, clampedZ - 3.0f })) == 0.0f);
            CHECK(fogTransmittance(fogOpticalDepth(lighting, camera, { 0.0f, 3.0f, clampedZ - 1.0f })) == 0.0f);
            CHECK(fogTransmittance(fogOpticalDepth(lighting, camera, { 0.0f, 3.0f, clampedZ - 1000.0f })) == 0.0f);
            // A level ray, and one that leaves it upwards
            CHECK(fogTransmittance(fogOpticalDepth(lighting, camera, { 0.0f, 3.0f, clampedZ - 2.0f })) == 0.0f);
            CHECK(fogTransmittance(fogOpticalDepth(lighting, camera, { 0.0f, 3.0f, clampedZ + 1.0f })) == 0.0f);
        }
    }

    TEST_CASE("a depth past the largest float is opaque")
    {
        const float depth = fogOpticalDepth(fogBlock(10.0f, 10.0f), { 0.0f, 0.0f, -50.0f }, { 0.0f, 0.0f, -1050.0f });
        CHECK(std::isinf(depth));
        CHECK(fogTransmittance(depth) == 0.0f);
    }

    TEST_CASE("there is no fog far above its height")
    {
        // Both ends' exponents are clamped, 8 m above the fog's height and more.
        const auto lighting = fogBlock(0.02f, 10.0f);
        const math::Float3 camera{ 0.0f, 0.0f, 20.0f };
        CHECK(fogTransmittance(fogOpticalDepth(lighting, camera, { 0.0f, 100.0f, 25.0f })) == 1.0f);
        CHECK(fogTransmittance(fogOpticalDepth(lighting, camera, { 0.0f, 100.0f, 15.0f })) == 1.0f);
    }

    TEST_CASE("a density of 0 gives no fog at any height")
    {
        const auto lighting = fogBlock(0.0f, 10.0f);
        const math::Float3 inside{ 0.0f, 0.0f, 5.0f };
        const math::Float3 farBelow{ 0.0f, 0.0f, -50.0f };
        CHECK(fogOpticalDepth(lighting, inside, { 0.0f, 30.0f, 6.0f }) == 0.0f);
        CHECK(fogOpticalDepth(lighting, inside, farBelow) == 0.0f);
        CHECK(fogOpticalDepth(lighting, farBelow, { 0.0f, 30.0f, -60.0f }) == 0.0f);
    }
}

TEST_SUITE("render_passes::detail::makeSkyBoxViewProjection")
{
    using aegis::render_passes::detail::makeSkyBoxViewProjection;

    TEST_CASE("drops the view's translation and keeps its rotation")
    {
        FrameScene::Camera camera;
        // A quarter turn about +Y (columns: the rotated axes).
        const math::Float4 x{ 0.0f, 0.0f, -1.0f, 0.0f };
        const math::Float4 y{ 0.0f, 1.0f, 0.0f, 0.0f };
        const math::Float4 z{ 1.0f, 0.0f, 0.0f, 0.0f };
        const auto rotationOnly = math::Float4x4::fromColumns(x, y, z, math::Float4{ 0.0f, 0.0f, 0.0f, 1.0f });
        camera.view = math::Float4x4::fromColumns(x, y, z, math::Float4{ 10.0f, 20.0f, 30.0f, 1.0f });
        camera.projection[0, 0] = 2.0f;

        CHECK(equal(makeSkyBoxViewProjection(camera), camera.projection * rotationOnly));
    }
}

TEST_SUITE("render_passes::detail::makePointLightConstants")
{
    using aegis::render_passes::detail::makePointLightConstants;

    TEST_CASE("places the billboard at the light and sizes it by intensity and scale")
    {
        const FrameScene::PointLight light{
            .position = { 1.0f, 2.0f, 3.0f }, .color = { 0.5f, 0.25f, 1.0f }, .intensity = 100.0f, .scale = 2.0f
        };

        const auto constants = makePointLightConstants(light, 42, 7);
        CHECK(equal(constants.worldPosition, math::Float4{ 1.0f, 2.0f, 3.0f, 1.0f }));
        CHECK(equal(constants.color, math::Float4{ 0.5f, 0.25f, 1.0f, 1.0f }));
        CHECK(constants.radius == doctest::Approx(0.4f));
        CHECK(constants.camera == 42);
        CHECK(constants.lighting == 7);
    }
}

TEST_SUITE("render_passes::detail::historyWeight")
{
    using aegis::render_passes::TemporalAaPass;
    using aegis::render_passes::detail::historyWeight;

    TEST_CASE("an enabled pass keeps what the current frame's weight leaves to the history")
    {
        CHECK(historyWeight(false, false, {}) == doctest::Approx(0.9f));
        CHECK(historyWeight(false, false, { .currentWeight = 0.25f }) == doctest::Approx(0.75f));
    }

    TEST_CASE("fresh history, a camera cut or a disabled pass keep none")
    {
        CHECK(historyWeight(true, false, {}) == 0.0f);
        CHECK(historyWeight(false, true, {}) == 0.0f);
        CHECK(historyWeight(false, false, { .enabled = false }) == 0.0f);
        CHECK(historyWeight(true, true, { .enabled = false }) == 0.0f);
    }

    TEST_CASE("a current weight outside 0 to 1 is clamped")
    {
        CHECK(historyWeight(false, false, { .currentWeight = 1.5f }) == 0.0f);
        CHECK(historyWeight(false, false, { .currentWeight = -0.5f }) == 1.0f);
    }
}
