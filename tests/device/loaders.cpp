// The device checks' loaders by path: a model, a texture and an environment file read straight from disk, without an
// asset library or a store. They decode here and upload through what the runtime keeps (Loader::upload,
// Texture::create, render_passes::Ibl), so the runtime libraries need no decoder.
module aegis.test;

import std;
import aegis.assets;
import aegis.assets.importers;
import aegis.core;
import aegis.render_graph;
import aegis.render_passes;
import aegis.rhi;

namespace aegis::test
{
auto loadTextureFile(rhi::Device& device, const std::filesystem::path& path, bool srgb)
    -> std::expected<std::shared_ptr<assets::Texture>, assets::Error>
{
    auto image = assets::decodeImageFile(path, assets::PixelFormat::RGBA8);
    if (!image)
        return std::unexpected{ std::move(image.error()) };
    // The mips the import cache's textures have.
    auto texture = assets::textureFromImage(*image, { .srgb = srgb });
    if (!texture)
        return std::unexpected{ std::move(texture.error()) };
    return assets::Texture::create(device, *texture, path.filename().string());
}

auto loadModel(const assets::Loader::Desc& desc, const std::filesystem::path& path) -> std::expected<assets::Model, assets::Error>
{
    auto imported = assets::importModel(path);
    if (!imported)
        return std::unexpected{ std::move(imported.error()) };

    // An embedded image's texture with all its mips, from the pixels the import decoded; an external one is read from
    // the model's folder below.
    assets::PreparedModel prepared{ .model = std::move(*imported), .textures = {} };
    for (const auto& image : prepared.model.images)
    {
        if (!image.uri.empty())
        {
            prepared.textures.emplace_back();
            continue;
        }
        auto texture = assets::textureFromImage(image.data, { .srgb = assets::textureSrgb(image.settings, image.srgb) });
        if (!texture)
        {
            log::warn("The texture '{}' is left out ({})", image.name, assets::describe(texture.error()));
            prepared.textures.emplace_back();
            continue;
        }
        prepared.textures.emplace_back(std::move(*texture));
    }
    if (desc.externalTexture)
        return assets::Loader::upload(desc, std::move(prepared));

    auto withFiles = desc;
    withFiles.externalTexture = [&desc, directory = path.parent_path()](const assets::ModelImage& image) -> std::shared_ptr<assets::Texture> {
        const auto file = directory / std::filesystem::path{ std::u8string_view{ reinterpret_cast<const char8_t*>(image.uri.data()), image.uri.size() } };
        auto texture = loadTextureFile(desc.device, file, image.srgb);
        if (!texture)
        {
            log::warn("The texture '{}' is left out ({})", file.generic_string(), assets::describe(texture.error()));
            return nullptr;
        }
        return std::move(*texture);
    };
    return assets::Loader::upload(withFiles, std::move(prepared));
}

auto loadEnvironment(rhi::Device& device, render_passes::Ibl& ibl, const std::filesystem::path& hdr)
    -> std::expected<std::shared_ptr<assets::Environment>, std::string>
{
    // The equirectangular map as the asset library uploads an environment file: RGBA32F, mip 0 only, clamped.
    auto image = assets::decodeImageFile(hdr, assets::PixelFormat::RGBA32F);
    if (!image)
        return std::unexpected{ assets::describe(image.error()) };
    auto equirect = assets::textureFromImage(*image, { .mips = false });
    if (!equirect)
        return std::unexpected{ assets::describe(equirect.error()) };
    auto texture = assets::Texture::create(device, *equirect, hdr.filename().string(), { .addressMode = rhi::SamplerAddressMode::ClampToEdge });
    if (!texture)
        return std::unexpected{ assets::describe(texture.error()) };

    auto cube = ibl.cubeFromEquirectangular(**texture);
    if (!cube)
        return std::unexpected{ render_graph::describe(cube.error()) };
    auto environment = ibl.environmentFrom(std::move(*cube));
    if (!environment)
        return std::unexpected{ render_graph::describe(environment.error()) };
    return std::move(*environment);
}
}
