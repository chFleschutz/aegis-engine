module aegis.asset_library.gpu;

import std;
import aegis.core;
import aegis.paths;
import aegis.serialize;

namespace aegis
{
using assets::AssetId;
using assets::AssetRef;
using assets::AssetState;

namespace
{
template<std::size_t N>
auto firstError(const std::array<std::expected<void, AssetLibraryError>, N>& results) -> std::expected<void, AssetLibraryError>
{
    for (const auto& result : results)
    {
        if (!result)
            return std::unexpected{ result.error() };
    }
    return {};
}

// The loaders of the GPU types, sharing the device, the default assets and the library's bookkeeping. Each loader
// holds it; the library's cache, which holds the loaders, waits for its jobs before they go.
//
// A file's loader looks up its entry, then runs a prepare step and an upload step. The prepare (prepareTexture,
// prepareModel, ...) does the CPU work: it reads the asset store (the development store's import cache, writing its
// entries) and decodes. It calls no device, fills no slot and writes neither the database nor a sidecar, and it takes
// copies of what it reads from the store's index (the entry, a model's sidecar), so it can run on a worker. The upload (uploadTexture,
// uploadModel, ...) creates the GPU objects and does the bookkeeping that belongs on the calling thread.
//
// The loader's prepare step (requestTexture, ..., AssetLoader::prepare) looks up the entry on the main thread and gives
// the cache a job that runs the prepare; the upload it hands back runs at the safe point, finding the entry again by ID
// (uploadEntry), since the database may change meanwhile (addFile, a rescan). A request runs the job on a worker, a
// load or a reload on the calling thread (AssetCache::load), so both go through these steps.
class GpuLoaders
{
public:
    // What a prepare step returns: the CPU data its upload step takes, or why it failed.
    template<class T>
    using Prepared = std::expected<T, AssetLibraryError>;

    GpuLoaders(AssetLoaderContext context, rhi::Device& device, assets::DefaultAssets defaults, EnvironmentBaker bakeEnvironment,
        std::uint64_t uploadBudget, std::chrono::microseconds uploadTime) :
        m_context{ context },
        m_device{ device },
        m_defaults{ std::move(defaults) },
        m_bakeEnvironment{ std::move(bakeEnvironment) },
        m_uploadBudget{ uploadBudget },
        m_uploadTime{ uploadTime }
    {
    }

    // The loaders keep 'this'
    GpuLoaders(const GpuLoaders&) = delete;
    auto operator=(const GpuLoaders&) -> GpuLoaders& = delete;

    [[nodiscard]] auto defaults() const -> const assets::DefaultAssets& { return m_defaults; }

    // Registers the loaders, each holding 'self'.
    [[nodiscard]] static auto registerLoaders(const std::shared_ptr<GpuLoaders>& self) -> std::expected<void, AssetLibraryError>
    {
        auto& cache = self->m_context.cache();
        const auto registered = std::array{
            // A reloaded texture keeps its object and descriptors, which materials hold
            cache.registerLoader<assets::Texture>({
                .prepare = [self](AssetId id) { return self->requestTexture(id); },
                .fallback = [self](AssetId id) { return id != assets::engine::checker ? self->m_context.cache().load<assets::Texture>(assets::engine::checker).shared() : nullptr; },
                .update = [self](assets::Texture& loaded, std::shared_ptr<assets::Texture> fresh) { return self->updateTexture(loaded, std::move(fresh)); },
            }),
            cache.registerLoader<assets::StaticMesh>({
                .prepare = [self](AssetId id) { return self->m_context.requestPart<assets::StaticMesh>(id, "mesh"); },
                .fallback = [self](AssetId) { return self->cubeMesh(); },
            }),
            cache.registerLoader<assets::Environment>({
                .prepare = [self](AssetId id) { return self->requestEnvironment(id); },
                .fallback = [self](AssetId) { return self->blackEnvironment(); },
            }),
            cache.registerLoader<assets::Model>({
                .prepare = [self](AssetId id) { return self->requestModel(id); },
                .fallback = [self](AssetId id) { return id != assets::engine::cube ? self->m_context.cache().load<assets::Model>(assets::engine::cube).shared() : nullptr; },
            }),
        };
        return firstError(registered);
    }

