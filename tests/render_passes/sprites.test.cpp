#include <doctest/doctest.h>

import std;
import aegis.math;
import aegis.render_passes;
import aegis.rhi;

namespace math = aegis::math;

namespace
{
using namespace aegis::render_passes;
using Sprite = FrameScene::Sprite;

auto cameraAt(const math::Float3& position, const math::Float3& forward, const math::Float3& up = math::world::up<float>) -> FrameScene::Camera
{
    return {
        .view = math::viewMatrix(position, forward, up),
        .projection = math::perspective(math::radians(60.0f), 1.0f, 0.1f, 100.0f),
        .position = position,
    };
}

auto checkNear(const math::Float3& actual, const math::Float3& expected) -> void
{
    CAPTURE(actual.x);
    CAPTURE(actual.y);
    CAPTURE(actual.z);
    CHECK(math::length(actual - expected) < 1e-5f);
}

// The x positions of 'sprites', which tell them apart
auto xs(std::span<const SpriteData> sprites) -> std::vector<float>
{
    std::vector<float> result;
    for (const auto& sprite : sprites)
        result.push_back(sprite.position.x);
    return result;
}
}

TEST_SUITE("render_passes::detail::spriteCorners")
{
    using detail::spriteCorners;

    TEST_CASE("a camera-facing sprite lies in the view's plane, upright on screen")
    {
        const Sprite sprite{ .position = { 1.0f, 5.0f, 2.0f }, .size = { 2.0f, 4.0f } };

        SUBCASE("seen by a level camera along +y")
        {
            const auto corners = spriteCorners(sprite, cameraAt({ 0.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }));
            checkNear(corners[0], { 0.0f, 5.0f, 0.0f });
            checkNear(corners[1], { 2.0f, 5.0f, 0.0f });
            checkNear(corners[2], { 0.0f, 5.0f, 4.0f });
            checkNear(corners[3], { 2.0f, 5.0f, 4.0f });
        }
        SUBCASE("seen from above, up on screen being +y")
        {
            const auto corners = spriteCorners(sprite, cameraAt({ 0.0f, 0.0f, 9.0f }, { 0.0f, 0.0f, -1.0f }, { 0.0f, 1.0f, 0.0f }));
            checkNear(corners[0], { 0.0f, 3.0f, 2.0f });
            checkNear(corners[1], { 2.0f, 3.0f, 2.0f });
            checkNear(corners[2], { 0.0f, 7.0f, 2.0f });
            checkNear(corners[3], { 2.0f, 7.0f, 2.0f });
        }
    }

    TEST_CASE("a sprite with an axis runs along it and turns its width towards the camera")
    {
        const Sprite sprite{ .position = { 0.0f, 5.0f, 0.0f }, .axis = { 1.0f, 0.0f, 0.0f }, .size = { 0.5f, 4.0f } };

        SUBCASE("seen from in front, its width is vertical")
        {
            const auto corners = spriteCorners(sprite, cameraAt({ 0.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }));
            // Its top, the axis, points right on screen, so its right points down
            checkNear(corners[0], { -2.0f, 5.0f, 0.25f });
            checkNear(corners[1], { -2.0f, 5.0f, -0.25f });
            checkNear(corners[2], { 2.0f, 5.0f, 0.25f });
            checkNear(corners[3], { 2.0f, 5.0f, -0.25f });
        }
        SUBCASE("seen from above, its width is level")
        {
            const auto corners = spriteCorners(sprite, cameraAt({ 0.0f, 5.0f, 9.0f }, { 0.0f, 0.0f, -1.0f }, { 0.0f, 1.0f, 0.0f }));
            checkNear(corners[0], { -2.0f, 5.25f, 0.0f });
            checkNear(corners[1], { -2.0f, 4.75f, 0.0f });
            checkNear(corners[2], { 2.0f, 5.25f, 0.0f });
            checkNear(corners[3], { 2.0f, 4.75f, 0.0f });
        }
    }

    TEST_CASE("a camera looking along a sprite's axis sees a quad of no area, without a NaN")
    {
        const Sprite sprite{ .position = { 0.0f, 5.0f, 0.0f }, .axis = { 0.0f, 1.0f, 0.0f }, .size = { 0.5f, 4.0f } };
        // On the axis, and at the sprite's center itself
        for (const float y : { 0.0f, 5.0f })
        {
            CAPTURE(y);
            const auto corners = spriteCorners(sprite, cameraAt({ 0.0f, y, 0.0f }, { 0.0f, 1.0f, 0.0f }));
            checkNear(corners[0], { 0.0f, 3.0f, 0.0f });
            checkNear(corners[1], { 0.0f, 3.0f, 0.0f });
            checkNear(corners[2], { 0.0f, 7.0f, 0.0f });
            checkNear(corners[3], { 0.0f, 7.0f, 0.0f });
        }
    }
}

