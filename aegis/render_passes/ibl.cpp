module;

#include <cassert>

module aegis.render_passes;
import std;
import aegis.assets;
import aegis.rhi;

namespace aegis::render_passes
{
namespace
{
// The maps are written by compute dispatches (computeStorage), then sampled by whatever shader reads them.
constexpr auto sampled = rhi::ResourceState::shaderRead(rhi::ShaderStage::All);

// An assets failure keeps its rhi cause.
auto fromAssets(const assets::Error& error, std::string_view context) -> std::unexpected<render_graph::Error>
{
    return std::unexpected{ render_graph::Error{ .code = render_graph::ErrorCode::InitializationFailed,
        .message = std::format("{}: {}", context, error.message),
        .rhi = error.rhi } };
}

auto groups(std::uint32_t size) -> std::uint32_t
{
    return groupCount(size, computeGroupSize);
}

// modules/lighting.slang reads the last mip of the prefiltered map as the roughest reflection.
static_assert(maxReflectionLod == static_cast<float>(Ibl::prefilteredMipLevels - 1));

auto cubeDesc(std::string_view name, std::uint32_t size, std::uint32_t mipLevels) -> assets::Texture::Desc
{
    return assets::Texture::Desc{
        .name = name,
        .type = rhi::ImageType::Cube,
        .extent = { size, size, 1 },
        .format = rhi::Format::RGBA16_SFLOAT,
        .mipLevels = mipLevels,
        .arrayLayers = 6,
        .sampler = { .addressMode = rhi::SamplerAddressMode::ClampToEdge },
        .usage = rhi::ImageUsage::Storage,
    };
}
}

PendingBake::PendingBake(std::shared_ptr<const assets::Texture> equirect, std::shared_ptr<assets::Environment> environment,
    render_graph::PendingSubmit submit) :
    m_equirect{ std::move(equirect) },
    m_environment{ std::move(environment) },
    m_submit{ std::move(submit) }
{
}

auto PendingBake::take() -> std::expected<std::shared_ptr<assets::Environment>, render_graph::Error>
{
    if (!m_environment)
        return render_graph::makeError(render_graph::ErrorCode::InitializationFailed, "EnvironmentBake: the environment was taken already");
    if (!m_submit.wait())
        return render_graph::makeError(render_graph::ErrorCode::SubmitFailed, "EnvironmentBake: failed to wait for completion");
    m_equirect.reset();
    return std::move(m_environment);
}

auto Ibl::create(rhi::Device& device) -> std::expected<Ibl, render_graph::Error>
{
    auto equirectToCube = createComputePipeline(device, "IblEquirectToCube", "ibl/equirect_to_cube.slang.spv");
    if (!equirectToCube)
        return std::unexpected{ equirectToCube.error() };
    auto irradiance = createComputePipeline(device, "IblIrradiance", "ibl/irradiance_convolution.slang.spv");
    if (!irradiance)
        return std::unexpected{ irradiance.error() };
    auto prefilter = createComputePipeline(device, "IblPrefilter", "ibl/prefilter_environment.slang.spv");
    if (!prefilter)
        return std::unexpected{ prefilter.error() };
    auto brdfLut = createComputePipeline(device, "IblBrdfLut", "ibl/brdf_lut.slang.spv");
    if (!brdfLut)
        return std::unexpected{ brdfLut.error() };

    return Ibl{ device, std::move(*equirectToCube), std::move(*irradiance), std::move(*prefilter), std::move(*brdfLut) };
}

Ibl::Ibl(rhi::Device& device, rhi::Pipeline equirectToCube, rhi::Pipeline irradiance, rhi::Pipeline prefilter,
    rhi::Pipeline brdfLut) :
    m_device{ &device },
    m_equirectToCube{ std::move(equirectToCube) },
    m_irradiance{ std::move(irradiance) },
    m_prefilter{ std::move(prefilter) },
    m_brdfLut{ std::move(brdfLut) }
{
}

auto Ibl::environmentFrom(std::shared_ptr<assets::Texture> cube) -> std::expected<std::shared_ptr<assets::Environment>, render_graph::Error>
{
    auto irradianceMap = irradiance(*cube);
    if (!irradianceMap)
        return std::unexpected{ irradianceMap.error() };
    auto prefilteredMap = prefiltered(*cube);
    if (!prefilteredMap)
        return std::unexpected{ prefilteredMap.error() };

    return std::make_shared<assets::Environment>(assets::Environment{
        .skybox = std::move(cube),
        .irradiance = std::move(*irradianceMap),
        .prefiltered = std::move(*prefilteredMap),
    });
}

auto Ibl::storageView(const assets::Texture& texture, std::uint32_t mipLevel) -> std::expected<rhi::ImageViewHandle, render_graph::Error>
{
    const auto& image = m_device->get(texture.image());
    auto view = m_device->createImageView(texture.image(),
        rhi::ImageView::Desc{
            .name = "IblStorageView",
            .type = image.arrayLayers() > 1 ? rhi::ImageViewType::Dim2DArray : rhi::ImageViewType::Dim2D,
            .range = { .baseMipLevel = mipLevel, .mipLevelCount = 1, .arrayLayerCount = image.arrayLayers() },
            .usage = rhi::ImageUsage::Storage,
        });
    if (!view)
        return render_graph::makeError(render_graph::ErrorCode::ResourceCreationFailed, "Failed to create IBL storage view", view.error());
    return *view;
}

auto Ibl::target(std::string_view name, std::uint32_t size, std::uint32_t mipLevels, std::uint32_t views)
    -> std::expected<Target, render_graph::Error>
{
    auto texture = assets::Texture::create(*m_device, cubeDesc(name, size, mipLevels));
    if (!texture)
        return fromAssets(texture.error(), std::format("Failed to create {}", name));
    Target created{ .texture = std::move(*texture) };
    for (std::uint32_t mip = 0; mip < views; ++mip)
    {
        auto view = storageView(*created.texture, mip);
        if (!view)
        {
            freeViews(created);
            return std::unexpected{ view.error() };
        }
        created.views.push_back(*view);
    }
    return created;
}

auto Ibl::freeViews(const Target& target) -> void
{
    for (const auto view : target.views)
        m_device->free(view);
}

auto Ibl::recordCube(const rhi::CommandBuffer& cmd, const assets::Texture& equirect, const Target& cube) const -> void
{
    const auto image = cube.texture->image();
    const auto size = m_device->get(image).extent().x;
    cmd.transitionImageLayout(image, rhi::ResourceState::unknown, computeStorage);
    cmd.bindPipeline(m_equirectToCube);
    cmd.pushConstants(EquirectToCubeConstants{ equirect.descriptor(), *m_device->get(cube.views[0]).storageDescriptor() });
    cmd.dispatch(groups(size), groups(size), 6);
    cmd.generateMipmaps(image, computeStorage);
    cmd.transitionImageLayout(image, rhi::ResourceState::copySrc, sampled);
}

auto Ibl::recordIrradiance(const rhi::CommandBuffer& cmd, const assets::Texture& cube, const Target& map) const -> void
{
    const auto image = map.texture->image();
    cmd.transitionImageLayout(image, rhi::ResourceState::unknown, computeStorage);
    cmd.bindPipeline(m_irradiance);
    cmd.pushConstants(IrradianceConstants{ cube.descriptor(), *m_device->get(map.views[0]).storageDescriptor() });
    cmd.dispatch(groups(irradianceSize), groups(irradianceSize), 6);
    cmd.transitionImageLayout(image, computeStorage, sampled);
}

auto Ibl::recordPrefiltered(const rhi::CommandBuffer& cmd, const assets::Texture& cube, const Target& map) const -> void
{
    const auto environmentSize = static_cast<float>(m_device->get(cube.image()).extent().x);
    const auto image = map.texture->image();
    cmd.transitionImageLayout(image, rhi::ResourceState::unknown, computeStorage);
    cmd.bindPipeline(m_prefilter);
    for (std::uint32_t mip = 0; mip < prefilteredMipLevels; ++mip)
    {
        cmd.pushConstants(PrefilterConstants{
            .environment = cube.descriptor(),
            .prefiltered = *m_device->get(map.views[mip]).storageDescriptor(),
            .roughness = static_cast<float>(mip) / static_cast<float>(prefilteredMipLevels - 1),
            .envResolution = environmentSize,
        });
        const auto size = std::max(prefilteredSize >> mip, 1u);
        cmd.dispatch(groups(size), groups(size), 6);
    }
    cmd.transitionImageLayout(image, computeStorage, sampled);
}

auto Ibl::bake(std::shared_ptr<const assets::Texture> equirect) -> std::expected<PendingBake, render_graph::Error>
{
    assert(equirect);
    // Four faces span the equirectangular image's width.
    const auto size = m_device->get(equirect->image()).extent().x / 4;
    auto cube = target("EnvironmentCube", size, rhi::Image::fullMipChain, 1);
    if (!cube)
        return std::unexpected{ cube.error() };
    auto irradianceMap = target("Irradiance", irradianceSize, 1, 1);
    if (!irradianceMap)
    {
        freeViews(*cube);
        return std::unexpected{ irradianceMap.error() };
    }
    auto prefilteredMap = target("Prefiltered", prefilteredSize, prefilteredMipLevels, prefilteredMipLevels);
    if (!prefilteredMap)
    {
        freeViews(*cube);
        freeViews(*irradianceMap);
        return std::unexpected{ prefilteredMap.error() };
    }

    auto submitted = render_graph::submitPending(*m_device, "EnvironmentBake", [&](const rhi::CommandBuffer& cmd) {
        recordCube(cmd, *equirect, *cube);
        recordIrradiance(cmd, *cube->texture, *irradianceMap);
        recordPrefiltered(cmd, *cube->texture, *prefilteredMap);
    });
    // Freed now, released once the GPU is past the submit
    freeViews(*cube);
    freeViews(*irradianceMap);
    freeViews(*prefilteredMap);
    if (!submitted)
        return std::unexpected{ submitted.error() };

    auto environment = std::make_shared<assets::Environment>(assets::Environment{
        .skybox = std::move(cube->texture),
        .irradiance = std::move(irradianceMap->texture),
        .prefiltered = std::move(prefilteredMap->texture),
    });
    return PendingBake{ std::move(equirect), std::move(environment), std::move(*submitted) };
}

auto Ibl::cubeFromEquirectangular(const assets::Texture& equirect) -> std::expected<std::shared_ptr<assets::Texture>, render_graph::Error>
{
    // Four faces span the equirectangular image's width.
    const auto size = m_device->get(equirect.image()).extent().x / 4;
    auto cube = target("EnvironmentCube", size, rhi::Image::fullMipChain, 1);
    if (!cube)
        return std::unexpected{ cube.error() };
    auto submitted = render_graph::submitImmediate(*m_device, "EquirectangularToCube", [&](const rhi::CommandBuffer& cmd) {
        recordCube(cmd, equirect, *cube);
    });
    freeViews(*cube);
    if (!submitted)
        return std::unexpected{ submitted.error() };
    return std::move(cube->texture);
}

auto Ibl::irradiance(const assets::Texture& cube) -> std::expected<std::shared_ptr<assets::Texture>, render_graph::Error>
{
    auto map = target("Irradiance", irradianceSize, 1, 1);
    if (!map)
        return std::unexpected{ map.error() };
    auto submitted = render_graph::submitImmediate(*m_device, "IrradianceConvolution", [&](const rhi::CommandBuffer& cmd) {
        recordIrradiance(cmd, cube, *map);
    });
    freeViews(*map);
    if (!submitted)
        return std::unexpected{ submitted.error() };
    return std::move(map->texture);
}

auto Ibl::prefiltered(const assets::Texture& cube) -> std::expected<std::shared_ptr<assets::Texture>, render_graph::Error>
{
    auto map = target("Prefiltered", prefilteredSize, prefilteredMipLevels, prefilteredMipLevels);
    if (!map)
        return std::unexpected{ map.error() };
    auto submitted = render_graph::submitImmediate(*m_device, "PrefilterEnvironment", [&](const rhi::CommandBuffer& cmd) {
        recordPrefiltered(cmd, cube, *map);
    });
    freeViews(*map);
    if (!submitted)
        return std::unexpected{ submitted.error() };
    return std::move(map->texture);
}

auto Ibl::brdfLut() -> std::expected<std::shared_ptr<assets::Texture>, render_graph::Error>
{
    auto lut = assets::Texture::create(*m_device,
        assets::Texture::Desc{
            .name = "BrdfLut",
            .extent = { brdfLutSize, brdfLutSize, 1 },
            .format = rhi::Format::RGBA16_SFLOAT,
            .mipLevels = 1,
            .sampler = { .addressMode = rhi::SamplerAddressMode::ClampToEdge },
            .usage = rhi::ImageUsage::Storage,
        });
    if (!lut)
        return fromAssets(lut.error(), "Failed to create BRDF LUT");
    auto view = storageView(**lut, 0);
    if (!view)
        return std::unexpected{ view.error() };

    const BrdfLutConstants constants{ *m_device->get(*view).storageDescriptor() };
    const auto image = (*lut)->image();
    auto submitted = render_graph::submitImmediate(*m_device, "BrdfLut", [&](const rhi::CommandBuffer& cmd) {
        cmd.transitionImageLayout(image, rhi::ResourceState::unknown, computeStorage);
        cmd.bindPipeline(m_brdfLut);
        cmd.pushConstants(constants);
        cmd.dispatch(groups(brdfLutSize), groups(brdfLutSize), 1);
        cmd.transitionImageLayout(image, computeStorage, sampled);
    });
    m_device->free(*view);
    if (!submitted)
        return std::unexpected{ submitted.error() };
    return std::move(*lut);
}
}