    auto blackEnvironment() const -> std::shared_ptr<assets::Environment>
    {
        return std::make_shared<assets::Environment>(assets::Environment{
            .skybox = m_defaults.blackCube,
            .irradiance = m_defaults.blackCube,
            .prefiltered = m_defaults.blackCube,
        });
    }

    // Allows the uploads one update() queues up to the byte budget and for up to the upload time. The first upload
    // goes whatever its size and time, so a part larger than the budget still makes progress.
    auto withinBudget() const -> std::function<bool()>
    {
        return [this, start = m_device.queuedUploadBytes(), started = std::chrono::steady_clock::now(), first = true] mutable {
            if (std::exchange(first, false))
                return true;
            const auto queued = m_device.queuedUploadBytes() - start;
            return (queued == 0 || queued < m_uploadBudget) && std::chrono::steady_clock::now() - started < m_uploadTime;
        };
    }

    auto waitIdle() const -> void { m_device.waitIdle(); }

private:
    // A texture's update hook: it takes the image of 'fresh', or for a failed reload of a new checker (the fallback
    // texture is shared).
    auto updateTexture(assets::Texture& loaded, std::shared_ptr<assets::Texture> fresh) -> std::expected<void, AssetLibraryError>
    {
        if (!fresh)
        {
            auto checker = newChecker();
            if (!checker)
            {
                checker.error().message = std::format("cannot load the fallback: {}", checker.error().message);
                return std::unexpected{ std::move(checker.error()) };
            }
            fresh = std::move(*checker);
        }
        if (auto adopted = loaded.adopt(*fresh); !adopted)
            return makeError(AssetLibraryErrorCode::CreateFailed, adopted.error(), "cannot give the loaded texture the new image");
        return {};
    }

    // A checker texture of its own, not the cache's shared one: its job and upload, run here.
    auto newChecker() -> Loaded<assets::Texture>
    {
        auto job = requestTexture(assets::engine::checker);
        if (!job)
            return std::unexpected{ std::move(job.error()) };
        if (!job->run)
            return makeError(AssetLibraryErrorCode::WrongType, "it is no texture file");
        auto upload = job->run();
        if (!upload)
            return std::unexpected{ std::move(upload.error()) };
        return upload->upload();
    }

    auto requestTexture(AssetId id) -> std::expected<AssetJob<assets::Texture>, AssetLibraryError>
    {
        if (const auto* found = m_context.store().find(id); found && !found->key.empty())
            return m_context.requestPart<assets::Texture>(id, "texture");
        auto entry = m_context.fileEntry(id, "texture", "a texture file");
        if (!entry)
            return std::unexpected{ std::move(entry.error()) };
        return AssetJob<assets::Texture>{
            .run = [this, id, entry = *entry]() -> std::expected<AssetUpload<assets::Texture>, AssetLibraryError> {
                auto data = prepareTexture(entry);
                if (!data)
                    return std::unexpected{ std::move(data.error()) };
                return AssetUpload<assets::Texture>{
                    .upload = [this, id, data = std::make_shared<assets::TextureData>(std::move(*data))]() -> Loaded<assets::Texture> {
                        const auto found = m_context.uploadEntry(id);
                        if (!found)
                            return std::unexpected{ found.error() };
                        return uploadTexture(*found, *data);
                    },
                };
            },
        };
    }

    auto requestEnvironment(AssetId id) -> std::expected<AssetJob<assets::Environment>, AssetLibraryError>
    {
        auto entry = m_context.fileEntry(id, "environment", "an environment file");
        if (!entry)
            return std::unexpected{ std::move(entry.error()) };
        if (!m_bakeEnvironment)
            return makeError(AssetLibraryErrorCode::Unsupported, std::format("cannot load '{}': the asset library has no environment baker", entry->path));
        return AssetJob<assets::Environment>{
            .run = [this, id, entry = *entry]() -> std::expected<AssetUpload<assets::Environment>, AssetLibraryError> {
                auto equirect = prepareEnvironment(entry);
                if (!equirect)
                    return std::unexpected{ std::move(equirect.error()) };
                auto upload = std::make_shared<EnvironmentUpload>(EnvironmentUpload{ .equirect = std::move(*equirect) });
                // One part, which starts the bake; the environment publishes in a later update, once the GPU is done
                return AssetUpload<assets::Environment>{
                    .stage = [this, id, upload] {
                        startBake(id, *upload);
                        return true; },
                    .ready = [upload] { return !upload->bake || upload->bake->done(); },
                    .upload = [this, id, upload] { return finishBake(id, *upload); },
                };
            },
        };
    }

