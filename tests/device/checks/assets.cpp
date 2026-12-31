module aegis.test;

import std;
import aegis.asset_library;
import aegis.asset_library.gpu;
import aegis.assets;
import aegis.assets.importers;
import aegis.core;
import aegis.paths;
import aegis.reflect;
import aegis.render_passes;
import aegis.renderer;
import aegis.rhi;
import aegis.math;
import aegis.scripting;
import aegis.serialize;
import aegis.world;

namespace aegis::test
{
namespace
{
// A script with an asset field, which notes whether the field was loaded when its onCreate ran
struct TextureUser : scripting::Script
{
    assets::AssetRef<assets::Texture> texture;
    bool loadedAtCreate{ false };

    void onCreate(scripting::ScriptContext&) override { loadedAtCreate = texture.state() == assets::AssetState::Ready; }
};

// The upload budget of a library createLibrary makes; empty: GpuAssetsDesc's default
struct UploadBudget
{
    std::optional<std::uint64_t> bytes;
    std::optional<std::chrono::microseconds> time;
};

// An asset library on 'device' that bakes environments with Ibl, as the engine's does, and reads its scenes against
// 'types'; with 'jobs', requests load in the background
auto createLibrary(rhi::Device& device, const reflect::TypeRegistry& types, core::JobSystem* jobs = nullptr, const UploadBudget& budget = {})
    -> std::expected<AssetLibrary, std::string>
{
    auto created = render_passes::Ibl::create(device);
    if (!created)
        return std::unexpected{ std::format("IBL pipelines: {}", render_graph::describe(created.error())) };
    auto ibl = std::make_shared<render_passes::Ibl>(std::move(*created));
    auto library = openProjectStore(AssetLibrary::Sources::standard(), &assets::importer()).and_then([&types, jobs](auto store) { return AssetLibrary::create(std::move(store), types, jobs); });
    if (!library)
        return std::unexpected{ describe(library.error()) };
    GpuAssetsDesc desc{
        .device = device,
        .bakeEnvironment = [ibl](std::shared_ptr<const assets::Texture> equirect) -> std::expected<EnvironmentBake, std::string> {
            auto bake = ibl->bake(std::move(equirect));
            if (!bake)
                return std::unexpected{ render_graph::describe(bake.error()) };
            // The pipelines outlive the bake that runs them: it goes first, waiting for the GPU if it is not done
            struct Baking
            {
                std::shared_ptr<render_passes::Ibl> ibl;
                render_passes::PendingBake bake;
            };
            auto baking = std::make_shared<Baking>(Baking{ .ibl = ibl, .bake = std::move(*bake) });
            return EnvironmentBake{
                .done = [baking] { return baking->bake.done(); },
                .take = [baking]() -> std::expected<std::shared_ptr<assets::Environment>, std::string> {
                    auto environment = baking->bake.take();
                    if (!environment)
                        return std::unexpected{ render_graph::describe(environment.error()) };
                    return std::move(*environment);
                },
            };
        },
    };
    if (budget.bytes)
        desc.uploadBudget = *budget.bytes;
    if (budget.time)
        desc.uploadTime = *budget.time;
    if (auto registered = registerGpuAssets(*library, desc); !registered)
        return std::unexpected{ describe(registered.error()) };
    return std::move(*library);
}
}

// Renderer textures must reach shaders through bindless, cover all their mips, and keep their
// bindless slot across a resize. The name is a temporary on purpose: the renderer must copy it.
// aegis.assets against a real device: default assets, a texture read back after its upload left
// it in ShaderRead, per-frame material blocks, and glTF + OBJ files instantiated as scenes.
auto Harness::verifyAssets() -> std::expected<void, std::string>
{
    constexpr auto framesInFlight = renderer::Renderer::maxFramesInFlight;
    auto defaults = createDefaultAssets(*m_device);
    if (!defaults)
        return std::unexpected{ defaults.error() };
    if (auto result = flushAndWait(); !result)
        return result;

    // The white texture: 1x1 RGBA32_SFLOAT, so 16 bytes of 1.0f.
    auto readback = m_device->createBuffer({
        .name = "AssetTestReadback",
        .size = 4 * sizeof(float),
        .usage = rhi::BufferUsage::TransferDst,
        .memory = rhi::MemoryUsage::CpuRead,
    });
    if (!readback)
        return std::unexpected{ "Failed to create asset readback buffer" };
    const std::array regions{ rhi::BufferImageCopy{ .extent = { 1, 1, 1 } } };
    auto copied = submitAndWait("AssetTestReadback", [&](const auto& cmd) {
        cmd.transitionImageLayout(defaults->white->image(), rhi::ResourceState::shaderRead(rhi::ShaderStage::All),
            rhi::ResourceState::copySrc);
        cmd.copyImageToBuffer(defaults->white->image(), m_device->get(*readback), regions);
        cmd.transitionImageLayout(defaults->white->image(), rhi::ResourceState::copySrc,
            rhi::ResourceState::shaderRead(rhi::ShaderStage::All));
    });
    if (!copied)
        return copied;
    std::array<float, 4> white{};
    m_device->get(*readback).read(reinterpret_cast<std::byte*>(white.data()), sizeof(white));
    m_device->free(*readback);
    if (white != std::array{ 1.0f, 1.0f, 1.0f, 1.0f })
        return std::unexpected{ std::format("Default white texture reads back as {}", white) };

    auto& material = *defaults->pbrMaterial;
    // The parameter blocks: a buffer per drawn material, a block per frame, freed once the material is gone.
    {
        render_passes::InstanceStore store;
        const auto updateAll = [&]() -> std::expected<void, std::string> {
            for (std::uint32_t frame = 0; frame < framesInFlight; ++frame)
            {
                if (auto updated = store.updateMaterials(*m_device, frame, framesInFlight); !updated)
                    return std::unexpected{ std::format("Updating the materials: {}", render_graph::describe(updated.error())) };
            }
            return {};
        };
        const auto buffersBefore = m_device->liveResources().buffers;
        auto drawn = defaults->createPbrMaterial();
        if (!drawn)
            return std::unexpected{ std::format("createPbrMaterial: {}", assets::describe(drawn.error())) };
        const auto variant = (*drawn)->variant();
        const auto id = store.add({ .material = std::move(*drawn) }, variant, false);
        if (!id)
            return std::unexpected{ std::format("Adding an instance: {}", render_graph::describe(id.error())) };
        if (auto updated = updateAll(); !updated)
            return updated;
        const auto& held = *store.get(*id).material;
        if (store.parameterAddress(held, 0) == 0 || store.parameterAddress(held, 1) == store.parameterAddress(held, 0))
            return std::unexpected{ "Material parameter blocks are null or shared between frames" };
        if (m_device->liveResources().buffers != buffersBefore + 1)
            return std::unexpected{ "A drawn material must get one parameter buffer" };
        store.remove(*id); // The material's last holder
        if (auto updated = updateAll(); !updated)
            return updated;
        if (m_device->liveResources().buffers != buffersBefore)
            return std::unexpected{ "A material that is gone must have its parameter buffer freed" };
    }

    // Caller bugs come back as errors instead of corrupting a parameter block or over-reading.
    const auto rejected = [](const auto& result) {
        return !result && result.error().code == assets::ErrorCode::InvalidArgument;
    };
    if (!rejected(material.setParameter("roughness", 1)) ||
        !rejected(material.setParameter("albedoMap", std::shared_ptr<assets::Texture>{})))
        return std::unexpected{ "A material accepted a value of the wrong type or a null texture" };
    const std::array<float, 4> oneTexel{};
    const auto wrongSize = assets::Texture::create(*m_device,
        { .name = "WrongSize", .extent = { 2, 2, 1 }, .format = rhi::Format::RGBA32_SFLOAT, .mipLevels = 1 },
        std::as_bytes(std::span{ oneTexel }));
    if (!rejected(wrongSize))
        return std::unexpected{ "Texture::create accepted 16 bytes as mip 0 of a 2x2 RGBA32_SFLOAT texture" };

    // The models as scene instances, loaded by an asset library (with its own default assets).
    reflect::TypeRegistry types;
    if (auto registered = world::registerComponents(types); !registered)
        return std::unexpected{ std::format("Component types: {}", reflect::describe(registered.error())) };
    auto library = createLibrary(*m_device, types);
    if (!library)
        return std::unexpected{ std::format("Asset library: {}", library.error()) };
    aegis::world::World models;
    for (const auto* model : { "models/damaged_helmet/DamagedHelmet.gltf", "models/basic/cube.obj" })
    {
        const auto id = library->find(model);
        if (!id)
            return std::unexpected{ std::format("'{}' is not in the sample project", model) };
        if (auto holder = library->instantiateScene(models, *id, {}); !holder)
            return std::unexpected{ std::format("Instantiating {}: {}", model, describe(holder.error())) };
    }
    const assets::Loader::Desc loaderDesc{
        .device = *m_device,
        .defaults = *defaults,
    };
    // Each load gets its own default material: editing one model's must not change another's (E-CONTENT-04).
    {
        std::array<std::shared_ptr<assets::Material>, 2> defaultMaterials;
        for (auto& slot : defaultMaterials)
        {
            auto cube = loadModel(loaderDesc, paths::projectContent(paths::project()) / "models/basic/cube.obj");
            if (!cube)
                return std::unexpected{ std::format("Loading cube.obj: {}", assets::describe(cube.error())) };
            slot = cube->meshes.at(0).primitives.at(0).material.shared();
        }
        if (!defaultMaterials[0] || !defaultMaterials[1] || defaultMaterials[0] == defaultMaterials[1] ||
            defaultMaterials[0] == defaults->pbrMaterial)
            return std::unexpected{ "Two loads share a default material" };
    }
    if (auto result = flushAndWait(); !result)
        return result;

    std::size_t meshes{ 0 };
    std::size_t texturedMaterials{ 0 };
    // The library's white texture: the PBR template's default albedo map
    const auto* albedoDefault = library->templates().pbr->parameter("albedoMap");
    const auto* libraryWhite = albedoDefault ? std::get_if<std::shared_ptr<assets::Texture>>(&albedoDefault->defaultValue) : nullptr;
    if (!libraryWhite || !*libraryWhite)
        return std::unexpected{ "The PBR template has no default albedo map" };
    for (auto&& [entity, renderer] : models.registry().view<aegis::MeshRenderer>().each())
    {
        if (!renderer.mesh || renderer.mesh->indexCount() == 0 || renderer.mesh->meshDataAddress() == 0)
            return std::unexpected{ "A loaded mesh is empty or has no device address" };
        if (!renderer.material)
            return std::unexpected{ "A loaded mesh has no material" };
        const auto* albedoMap = renderer.material->parameter<std::shared_ptr<assets::Texture>>("albedoMap");
        if (!albedoMap || !*albedoMap)
            return std::unexpected{ "A loaded material has no albedo map" };
        const auto& albedo = *albedoMap;
        if (albedo != *libraryWhite)
        {
            // The helmet's albedo: decoded at full size, with GPU-generated mips.
            const auto& image = m_device->get(albedo->image());
            if (image.extent().x != 2048 || image.extent().y != 2048 || image.mipLevels() != 12)
            {
                return std::unexpected{ std::format("Loaded albedo map is {}x{} with {} mips, want 2048x2048 with 12",
                    image.extent().x, image.extent().y, image.mipLevels()) };
            }
            ++texturedMaterials;
        }
        ++meshes;
    }
    if (meshes != 2 || texturedMaterials != 1)
    {
        return std::unexpected{
            std::format("Expected 2 meshes, 1 with its own albedo map; got {} and {}", meshes, texturedMaterials)
        };
    }

    std::println("Assets verified: defaults (white texture read back), material blocks, invalid parameters "
                 "and mip 0 sizes rejected, glTF + OBJ instantiated as scenes ({} meshes)",
        meshes);
    return {};
}

// AssetLibrary against a real device: an ID loads once, the parts of a model are the assets their own IDs
// load, and a missing ID fails loudly into engine content instead of leaving a hole.
auto Harness::verifyAssetLibrary() -> std::expected<void, std::string>
{
    const auto fail = [](std::string message) -> std::expected<void, std::string> { return std::unexpected{ std::move(message) }; };
    // The components its scene files may hold; before the libraries, which read their scenes against it
    reflect::TypeRegistry types;
    if (auto registered = world::registerComponents(types); !registered)
        return fail(std::format("Component types: {}", reflect::describe(registered.error())));
    auto library = createLibrary(*m_device, types);
    if (!library)
        return std::unexpected{ std::format("Asset library: {}", library.error()) };

    const auto helmetFile = library->find("models/damaged_helmet/DamagedHelmet.gltf");
    if (!helmetFile)
        return fail("The helmet has no ID in the database");
    const auto first = library->loadModel(*helmetFile);
    const auto second = library->loadModel(*helmetFile);
    if (first.state() != assets::AssetState::Ready || !first || first.get() != second.get())
        return fail("Loading one model ID twice must return the same ready model");

    const auto& model = *first;
    if (model.materials.empty() || model.meshes.empty())
        return fail("The helmet model has no materials or meshes");
    std::size_t parts{ 0 };
    for (const auto& primitive : model.meshes.front().primitives)
    {
        const auto* entry = library->store().find(primitive.mesh.id());
        if (!entry || entry->key.empty() || entry->path != "models/damaged_helmet/DamagedHelmet.gltf")
            return fail("A primitive's mesh has no sub-asset ID in the database");
        if (library->loadMesh(primitive.mesh.id()).get() != primitive.mesh.get())
            return fail("Loading a mesh by its own ID must return the model's mesh");
        if (library->loadMaterial(primitive.material.id()).get() != primitive.material.get())
            return fail("Loading a material by its own ID must return the model's material");
        ++parts;
    }
    // The helmet's images are files of their own: its material uses the textures their own IDs load, once.
    if (!model.textures.empty())
        return fail("The helmet's external images must not be parts of the model");
    const auto& helmetMaterial = *model.materials.front().material;
    for (const auto& [parameter, image] : { std::pair{ assets::pbr::albedoMap, "Default_albedo.jpg" }, std::pair{ assets::pbr::normalMap, "Default_normal.jpg" } })
    {
        const auto* texture = helmetMaterial.parameter<std::shared_ptr<assets::Texture>>(parameter);
        const auto imageId = library->find(std::format("models/damaged_helmet/{}", image));
        if (!texture || !*texture || !imageId || library->loadTexture(*imageId).get() != texture->get())
            return fail(std::format("The helmet's material must use the texture of '{}' that its own ID loads", image));
    }

    const auto painting = library->id("materials/textures/painting.png");
    if (!painting)
        return fail(std::format("id() of a sample texture failed: {}", describe(painting.error())));
    const auto paintingId = *painting;
    if (library->loadTexture(paintingId).get() != library->loadTexture(paintingId).get() || !library->loadTexture(paintingId))
        return fail("Loading one texture ID twice must return the same texture");

    // An unknown path is an error the caller can act on, not the end of the process.
    const auto unknown = library->id("models/no/such/file.gltf");
    if (unknown || unknown.error().code != AssetLibraryErrorCode::NotFound || !unknown.error().message.contains("models/no/such/file.gltf"))
        return fail("id() of an unknown path must return NotFound naming the path");

    // Engine content is found like any other asset, in the read-only root.
    for (const auto id : { assets::engine::white, assets::engine::black, assets::engine::normal, assets::engine::checker })
    {
        const auto texture = library->loadTexture(id);
        const auto* entry = library->store().find(id);
        if (texture.state() != assets::AssetState::Ready || !entry || entry->root != 1)
            return fail("An engine content texture is missing or not in the engine content root");
    }

    // A missing ID is Failed with a fallback of its type.
    const assets::AssetId missing{ 0x0123456789abcdefULL };
    const auto texture = library->loadTexture(missing);
    const auto mesh = library->loadMesh(missing);
    const auto material = library->loadMaterial(missing);
    const auto environment = library->loadEnvironment(missing);
    const auto missingModel = library->loadModel(missing);
    if (texture.state() != assets::AssetState::Failed || !texture || texture.get() != library->loadTexture(assets::engine::checker).get())
        return fail("A missing texture must fall back to the checker");
    if (mesh.state() != assets::AssetState::Failed || !mesh)
        return fail("A missing mesh must fall back to the cube");
    if (material.state() != assets::AssetState::Failed || !material)
        return fail("A missing material must fall back to a default material");
    if (environment.state() != assets::AssetState::Failed || !environment)
        return fail("A missing environment must fall back to a black sky");
    if (missingModel.state() != assets::AssetState::Failed || !missingModel)
        return fail("A missing model must fall back to the cube");

    // A run-time asset gets its own ID and loads back as itself.
    const auto created = library->createMaterial();
    if (!created)
        return fail(std::format("createMaterial failed: {}", describe(created.error())));
    const auto added = library->add(created->shared());
    if (library->loadMaterial(added.id()).get() != added.get())
        return fail("A run-time asset must load back by its ID");

    // A copy of a shared material is its own: changing it leaves the original as it was.
    const auto& shared = model.meshes.front().primitives.front().material;
    const auto copied = library->copyMaterial(shared);
    if (!copied)
        return fail(std::format("copyMaterial failed: {}", describe(copied.error())));
    const auto& copy = *copied;
    if (!copy || copy.get() == shared.get() || copy.id() == shared.id() ||
        copy->materialTemplate() != shared->materialTemplate())
        return fail("copyMaterial must give a new material of the same template under a new ID");
    const auto albedoOf = [](const assets::Material& material) -> std::optional<math::Float3> {
        const auto* value = material.parameter<math::Float3>(assets::pbr::albedo);
        return value ? std::optional{ *value } : std::nullopt;
    };
    const auto same = [](const std::optional<math::Float3>& a, const std::optional<math::Float3>& b) {
        return a && b && a->x == b->x && a->y == b->y && a->z == b->z;
    };
    const auto original = albedoOf(*shared);
    if (!same(albedoOf(*copy), original))
        return fail("A material copy must start with the original's parameters");
    if (auto set = copy->setParameter(assets::pbr::albedo, math::Float3{ 0.25f, 0.5f, 0.75f }); !set)
        return fail(std::format("Recoloring a material copy: {}", assets::describe(set.error())));
    if (!same(albedoOf(*shared), original) || same(albedoOf(*copy), original))
        return fail("Changing a material copy must change it and not the shared material");

    // The parts of the engine's shapes have the IDs their read-only sidecars record (a scan of the folder alone),
    // including the default material, so references to them survive a restart.
    const auto content = assets::AssetDatabase::scan({ .roots = { { paths::content(), true } } });
    if (!content)
        return fail(std::format("Scanning the engine content: {}", assets::describe(content.error())));
    for (const auto& [id, name] : { std::pair{ assets::engine::cube, "cube" }, std::pair{ assets::engine::sphere, "sphere" }, std::pair{ assets::engine::plane, "plane" } })
    {
        const auto shape = library->loadModel(id);
        if (shape.state() != assets::AssetState::Ready)
            return fail(std::format("The engine's {} must load: {}", name, shape.slot()->message));
        const auto file = std::format("{}.obj", name);
        const auto& primitive = shape->meshes.at(0).primitives.at(0);
        if (primitive.mesh.id() != content->find(0, file, std::format("StaticMesh/{}/0", name)) ||
            primitive.material.id() != content->find(0, file, assets::SubAssetKeys::defaultMaterial))
            return fail(std::format("The mesh and default material of the engine's {} must have the IDs of its sidecar", name));
    }

    // The editor's preview sky loads as an environment, not as the black fallback
    const auto previewSky = library->loadEnvironment(assets::engine::previewSky);
    if (previewSky.state() != assets::AssetState::Ready || !previewSky->skybox)
        return fail(std::format("The engine's preview sky must load as an environment: {}", previewSky.slot()->message));

    // A model file's main ID is its scene. As a world's root scene its entities keep their local IDs: those its
    // sidecar records, so they survive a restart. The helmet is loaded already; the SciFiHelmet loads with its
    // scene, which adds its parts to the database first.
    for (const std::string_view path : { "models/damaged_helmet/DamagedHelmet.gltf", "models/sci_fi_helmet/SciFiHelmet.gltf" })
    {
        const auto id = library->find(path);
        if (!id)
            return fail(std::format("'{}' has no ID in the database", path));
        aegis::world::World modelWorld;
        if (auto created = library->instantiateScene(modelWorld, *id); !created)
            return fail(std::format("Instantiating the scene of '{}': {}", path, describe(created.error())));
        std::set<std::uint64_t> entityIds;
        for (const auto handle : modelWorld.registry().view<aegis::StableId>())
            entityIds.insert(modelWorld.registry().get<aegis::StableId>(aegis::world::Entity{ handle }).value);

        std::ifstream stream{ assets::sidecarPath(paths::projectContent(paths::project()) / path), std::ios::binary };
        const std::string text{ std::istreambuf_iterator<char>{ stream }, std::istreambuf_iterator<char>{} };
        const auto sidecar = assets::parseSidecar(text);
        if (!sidecar)
            return fail(std::format("The sidecar of '{}': {}", path, assets::describe(sidecar.error())));
        std::set<std::uint64_t> recorded;
        for (const auto& [key, entityId] : sidecar->subAssets)
        {
            if (assets::SubAssetKeys::isEntityKey(key))
                recorded.insert(entityId.value);
        }
        if (entityIds.size() < 2 || entityIds != recorded)
            return fail(std::format("The scene of '{}' has {} entities; its sidecar records {} entity IDs, which must be theirs", path,
                entityIds.size(), recorded.size()));
    }

    // A script's AssetRef field read from a scene file is loaded, as a component's is, before its onCreate runs
    if (auto script = scripting::registerScript<TextureUser>(types, "TextureUser"); !script || !script->field("texture", &TextureUser::texture).status())
        return fail("Registering a script with an asset field failed");
    const auto sceneText = std::format(R"({{ "type": "Scene", "id": "00000000000000aa", "version": 1, "types": {{ "TextureUser": 1, "Transform": 1 }},
  "entities": [ {{ "id": "0000000000000001", "name": "User", "scripts": [ {{ "TextureUser": {{ "texture": "{:016x}" }} }} ] }} ] }})",
        assets::engine::checker.value);
    const auto scriptScene = serialize::parseScene(sceneText, types);
    if (!scriptScene)
        return fail(std::format("Parsing a scene with a script: {}", serialize::describe(scriptScene.error())));
    aegis::world::World scriptWorld;
    scriptWorld.addSystem<scripting::ScriptSystem>();
    const auto prepare = [&](const reflect::TypeInfo& type, void* object) { library->resolve(type, object); };
    if (auto created = serialize::instantiate(scriptWorld.registry(), types, *scriptScene, prepare); !created)
        return fail(std::format("Instantiating a scene with a script: {}", serialize::describe(created.error())));
    scriptWorld.update(1.0f / 60.0f);
    const auto userEntity = scriptWorld.registry().find(aegis::StableId{ 1 });
    const auto* user = dynamic_cast<const TextureUser*>(scriptWorld.registry().get<scripting::Scripts>(userEntity).entries.at(0).script.get());
    if (!user || !user->loadedAtCreate || user->texture.get() != library->loadTexture(assets::engine::checker).get())
        return fail("A script's asset field from a scene file must be loaded when its onCreate runs");

    // A requested material file loads in the background: its slot stays Pending until the texture it names has
    // published, then turns ready holding it. A library of its own, whose job system outlives it and whose uploads the
    // flush below submits.
    core::JobSystem jobs{ { .threads = 2 } };
    auto background = createLibrary(*m_device, types, &jobs);
    if (!background)
        return std::unexpected{ std::format("Asset library with a job system: {}", background.error()) };
    const auto materialFile = background->id("materials/brushed_metal.material");
    const auto albedoFile = background->id("materials/textures/brushed-metal.png");
    if (!materialFile || !albedoFile)
        return fail("The sample project has no brushed_metal.material or its brushed-metal.png");
    (void)background->takeReadied();
    const auto requested = background->request<assets::Material>(*materialFile);
    if (requested.state() != assets::AssetState::Pending)
        return fail("A requested material file must come back Pending");
    // The update in which each left Pending
    std::optional<std::size_t> albedoReadied, materialReadied;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{ 60 };
    for (std::size_t update = 0; background->jobsInFlight() != 0; ++update)
    {
        if (std::chrono::steady_clock::now() > deadline)
            return fail("A requested material file did not publish within 60 s");
        background->update();
        const auto readied = background->takeReadied().reloaded;
        if (!albedoReadied && std::ranges::contains(readied, *albedoFile))
            albedoReadied = update;
        if (!materialReadied && std::ranges::contains(readied, *materialFile))
            materialReadied = update;
        std::this_thread::sleep_for(std::chrono::milliseconds{ 1 });
    }
    if (requested.state() != assets::AssetState::Ready)
        return fail(std::format("A requested material file must turn ready: {}", requested.slot()->message));
    if (!albedoReadied || !materialReadied || *albedoReadied >= *materialReadied)
        return fail("A requested material file must stay Pending until the texture it names has published in an earlier update");
    const auto* albedo = requested->parameter<std::shared_ptr<assets::Texture>>(assets::pbr::albedoMap);
    const auto albedoTexture = background->loadTexture(*albedoFile);
    if (!albedo || !*albedo || albedoTexture.state() != assets::AssetState::Ready || albedo->get() != albedoTexture.get())
        return fail("A requested material file's albedoMap must be the texture its ID loads");
    if (auto result = flushAndWait(); !result)
        return result;

    // Under an upload budget ('budget' names it) a requested model uploads part by part, one update and flush per frame,
    // and its parts stay Pending until the update that publishes the whole model.
    // @return The updates that uploaded a part of it and published nothing.
    constexpr std::string_view spheresPath{ "models/metal_rough_spheres/MetalRoughSpheres.gltf" };
    const auto uploadPartByPart = [&](AssetLibrary& budgeted, std::string_view budget) -> std::expected<std::size_t, std::string> {
        const auto spheresFile = budgeted.find(spheresPath);
        if (!spheresFile)
            return std::unexpected{ std::format("'{}' has no ID in the database", spheresPath) };
        (void)budgeted.takeReadied();
        const auto spheres = budgeted.request<assets::Model>(*spheresFile);
        // The mesh and material parts its sidecar names, which the request reserved
        std::vector<std::pair<assets::AssetId, std::function<assets::AssetState()>>> spheresParts;
        for (const auto& entry : budgeted.store().entries())
        {
            if (entry.path != spheresPath || entry.key.empty())
                continue;
            if (entry.type == assets::StaticMesh::assetType)
                spheresParts.emplace_back(entry.id, [part = budgeted.reserve<assets::StaticMesh>(entry.id)] { return part.state(); });
            else if (entry.type == assets::Material::assetType)
                spheresParts.emplace_back(entry.id, [part = budgeted.reserve<assets::Material>(entry.id)] { return part.state(); });
        }
        if (spheresParts.size() < 2)
            return std::unexpected{ std::format("The sidecar of '{}' must name its mesh and material parts", spheresPath) };
        std::size_t partialUpdates{ 0 };             // Updates that queued uploads and published nothing: a part of the model
        std::optional<rhi::TimelineValue> lastBatch; // Of the last flush that submitted a batch
        const auto spheresDeadline = std::chrono::steady_clock::now() + std::chrono::seconds{ 60 };
        while (budgeted.jobsInFlight() != 0)
        {
            if (std::chrono::steady_clock::now() > spheresDeadline)
                return std::unexpected{ std::format("A requested model under {} did not publish within 60 s", budget) };
            const auto before = m_device->queuedUploadBytes();
            budgeted.update();
            const auto queued = m_device->queuedUploadBytes() - before;
            auto flushed = m_device->flushUploads();
            if (!flushed)
                return std::unexpected{ std::format("Flushing the uploads of an update: {}", rhi::describe(flushed.error())) };
            if (*flushed)
                lastBatch = **flushed;
            const auto readied = budgeted.takeReadied().reloaded;
            const bool published = std::ranges::contains(readied, *spheresFile);
            if (!published && spheres.state() != assets::AssetState::Pending)
                return std::unexpected{ std::format("A model under {} must stay Pending until the update that publishes it", budget) };
            for (const auto& [id, state] : spheresParts)
            {
                if (!published && state() != assets::AssetState::Pending)
                    return std::unexpected{ std::format("A part of a model under {} must stay Pending until the model publishes", budget) };
                if (published && (state() != assets::AssetState::Ready || !std::ranges::contains(readied, id)))
                    return std::unexpected{ std::format("A part of a model under {} must turn ready in the update that publishes the model", budget) };
            }
            if (!published && readied.empty() && queued != 0)
                ++partialUpdates;
            std::this_thread::sleep_for(std::chrono::milliseconds{ 1 });
        }
        if (spheres.state() != assets::AssetState::Ready)
            return std::unexpected{ std::format("A requested model under {} must turn ready: {}", budget, spheres.slot()->message) };
        if (partialUpdates == 0)
            return std::unexpected{ std::format("A requested model under {} must upload over more than one update", budget) };
        if (lastBatch)
            (void)m_device->graphicsQueue().wait(*lastBatch);
        return partialUpdates;
    };

    auto budgeted = createLibrary(*m_device, types, &jobs, { .bytes = 1024 * 1024 });
    if (!budgeted)
        return std::unexpected{ std::format("Asset library with a 1 MB upload budget: {}", budgeted.error()) };
    const auto byBytes = uploadPartByPart(*budgeted, "a 1 MB upload budget");
    if (!byBytes)
        return std::unexpected{ byBytes.error() };

    // With no upload time, an update uploads only its first part, whatever the byte budget (the default, which holds
    // the whole model): the time limit alone spreads the model over updates.
    auto timed = createLibrary(*m_device, types, &jobs, { .time = std::chrono::microseconds{ 0 } });
    if (!timed)
        return std::unexpected{ std::format("Asset library with no upload time: {}", timed.error()) };
    const auto byTime = uploadPartByPart(*timed, "no upload time");
    if (!byTime)
        return std::unexpected{ byTime.error() };

    // Under a budget a requested environment starts its bake in the update that uploads its equirectangular texture, and
    // publishes in a later one once the GPU is done (the CPU doesn't wait for it), with its baked cube
    constexpr std::string_view skyPath{ "environments/KloppenheimSky.hdr" };
    const auto skyFile = budgeted->find(skyPath);
    if (!skyFile)
        return std::unexpected{ std::format("'{}' has no ID in the database", skyPath) };
    (void)budgeted->takeReadied();
    const auto sky = budgeted->request<assets::Environment>(*skyFile);
    std::size_t skyUpdates{ 0 };
    std::optional<rhi::TimelineValue> skyBatch;
    const auto skyDeadline = std::chrono::steady_clock::now() + std::chrono::seconds{ 60 };
    while (budgeted->jobsInFlight() != 0)
    {
        if (std::chrono::steady_clock::now() > skyDeadline)
            return std::unexpected{ "A requested environment under a budget did not publish within 60 s" };
        const auto before = m_device->queuedUploadBytes();
        budgeted->update();
        const auto queued = m_device->queuedUploadBytes() - before;
        auto flushed = m_device->flushUploads();
        if (!flushed)
            return std::unexpected{ std::format("Flushing the uploads of an update: {}", rhi::describe(flushed.error())) };
        if (*flushed)
            skyBatch = **flushed;
        ++skyUpdates;
        // The update that uploads the equirectangular texture starts the bake, and does not wait for it
        if (queued != 0 && std::ranges::contains(budgeted->takeReadied().reloaded, *skyFile))
            return std::unexpected{ "A requested environment under a budget must not publish in the update that starts its bake" };
        std::this_thread::sleep_for(std::chrono::milliseconds{ 1 });
    }
    if (sky.state() != assets::AssetState::Ready || !sky->skybox || m_device->get(sky->skybox->image()).extent().x != 512)
        return std::unexpected{ std::format("A requested environment under a budget must turn ready with its 512 cube: {}", sky.slot()->message) };
    if (skyBatch)
        (void)m_device->graphicsQueue().wait(*skyBatch);

    std::println("Asset library verified: one load per ID, {} mesh parts and the textures shared by ID, engine content, fallbacks, "
                 "model entity IDs in the sidecar, a script's asset field loaded from a scene file, a requested material file "
                 "published after its texture, a model published after {} updates of its parts under a 1 MB upload budget and "
                 "after {} with no upload time, a requested environment baked and published after {} updates",
        parts, *byBytes + 1, *byTime + 1, skyUpdates);
    return {};
}
}
