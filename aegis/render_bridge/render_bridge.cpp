module;

#include <cassert>

// Only the ECS headers: entt.hpp pulls in entt::meta, which crashes clang -O3 against libstdc++
#include <entt/entity/entity.hpp>
#include <entt/entity/registry.hpp>
#include <entt/entity/view.hpp>

module aegis.render_bridge;
import std;
import aegis.animation;
import aegis.assets;
import aegis.core;
import aegis.math;
import aegis.render_graph;
import aegis.render_passes.scene;
import aegis.rhi;
import aegis.world;

namespace aegis
{
namespace
{
// Warns once per skeleton, the first time its pose's 'palette' (render_passes::detail::jointPalette) mirrors a joint:
// a skin matrix whose 3x3 part has a negative determinant turns its triangles over, which skinning, a vertex at a time,
// cannot wind back (docs/adr/0006-preserve-mirrored-transforms.md). 'warned' holds the skeletons warned about.
auto warnIfMirrored(std::set<std::weak_ptr<assets::Skeleton>, std::owner_less<>>& warned, const std::shared_ptr<assets::Skeleton>& skeleton,
    std::span<const math::Float3x4> palette) -> void
{
    const auto mirrored = std::ranges::find_if(palette, [](const math::Float3x4& joint) { return math::determinant(math::Float3x3{ joint }) < 0.0f; });
    if (mirrored == palette.end() || !warned.insert(skeleton).second)
        return;
    const auto& joint = skeleton->joints[static_cast<std::size_t>(mirrored - palette.begin())];
    log::warn("InstanceBridge: skeleton '{}' mirrors joint '{}' in its pose, so the triangles it skins turn over and are drawn "
              "as back faces; a two-sided material draws them (logged once per skeleton)",
        skeleton->name, joint.name);
}

auto descriptorOf(const std::shared_ptr<assets::Texture>& texture) -> std::optional<rhi::TextureDescriptor>
{
    if (!texture)
        return std::nullopt;
    return texture->descriptor();
}
}

// Instance bridge ------------------------------------------------------------------------------------

InstanceBridge::InstanceBridge(render_passes::InstanceStore& store) :
    m_store{ store }
{
}

InstanceBridge::~InstanceBridge()
{
    disconnect();
}

auto InstanceBridge::connect(world::Registry& registry) -> void
{
    disconnect();
    m_store.clear();
    m_syncedVersion.reset();
    m_dirty.clear();
    m_registry = &registry;

    for (auto&& [entity, renderer] : registry.view<MeshRenderer>().each())
        registry.getOrAdd<RenderInstance>(world::Entity{ entity }) = {};
    for (auto&& [entity, renderer] : registry.view<animation::SkinnedMeshRenderer>().each())
        registry.getOrAdd<SkinnedRenderInstance>(world::Entity{ entity }) = {};

    registry.onConstruct<MeshRenderer>().connect<&InstanceBridge::onRendererConstruct>(this);
    registry.onDestroy<MeshRenderer>().connect<&InstanceBridge::onRendererDestroy>(this);
    registry.onDestroy<RenderInstance>().connect<&InstanceBridge::onInstanceDestroy>(this);
    registry.onConstruct<animation::SkinnedMeshRenderer>().connect<&InstanceBridge::onSkinnedConstruct>(this);
    registry.onDestroy<animation::SkinnedMeshRenderer>().connect<&InstanceBridge::onSkinnedDestroy>(this);
    registry.onDestroy<SkinnedRenderInstance>().connect<&InstanceBridge::onSkinnedInstanceDestroy>(this);
    registry.onConstruct<DynamicTag>().connect<&InstanceBridge::onDynamicConstruct>(this);
    registry.onDestroy<DynamicTag>().connect<&InstanceBridge::onDynamicDestroy>(this);
    registry.invalidateStatic();
}

auto InstanceBridge::disconnect() -> void
{
    if (!m_registry)
        return;

    m_registry->onConstruct<MeshRenderer>().disconnect(this);
    m_registry->onDestroy<MeshRenderer>().disconnect(this);
    m_registry->onDestroy<RenderInstance>().disconnect(this);
    m_registry->onConstruct<animation::SkinnedMeshRenderer>().disconnect(this);
    m_registry->onDestroy<animation::SkinnedMeshRenderer>().disconnect(this);
    m_registry->onDestroy<SkinnedRenderInstance>().disconnect(this);
    m_registry->onConstruct<DynamicTag>().disconnect(this);
    m_registry->onDestroy<DynamicTag>().disconnect(this);

    // The ids name instances of the store, which is emptied with them.
    std::vector<entt::entity> tracked;
    for (auto&& [entity, instance] : m_registry->view<RenderInstance>().each())
        tracked.push_back(entity);
    for (const auto entity : tracked)
        m_registry->remove<RenderInstance>(world::Entity{ entity });
    tracked.clear();
    for (auto&& [entity, instance] : m_registry->view<SkinnedRenderInstance>().each())
        tracked.push_back(entity);
    for (const auto entity : tracked)
        m_registry->remove<SkinnedRenderInstance>(world::Entity{ entity });
    m_store.clear();
    m_dirty.clear();
    m_registry = nullptr;
}

auto InstanceBridge::sync() -> void
{
    if (!m_registry)
        return;

    const auto version = m_registry->staticVersion();
    const bool readAll = m_syncedVersion != version;
    m_syncedVersion = version;
    m_staticReads = 0;

    // The tags are taken on a full read too, so none is left over for the next sync.
    for (const auto entity : m_registry->view<RenderDirtyTag>())
        m_dirty.push_back(entity);
    std::ranges::sort(m_dirty);
    const auto [duplicates, end] = std::ranges::unique(m_dirty);
    m_dirty.erase(duplicates, end);
    for (const auto id : m_dirty)
    {
        const world::Entity entity{ id };
        if (!m_registry->valid(entity)) // Destroyed since
            continue;
        if (m_registry->has<RenderDirtyTag>(entity))
            m_registry->remove<RenderDirtyTag>(entity);
        if (readAll || m_registry->has<DynamicTag>(entity) ||
            !m_registry->has<RenderInstance, MeshRenderer, GlobalTransform>(entity))
            continue;
        refresh(m_registry->get<RenderInstance>(entity), m_registry->get<MeshRenderer>(entity),
            m_registry->get<GlobalTransform>(entity), false);
        ++m_staticReads;
    }
    m_dirty.clear();

    if (readAll)
    {
        auto statics = m_registry->view<RenderInstance, MeshRenderer, GlobalTransform>(entt::exclude<DynamicTag>);
        for (auto&& [entity, instance, renderer, transform] : statics.each())
        {
            refresh(instance, renderer, transform, false);
            ++m_staticReads;
        }
    }
    // DynamicTag is empty, so the view's each() does not yield it.
    auto dynamics = m_registry->view<RenderInstance, MeshRenderer, GlobalTransform, DynamicTag>();
    for (auto&& [entity, instance, renderer, transform] : dynamics.each())
        refresh(instance, renderer, transform, true);
    for (auto&& [entity, instance] : m_registry->view<SkinnedRenderInstance>().each())
        refreshSkinned(instance, entity);

    if (auto synced = m_store.syncVariants(); !synced)
        warnOnce(synced.error());
}

auto InstanceBridge::refresh(RenderInstance& instance, const MeshRenderer& renderer,
    const GlobalTransform& transform, bool dynamic) -> void
{
    if (!renderer.mesh || !renderer.material)
    {
        if (instance.id)
            m_store.remove(*instance.id);
        instance.id.reset();
        return;
    }

    const auto model = render_passes::detail::toModelRows(transform.matrix);
    if (instance.id)
    {
        // Most instances are the same as at the last sync: compare before copying the shared pointers. A material
        // whose variant changed has had its instances moved already (InstanceStore::syncVariants).
        const auto& current = m_store.get(*instance.id);
        if (current.mesh.get() == renderer.mesh.get() && current.material.get() == renderer.material.get() &&
            render_passes::detail::sameModel(current.model, model))
            return;
    }

    store(instance.id,
        render_passes::Instance{
            .model = model,
            .mesh = renderer.mesh.shared(),
            .material = renderer.material.shared(),
        },
        renderer.material->variant(), dynamic);
}

auto InstanceBridge::refreshSkinned(SkinnedRenderInstance& instance, entt::entity entity) -> void
{
    const auto& renderer = m_registry->get<animation::SkinnedMeshRenderer>(world::Entity{ entity });
    const auto poseEntity = m_registry->find(renderer.pose);
    const auto* pose = poseEntity && m_registry->has<animation::Pose, GlobalTransform>(poseEntity)
                           ? &m_registry->get<animation::Pose>(poseEntity)
                           : nullptr;
    // A pose is built for its skeleton by the AnimationSystem's update, before the sync.
    const bool posed = pose && pose->builtFor && pose->matrices.size() == pose->builtFor->joints.size();
    const auto drop = [&] {
        if (instance.id)
            m_store.remove(*instance.id);
        instance.id.reset();
    };
    if (!posed)
    {
        drop();
        return;
    }

    // Checked before the mesh: the pose mirrors whatever it skins, and a mesh still loading is warned about early.
    auto palette = render_passes::detail::jointPalette(pose->matrices, *pose->builtFor);
    warnIfMirrored(m_mirrorWarned, pose->builtFor, palette);
    if (!renderer.mesh || !renderer.material)
    {
        drop();
        return;
    }

    store(instance.id,
        render_passes::Instance{
            .model = render_passes::detail::toModelRows(m_registry->get<GlobalTransform>(poseEntity).matrix),
            .mesh = renderer.mesh.shared(),
            .material = renderer.material.shared(),
            .skeleton = pose->builtFor,
            .palette = std::move(palette),
        },
        renderer.material->variant(), true);
}

auto InstanceBridge::store(std::optional<render_passes::InstanceId>& id, render_passes::Instance drawn,
    const assets::MaterialVariant& variant, bool dynamic) -> void
{
    std::expected<void, render_graph::Error> stored;
    if (id)
    {
        stored = m_store.update(*id, std::move(drawn), variant);
    }
    else if (auto added = m_store.add(std::move(drawn), variant, dynamic))
    {
        id = *added;
    }
    else
    {
        stored = std::unexpected{ added.error() };
    }

    if (!stored)
        warnOnce(stored.error());
}

auto InstanceBridge::warnOnce(const render_graph::Error& error) -> void
{
    if (m_warned)
        return;
    log::warn("InstanceBridge: renderers are not drawn as they are, or with their material's old variant (logged once): {}",
        describe(error));
    m_warned = true;
}

auto InstanceBridge::setDynamic(entt::registry& registry, entt::entity entity, bool dynamic) -> void
{
    if (const auto* instance = registry.try_get<RenderInstance>(entity); instance && instance->id)
        m_store.setDynamic(*instance->id, dynamic);
    // A dynamic instance is read every sync; one that became static is read once more, as it is now.
    if (!dynamic)
        m_dirty.push_back(entity);
}

auto InstanceBridge::onRendererConstruct(entt::registry& registry, entt::entity entity) -> void
{
    registry.emplace<RenderInstance>(entity);
    // The next sync() adds it: every frame for a dynamic entity, and from the dirty list for a static one, after
    // the TransformSystem computed its global transform.
    if (!registry.all_of<DynamicTag>(entity))
    {
        m_registry->markStaticDirty(world::Entity{ entity });
        m_dirty.push_back(entity);
    }
}

auto InstanceBridge::onRendererDestroy(entt::registry& registry, entt::entity entity) -> void
{
    // Already gone if the entity is being destroyed and its RenderInstance went first. Removing it removes the
    // instance (onInstanceDestroy).
    registry.remove<RenderInstance>(entity);
}

auto InstanceBridge::onInstanceDestroy(entt::registry& registry, entt::entity entity) -> void
{
    if (const auto& id = registry.get<RenderInstance>(entity).id)
        m_store.remove(*id);
}

auto InstanceBridge::onSkinnedConstruct(entt::registry& registry, entt::entity entity) -> void
{
    // Dynamic: the next sync() adds it, as every sync reads it.
    registry.emplace<SkinnedRenderInstance>(entity);
}

auto InstanceBridge::onSkinnedDestroy(entt::registry& registry, entt::entity entity) -> void
{
    // Removing it removes the instance (onSkinnedInstanceDestroy), as for a MeshRenderer.
    registry.remove<SkinnedRenderInstance>(entity);
}

auto InstanceBridge::onSkinnedInstanceDestroy(entt::registry& registry, entt::entity entity) -> void
{
    if (const auto& id = registry.get<SkinnedRenderInstance>(entity).id)
        m_store.remove(*id);
}

auto InstanceBridge::onDynamicConstruct(entt::registry& registry, entt::entity entity) -> void
{
    setDynamic(registry, entity, true);
}

auto InstanceBridge::onDynamicDestroy(entt::registry& registry, entt::entity entity) -> void
{
    setDynamic(registry, entity, false);
}

// Frame scene ----------------------------------------------------------------------------------------

auto extractFrameScene(world::World& world, const render_passes::InstanceStore& instances, float deltaSeconds,
    const assets::Environment* fallbackSky) -> render_passes::FrameScene
{
    using render_passes::FrameScene;
    auto& registry = world.registry();
    FrameScene scene{ .instances = instances, .deltaSeconds = deltaSeconds };

    auto& view = scene.views.emplace_back(FrameScene::View{ .name = std::string{ render_passes::names::mainView } });
    if (const auto camera = world.mainCamera(); camera && registry.has<CameraMatrices, GlobalTransform>(camera))
    {
        const auto& matrices = registry.get<CameraMatrices>(camera);
        view.camera = FrameScene::Camera{
            .view = matrices.view,
            .projection = matrices.projection,
            .position = registry.get<GlobalTransform>(camera).location(),
        };
    }
    if (const auto camera = world.mainCamera(); camera && registry.has<PostProcess>(camera))
    {
        const auto& settings = registry.get<PostProcess>(camera);
        scene.postProcess = FrameScene::PostProcess{
            .toneMapping = settings.toneMapping == ToneMapping::Reinhard ? render_passes::ToneMapping::Reinhard
                                                                         : render_passes::ToneMapping::Aces,
            .exposureMode = settings.exposureMode == ExposureMode::Auto ? render_passes::ExposureMode::Auto
                                                                        : render_passes::ExposureMode::Manual,
            .exposure = settings.exposure,
            .exposureCompensation = settings.exposureCompensation,
            .minExposure = settings.minExposure,
            .maxExposure = settings.maxExposure,
            .adaptationSpeedUp = settings.adaptationSpeedUp,
            .adaptationSpeedDown = settings.adaptationSpeedDown,
            .gamma = settings.gamma,
            .bloomIntensity = settings.bloomIntensity,
            .bloomThreshold = settings.bloomThreshold,
            .bloomSoftThreshold = settings.bloomSoftThreshold,
        };
    }
    if (const auto ambient = world.ambientLight(); ambient && registry.has<AmbientLight>(ambient))
    {
        const auto& light = registry.get<AmbientLight>(ambient);
        scene.ambientLight = FrameScene::AmbientLight{ .color = light.color, .intensity = light.intensity };
    }
    if (const auto directional = world.directionalLight();
        directional && registry.has<DirectionalLight, GlobalTransform>(directional))
    {
        const auto& light = registry.get<DirectionalLight>(directional);
        scene.directionalLight = FrameScene::DirectionalLight{
            .color = light.color,
            .intensity = light.intensity,
            .direction = registry.get<GlobalTransform>(directional).forward(),
            .shadowDistance = light.shadowDistance,
            .shadowBias = light.shadowBias,
            .shadowCascades = light.shadowCascades,
            .shadowSplitLambda = light.shadowSplitLambda,
        };
    }
    for (auto&& [entity, transform, light] : registry.view<GlobalTransform, PointLight>().each())
    {
        scene.pointLights.push_back({
            .position = transform.location(),
            .color = light.color,
            .intensity = light.intensity,
            .range = light.range,
            .scale = math::length(math::Float3{ transform.matrix.column(0) }),
            .castsShadows = light.castsShadows,
            .shadowBias = light.shadowBias,
        });
    }
    for (auto&& [entity, transform, light] : registry.view<GlobalTransform, SpotLight>().each())
    {
        scene.spotLights.push_back({
            .position = transform.location(),
            .direction = transform.forward(),
            .color = light.color,
            .intensity = light.intensity,
            .range = light.range,
            .innerConeAngle = light.innerConeAngle,
            .outerConeAngle = light.outerConeAngle,
            .castsShadows = light.castsShadows,
            .shadowBias = light.shadowBias,
        });
    }
    if (const auto sky = registry.first<Sky>())
    {
        if (const auto* environment = skyEnvironment(registry.get<Sky>(sky), fallbackSky))
        {
            scene.environment = {
                .irradiance = descriptorOf(environment->irradiance),
                .prefiltered = descriptorOf(environment->prefiltered),
                .skybox = descriptorOf(environment->skybox),
            };
        }
    }
    return scene;
}

auto skyEnvironment(const Sky& sky, const assets::Environment* fallbackSky) -> const assets::Environment*
{
    // No environment named, or a pending slot (a load that finishes later), not a reference without a slot, which no
    // load fills
    const auto& ref = sky.environment;
    const bool none = !ref.id().valid();
    const bool pending = ref.slot() && ref.state() == assets::AssetState::Pending;
    if ((none || pending) && fallbackSky)
        return fallbackSky;
    return ref.get();
}

// Worlds ---------------------------------------------------------------------------------------------

Worlds::Worlds(Setup setup) :
    m_setup{ std::move(setup) }
{
}

Worlds::~Worlds() = default;

auto Worlds::create() -> world::World&
{
    auto& entry = *m_entries.emplace_back(std::make_unique<Entry>());
    entry.bridge.connect(entry.world.registry());
    m_setup(entry.world);
    return entry.world;
}

auto Worlds::destroy(world::World& world) -> void
{
    const auto found = std::ranges::find(m_entries, &world, [](const auto& entry) { return &entry->world; });
    assert(found != m_entries.end() && "Worlds::destroy: not one of these worlds");
    m_entries.erase(found);
}

auto Worlds::reset(world::World& world) -> void
{
    [[maybe_unused]] const auto& found = entry(world); // Asserts the world is one of these
    world.reset();
    m_setup(world);
}

auto Worlds::update(world::World& world, float deltaSeconds, world::UpdateMode mode) -> void
{
    [[maybe_unused]] const auto& found = entry(world); // Asserts the world is one of these
    if (!world.begun())
        world.begin(mode);
    world.update(deltaSeconds, mode);
}

auto Worlds::sync(world::World& world) -> void
{
    entry(world).bridge.sync();
}

auto Worlds::contains(const world::World& world) const -> bool
{
    return std::ranges::any_of(m_entries, [&world](const auto& entry) { return &entry->world == &world; });
}

auto Worlds::all() -> std::vector<world::World*>
{
    std::vector<world::World*> worlds;
    worlds.reserve(m_entries.size());
    for (const auto& entry : m_entries)
        worlds.push_back(&entry->world);
    return worlds;
}

auto Worlds::instances(const world::World& world) -> render_passes::InstanceStore&
{
    return entry(world).instances;
}

auto Worlds::entry(const world::World& world) -> Entry&
{
    const auto found = std::ranges::find(m_entries, &world, [](const auto& entry) -> const world::World* { return &entry->world; });
    assert(found != m_entries.end() && "Worlds: not one of these worlds");
    return **found;
}
}
