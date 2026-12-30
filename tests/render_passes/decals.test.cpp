#include <doctest/doctest.h>

import std;
import aegis.assets;
import aegis.math;
import aegis.render_passes;
import aegis.rhi;

namespace math = aegis::math;

namespace
{
using aegis::render_passes::FrameScene;
using aegis::render_passes::detail::decalFadeCosine;
using aegis::render_passes::detail::decalFadeWeight;
using aegis::render_passes::detail::decalPipelineKey;
using aegis::render_passes::detail::decalUv;
using aegis::render_passes::detail::visibleDecals;

auto decalAt(const math::Float4x4& model) -> FrameScene::Decal
{
    using namespace aegis::assets;
    return {
        .model = model,
        .inverseModel = math::affineInverse(model),
        .material = Material::create(std::make_shared<const MaterialTemplate>("pbr")),
    };
}

auto movedTo(math::Float3 location, math::Float3 scale = math::Float3{ 1.0f }) -> math::Float4x4
{
    return math::transformMatrix(location, math::Quat::identity(), scale);
}

auto isUv(const std::optional<math::Float2>& uv, float u, float v) -> bool
{
    return uv && uv->x == doctest::Approx(u).epsilon(1e-4) && uv->y == doctest::Approx(v).epsilon(1e-4);
}

// A unit vector 'angle' radians off facing against a projection along +Y
auto turned(float angle) -> math::Float3
{
    return { std::sin(angle), -std::cos(angle), 0.0f };
}

constexpr math::Float3 forward{ 0.0f, 1.0f, 0.0f };
}

TEST_SUITE("render_passes::detail::decalUv")
{
    TEST_CASE("the box's center reads the image's center, whatever the depth in the box")
    {
        const auto inverse = math::Float4x4::identity();
        CHECK(isUv(decalUv(inverse, { 0.0f, 0.0f, 0.0f }), 0.5f, 0.5f));
        CHECK(isUv(decalUv(inverse, { 0.0f, -0.49f, 0.0f }), 0.5f, 0.5f));
        CHECK(isUv(decalUv(inverse, { 0.0f, 0.49f, 0.0f }), 0.5f, 0.5f));
    }

    TEST_CASE("u runs along the right axis and the image's top is at the up axis")
    {
        const auto inverse = math::Float4x4::identity();
        CHECK(isUv(decalUv(inverse, { 0.25f, 0.0f, 0.0f }), 0.75f, 0.5f));
        CHECK(isUv(decalUv(inverse, { 0.0f, 0.0f, 0.25f }), 0.5f, 0.25f));
        CHECK(isUv(decalUv(inverse, { -0.5f, 0.0f, 0.5f }), 0.0f, 0.0f));
        CHECK(isUv(decalUv(inverse, { 0.5f, 0.0f, -0.5f }), 1.0f, 1.0f));
    }

    TEST_CASE("a point past the box on any axis is outside")
    {
        const auto inverse = math::Float4x4::identity();
        for (std::size_t axis = 0; axis < 3; ++axis)
        {
            CAPTURE(axis);
            for (const float side : { -0.51f, 0.51f })
            {
                math::Float3 point{ 0.0f };
                point[axis] = side;
                CHECK_FALSE(decalUv(inverse, point).has_value());
            }
        }
    }

    TEST_CASE("a moved and scaled box is sized in meters")
    {
        // 4 m wide, 0.5 m deep, 2 m high
        const auto inverse = math::affineInverse(movedTo({ 10.0f, 5.0f, 1.0f }, { 4.0f, 0.5f, 2.0f }));
        CHECK(isUv(decalUv(inverse, { 11.0f, 5.2f, 1.5f }), 0.75f, 0.25f));
        CHECK(isUv(decalUv(inverse, { 8.1f, 4.8f, 0.1f }), 0.025f, 0.95f));
        CHECK_FALSE(decalUv(inverse, { 12.1f, 5.0f, 1.0f }).has_value());
        CHECK_FALSE(decalUv(inverse, { 10.0f, 5.3f, 1.0f }).has_value());
        CHECK_FALSE(decalUv(inverse, { 10.0f, 5.0f, 2.1f }).has_value());
    }

    TEST_CASE("a turned box projects along its own forward axis")
    {
        // A quarter turn about up: right is +Y, forward is -X; half a meter deep
        const auto quarter = math::Quat::fromAxisAngle({ 0.0f, 0.0f, 1.0f }, std::numbers::pi_v<float> * 0.5f);
        const auto inverse = math::affineInverse(math::transformMatrix({ 3.0f, 0.0f, 0.0f }, quarter, { 2.0f, 0.5f, 1.0f }));
        CHECK(isUv(decalUv(inverse, { 3.0f, 0.5f, 0.25f }), 0.75f, 0.25f));
        CHECK(isUv(decalUv(inverse, { 3.2f, -0.9f, 0.0f }), 0.05f, 0.5f));
        CHECK_FALSE(decalUv(inverse, { 3.3f, 0.0f, 0.0f }).has_value());
        CHECK_FALSE(decalUv(inverse, { 3.0f, 1.1f, 0.0f }).has_value());
    }

    TEST_CASE("a mirrored box mirrors the image")
    {
        const auto inverse = math::affineInverse(movedTo({}, { -1.0f, 1.0f, 1.0f }));
        CHECK(isUv(decalUv(inverse, { 0.25f, 0.0f, 0.0f }), 0.25f, 0.5f));
    }
}

