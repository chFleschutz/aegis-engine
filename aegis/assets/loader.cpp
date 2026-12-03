module aegis.assets;
import std;
import aegis.core;
import aegis.rhi;
import aegis.math;

namespace aegis::assets
{
namespace
{
// The pixels of an embedded image with all its mips: its texture entry in 'importCache', else made from the decoded
// pixels.
auto textureData(const ModelImage& image, bool srgb, const ImportCache* importCache) -> std::expected<TextureData, Error>
{
    if (!importCache)
        return textureFromImage(image.data, { .srgb = srgb });
    const auto* decoded = image.data.pixels.empty() ? nullptr : &image.data;
    auto loaded = importCache->loadTexture(image.encoded, { .name = image.name, .srgb = srgb }, decoded);
    if (!loaded)
        return std::unexpected{ std::move(loaded.error()) };
    return std::move(loaded->texture);
}

/// @brief The GPU objects of one PreparedModel: textures, meshes and materials, indexed like its data.
class ModelUpload
{
public:
    ModelUpload(const Loader::Desc& desc, const PreparedModel& prepared) :
        m_desc{ desc },
        m_prepared{ prepared },
        m_model{ prepared.model }
    {
    }

    auto run() -> std::expected<Model, Error>
    {
        // Meshes before textures, as the loader always did: queuing the texture uploads first made the
        // CPU-driven --mutate-scene run lose the device.
        if (auto result = uploadMeshes(); !result)
            return std::unexpected{ result.error() };
        if (auto result = uploadTextures(); !result)
            return std::unexpected{ result.error() };
        if (auto result = uploadMaterials(); !result)
            return std::unexpected{ result.error() };
        return assemble();
    }

private:
    auto uploadTextures() -> std::expected<void, Error>
    {
        m_textures.reserve(m_model.images.size());
        for (std::size_t i = 0; i < m_model.images.size(); ++i)
        {
            const auto& image = m_model.images[i];
            if (!image.uri.empty())
            {
                m_textures.push_back(m_desc.externalTexture ? m_desc.externalTexture(image) : nullptr);
                continue;
            }
            const auto* data = i < m_prepared.textures.size() && m_prepared.textures[i] ? &*m_prepared.textures[i] : nullptr;
            if (!data)
            {
                m_textures.push_back(nullptr); // Left out by prepare, which logged it
                continue;
            }
            auto texture = Texture::create(m_desc.device, *data, image.name, modelSamplerDesc(image.sampler));
            if (!texture)
                return std::unexpected{ texture.error() };
            m_textures.push_back(std::move(*texture));
        }
        return {};
    }

    auto uploadMeshes() -> std::expected<void, Error>
    {
        m_meshes.resize(m_model.meshes.size());
        for (std::size_t meshIndex = 0; meshIndex < m_model.meshes.size(); ++meshIndex)
        {
            const auto& mesh = m_model.meshes[meshIndex];
            const bool isRootMesh = m_model.rootMesh == meshIndex;
            for (std::size_t primitiveIndex = 0; primitiveIndex < mesh.primitives.size(); ++primitiveIndex)
            {
                const auto name = isRootMesh ? mesh.name : std::format("{}_{}", mesh.name, primitiveIndex);
                auto staticMesh = StaticMesh::create(m_desc.device, mesh.primitives[primitiveIndex].mesh, name);
                if (!staticMesh)
                    return std::unexpected{ staticMesh.error() };
                m_meshes[meshIndex].push_back(std::move(*staticMesh));
            }
        }
        return {};
    }

    auto uploadMaterials() -> std::expected<void, Error>
    {
        m_materials.reserve(m_model.materials.size());
        for (const auto& data : m_model.materials)
        {
            auto material = Material::create(m_desc.device, m_desc.defaults.pbrTemplate, m_desc.framesInFlight);
            if (!material)
                return std::unexpected{ material.error() };

            auto& instance = **material;
            struct Override
            {
                const char* name;
                MaterialValue value;
            };
            std::vector<Override> overrides{
                { pbr::albedo, math::Float3{ data.baseColor } },
                { pbr::alpha, data.baseColor.w },
                { pbr::alphaCutoff, data.alphaCutoff },
                { pbr::metallic, data.metallic },
                { pbr::roughness, data.roughness },
                { pbr::emissive, data.emissive },
            };
            const auto addTexture = [&](const char* parameter, const std::optional<std::uint32_t>& image) {
                if (image && m_textures[*image])
                    overrides.push_back(Override{ parameter, m_textures[*image] });
            };
            addTexture(pbr::albedoMap, data.baseColorImage);
            addTexture(pbr::metalRoughnessMap, data.metalRoughnessImage);
            addTexture(pbr::normalMap, data.normalImage);
            addTexture(pbr::ambientOcclusionMap, data.occlusionImage);
            addTexture(pbr::emissiveMap, data.emissiveImage);

            for (auto& [name, value] : overrides)
            {
                if (auto set = instance.setParameter(name, std::move(value)); !set)
                    return std::unexpected{ set.error() };
            }

            const auto modes = modelMaterialModes(data);
            instance.setAlphaMode(modes.alphaMode);
            instance.setCullMode(modes.cullMode);

            m_materials.emplace_back(std::move(*material));
        }
        return {};
    }

    auto materialFor(const ModelPrimitive& primitive) -> std::expected<std::shared_ptr<Material>, Error>
    {
        if (primitive.material)
            return m_materials[*primitive.material];
        // One default material per load, created when the first primitive needs it.
        if (!m_defaultMaterial)
        {
            auto material = m_desc.defaults.createPbrMaterial(m_desc.device, m_desc.framesInFlight);
            if (!material)
                return std::unexpected{ material.error() };
            m_defaultMaterial = std::move(*material);
        }
        return m_defaultMaterial;
    }

