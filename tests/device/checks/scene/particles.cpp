module aegis.test;

import std;
import aegis.assets;
import aegis.engine;
import aegis.math;
import aegis.particles;
import aegis.render_graph;
import aegis.world;

namespace aegis::test
{
namespace
{
// Two emitters, stepped and drawn as sprites. A run steps the world by a fixed time, so the last frame always holds the
// same particles.
class ParticlesCheck final : public SceneCheck
{
public:
    auto setUp(world::World& world, AssetLibrary& assets) -> std::expected<void, std::string> override
    {
        addSpriteSettings(world);
        return addParticleEmitters(world.registry(), assets);
    }

    auto beforeUpdate(FrameContext& context, std::uint32_t frame) -> std::expected<void, std::string> override
    {
        return isLastFrame(frame) ? verifyParticles(context.frameGraph) : std::expected<void, std::string>{};
    }

private:
    // Between the main camera (at Y -3, looking along +Y) and the helmet, two emitters pointing up. On the left
    // smoke, which grows and fades as it rises, each puff a quarter of a ring-shaped icon: a 2x2 flipbook; on the right
    // sparks, stretched along their flight, a burst and a stream that gravity turns around.
    static auto addParticleEmitters(world::Registry& registry, AssetLibrary& library) -> std::expected<void, std::string>
    {
        constexpr std::string_view texturePath{ "ui/goal_icon.png" };
        const auto texture = library.store().find(assets::AssetStore::projectRoot, texturePath);
        if (!texture)
            return std::unexpected{ std::format("no asset at {} in the project's content", texturePath) };

        const auto up = math::Quat::fromAxisAngle(math::world::right<float>, math::radians(90.0f));
        const auto add = [&](std::string_view name, const math::Float3& location, particles::ParticleEmitter emitter) {
            const auto entity = registry.create(std::string{ name }, location, up);
            registry.add<particles::ParticleEmitter>(entity, std::move(emitter));
            registry.markStaticDirty(entity); // Once the world has begun, a new static entity needs it for its global transform
        };
        add("Smoke", { -0.8f, -1.2f, -0.6f },
            {
                .rate = 24.0f,
                .lifetime = 0.9f,
                .lifetimeVariation = 0.1f,
                .speed = 1.2f,
                .speedVariation = 0.2f,
                .radius = 0.05f,
                .texture = library.load<assets::Texture>(*texture), // Ready at once, so the smoke starts in the first frame
                .startColor = { 0.02f, 0.02f, 0.02f, 1.0f },
                .endColor = { 0.1f, 0.1f, 0.1f, 0.0f },
                .startSize = 0.12f,
                .endSize = 0.6f,
                .flipbookColumns = 2,
                .flipbookRows = 2,
                .seed = 1,
            });
        add("Sparks", { 0.8f, -1.2f, -0.5f },
            {
                .rate = 60.0f,
                .burst = 40,
                .lifetime = 1.2f,
                .lifetimeVariation = 0.1f,
                .speed = 3.5f,
                .speedVariation = 0.3f,
                .coneAngle = math::radians(12.0f),
                .acceleration = { 0.0f, 0.0f, -7.0f },
                .blend = SpriteBlend::Additive,
                .startColor = { 1.0f, 0.6f, 0.15f, 1.0f },
                .endColor = { 1.0f, 0.1f, 0.02f, 0.5f },
                .intensity = 8.0f,
                .startSize = 0.015f,
                .endSize = 0.01f,
                .stretch = 0.03f,
                .seed = 2,
            });
        return {};
    }

    // The forward pass drew particles of both emitters in the frame before, the smoke's with its texture.
    static auto verifyParticles(const render_graph::FrameGraph& frameGraph) -> std::expected<void, std::string>
    {
        const auto drawn = drawnSprites(frameGraph);
        if (!drawn)
            return std::unexpected{ drawn.error() };
        const auto smoke = std::ranges::count_if(*drawn, [](const auto& sprite) { return sprite.textured != 0; });
        const auto sparks = std::ssize(*drawn) - smoke;
        if (smoke < 10 || sparks < 40)
            return std::unexpected{ std::format("{} smoke and {} spark sprites are drawn, not at least 10 and 40", smoke, sparks) };
        std::println("Particles verified: {} smoke and {} spark sprites drawn by the forward pass", smoke, sparks);
        return {};
    }
};

const RegisterSceneCheck<ParticlesCheck> registered{ {
    .name = "particles",
    .summary = "smoke that grows and fades as it rises, and a fountain of sparks whose burst is falling",
    .frames = 60,
    .reference = "scene-particles.png",
} };
}
}