TEST_SUITE("render_passes::detail::decalFadeWeight")
{
    TEST_CASE("is whole on a surface facing the projection, gone at the fade angle and past it")
    {
        for (const float degrees : { 30.0f, 60.0f, 90.0f })
        {
            CAPTURE(degrees);
            const float fade = math::radians(degrees);
            const float cosine = decalFadeCosine(fade);
            CHECK(decalFadeWeight(turned(0.0f), forward, cosine) == doctest::Approx(1.0f));
            CHECK(decalFadeWeight(turned(fade), forward, cosine) == doctest::Approx(0.0f).epsilon(1e-5));
            CHECK(decalFadeWeight(turned(fade + 0.05f), forward, cosine) == 0.0f);
            CHECK(decalFadeWeight(turned(std::numbers::pi_v<float>), forward, cosine) == 0.0f); // Facing away
        }
    }

    TEST_CASE("falls steadily between, the same to either side")
    {
        const float cosine = decalFadeCosine(math::radians(60.0f));
        float last = 1.0f;
        for (int degrees = 5; degrees < 60; degrees += 5)
        {
            CAPTURE(degrees);
            const float angle = math::radians(static_cast<float>(degrees));
            const float weight = decalFadeWeight(turned(angle), forward, cosine);
            CHECK(weight < last);
            CHECK(weight > 0.0f);
            CHECK(weight == doctest::Approx(decalFadeWeight(turned(-angle), forward, cosine)));
            last = weight;
        }
    }

    TEST_CASE("an angle outside 1 to 180 degrees counts as the nearest one that is not")
    {
        CHECK(decalFadeCosine(0.0f) == decalFadeCosine(math::radians(1.0f)));
        CHECK(decalFadeCosine(-1.0f) == decalFadeCosine(math::radians(1.0f)));
        CHECK(decalFadeCosine(10.0f) == decalFadeCosine(math::radians(180.0f)));
        CHECK(decalFadeWeight(turned(0.0f), forward, decalFadeCosine(0.0f)) == doctest::Approx(1.0f));
    }
}

TEST_SUITE("render_passes::detail::decalPipelineKey")
{
    TEST_CASE("names the decal technique and the template, not the material's modes")
    {
        using namespace aegis::assets;
        using aegis::render_passes::Technique;
        using aegis::rhi::CullMode;
        auto decal = decalAt(movedTo({}));
        const auto key = decalPipelineKey(decal);
        CHECK(key.technique == Technique::Decal);
        CHECK(key.variant == MaterialVariant{ .materialTemplate = decal.material->materialTemplate() });
        CHECK(aegis::render_passes::techniqueShader(aegis::render_passes::DecalPass::shaderFile, key.variant) == "decal.pbr.spv");

        const auto masked = Material::create(decal.material->materialTemplate());
        masked->setAlphaMode(AlphaMode::Mask);
        masked->setCullMode(CullMode::None);
        decal.material = masked;
        CHECK(decalPipelineKey(decal) == key);
    }

    TEST_CASE("turns the front face of a mirrored box")
    {
        using aegis::rhi::FrontFace;
        CHECK(decalPipelineKey(decalAt(movedTo({}))).frontFace == FrontFace::CounterClockwise);
        CHECK(decalPipelineKey(decalAt(movedTo({}, { 1.0f, 1.0f, -2.0f }))).frontFace == FrontFace::Clockwise);
        CHECK(decalPipelineKey(decalAt(movedTo({}, { -1.0f, 1.0f, -2.0f }))).frontFace == FrontFace::CounterClockwise);
    }
}

TEST_SUITE("render_passes::detail::visibleDecals")
{
    TEST_CASE("keeps the decals in view with an opacity, in their order")
    {
        // The identity camera sees the box of x and y from -1 to 1 and z from 0 to 1
        const FrameScene::Camera camera;
        const math::Float3 inView{ 0.0f, 0.0f, 0.5f };
        std::vector decals{ decalAt(movedTo(inView)), decalAt(movedTo({ 5.0f, 0.0f, 0.5f })), decalAt(movedTo(inView)), decalAt(movedTo(inView)),
            decalAt(movedTo({ 5.0f, 0.0f, 0.5f }, { 20.0f, 1.0f, 1.0f })), decalAt(movedTo(inView)) };
        decals[2].opacity = 0.0f;
        decals[3].opacity = std::numeric_limits<float>::quiet_NaN();
        CHECK(visibleDecals(decals, camera) == std::vector<std::uint32_t>{ 0, 4, 5 });
    }

    TEST_CASE("without decals there are none")
    {
        CHECK(visibleDecals({}, FrameScene::Camera{}).empty());
    }
}
