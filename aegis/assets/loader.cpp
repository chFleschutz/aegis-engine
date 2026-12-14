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
}

ModelUpload::ModelUpload(const Loader::Desc& desc, PreparedModel model) :
    m_desc{ desc },
    m_prepared{ std::move(model) }
{
    const auto& data = m_prepared.model;
    for (std::size_t mesh = 0; mesh < data.meshes.size(); ++mesh)
    {
        for (std::size_t primitive = 0; primitive < data.meshes[mesh].primitives.size(); ++primitive)
            m_meshParts.push_back({ .mesh = mesh, .primitive = primitive });
    }
    m_meshes.resize(data.meshes.size());
    m_textures.reserve(data.images.size());
    m_materials.reserve(data.materials.size());
}

auto ModelUpload::done() const noexcept -> bool
{
    return m_failure.has_value() || m_next == partCount();
}

auto ModelUpload::nextPart() const -> std::string
{
    if (done())
        return {};
    const auto& images = m_prepared.model.images;
    if (m_next < images.size())
        return images[m_next].name;
    const auto part = m_next - images.size();
    if (part < m_meshParts.size())
        return meshName(m_meshParts[part]);
    return m_prepared.model.materials[part - m_meshParts.size()].name;
}

auto ModelUpload::step() -> void
{
    if (done())
        return;
    // Each part's CPU data goes once it is uploaded (staged), so a model spread over frames does not keep all of it
    const auto uploaded = [this] {
        auto& data = m_prepared.model;
        if (m_next < data.images.size())
        {
            auto result = uploadTexture(m_next);
            if (m_next < m_prepared.textures.size())
                m_prepared.textures[m_next].reset();
            auto& image = data.images[m_next];
            image.data = {};
            image.encoded = {};
            return result;
        }
        const auto part = m_next - data.images.size();
        if (part < m_meshParts.size())
        {
            const auto& meshPart = m_meshParts[part];
            auto result = uploadMesh(meshPart);
            auto& primitive = data.meshes[meshPart.mesh].primitives[meshPart.primitive];
            primitive.mesh = {};
            return result;
        }
        return uploadMaterial(part - m_meshParts.size());
    }();
    if (!uploaded)
        m_failure = uploaded.error();
    ++m_next;
}

auto ModelUpload::finish() -> std::expected<Model, Error>
{
    while (!done())
        step();
    if (m_failure)
        return std::unexpected{ *m_failure };
    return assemble();
}

auto ModelUpload::partCount() const noexcept -> std::size_t
{
    return m_meshParts.size() + m_prepared.model.images.size() + m_prepared.model.materials.size();
}

auto ModelUpload::meshName(const MeshPart& part) const -> std::string
{
    const auto& mesh = m_prepared.model.meshes[part.mesh];
    return m_prepared.model.rootMesh == part.mesh ? mesh.name : std::format("{}_{}", mesh.name, part.primitive);
}

auto ModelUpload::uploadMesh(const MeshPart& part) -> std::expected<void, Error>
{
    const auto& primitive = m_prepared.model.meshes[part.mesh].primitives[part.primitive];
    auto staticMesh = StaticMesh::create(m_desc.device, primitive.mesh, meshName(part));
    if (!staticMesh)
        return std::unexpected{ staticMesh.error() };
    m_meshes[part.mesh].push_back(std::move(*staticMesh));
    return {};
}

auto ModelUpload::uploadTexture(std::size_t index) -> std::expected<void, Error>
{
    const auto& image = m_prepared.model.images[index];
    if (!image.uri.empty())
    {
        m_textures.push_back(m_desc.externalTexture ? m_desc.externalTexture(image) : nullptr);
        return {};
    }
    const auto& textures = m_prepared.textures;
    const auto* data = index < textures.size() && textures[index] ? &*textures[index] : nullptr;
    if (!data)
    {
        m_textures.push_back(nullptr); // Left out by prepare, which logged it
        return {};
    }
    auto texture = Texture::create(m_desc.device, *data, image.name, modelSamplerDesc(image.sampler));
    if (!texture)
        return std::unexpected{ texture.error() };
    m_textures.push_back(std::move(*texture));
    return {};
}

auto ModelUpload::uploadMaterial(std::size_t index) -> std::expected<void, Error>
{
    const auto& data = m_prepared.model.materials[index];
    auto material = Material::create(m_desc.defaults.pbrTemplate);
    auto& instance = *material;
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

    m_materials.emplace_back(std::move(material));
    return {};
}

auto ModelUpload::materialFor(const ModelPrimitive& primitive) -> std::expected<std::shared_ptr<Material>, Error>
{
    if (primitive.material)
        return m_materials[*primitive.material];
    // One default material per load, created when the first primitive needs it.
    if (!m_defaultMaterial)
    {
        auto material = m_desc.defaults.createPbrMaterial();
        if (!material)
            return std::unexpected{ material.error() };
        m_defaultMaterial = std::move(*material);
    }
    return m_defaultMaterial;
}

auto ModelUpload::assemble() -> std::expected<Model, Error>
{
    const auto& data = m_prepared.model;
    Model model{
        .name = data.name,
        .rootRotation = data.rootRotation,
        .rootMesh = data.rootMesh,
        .nodes = data.nodes,
    };
    for (std::size_t i = 0; i < data.images.size(); ++i)
    {
        if (data.images[i].uri.empty())
            model.textures.push_back({ data.images[i].name, m_textures[i] });
    }
    for (std::size_t i = 0; i < data.materials.size(); ++i)
        model.materials.push_back({ data.materials[i].name, m_materials[i] });
    model.meshes.reserve(data.meshes.size());
    for (std::size_t meshIndex = 0; meshIndex < data.meshes.size(); ++meshIndex)
    {
        const auto& primitives = data.meshes[meshIndex].primitives;
        auto& mesh = model.meshes.emplace_back(ModelGpuMesh{ .name = data.meshes[meshIndex].name });
        for (std::size_t i = 0; i < primitives.size(); ++i)
        {
            auto material = materialFor(primitives[i]);
            if (!material)
                return std::unexpected{ material.error() };
            mesh.primitives.push_back({ .mesh = AssetRef<StaticMesh>::ready({}, m_meshes[meshIndex][i]),
                .material = AssetRef<Material>::ready({}, std::move(*material)) });
        }
    }
    for (std::size_t i = 0; i < data.skeletons.size(); ++i)
        model.skeletons.push_back({ .name = data.skeletons[i].name, .skeleton = {}, .jointNodes = data.skeletonJointNodes.at(i) });
    return model;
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
        return upload(desc, std::move(*model));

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
    return upload(withFiles, std::move(*model));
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

auto Loader::upload(const Desc& desc, PreparedModel model) -> std::expected<Model, Error>
{
    return ModelUpload{ desc, std::move(model) }.finish();
}
}