    // A model's request reserves the slots of the parts its sidecar names (the database's entries of its file), which
    // its upload fills. Its external textures are requested with it, from the URIs the store reads without importing
    // the file (AssetJob::early), so they decode beside its import; its request step requests them again by the
    // import's images, which a texture in flight already is, and its upload waits for them.
    auto requestModel(AssetId id) -> std::expected<AssetJob<assets::Model>, AssetLibraryError>
    {
        const auto* found = m_context.store().find(id);
        if (!found)
            return makeError(AssetLibraryErrorCode::NotFound, "no asset has this ID");
        const auto entry = *found;
        if (!AssetLoaderContext::isModelFile(entry))
            return makeError(AssetLibraryErrorCode::WrongType, std::format("'{}' is not a model file", entry.path));

        auto sidecar = std::make_shared<AssetLoaderContext::ModelSidecar>(m_context.modelSidecar(entry));
        std::vector<TypedAssetId> parts;
        const auto reserve = [&]<class T>(AssetId part) {
            (void)m_context.cache().reserve<T>(part);
            parts.push_back(TypedAssetId::of<T>(part));
        };
        for (const auto& part : m_context.store().entries())
        {
            if (part.root != entry.root || part.path != entry.path || part.key.empty())
                continue;
            if (part.type == assets::Texture::assetType)
                reserve.template operator()<assets::Texture>(part.id);
            else if (part.type == assets::Material::assetType)
                reserve.template operator()<assets::Material>(part.id);
            else if (part.type == assets::StaticMesh::assetType)
                reserve.template operator()<assets::StaticMesh>(part.id);
        }
        return AssetJob<assets::Model>{
            .run = [this, id, entry, sidecar]() -> std::expected<AssetUpload<assets::Model>, AssetLibraryError> {
                auto prepared = prepareModel(entry, sidecar->sidecar);
                if (!prepared)
                    return std::unexpected{ std::move(prepared.error()) };
                auto model = std::make_shared<PreparedModelFile>(std::move(*prepared));
                return AssetUpload<assets::Model>{
                    .request = [this, id, model] { return requestExternalImages(id, model->model.model); },
                    .stage = [this, model] { return uploadModelPart(*model); },
                    .upload = [this, id, model, sidecar]() -> Loaded<assets::Model> {
                        const auto found = m_context.uploadEntry(id);
                        if (!found)
                            return std::unexpected{ found.error() };
                        return uploadModel(*found, *model, std::move(*sidecar));
                    },
                };
            },
            .fills = std::move(parts),
            .early = m_context.externalTextures(entry),
        };
    }

    // Resolves the external images of the model 'id' to their textures' IDs and requests them: what its upload waits for.
    auto requestExternalImages(AssetId id, assets::ModelData& model) -> std::vector<TypedAssetId>
    {
        const auto* found = m_context.store().find(id);
        if (!found)
            return {};             // Its upload fails
        const auto entry = *found; // A copy: a request may load a model, which moves the database's entries
        m_context.resolveExternalImages(entry, model);
        std::vector<TypedAssetId> textures;
        for (const auto& image : model.images)
        {
            if (!image.texture.valid())
                continue;
            (void)m_context.cache().request<assets::Texture>(image.texture);
            textures.push_back(TypedAssetId::of<assets::Texture>(image.texture));
        }
        return textures;
    }

    // The pixels of the texture file 'entry' with all its mips, from the asset store.
    auto prepareTexture(const assets::AssetEntry& entry) const -> Prepared<assets::TextureData>
    {
        auto loaded = m_context.store().loadTexture(entry, { .name = entry.path, .srgb = assets::textureSrgb(entry.settings, true) });
        if (!loaded)
            return makeError(AssetLibraryErrorCode::ReadFailed, loaded.error(), std::format("cannot load '{}'", entry.path));
        return std::move(loaded->texture);
    }