    auto assemble() -> std::expected<Model, Error>
    {
        Model model{
            .name = m_model.name,
            .rootRotation = m_model.rootRotation,
            .rootMesh = m_model.rootMesh,
            .nodes = m_model.nodes,
        };
        for (std::size_t i = 0; i < m_model.images.size(); ++i)
        {
            if (m_model.images[i].uri.empty())
                model.textures.push_back({ m_model.images[i].name, m_textures[i] });
        }
        for (std::size_t i = 0; i < m_model.materials.size(); ++i)
            model.materials.push_back({ m_model.materials[i].name, m_materials[i] });
        model.meshes.reserve(m_model.meshes.size());
        for (std::size_t meshIndex = 0; meshIndex < m_model.meshes.size(); ++meshIndex)
        {
            const auto& primitives = m_model.meshes[meshIndex].primitives;
            auto& mesh = model.meshes.emplace_back(ModelGpuMesh{ .name = m_model.meshes[meshIndex].name });
            for (std::size_t i = 0; i < primitives.size(); ++i)
            {
                auto material = materialFor(primitives[i]);
                if (!material)
                    return std::unexpected{ material.error() };
                mesh.primitives.push_back({ .mesh = AssetRef<StaticMesh>::ready({}, m_meshes[meshIndex][i]),
                    .material = AssetRef<Material>::ready({}, std::move(*material)) });
            }
        }
        return model;
    }

    const Loader::Desc& m_desc;
    const PreparedModel& m_prepared;
    const ModelData& m_model;                                       // m_prepared's
    std::vector<std::shared_ptr<Texture>> m_textures;               // Per ModelData image; null if left out
    std::vector<std::vector<std::shared_ptr<StaticMesh>>> m_meshes; // Per ModelData mesh, one per primitive
    std::vector<std::shared_ptr<Material>> m_materials;             // Per ModelData material
    std::shared_ptr<Material> m_defaultMaterial;                    // For primitives without one
};
}

auto modelMaterialModes(const ModelMaterial& material) noexcept -> ModelMaterialModes
{
    return {
        .alphaMode = material.alphaMode,
        .cullMode = material.doubleSided ? rhi::CullMode::None : rhi::CullMode::Back,
    };
}

auto modelSamplerDesc(const ModelSampler& sampler) noexcept -> rhi::Sampler::Desc
{
    const auto filter = [](TextureFilter f) { return f == TextureFilter::Nearest ? rhi::Filter::Nearest : rhi::Filter::Linear; };
    const auto addressMode = [&] {
        switch (sampler.wrapU)
        {
        case TextureWrap::MirroredRepeat:
            return rhi::SamplerAddressMode::MirroredRepeat;
        case TextureWrap::ClampToEdge:
            return rhi::SamplerAddressMode::ClampToEdge;
        case TextureWrap::Repeat:
            break;
        }
        return rhi::SamplerAddressMode::Repeat;
    }();

    rhi::Sampler::Desc desc{
        .magFilter = filter(sampler.magFilter),
        .minFilter = filter(sampler.minFilter),
        .addressMode = addressMode,
    };
    if (sampler.mipmapFilter)
        desc.mipmapMode = *sampler.mipmapFilter == TextureFilter::Nearest ? rhi::SamplerMipmapMode::Nearest : rhi::SamplerMipmapMode::Linear;
    else
        desc.maxLod = 0.0f;
    if (sampler.magFilter == TextureFilter::Nearest || sampler.minFilter == TextureFilter::Nearest)
        desc.maxAnisotropy = 1.0f;
    return desc;
}

auto Loader::load(const Desc& desc, const std::filesystem::path& path) -> std::expected<Model, Error>
{
    auto imported = importModel(path);
    if (!imported)
        return std::unexpected{ std::move(imported.error()) };
    auto model = prepare(std::move(*imported), nullptr);
    if (!model)
        return std::unexpected{ std::move(model.error()) };
    if (desc.externalTexture)
        return upload(desc, *model);

    auto withFiles = desc;
    withFiles.externalTexture = [&desc, directory = path.parent_path()](const ModelImage& image) -> std::shared_ptr<Texture> {
        const auto file = directory / std::filesystem::path{ std::u8string_view{ reinterpret_cast<const char8_t*>(image.uri.data()), image.uri.size() } };
        auto texture = Texture::loadFromFile(desc.device, file, image.srgb ? rhi::Format::RGBA8_SRGB : rhi::Format::RGBA8_UNORM);
        if (!texture)
        {
            log::warn("The texture '{}' is left out ({})", file.generic_string(), describe(texture.error()));
            return nullptr;
        }
        return std::move(*texture);
    };
    return upload(withFiles, *model);
}

auto Loader::prepare(ModelData model, const ImportCache* importCache) -> std::expected<PreparedModel, Error>
{
    PreparedModel prepared{ .model = std::move(model), .textures = {} };
    prepared.textures.reserve(prepared.model.images.size());
    for (const auto& image : prepared.model.images)
    {
        if (!image.uri.empty())
        {
            prepared.textures.emplace_back(); // An external image is a texture asset of its own
            continue;
        }
        // Color data is sRGB; normal, metal/roughness and occlusion data are linear, unless the image's settings say otherwise.
        auto data = textureData(image, textureSrgb(image.settings, image.srgb), importCache);
        if (!data)
        {
            log::warn("The texture '{}' is left out ({})", image.name, describe(data.error()));
            prepared.textures.emplace_back();
            continue;
        }
        prepared.textures.emplace_back(std::move(*data));
    }
    return prepared;
}

auto Loader::upload(const Desc& desc, const PreparedModel& model) -> std::expected<Model, Error>
{
    return ModelUpload{ desc, model }.run();
}
}
