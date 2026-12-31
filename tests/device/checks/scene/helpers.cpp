module aegis.test;

import std;
import aegis.assets;
import aegis.engine;
import aegis.math;
import aegis.rhi;
import aegis.world;

namespace aegis::test
{
auto subtree(world::Registry& registry, world::Entity root) -> std::vector<world::Entity>
{
    std::vector<world::Entity> entities{ root };
    for (std::size_t i = 0; i < entities.size(); ++i)
    {
        for (auto child = registry.get<Children>(entities[i]).first; child;
            child = registry.get<Siblings>(child).next)
            entities.push_back(child);
    }
    return entities;
}

auto instantiateLoaded(AssetLibrary& library, world::World& world, assets::AssetId model) -> std::expected<world::Entity, AssetLibraryError>
{
    (void)library.loadModel(model);
    return library.instantiateScene(world, model, {});
}

auto instantiateModel(AssetLibrary& library, world::World& world, std::string_view path) -> std::expected<world::Entity, std::string>
{
    const auto id = library.find(path);
    if (!id)
        return std::unexpected{ std::format("'{}' is not in the sample project", path) };
    auto holder = instantiateLoaded(library, world, *id);
    if (!holder)
        return std::unexpected{ describe(holder.error()) };
    return *holder;
}

auto addSpriteSettings(world::World& world) -> void
{
    const PostProcess settings{
        .exposure = 0.3f,
        .bloomIntensity = 2.0f,
        .bloomThreshold = 2.0f,
        .bloomSoftThreshold = 0.0f,
    };
    auto& registry = world.registry();
    if (const auto camera = world.mainCamera(); camera && !registry.has<PostProcess>(camera))
        registry.add<PostProcess>(camera, settings);
}

auto showUnlitColor(world::World& world) -> std::expected<void, std::string>
{
    const auto mainCamera = world.mainCamera();
    if (!mainCamera)
        return std::unexpected{ "the scene has no main camera" };
    auto& registry = world.registry();
    const PostProcess settings{ .toneMapping = ToneMapping::Reinhard, .exposure = 1.0f, .gamma = 2.2f, .bloomIntensity = 0.0f };
    if (registry.has<PostProcess>(mainCamera))
        registry.get<PostProcess>(mainCamera) = settings;
    else
        registry.add<PostProcess>(mainCamera, settings);
    return {};
}

auto unlitPixels(std::span<const std::byte> pixels) -> std::size_t
{
    std::size_t count{ 0 };
    for (std::size_t i = 0; i + 3 < pixels.size(); i += 4)
    {
        const auto red = std::to_integer<int>(pixels[i]);
        const auto green = std::to_integer<int>(pixels[i + 1]);
        const auto blue = std::to_integer<int>(pixels[i + 2]);
        if (red == 0 && green >= 184 && green <= 190 && blue >= 184 && blue <= 190)
            ++count;
    }
    return count;
}

auto verifyGlow(std::span<const std::byte> pixels, rhi::Extent2D extent, std::string_view what) -> std::expected<void, std::string>
{
    // As fractions of the frame's height: the square's top edge, 0.32 m above the main camera's axis and 1.6 m away,
    // seen with a vertical field of view of 60 degrees, and half the width of the strip above it.
    constexpr float edge{ 0.3268f };
    constexpr float halfWidth{ 0.04f };

    const auto height = static_cast<float>(extent.y);
    const auto left = extent.x / 2 - static_cast<std::uint32_t>(halfWidth * height);
    const auto right = extent.x / 2 + static_cast<std::uint32_t>(halfWidth * height);
    // The strip's mean red between two distances above the edge.
    const auto meanRed = [&](float from, float to) {
        const auto top = static_cast<std::uint32_t>((edge - to) * height);
        const auto bottom = static_cast<std::uint32_t>((edge - from) * height);
        std::size_t sum{ 0 };
        std::size_t count{ 0 };
        for (auto y = top; y < bottom; ++y)
        {
            for (auto x = left; x < right; ++x)
            {
                sum += std::to_integer<std::size_t>(pixels[(std::size_t{ y } * extent.x + x) * 4]);
                ++count;
            }
        }
        return count > 0 ? static_cast<float>(sum) / static_cast<float>(count) : 0.0f;
    };
    const float atEdge = meanRed(0.0015f, 0.0085f);
    const float further = meanRed(0.027f, 0.042f);
    constexpr float minimumFalloff{ 30.0f };
    if (atEdge - further < minimumFalloff)
        return std::unexpected{ std::format("the glow of the {} doesn't fall off: red is {:.0f} at its edge and {:.0f} further up", what, atEdge, further) };
    std::println("Glow verified: red falls from {:.0f} at the edge of the {} to {:.0f} further up", atEdge, what, further);
    return {};
}
}