    auto uploadTexture(const assets::AssetEntry& entry, const assets::TextureData& data) -> Loaded<assets::Texture>
    {
        auto texture = assets::Texture::create(m_device, data, entry.path);
        if (!texture)
            return makeError(AssetLibraryErrorCode::CreateFailed, texture.error(), std::format("cannot create the texture of '{}'", entry.path));
        return std::move(*texture);
    }

    // The equirectangular map of the environment file 'entry', from the asset store.
    auto prepareEnvironment(const assets::AssetEntry& entry) const -> Prepared<assets::TextureData>
    {
        auto equirect = m_context.store().loadTexture(entry, { .name = entry.path, .environment = true });
        if (!equirect)
            return makeError(AssetLibraryErrorCode::ReadFailed, equirect.error(), std::format("cannot load '{}'", entry.path));
        return std::move(equirect->texture);
    }

    // The upload of an environment file: its equirectangular map, then the bake of its cube and maps on the GPU, each
    // load (they are not cached).
    struct EnvironmentUpload
    {
        assets::TextureData equirect;             // Its pixels until the texture is created
        std::optional<EnvironmentBake> bake;      // Once started
        std::string path;                         // Of its file, as the bake's start found it
        std::optional<AssetLibraryError> failure; // Why it could not start
    };

    // Creates the equirectangular texture of 'upload', the environment 'id', and starts its bake, once: the stage step of
    // an update with a budget, or the upload's if that did not run. A failure is kept for the upload.
    auto startBake(AssetId id, EnvironmentUpload& upload) -> void
    {
        if (upload.bake || upload.failure)
            return;
        const auto found = m_context.uploadEntry(id);
        if (!found)
        {
            upload.failure = found.error();
            return;
        }
        upload.path = found->path;
        auto texture = assets::Texture::create(m_device, upload.equirect, found->path, { .addressMode = rhi::SamplerAddressMode::ClampToEdge });
        upload.equirect = {}; // Uploaded, or failed
        if (!texture)
        {
            upload.failure = makeError(AssetLibraryErrorCode::CreateFailed, texture.error(), std::format("cannot create the texture of '{}'", found->path)).error();
            return;
        }
        // The baker gives its failure as text (EnvironmentBaker), which goes into the message
        auto bake = m_bakeEnvironment(std::move(*texture));
        if (!bake)
        {
            upload.failure = makeError(AssetLibraryErrorCode::CreateFailed, std::format("cannot bake '{}': {}", found->path, bake.error())).error();
            return;
        }
        upload.bake = std::move(*bake);
    }

    // The environment 'id' once its bake is done: starts the bake if no stage step did, and waits for it if it is not
    // done (a load, a reload, waitForAll).
    auto finishBake(AssetId id, EnvironmentUpload& upload) -> Loaded<assets::Environment>
    {
        startBake(id, upload);
        if (upload.failure)
            return std::unexpected{ *upload.failure };
        auto environment = upload.bake->take();
        if (!environment)
            return makeError(AssetLibraryErrorCode::CreateFailed, std::format("cannot bake '{}': {}", upload.path, environment.error()));
        return std::move(*environment);
    }

    // A model file's import with the CPU work of its upload done, and what registerModelParts names its parts by.
    struct PreparedModelFile
    {
        assets::PreparedModel model;               // Moved into 'upload' once it begins
        assets::SubAssetKeys keys;                 // The keys so far: the embedded images' (imageKeys)
        std::vector<std::string> imageKeys;        // assets::embeddedImageKeys
        detail::ModelShape shape;                  // detail::modelShape of the import
        std::optional<assets::ModelUpload> upload; // Its GPU objects, part by part (modelUpload)
    };

