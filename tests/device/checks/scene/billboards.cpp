module aegis.test;

import std;
import aegis.assets;
import aegis.engine;
import aegis.math;
import aegis.render_graph;
import aegis.rhi;
import aegis.world;

namespace aegis::test
{
namespace
{
// Three billboards in front of the helmet, one of each blend (#1095): the orange one blooms, with a glow that falls off from
// its edge (#1107).
class BillboardsCheck final : public SceneCheck
{
public:
    auto setUp(world::World& world, AssetLibrary& assets) -> std::expected<void, std::string> override
    {
        addSpriteSettings(world);
        return addBillboards(world.registry(), assets);
    }

    auto beforeUpdate(FrameContext& context, std::uint32_t frame) -> std::expected<void, std::string> override
    {
        return isLastFrame(frame) ? verifyBillboards(context.frameGraph) : std::expected<void, std::string>{};
    }

    auto verify(std::span<const std::byte> pixels, rhi::Extent2D extent) -> std::expected<void, std::string> override
    {
        return verifyGlow(pixels, extent, "orange square");
    }

private:
    // One billboard of each blend between the main camera (at Y -3, looking along +Y) and the helmet. On the
    // left a green icon, cut out by its texture's alpha; over the helmet's dark visor an orange square bright enough to
    // bloom; below them a blue beam, half covering, whose entity's forward axis runs from the lower left, near the camera,
    // to the right, up and away.
    static auto addBillboards(world::Registry& registry, AssetLibrary& library) -> std::expected<void, std::string>
    {
        constexpr std::string_view iconPath{ "ui/goal_icon.png" };
        const auto icon = library.store().find(assets::AssetStore::projectRoot, iconPath);
        if (!icon)
            return std::unexpected{ std::format("no asset at {} in the project's content", iconPath) };

        const auto add = [&](std::string_view name, const Transform& transform, Billboard billboard) {
            const auto entity = registry.create(std::string{ name }, transform.location, transform.rotation, transform.scale);
            registry.add<Billboard>(entity, std::move(billboard));
            registry.markStaticDirty(entity); // Once the world has begun, a new static entity needs it for its global transform
        };
        add("Icon", { .location = { -0.75f, -1.4f, 0.4f } },
            {
                .texture = library.load<assets::Texture>(*icon),
                .color = { 0.1f, 1.0f, 0.2f, 0.9f },
                .size = { 0.6f, 0.6f },
            });
        add("Glow", { .location = { 0.0f, -1.4f, 0.22f } },
            {
                .color = { 1.0f, 0.25f, 0.02f, 1.0f },
                .intensity = 6.0f,
                .size = { 0.2f, 0.2f },
                .blend = SpriteBlend::Additive,
            });
        const auto turned = math::Quat::fromAxisAngle(math::world::up<float>, math::radians(-65.0f)) *
                            math::Quat::fromAxisAngle(math::world::right<float>, math::radians(20.0f));
        add("Beam", { .location = { 0.0f, -1.5f, -0.45f }, .rotation = turned, .scale = { 1.0f, 1.5f, 1.0f } },
            {
                .color = { 0.05f, 0.3f, 1.0f, 0.5f },
                .size = { 0.06f, 1.0f },
                .facing = BillboardFacing::Axis,
                .blend = SpriteBlend::Premultiplied,
            });
        return {};
    }

    // The forward pass drew all three in the frame before, the icon with its texture.
    static auto verifyBillboards(const render_graph::FrameGraph& frameGraph) -> std::expected<void, std::string>
    {
        const auto drawn = drawnSprites(frameGraph);
        if (!drawn)
            return std::unexpected{ drawn.error() };
        const auto textured = std::ranges::count_if(*drawn, [](const auto& sprite) { return sprite.textured != 0; });
        if (drawn->size() != 3 || textured != 1)
            return std::unexpected{ std::format("{} sprites are drawn, {} of them textured, not 3 and 1", drawn->size(), textured) };
        std::println("Billboards verified: 3 sprites drawn by the forward pass, 1 textured");
        return {};
    }
};

const RegisterSceneCheck<BillboardsCheck> registered{ {
    .name = "billboards",
    .summary = "a textured icon, a glowing square and a beam, one billboard of each blend",
    .reference = "scene-billboards.png",
} };
}
}
