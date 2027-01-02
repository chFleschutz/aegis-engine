module aegis.test;

import std;
import aegis.assets;
import aegis.engine;
import aegis.math;
import aegis.rhi;
import aegis.world;

namespace aegis::test
{
namespace
{
// Pairs of white cubes with one material in front of the camera, the upper one of each tinted once they have been drawn for
// some frames, so that the change reaches every frame's copy of the instances. From left to right a lit pair with a red
// color, a premultiplied one that covers nothing with a red emissive, which must not show, an unlit and a blended one with
// a red color, and a lit one with an emissive.
class TintCheck final : public SceneCheck
{
public:
    auto setUp(world::World& world, AssetLibrary& /*assets*/) -> std::expected<void, std::string> override
    {
        return showUnlitColor(world);
    }

    auto beforeUpdate(FrameContext& context, std::uint32_t frame) -> std::expected<void, std::string> override
    {
        if (frame == 1) // As the camera has its global transform then
            return addCubes(context);
        if (frame == tintedFrom)
        {
            for (const auto& pair : m_pairs)
                Entity{ context.world.registry(), pair.tintedCube }.add<Tint>(pair.tint);
        }
        if (isLastFrame(frame))
            return findCenters(context.world);
        return {};
    }

    auto verify(std::span<const std::byte> pixels, rhi::Extent2D extent) -> std::expected<void, std::string> override
    {
        for (const auto& pair : m_pairs)
        {
            const auto tinted = meanColor(pixels, extent, pair.tintedCenter);
            const auto plain = meanColor(pixels, extent, pair.plainCenter);
            const auto text = std::format("the tinted cube of the {} pair shows ({:.0f}, {:.0f}, {:.0f}), its neighbour ({:.0f}, {:.0f}, {:.0f})",
                pair.name, tinted.x, tinted.y, tinted.z, plain.x, plain.y, plain.z);
            if (pair.uncovered)
            {
                if ((tinted.x - tinted.z) - (plain.x - plain.z) > 15.0f)
                    return std::unexpected{ text };
                std::println("Tint verified: {}", text);
                continue;
            }
            const bool white = std::min({ plain.x, plain.y, plain.z }) > 0.7f * std::max({ plain.x, plain.y, plain.z }) && plain.x > 60.0f;
            const bool glows = pair.tint.emissive != math::Float3{ 0.0f };
            const bool right = glows ? std::min({ tinted.x - plain.x, tinted.y - plain.y, tinted.z - plain.z }) > 20.0f
                                     : tinted.x > 60.0f && tinted.x > 1.5f * std::max(tinted.y, tinted.z);
            if (!white || !right)
                return std::unexpected{ text };
            std::println("Tint verified: {}", text);
        }
        return {};
    }

private:
    static constexpr std::uint32_t tintedFrom{ 10 };

    struct Pair
    {
        std::string_view name;
        Tint tint;
        bool unlit{ false };
        bool blended{ false };
        bool dynamic{ false };
        bool uncovered{ false }; // Premultiplied, black and with an alpha of 0: the sky behind shows
        world::Entity tintedCube{};
        world::Entity plainCube{};
        math::Float2 tintedCenter{}; // In the last frame, from 0 to 1 from its top left
        math::Float2 plainCenter{};
    };