    // The import of the model file 'entry' from the asset store, with the keys and settings of its embedded images from
    // its sidecar 'sidecar' and their pixels (assets::prepareModel).
    auto prepareModel(const assets::AssetEntry& entry, const assets::Sidecar& sidecar) const -> Prepared<PreparedModelFile>
    {
        auto imported = m_context.store().loadModel(entry, m_context.jobs());
        if (!imported)
            return makeError(AssetLibraryErrorCode::ReadFailed, imported.error(), std::format("cannot load '{}'", entry.path));
        // Embedded images are parts, with their settings in the model's sidecar
        assets::SubAssetKeys keys{ sidecar.settings.strictNames };
        auto imageKeys = assets::embeddedImageKeys(imported->model, keys);
        if (!imageKeys)
            return makeError(AssetLibraryErrorCode::ReadFailed, imageKeys.error(), std::format("cannot name the embedded images of '{}'", entry.path));
        assets::applyEmbeddedImageSettings(sidecar, *imageKeys, imported->model);
        auto shape = detail::modelShape(imported->model);
        auto model = assets::prepareModel(std::move(imported->model), m_context.store());
        if (!model)
            return makeError(AssetLibraryErrorCode::ReadFailed, model.error(), std::format("cannot prepare '{}'", entry.path));
        return PreparedModelFile{ .model = std::move(*model), .keys = std::move(keys), .imageKeys = std::move(*imageKeys), .shape = std::move(shape) };
    }

    // The upload of a prepared model file's GPU objects, begun on first use: its external images are resolved
    // (assets::resolveExternalImages), and their textures, which its request step requested, have published.
    auto modelUpload(PreparedModelFile& prepared) -> assets::ModelUpload&
    {
        if (!prepared.upload)
        {
            const auto externalTexture = [this](const assets::ModelImage& image) -> std::shared_ptr<assets::Texture> {
                const auto published = image.texture.valid() ? m_context.cache().find<assets::Texture>(image.texture) : std::nullopt;
                return published ? published->shared() : nullptr;
            };
            prepared.upload.emplace(assets::Loader::Desc{ .device = m_device, .defaults = m_defaults, .externalTexture = externalTexture },
                std::move(prepared.model));
        }
        return *prepared.upload;
    }

    // Uploads the next part of a requested model (AssetUpload::stage), logging one larger than the upload budget.
    // @return Whether no part is left.
    auto uploadModelPart(PreparedModelFile& prepared) -> bool
    {
        auto& upload = modelUpload(prepared);
        if (upload.done())
            return true;
        const auto part = upload.nextPart();
        const auto before = m_device.queuedUploadBytes();
        upload.step();
        if (const auto bytes = m_device.queuedUploadBytes() - before; bytes > m_uploadBudget)
            log::info("The model part '{}' uploads {} bytes, more than the upload budget of {}: it goes whole, in one frame", part, bytes, m_uploadBudget);
        return upload.done();
    }

    // Uploads what is left of a prepared model file, whose sidecar is 'sidecar' (modelUpload), and registers its parts.
    auto uploadModel(const assets::AssetEntry& entry, PreparedModelFile& prepared, AssetLoaderContext::ModelSidecar sidecar) -> Loaded<assets::Model>
    {
        auto model = modelUpload(prepared).finish();
        if (!model)
            return makeError(AssetLibraryErrorCode::CreateFailed, model.error(), std::format("cannot create the GPU objects of '{}'", entry.path));

        auto shared = std::make_shared<assets::Model>(std::move(*model));
        if (auto registered = m_context.registerModelParts(entry, std::move(sidecar), prepared.keys, prepared.imageKeys, prepared.shape, *shared); !registered)
            return makeError(AssetLibraryErrorCode::ReadFailed, registered.error(), std::format("cannot register the parts of '{}'", entry.path));
        return shared;
    }

    // The default cube's mesh, or none if the engine content is missing it.
    auto cubeMesh() -> std::shared_ptr<assets::StaticMesh>
    {
        const auto cube = m_context.cache().load<assets::Model>(assets::engine::cube);
        if (!cube || cube->meshes.empty() || cube->meshes.front().primitives.empty())
            return nullptr;
        return cube->meshes.front().primitives.front().mesh.shared();
    }

