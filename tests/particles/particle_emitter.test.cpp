#include <doctest/doctest.h>

import std;
import aegis.assets.data;
import aegis.math;
import aegis.particles;
import aegis.reflect;
import aegis.serialize;
import aegis.world;

namespace math = aegis::math;

using aegis::particles::ParticleEmitter;
using aegis::reflect::TypeRegistry;
using aegis::world::Registry;

namespace
{
constexpr std::uint64_t emitterId = 0xc0ffee0000000007;

auto saveText(Registry& registry, const TypeRegistry& types) -> std::string
{
    auto scene = aegis::serialize::saveScene(registry, types, 0x9d41c7e0a25b6f18);
    REQUIRE(scene.has_value());
    return aegis::serialize::writeScene(*scene).value();
}

// The emitter of a world that was saved to a scene file with `emitter` and loaded from it
auto roundTrip(const ParticleEmitter& emitter) -> ParticleEmitter
{
    TypeRegistry types;
    REQUIRE(aegis::world::registerComponents(types).has_value());
    REQUIRE(aegis::particles::registerComponents(types).has_value());

    Registry original;
    original.add<ParticleEmitter>(original.createWithId(emitterId, "Sparks"), emitter);
    const std::string text = saveText(original, types);

    const auto scene = aegis::serialize::parseScene(text, types);
    REQUIRE(scene.has_value());
    Registry loaded;
    REQUIRE(aegis::serialize::instantiate(loaded, types, *scene).has_value());
    CHECK(saveText(loaded, types) == text);

    const auto entity = loaded.find(aegis::StableId{ emitterId });
    REQUIRE(loaded.has<ParticleEmitter>(entity));
    return loaded.get<ParticleEmitter>(entity);
}
}

TEST_SUITE("particles::ParticleEmitter")
{
    TEST_CASE("round-trips every field through a scene file")
    {
        const ParticleEmitter loaded = roundTrip({
            .rate = 25.0f,
            .burst = 12,
            .loop = false,
            .duration = 0.25f,
            .playOnBegin = false,
            .maxParticles = 64,
            .lifetime = 2.0f,
            .lifetimeVariation = 0.5f,
            .speed = 8.0f,
            .speedVariation = 0.25f,
            .coneAngle = 1.5f,
            .radius = 0.75f,
            .acceleration = { 0.5f, 0.0f, -9.5f },
            .drag = 0.125f,
            .texture = aegis::assets::AssetRef<aegis::assets::Texture>{ aegis::assets::AssetId{ 0x1a2b3c4d5e6f7081 } },
            .blend = aegis::SpriteBlend::Additive,
            .startColor = { 1.0f, 0.5f, 0.25f, 0.75f },
            .endColor = { 0.25f, 0.0f, 0.0f, 0.5f },
            .intensity = 6.0f,
            .startSize = 0.25f,
            .endSize = 0.5f,
            .stretch = 0.0625f,
            .flipbookColumns = 4,
            .flipbookRows = 2,
            .worldSpace = false,
            .destroyWhenDone = true,
            .seed = 0xdeadbeef,
        });
        CHECK(loaded.rate == 25.0f);
        CHECK(loaded.burst == 12);
        CHECK_FALSE(loaded.loop);
        CHECK(loaded.duration == 0.25f);
        CHECK_FALSE(loaded.playOnBegin);
        CHECK(loaded.maxParticles == 64);
        CHECK(loaded.lifetime == 2.0f);
        CHECK(loaded.lifetimeVariation == 0.5f);
        CHECK(loaded.speed == 8.0f);
        CHECK(loaded.speedVariation == 0.25f);
        CHECK(loaded.coneAngle == 1.5f);
        CHECK(loaded.radius == 0.75f);
        CHECK(loaded.acceleration == math::Float3{ 0.5f, 0.0f, -9.5f });
        CHECK(loaded.drag == 0.125f);
        CHECK(loaded.texture.id() == aegis::assets::AssetId{ 0x1a2b3c4d5e6f7081 });
        CHECK(loaded.blend == aegis::SpriteBlend::Additive);
        CHECK(loaded.startColor == math::Float4{ 1.0f, 0.5f, 0.25f, 0.75f });
        CHECK(loaded.endColor == math::Float4{ 0.25f, 0.0f, 0.0f, 0.5f });
        CHECK(loaded.intensity == 6.0f);
        CHECK(loaded.startSize == 0.25f);
        CHECK(loaded.endSize == 0.5f);
        CHECK(loaded.stretch == 0.0625f);
        CHECK(loaded.flipbookColumns == 4);
        CHECK(loaded.flipbookRows == 2);
        CHECK_FALSE(loaded.worldSpace);
        CHECK(loaded.destroyWhenDone);
        CHECK(loaded.seed == 0xdeadbeef);
    }
}
