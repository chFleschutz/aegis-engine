module aegis.test;

import std;
import aegis.assets;
import aegis.math;
import aegis.paths;
import aegis.render_graph;
import aegis.render_passes;
import aegis.rhi;

namespace aegis::test
{
namespace
{
// The width of a face of verifyIblDirections' cube. Small: baking at the texels' corners shifts a map by half a texel,
// which a large face hides.
constexpr std::uint32_t directionCubeSize{ 16 };

// An equirectangular image whose color is its direction: 0.5 + 0.5 * the direction, as equirect_to_cube.slang maps it.
auto directionImage() -> assets::ImageData
{
    constexpr auto width = directionCubeSize * 4; // Four faces span it
    constexpr auto height = width / 2;
    std::vector<float> texels;
    texels.reserve(std::size_t{ width } * height * 4);
    for (std::uint32_t y = 0; y < height; ++y)
    {
        for (std::uint32_t x = 0; x < width; ++x)
        {
            const auto longitude = ((static_cast<float>(x) + 0.5f) / static_cast<float>(width) - 0.5f) * 2.0f * std::numbers::pi_v<float>;
            const auto latitude = (0.5f - (static_cast<float>(y) + 0.5f) / static_cast<float>(height)) * std::numbers::pi_v<float>;
            const math::Float3 direction{ std::cos(latitude) * std::cos(longitude), std::cos(latitude) * std::sin(longitude), std::sin(latitude) };
            texels.insert(texels.end(), { 0.5f + 0.5f * direction.x, 0.5f + 0.5f * direction.y, 0.5f + 0.5f * direction.z, 1.0f });
        }
    }
    const auto bytes = std::as_bytes(std::span{ texels });
    return { .width = width, .height = height, .format = assets::PixelFormat::RGBA32F, .pixels = { bytes.begin(), bytes.end() } };
}

// How far a face's average tangential component moves when each of its size x size texels holds the direction of its
// corner instead of its center, which averages to 0.
auto cornerShift(std::uint32_t size) -> float
{
    auto sum = 0.0f;
    for (std::uint32_t y = 0; y < size; ++y)
    {
        for (std::uint32_t x = 0; x < size; ++x)
        {
            const auto u = 2.0f * static_cast<float>(x) / static_cast<float>(size) - 1.0f;
            const auto v = 2.0f * static_cast<float>(y) / static_cast<float>(size) - 1.0f;
            sum += u / std::sqrt(1.0f + u * u + v * v);
        }
    }
    return std::abs(sum) / static_cast<float>(size * size);
}
}

// IBL on the GPU from a real HDR: shapes of every map, plus values with a known answer. The
// BRDF LUT at NdotV ~ 1, roughness 0 is (~1, ~0), and a surface seen edge-on keeps a reflection
// (its first column); a lit sky's irradiance is positive.
auto Harness::verifyIbl() -> std::expected<void, std::string>
{
    auto ibl = render_passes::Ibl::create(*m_device);
    if (!ibl)
        return std::unexpected{ std::format("IBL pipelines: {}", describe(ibl.error())) };
    auto environment = loadEnvironment(*m_device, *ibl, paths::projectContent(paths::project()) / "environments/KloppenheimSky.hdr");
    if (!environment)
        return std::unexpected{ std::format("IBL environment: {}", environment.error()) };
    auto brdfLut = ibl->brdfLut();
    if (!brdfLut)
        return std::unexpected{ std::format("IBL BRDF LUT: {}", describe(brdfLut.error())) };

    const auto check = [&](const auto& texture, std::uint32_t size, std::uint32_t mips, std::uint32_t layers,
                           std::string_view what) -> std::expected<void, std::string> {
        const auto& image = m_device->get(texture->image());
        if (image.extent().x != size || image.mipLevels() != mips || image.arrayLayers() != layers)
        {
            return std::unexpected{ std::format("{} is {}x{} with {} mips and {} layers", what, image.extent().x,
                image.extent().y, image.mipLevels(), image.arrayLayers()) };
        }
        return {};
    };
    using render_passes::Ibl;
    for (auto result : {
             check((*environment)->skybox, 512, 10, 6, "Environment cube"),
             check((*environment)->irradiance, Ibl::irradianceSize, 1, 6, "Irradiance map"),
             check((*environment)->prefiltered, Ibl::prefilteredSize, Ibl::prefilteredMipLevels, 6, "Prefiltered map"),
             check(*brdfLut, Ibl::brdfLutSize, 1, 1, "BRDF LUT"),
         })
    {
        if (!result)
            return result;
    }

    auto lut = readRgba16f((*brdfLut)->image(), Ibl::brdfLutSize, 1);
    if (!lut)
        return std::unexpected{ lut.error() };
    const auto lutTexel = [&](std::uint32_t x, std::uint32_t y, std::uint32_t c) {
        return (*lut)[(std::size_t{ y } * Ibl::brdfLutSize + x) * 4 + c];
    };
    const auto scale = lutTexel(Ibl::brdfLutSize - 1, 0, 0);
    const auto bias = lutTexel(Ibl::brdfLutSize - 1, 0, 1);
    if (scale < 0.9f || scale > 1.05f || bias > 0.05f)
        return std::unexpected{ std::format("BRDF LUT at NdotV~1, roughness 0 is ({}, {}), want ~(1, 0)", scale, bias) };

    if (const auto edgeOn = lutTexel(0, Ibl::brdfLutSize / 2, 0); !(edgeOn > 0.0f))
        return std::unexpected{ std::format("BRDF LUT at NdotV~0, roughness 0.5 scales F0 by {}, want more than 0", edgeOn) };

    auto irradiance = readRgba16f((*environment)->irradiance->image(), Ibl::irradianceSize, 6);
    if (!irradiance)
        return std::unexpected{ irradiance.error() };
    const auto center = (std::size_t{ Ibl::irradianceSize / 2 } * Ibl::irradianceSize + Ibl::irradianceSize / 2) * 4;
    const auto red = (*irradiance)[center];
    if (!(red > 0.0f && red < 1000.0f))
        return std::unexpected{ std::format("Irradiance at face 0's center is {}, want a positive radiance", red) };

    if (auto baked = verifyIblBake(*ibl, **environment); !baked)
        return baked;
    if (auto directions = verifyIblDirections(*ibl); !directions)
        return directions;

    std::println("IBL verified: environment cube, irradiance, prefiltered map and BRDF LUT from an HDR, and the same maps "
                 "from one bake (LUT ({:.3f}, {:.3f}), irradiance red {:.3f})",
        scale, bias, red);
    return {};
}

// Ibl::bake records the steps of cubeFromEquirectangular and environmentFrom into one submit that the CPU doesn't wait
// for: once done, its maps are those of the steps submitted one by one ('expected'), mip 0 of every face.
auto Harness::verifyIblBake(render_passes::Ibl& ibl, const assets::Environment& expected) -> std::expected<void, std::string>
{
    using render_passes::Ibl;
    auto equirect = loadEquirectangular(*m_device, paths::projectContent(paths::project()) / "environments/KloppenheimSky.hdr");
    if (!equirect)
        return std::unexpected{ std::format("IBL bake: {}", equirect.error()) };
    auto bake = ibl.bake(std::move(*equirect));
    if (!bake)
        return std::unexpected{ std::format("IBL bake: {}", describe(bake.error())) };
    if (!bake->wait() || !bake->done())
        return std::unexpected{ "IBL bake: the wait for it failed, or it is not done after it" };
    auto baked = bake->take();
    if (!baked)
        return std::unexpected{ std::format("IBL bake: {}", describe(baked.error())) };
    if (bake->take())
        return std::unexpected{ "IBL bake: a second take gave an environment" };

    const std::array maps{
        std::tuple{ (*baked)->skybox, expected.skybox, std::uint32_t{ 512 }, "environment cube" },
        std::tuple{ (*baked)->irradiance, expected.irradiance, Ibl::irradianceSize, "irradiance map" },
        std::tuple{ (*baked)->prefiltered, expected.prefiltered, Ibl::prefilteredSize, "prefiltered map" },
    };
    for (const auto& [texture, reference, size, what] : maps)
    {
        auto texels = readRgba16f(texture->image(), size, 6);
        if (!texels)
            return std::unexpected{ texels.error() };
        auto read = readRgba16f(reference->image(), size, 6);
        if (!read)
            return std::unexpected{ read.error() };
        // Exact: the same shaders on the same input. A NaN differs from itself, so a broken map fails too
        const auto mismatch = std::ranges::mismatch(*texels, *read);
        if (mismatch.in1 != texels->end())
        {
            return std::unexpected{ std::format("IBL bake: the baked {} differs from the one submitted step by step at float {} ({} vs {})",
                what, mismatch.in1 - texels->begin(), *mismatch.in1, *mismatch.in2) };
        }
    }
    return {};
}

// Each map holds in a texel the light around the direction of the texel's center: baked from an environment whose color
// is its direction, the two components along a face average to the middle value, 0.5. A map baked at the texels' corners
// is turned towards one corner of each face, which moves both averages.
auto Harness::verifyIblDirections(render_passes::Ibl& ibl) -> std::expected<void, std::string>
{
    using render_passes::Ibl;
    auto equirect = assets::Texture::create(*m_device, directionImage(),
        { .name = "Directions", .format = rhi::Format::RGBA32_SFLOAT, .mipLevels = 1, .sampler = { .addressMode = rhi::SamplerAddressMode::ClampToEdge } });
    if (!equirect)
        return std::unexpected{ std::format("IBL directions: {}", assets::describe(equirect.error())) };
    auto cube = ibl.cubeFromEquirectangular(**equirect);
    if (!cube)
        return std::unexpected{ std::format("IBL directions: {}", describe(cube.error())) };
    auto environment = ibl.environmentFrom(std::move(*cube));
    if (!environment)
        return std::unexpected{ std::format("IBL directions: {}", describe(environment.error())) };

    struct Map
    {
        std::string_view name;
        rhi::ImageHandle image;
        std::uint32_t mip;
        std::uint32_t size; // Of the mip
        float contrast;     // How much of the direction is left in its color: both lobes blur it by the same factor
    };
    constexpr auto roughest = Ibl::prefilteredMipLevels - 1;
    const std::array maps{
        Map{ "environment cube", (*environment)->skybox->image(), 0, directionCubeSize, 1.0f },
        Map{ "irradiance map", (*environment)->irradiance->image(), 0, Ibl::irradianceSize, 2.0f / 3.0f },
        Map{ "roughest prefiltered mip", (*environment)->prefiltered->image(), roughest, Ibl::prefilteredSize >> roughest, 2.0f / 3.0f },
    };
    for (const auto& map : maps)
    {
        auto texels = readRgba16f(map.image, map.size, 6, map.mip);
        if (!texels)
            return std::unexpected{ texels.error() };
        // Half of what baking at the corners would move the average by
        const auto tolerance = 0.5f * 0.5f * map.contrast * cornerShift(map.size);
        const auto texelsPerFace = std::size_t{ map.size } * map.size;
        for (std::size_t face = 0; face < 6; ++face)
        {
            for (std::size_t axis = 0; axis < 3; ++axis)
            {
                auto average = 0.0f;
                for (std::size_t texel = 0; texel < texelsPerFace; ++texel)
                    average += (*texels)[(face * texelsPerFace + texel) * 4 + axis] / static_cast<float>(texelsPerFace);

                // The faces are +x, -x, +y and so on. The component along a face's own axis shows that the map holds
                // the image at all. Written so that a NaN fails
                const auto offset = average - 0.5f;
                const auto outward = face % 2 == 0 ? offset : -offset;
                const auto right = axis == face / 2 ? outward > 0.1f : std::abs(offset) < tolerance;
                if (!right)
                {
                    return std::unexpected{ std::format("IBL directions: face {} of the {} averages to {} along {}, want {}", face,
                        map.name, average, "xyz"[axis], axis == face / 2 ? "its own side of 0.5" : std::format("0.5 within {}", tolerance)) };
                }
            }
        }
    }
    return {};
}

// Reads one mip of an RGBA16_SFLOAT image in ResourceState::shaderRead(ShaderStage::All) (all layers) as floats; 'size'
// is that mip's.
auto Harness::readRgba16f(rhi::ImageHandle image, std::uint32_t size, std::uint32_t layers, std::uint32_t mip)
    -> std::expected<std::vector<float>, std::string>
{
    const auto texels = std::size_t{ size } * size * layers;
    auto readback = m_device->createBuffer({
        .name = "IblReadback",
        .size = texels * 8,
        .usage = rhi::BufferUsage::TransferDst,
        .memory = rhi::MemoryUsage::CpuRead,
    });
    if (!readback)
        return std::unexpected{ "Failed to create IBL readback buffer" };
    const std::array regions{ rhi::BufferImageCopy{ .mipLevel = mip, .arrayLayerCount = layers, .extent = { size, size, 1 } } };
    auto copied = submitAndWait("IblReadback", [&](const auto& cmd) {
        cmd.transitionImageLayout(image, rhi::ResourceState::shaderRead(rhi::ShaderStage::All), rhi::ResourceState::copySrc);
        cmd.copyImageToBuffer(image, m_device->get(*readback), regions);
        cmd.transitionImageLayout(image, rhi::ResourceState::copySrc, rhi::ResourceState::shaderRead(rhi::ShaderStage::All));
    });
    if (!copied)
        return std::unexpected{ copied.error() };

    std::vector<std::uint16_t> halves(texels * 4);
    m_device->get(*readback).read(reinterpret_cast<std::byte*>(halves.data()), halves.size() * 2);
    m_device->free(*readback);

    std::vector<float> values(halves.size());
    std::ranges::transform(halves, values.begin(), halfToFloat);
    return values;
}

auto Harness::halfToFloat(std::uint16_t half) -> float
{
    const auto sign = (half >> 15) ? -1.0f : 1.0f;
    const auto exponent = (half >> 10) & 0x1F;
    const auto mantissa = half & 0x3FF;
    if (exponent == 0)
        return sign * std::ldexp(static_cast<float>(mantissa), -24);
    if (exponent == 31)
        return mantissa ? std::numeric_limits<float>::quiet_NaN() : sign * std::numeric_limits<float>::infinity();
    return sign * std::ldexp(static_cast<float>(mantissa | 0x400), exponent - 25);
}
}