TEST_SUITE("render_passes::detail::visibleSprites")
{
    using detail::visibleSprites;

    const auto camera = cameraAt({ 0.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f });

    TEST_CASE("orders the sprites back to front")
    {
        const std::array sprites{
            Sprite{ .position = { 0.1f, 5.0f, 0.0f } },
            Sprite{ .position = { 0.2f, 20.0f, 0.0f } },
            Sprite{ .position = { 0.3f, 10.0f, 0.0f } },
        };
        CHECK(xs(visibleSprites(sprites, camera)) == std::vector{ 0.2f, 0.3f, 0.1f });
    }

    TEST_CASE("leaves out what the view does not show, but not a sprite reaching into it")
    {
        const std::array sprites{
            Sprite{ .position = { 0.1f, -5.0f, 0.0f } },                          // Behind the camera
            Sprite{ .position = { 50.0f, 5.0f, 0.0f } },                          // Beside the view
            Sprite{ .position = { 3.5f, 5.0f, 0.0f }, .size = { 2.0f, 2.0f } },   // Its center outside, an edge inside
            Sprite{ .position = { 0.2f, 200.0f, 0.0f }, .size = { 1.0f, 1.0f } }, // Past the far plane
        };
        CHECK(xs(visibleSprites(sprites, camera)) == std::vector{ 3.5f });
    }

    TEST_CASE("leaves out sprites of no area or an alpha of 0, and clamps an alpha above 1")
    {
        const math::Float3 position{ 0.0f, 5.0f, 0.0f };
        const std::array sprites{
            Sprite{ .position = position, .size = { 0.0f, 1.0f } },
            Sprite{ .position = position, .size = { 1.0f, 0.0f } },
            Sprite{ .position = position, .color = { 1.0f, 1.0f, 1.0f, 0.0f } },
            Sprite{ .position = position, .color = { 6.0f, 2.0f, 0.5f, 3.0f } },
        };
        const auto visible = visibleSprites(sprites, camera);
        REQUIRE(visible.size() == 1);
        CHECK(visible[0].color == math::Float4{ 6.0f, 2.0f, 0.5f, 1.0f });
    }

    TEST_CASE("hands the shader each sprite's own look")
    {
        const aegis::rhi::TextureDescriptor texture{ .image = { 7 }, .sampler = { 3 } };
        const std::array sprites{
            Sprite{
                .position = { 0.0f, 9.0f, 0.0f },
                .axis = { 0.0f, 0.0f, 1.0f },
                .size = { 0.5f, 2.0f },
                .uvRect = { 0.25f, 0.5f, 0.25f, 0.5f },
                .texture = texture,
                .blend = SpriteBlend::Additive,
            },
            Sprite{ .position = { 0.0f, 5.0f, 0.0f } },
        };
        const auto visible = visibleSprites(sprites, camera);
        REQUIRE(visible.size() == 2);
        CHECK(visible[0].axis == math::Float3{ 0.0f, 0.0f, 1.0f });
        CHECK(visible[0].size == math::Float2{ 0.5f, 2.0f });
        CHECK(visible[0].uvRect == math::Float4{ 0.25f, 0.5f, 0.25f, 0.5f });
        CHECK(visible[0].textured == 1);
        CHECK(visible[0].texture.image.index == 7);
        CHECK(visible[0].texture.sampler.index == 3);
        CHECK(visible[0].blend == SpriteBlend::Additive);
        CHECK(visible[1].textured == 0);
        CHECK(visible[1].uvRect == math::Float4{ 0.0f, 0.0f, 1.0f, 1.0f });
        CHECK(visible[1].blend == SpriteBlend::Alpha);
    }
}