    auto addCubes(FrameContext& context) -> std::expected<void, std::string>
    {
        auto& registry = context.world.registry();
        const auto& camera = registry.get<GlobalTransform>(context.world.mainCamera());
        for (std::size_t i = 0; i < m_pairs.size(); ++i)
        {
            auto& pair = m_pairs[i];
            const auto created = pair.unlit ? context.assets.createMaterial(context.assets.templates().unlit) : context.assets.createMaterial();
            if (!created)
                return std::unexpected{ describe(created.error()) };
            const auto& material = *created;
            if (auto set = material->setParameter(pair.unlit ? "color" : "albedo", math::Float3{ pair.uncovered ? 0.0f : 1.0f }); !set)
                return std::unexpected{ assets::describe(set.error()) };
            if (pair.blended) // Nearly opaque, as the sky behind is bright
            {
                if (auto set = material->setParameter("alpha", 0.95f); !set)
                    return std::unexpected{ assets::describe(set.error()) };
                material->setAlphaMode(assets::AlphaMode::Blend);
            }

            if (pair.uncovered)
            {
                if (auto set = material->setParameter("alpha", 0.0f); !set)
                    return std::unexpected{ assets::describe(set.error()) };
                material->setAlphaMode(assets::AlphaMode::Premultiplied);
            }

            for (const bool tinted : { true, false })
            {
                const auto cube = instantiateLoaded(context.assets, context.world, assets::engine::cube);
                if (!cube)
                    return std::unexpected{ describe(cube.error()) };
                registry.get<Transform>(*cube) = {
                    .location = camera.location() + camera.forward() * 1.5f + camera.right() * (0.45f * static_cast<float>(i) - 0.9f) +
                                camera.up() * (tinted ? 0.35f : -0.35f),
                    .rotation = camera.rotation(),
                    .scale = math::Float3{ 0.2f },
                };
                for (const auto entity : subtree(registry, *cube))
                {
                    if (registry.has<MeshRenderer>(entity))
                        registry.get<MeshRenderer>(entity).material = material;
                    if (pair.dynamic && !registry.has<DynamicTag>(entity))
                        registry.add<DynamicTag>(entity);
                }
                (tinted ? pair.tintedCube : pair.plainCube) = *cube;
            }
        }
        return {};
    }

    auto findCenters(world::World& world) -> std::expected<void, std::string>
    {
        auto& registry = world.registry();
        const auto& camera = registry.get<CameraMatrices>(world.mainCamera());
        const auto onScreen = [&](world::Entity cube) {
            const auto clip = camera.projection * camera.view * math::Float4{ registry.get<GlobalTransform>(cube).location(), 1.0f };
            return math::Float2{ clip.x, clip.y } / clip.w * 0.5f + math::Float2{ 0.5f };
        };
        for (auto& pair : m_pairs)
        {
            pair.tintedCenter = onScreen(pair.tintedCube);
            pair.plainCenter = onScreen(pair.plainCube);
            for (const auto center : { pair.tintedCenter, pair.plainCenter })
            {
                if (std::min(center.x, center.y) < 0.05f || std::max(center.x, center.y) > 0.95f)
                    return std::unexpected{ std::format("a cube of the {} pair is not in the frame", pair.name) };
            }
        }
        return {};
    }

    // The mean of the pixels (RGBA8) around 'center', in the middle of a cube's front
    static auto meanColor(std::span<const std::byte> pixels, rhi::Extent2D extent, const math::Float2& center) -> math::Float3
    {
        constexpr std::uint32_t radius{ 4 };
        const auto centerX = static_cast<std::uint32_t>(center.x * static_cast<float>(extent.x));
        const auto centerY = static_cast<std::uint32_t>(center.y * static_cast<float>(extent.y));
        math::Float3 sum{ 0.0f };
        for (auto y = centerY - radius; y <= centerY + radius; ++y)
        {
            for (auto x = centerX - radius; x <= centerX + radius; ++x)
            {
                const auto texel = (std::size_t{ y } * extent.x + x) * 4;
                const auto channel = [&](std::size_t index) { return static_cast<float>(std::to_integer<int>(pixels[texel + index])); };
                sum += math::Float3{ channel(0), channel(1), channel(2) };
            }
        }
        constexpr auto side = static_cast<float>(2 * radius + 1);
        return sum / (side * side);
    }

    static constexpr math::Float3 red{ 1.0f, 0.0f, 0.0f };
    std::array<Pair, 5> m_pairs{ {
        { .name = "lit", .tint = { .color = red } },
        { .name = "premultiplied", .tint = { .emissive = math::Float3{ 4.0f, 0.0f, 0.0f } }, .uncovered = true },
        { .name = "unlit", .tint = { .color = red }, .unlit = true, .dynamic = true },
        { .name = "blended", .tint = { .color = red }, .blended = true },
        { .name = "emissive", .tint = { .emissive = math::Float3{ 4.0f } }, .dynamic = true },
    } };
};

const RegisterSceneCheck<TintCheck> registered{ {
    .name = "tint",
    .summary = "a Tint colors one of two cubes with the same material, lit, unlit and blended, and makes one glow, but not where a premultiplied one covers nothing",
} };
}
}