    AssetLoaderContext m_context;
    rhi::Device& m_device;
    assets::DefaultAssets m_defaults;
    EnvironmentBaker m_bakeEnvironment;     // Empty without a baker
    std::uint64_t m_uploadBudget;           // GpuAssetsDesc::uploadBudget
    std::chrono::microseconds m_uploadTime; // GpuAssetsDesc::uploadTime
};
}

auto loadEngineTemplates(const assets::AssetStore& store, const std::filesystem::path& shaders)
    -> std::expected<assets::EngineTemplates, AssetLibraryError>
{
    const auto load = [&](assets::AssetId id, std::string_view name) -> std::expected<assets::TemplateSource, AssetLibraryError> {
        const auto* entry = store.find(id);
        if (!entry)
            return makeError(AssetLibraryErrorCode::ReadFailed, std::format("the engine content has no '{}' ({})", name, id));
        auto text = store.read(*entry);
        if (!text)
            return makeError(AssetLibraryErrorCode::ReadFailed, text.error(), std::format("cannot read '{}'", entry->path));
        auto file = serialize::parseTemplate(*text);
        if (!file)
            return makeError(AssetLibraryErrorCode::ReadFailed, file.error(), std::format("cannot parse '{}'", entry->path));

        // The surface layouts are files beside the shaders, not assets
        const auto layoutPath = shaders / "surfaces" / std::format("{}.layout.json", file->desc.surface);
        auto layout = core::readText(layoutPath);
        if (!layout)
            return makeError(AssetLibraryErrorCode::ReadFailed, std::format("'{}': cannot read '{}', the layout of its surface shader", entry->path, layoutPath.string()));
        auto block = serialize::parseSurfaceLayout(*layout);
        if (!block)
            return makeError(AssetLibraryErrorCode::ReadFailed, block.error(), std::format("cannot parse '{}'", layoutPath.string()));
        return assets::TemplateSource{ .name = std::filesystem::path{ entry->path }.filename().string(), .desc = std::move(file->desc), .block = std::move(*block) };
    };

    auto pbr = load(assets::engine::pbrTemplate, "pbr.template");
    if (!pbr)
        return std::unexpected{ std::move(pbr.error()) };
    auto unlit = load(assets::engine::unlitTemplate, "unlit.template");
    if (!unlit)
        return std::unexpected{ std::move(unlit.error()) };
    return assets::EngineTemplates{ .pbr = std::move(*pbr), .unlit = std::move(*unlit) };
}

auto registerGpuAssets(AssetLibrary& library, const GpuAssetsDesc& desc) -> std::expected<void, AssetLibraryError>
{
    auto context = library.loaders();
    auto templates = loadEngineTemplates(context.store(), paths::shaders());
    if (!templates)
    {
        templates.error().message = std::format("failed to load the material templates: {}", templates.error().message);
        return std::unexpected{ std::move(templates.error()) };
    }
    auto defaults = assets::DefaultAssets::create(desc.device, *templates);
    if (!defaults)
        return makeError(AssetLibraryErrorCode::CreateFailed, defaults.error(), "failed to create the default assets");

    auto loaders = std::make_shared<GpuLoaders>(context, desc.device, std::move(*defaults), desc.bakeEnvironment, desc.uploadBudget, desc.uploadTime);
    if (auto registered = GpuLoaders::registerLoaders(loaders); !registered)
        return std::unexpected{ std::move(registered.error()) };

    // The hooks hold the loaders weakly: the cache's loaders own them, and the library outlives neither
    const std::weak_ptr<GpuLoaders> weak = loaders;
    context.install({
        .templates = { .pbr = loaders->defaults().pbrTemplate, .unlit = loaders->defaults().unlitTemplate },
        .createDefaultMaterial = [weak]() -> std::shared_ptr<assets::Material> {
            const auto self = weak.lock();
            if (!self)
                return nullptr;
            auto material = self->defaults().createPbrMaterial();
            return material ? std::move(*material) : nullptr;
        },
        .beginUpdate = [weak]() -> std::function<bool()> {
            const auto self = weak.lock();
            return self ? self->withinBudget() : std::function<bool()>{};
        },
        .beforeReload = [weak] {
            if (const auto self = weak.lock())
                self->waitIdle(); },
    });
    (void)library.fill<assets::Environment>(library.defaultEnvironment().id(), loaders->blackEnvironment());
    return {};
}
}
