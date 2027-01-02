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
import aegis.particles;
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

// The descriptor and size of the color lookup table 'lut' names: none while it is pending, failed or of an extent that
// holds no table, the last logged once per asset
auto colorLutOf(const assets::AssetRef<assets::Texture>& lut) -> std::pair<std::optional<rhi::TextureDescriptor>, std::uint32_t>
{
    if (lut.state() != assets::AssetState::Ready || !lut)
        return { std::nullopt, 0 };
    const auto extent = lut->extent();
    const auto size = render_passes::colorLutSize(extent);
    if (!size)
    {
        // Main thread only (docs/adr/0014-main-thread-owns-the-device.md), as resolvePostProcess is
        static std::unordered_set<assets::AssetId> warned;
        if (warned.insert(lut.id()).second)
        {
            log::warn("Color lookup table {} is {}x{}, not an N²×N image with N from {} to {}: rendering without it",
                lut.id(), extent.x, extent.y, render_passes::colorLutMinSize, render_passes::colorLutMaxSize);
        }
        return { std::nullopt, 0 };
    }
    return { lut->descriptor(), *size };
}

auto frameSceneBlend(SpriteBlend blend) -> render_passes::SpriteBlend
{
    switch (blend)
    {
    case SpriteBlend::Alpha: return render_passes::SpriteBlend::Alpha;
    case SpriteBlend::Additive: return render_passes::SpriteBlend::Additive;
    case SpriteBlend::Premultiplied: return render_passes::SpriteBlend::Premultiplied;
    }
    std::unreachable();
}

// Adds a sprite for each of an emitter's live 'particles', its look by its age over its lifetime
auto addParticles(std::vector<render_passes::FrameScene::Sprite>& sprites, const particles::ParticleEmitter& emitter,
    const particles::EmitterPose& pose, std::span<const particles::Particle> live) -> void
{
    const auto texture = descriptorOf(emitter.texture.shared());
    const auto blend = frameSceneBlend(emitter.blend);
    const float intensity = std::max(emitter.intensity, 0.0f);
    const auto columns = std::max(emitter.flipbookColumns, 1u);
    const math::Float2 frameSize{ 1.0f / static_cast<float>(columns), 1.0f / static_cast<float>(std::max(emitter.flipbookRows, 1u)) };
    for (const auto& particle : live)
    {
        const float life = particle.age / particle.lifetime;
        const auto color = math::lerp(emitter.startColor, emitter.endColor, life);
        const float size = std::lerp(emitter.startSize, emitter.endSize, life);
        const auto velocity = emitter.worldSpace ? particle.velocity : pose.rotation * particle.velocity;
        const float speed = math::length(velocity);
        const bool stretched = emitter.stretch > 0.0f && speed > 0.0f;
        sprites.push_back({
            .position = emitter.worldSpace ? particle.position : pose.location + pose.rotation * particle.position,
            .axis = stretched ? velocity / speed : math::Float3{ 0.0f },
            .size = { size, stretched ? size + speed * emitter.stretch : size },
            .color = math::Float4{ color.xyz() * intensity, color.w },
            .uvRect = {
                static_cast<float>(particle.frame % columns) * frameSize.x,
                static_cast<float>(particle.frame / columns) * frameSize.y,
                frameSize.x,
                frameSize.y,
            },
            .texture = texture,
            .blend = blend,
        });
    }
}

// The entities the world hides, sorted: those with a Hidden and everything below them. None in a world that began in Edit,
// and nothing to look for in one without the component.
auto hiddenEntities(const world::Registry& registry) -> std::vector<entt::entity>
{
    std::vector<entt::entity> entities;
    if (registry.time().beganIn != world::UpdateMode::Play)
        return entities;
    for (const auto hidden : registry.view<Hidden>())
    {
        for (const auto entity : registry.subtree(world::Entity{ hidden }))
            entities.push_back(entity.id());
    }
    // One hidden entity below another lists what is below it twice
    std::ranges::sort(entities);
    const auto [duplicates, end] = std::ranges::unique(entities);
    entities.erase(duplicates, end);
    return entities;
}

// The tint of each renderer on or below an entity with a Tint, sorted by entity: the nearest Tint's. Any other renderer has
// the neutral one.
auto resolveTints(const world::Registry& registry) -> std::vector<std::pair<entt::entity, render_passes::InstanceTint>>
{
    std::vector<std::pair<entt::entity, render_passes::InstanceTint>> tints;
    std::vector<world::Entity> stack;
    for (auto&& [tinted, tint] : registry.view<Tint>().each())
    {
        const auto packed = render_passes::toInstanceTint(tint.color, tint.emissive);
        stack.push_back(world::Entity{ tinted });
        while (!stack.empty())
        {
            const auto entity = stack.back();
            stack.pop_back();
            if (registry.has<RenderInstance>(entity) || registry.has<SkinnedRenderInstance>(entity))
                tints.emplace_back(entity.id(), packed);
            // One with a Tint of its own is walked from there, so no entity is listed twice
            for (const auto child : registry.children(entity))
            {
                if (!registry.has<Tint>(child))
                    stack.push_back(child);
            }
        }
    }
    std::ranges::sort(tints, {}, &std::pair<entt::entity, render_passes::InstanceTint>::first);
    return tints;
}

// Adds the world's decals in the order they draw in, without those of the 'hidden' entities (hiddenEntities)
auto addDecals(std::vector<render_passes::FrameScene::Decal>& decals, world::Registry& registry, std::span<const entt::entity> hidden) -> void
{
    std::vector<std::pair<entt::entity, render_passes::FrameScene::Decal>> found;
    for (auto&& [entity, transform, decal] : registry.view<GlobalTransform, Decal>().each())
    {
        // A box without a volume holds nothing and its matrix has no inverse
        if (!decal.material || !std::isnormal(math::determinant(transform.matrix)) || std::ranges::binary_search(hidden, entity))
            continue;
        found.emplace_back(entity, render_passes::FrameScene::Decal{
                                       .model = transform.matrix,
                                       .inverseModel = math::affineInverse(transform.matrix),
                                       .material = decal.material.shared(),
                                       .opacity = decal.opacity,
                                       .angleFade = decal.angleFade,
                                       .order = decal.order,
                                   });
    }
    std::ranges::sort(found, {}, [](const auto& entry) { return std::pair{ entry.second.order, entt::to_integral(entry.first) }; });
    decals.append_range(found | std::views::values | std::views::as_rvalue);
}

auto frameScenePostProcess(const PostProcess& settings) -> render_passes::FrameScene::PostProcess
{
    const auto [colorLut, colorLutSize] = colorLutOf(settings.colorLut);
    return render_passes::FrameScene::PostProcess{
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
        .temperature = settings.temperature,
        .tint = settings.tint,
        .colorFilter = settings.colorFilter,
        .contrast = settings.contrast,
        .saturation = settings.saturation,
        .colorLut = colorLut,
        .colorLutSize = colorLutSize,
        .colorLutIntensity = settings.colorLutIntensity,
        .vignetteIntensity = settings.vignetteIntensity,
        .vignetteSmoothness = settings.vignetteSmoothness,
    };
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
    m_viewModelStatics.clear();
    m_hidden.clear();
    m_tints.clear();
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
    m_viewModelStatics.clear();
    m_hidden.clear();
    m_tints.clear();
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
    updateHidden();
    updateViewModelStatics();
    updateTints();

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
        if (readAll || m_registry->has<DynamicTag>(entity) || std::ranges::binary_search(m_viewModelStatics, id) || isHidden(id) ||
            !m_registry->has<RenderInstance, MeshRenderer, GlobalTransform>(entity))
            continue;
        refresh(m_registry->get<RenderInstance>(entity), m_registry->get<MeshRenderer>(entity),
            m_registry->get<GlobalTransform>(entity), tintOf(id), false);
        ++m_staticReads;
    }
    m_dirty.clear();

    if (readAll)
    {
        auto statics = m_registry->view<RenderInstance, MeshRenderer, GlobalTransform>(entt::exclude<DynamicTag>);
        for (auto&& [entity, instance, renderer, transform] : statics.each())
        {
            if (std::ranges::binary_search(m_viewModelStatics, entity) || isHidden(entity))
                continue;
            refresh(instance, renderer, transform, tintOf(entity), false);
            ++m_staticReads;
        }
    }
    else
    {
        // After the tagged ones, which are up to date by now and so are not read twice
        refreshWrittenStatics();
    }
    // DynamicTag is empty, so the view's each() does not yield it.
    auto dynamics = m_registry->view<RenderInstance, MeshRenderer, GlobalTransform, DynamicTag>();
    for (auto&& [entity, instance, renderer, transform] : dynamics.each())
    {
        if (!isHidden(entity))
            refresh(instance, renderer, viewModelTransform(*m_registry, world::Entity{ entity }, transform), tintOf(entity), true);
    }
    for (const auto id : m_viewModelStatics)
    {
        if (isHidden(id))
            continue;
        const world::Entity entity{ id };
        refresh(m_registry->get<RenderInstance>(entity), m_registry->get<MeshRenderer>(entity), viewModelTransform(*m_registry, entity), tintOf(id), true);
    }
    for (auto&& [entity, instance] : m_registry->view<SkinnedRenderInstance>().each())
    {
        if (!isHidden(entity))
            refreshSkinned(instance, entity);
    }

    if (auto synced = m_store.syncVariants(); !synced)
        warnOnce(synced.error());

    std::vector<std::shared_ptr<const assets::Material>> decalMaterials;
    for (auto&& [entity, decal] : m_registry->view<Decal>().each())
    {
        if (decal.material)
            decalMaterials.push_back(decal.material.shared());
    }
    m_store.holdMaterials(std::move(decalMaterials));
}

auto InstanceBridge::refreshWrittenStatics() -> void
{
    // Over every renderer in every frame: what only a written one needs is looked up once it differs
    for (auto&& [id, instance, renderer] : m_registry->view<RenderInstance, MeshRenderer>().each())
    {
        if (isUpToDate(instance, renderer))
            continue;
        const world::Entity entity{ id };
        if (m_registry->has<DynamicTag>(entity) || std::ranges::binary_search(m_viewModelStatics, id) || isHidden(id) || !m_registry->has<GlobalTransform>(entity))
            continue;
        refresh(instance, renderer, m_registry->get<GlobalTransform>(entity), tintOf(id), false);
        ++m_staticReads;
    }
}

auto InstanceBridge::isUpToDate(const RenderInstance& instance, const MeshRenderer& renderer) -> bool
{
    const auto* mesh = renderer.mesh.get();
    const auto* material = renderer.material.get();
    if (!mesh || !material)
        return !instance.id;
    return instance.mesh == mesh && instance.material == material;
}

auto InstanceBridge::updateHidden() -> void
{
    m_hidden = hiddenEntities(*m_registry);
    // Without an instance, a renderer that shows again is one the passes of sync() add: the dynamic ones read each, and
    // refreshWrittenStatics finds a static one, as one whose mesh has loaded
    for (const auto id : m_hidden)
    {
        const world::Entity entity{ id };
        if (m_registry->has<RenderInstance>(entity))
        {
            auto& instance = m_registry->get<RenderInstance>(entity);
            if (instance.id)
                m_store.remove(*instance.id);
            instance = {};
        }
        if (m_registry->has<SkinnedRenderInstance>(entity))
        {
            auto& instance = m_registry->get<SkinnedRenderInstance>(entity);
            if (instance.id)
                m_store.remove(*instance.id);
            instance = {};
        }
    }
}

auto InstanceBridge::isHidden(entt::entity entity) const -> bool
{
    return std::ranges::binary_search(m_hidden, entity);
}

auto InstanceBridge::updateTints() -> void
{
    const auto previous = std::exchange(m_tints, resolveTints(*m_registry));
    // The static instances drawn with another tint than theirs now are read again, those that lost it included. The others
    // are read in every sync, and a renderer without an instance takes its tint when it gets one.
    for (const auto* entries : { &previous, &std::as_const(m_tints) })
    {
        for (const auto id : *entries | std::views::keys)
        {
            const world::Entity entity{ id };
            if (!m_registry->valid(entity) || !m_registry->has<RenderInstance>(entity))
                continue;
            const auto& instance = m_registry->get<RenderInstance>(entity).id;
            if (instance && m_store.get(*instance).tint != tintOf(id))
                m_dirty.push_back(id);
        }
    }
}

auto InstanceBridge::tintOf(entt::entity entity) const -> render_passes::InstanceTint
{
    const auto found = std::ranges::lower_bound(m_tints, entity, {}, &std::pair<entt::entity, render_passes::InstanceTint>::first);
    return found != m_tints.end() && found->first == entity ? found->second : render_passes::InstanceTint{};
}

auto InstanceBridge::updateViewModelStatics() -> void
{
    std::vector<entt::entity> statics;
    if (m_registry->time().beganIn == world::UpdateMode::Play)
    {
        for (const auto viewModel : m_registry->view<ViewModel>())
        {
            for (const auto entity : m_registry->subtree(world::Entity{ viewModel }))
            {
                if (m_registry->has<RenderInstance, MeshRenderer, GlobalTransform>(entity) && !m_registry->has<DynamicTag>(entity))
                    statics.push_back(entity.id());
            }
        }
        // One ViewModel below another lists its renderers twice
        std::ranges::sort(statics);
        const auto [duplicates, end] = std::ranges::unique(statics);
        statics.erase(duplicates, end);
    }

    const auto setDynamic = [this](world::Entity entity, bool dynamic) {
        if (const auto& id = m_registry->get<RenderInstance>(entity).id)
            m_store.setDynamic(*id, dynamic);
    };
    for (const auto id : m_viewModelStatics)
    {
        const world::Entity entity{ id };
        if (std::ranges::binary_search(statics, id) || !m_registry->valid(entity) || !m_registry->has<RenderInstance>(entity) ||
            m_registry->has<DynamicTag>(entity))
            continue;
        // Static again, and read once more with its own transform
        setDynamic(entity, false);
        m_dirty.push_back(id);
    }
    for (const auto id : statics)
        setDynamic(world::Entity{ id }, true);
    m_viewModelStatics = std::move(statics);
}

auto InstanceBridge::refresh(RenderInstance& instance, const MeshRenderer& renderer,
    const GlobalTransform& transform, render_passes::InstanceTint tint, bool dynamic) -> void
{
    if (!renderer.mesh || !renderer.material)
    {
        if (instance.id)
            m_store.remove(*instance.id);
        instance = {};
        return;
    }

    const auto model = render_passes::detail::toModelRows(transform.matrix);
    // Most instances are the same as at the last sync: compare before copying the shared pointers. A material whose
    // variant changed has had its instances moved already (InstanceStore::syncVariants).
    if (instance.id && isUpToDate(instance, renderer))
    {
        const auto& drawn = m_store.get(*instance.id);
        if (drawn.tint == tint && render_passes::detail::sameModel(drawn.model, model))
            return;
    }

    const bool stored = store(instance.id,
        render_passes::Instance{
            .model = model,
            .mesh = renderer.mesh.shared(),
            .material = renderer.material.shared(),
            .tint = tint,
        },
        renderer.material->variant(), dynamic);
    if (stored)
    {
        instance.mesh = renderer.mesh.get();
        instance.material = renderer.material.get();
    }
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
            .model = render_passes::detail::toModelRows(viewModelTransform(*m_registry, world::Entity{ entity }, m_registry->get<GlobalTransform>(poseEntity)).matrix),
            .mesh = renderer.mesh.shared(),
            .material = renderer.material.shared(),
            .tint = tintOf(entity),
            .skeleton = pose->builtFor,
            .palette = std::move(palette),
        },
        renderer.material->variant(), true);
}

auto InstanceBridge::store(std::optional<render_passes::InstanceId>& id, render_passes::Instance drawn,
    const assets::MaterialVariant& variant, bool dynamic) -> bool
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
    return stored.has_value();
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
    const auto hidden = hiddenEntities(registry);
    const auto isHidden = [&hidden](entt::entity entity) { return std::ranges::binary_search(hidden, entity); };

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
        if (isHidden(entity))
            continue;
        scene.pointLights.push_back({
            .position = transform.location(),
            .color = light.color,
            .intensity = light.intensity,
            .range = light.range,
            .castsShadows = light.castsShadows,
            .shadowBias = light.shadowBias,
        });
    }
    for (auto&& [entity, transform, light] : registry.view<GlobalTransform, SpotLight>().each())
    {
        if (isHidden(entity))
            continue;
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
    for (auto&& [entity, global, billboard] : registry.view<GlobalTransform, Billboard>().each())
    {
        // Not drawn until its texture is there
        if (isHidden(entity) || (billboard.texture.id().valid() && !billboard.texture))
            continue;
        const auto transform = viewModelTransform(registry, world::Entity{ entity }, global);
        const bool beam = billboard.facing == BillboardFacing::Axis;
        // The quad lies across the view however its entity is turned, but for a beam's length, which runs along its axis
        const float across = viewModelScale(registry, world::Entity{ entity }).x;
        const float widthScale = math::length(math::Float3{ global.matrix.column(0) }) * across;
        const float heightScale = beam ? math::length(math::Float3{ transform.matrix.column(1) })
                                       : math::length(math::Float3{ global.matrix.column(2) }) * across;
        scene.sprites.push_back({
            .position = transform.location(),
            .axis = beam ? transform.forward() : math::Float3{ 0.0f },
            .size = { billboard.size.x * widthScale, billboard.size.y * heightScale },
            .color = math::Float4{ billboard.color.xyz() * std::max(billboard.intensity, 0.0f), billboard.color.w },
            .texture = descriptorOf(billboard.texture.shared()),
            .blend = frameSceneBlend(billboard.blend),
        });
    }
    for (auto&& [entity, transform, emitter, state] : registry.view<GlobalTransform, particles::ParticleEmitter, particles::EmitterState>().each())
    {
        if (!isHidden(entity) && (!emitter.texture.id().valid() || emitter.texture))
            addParticles(scene.sprites, emitter, particles::poseOf(transform), state.simulation.particles());
    }
    addDecals(scene.decals, registry, hidden);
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
    if (const auto fog = registry.first<HeightFog, GlobalTransform>())
    {
        const auto& settings = registry.get<HeightFog>(fog);
        scene.fog = FrameScene::Fog{
            .color = settings.color,
            .density = settings.density,
            .height = registry.get<GlobalTransform>(fog).location().z,
            .heightFalloff = settings.heightFalloff,
            .startDistance = settings.startDistance,
            .maxOpacity = settings.maxOpacity,
            .sunColor = settings.sunColor,
            .sunIntensity = settings.sunIntensity,
            .sunExponent = settings.sunExponent,
        };
    }
    resolvePostProcess(world, scene);
    return scene;
}

auto resolvePostProcess(world::World& world, render_passes::FrameScene& scene) -> void
{
    auto& registry = world.registry();
    PostProcess base;
    if (const auto camera = world.mainCamera(); camera && registry.has<PostProcess>(camera) && !registry.has<PostProcessVolume>(camera))
        base = registry.get<PostProcess>(camera);

    // The volumes in the order they blend in, each with its box in the world: its location, the inverse of its
    // rotation and half its size on each axis, in meters
    struct Volume
    {
        float priority;
        std::uint64_t id;
        PostProcessVolume shape;
        PostProcess settings;
        math::Float3 location;
        math::Quat inverseRotation = math::Quat::identity();
        math::Float3 halfSize;
    };
    std::vector<Volume> volumes;
    for (auto&& [handle, volume, stableId] : registry.view<PostProcessVolume, StableId>().each())
    {
        const world::Entity entity{ handle };
        if (!volume.unbounded && !registry.has<GlobalTransform>(entity))
            continue; // A box with no place in the world
        Volume& added = volumes.emplace_back(Volume{
            .priority = volume.priority,
            .id = stableId.value,
            .shape = volume,
            .settings = registry.has<PostProcess>(entity) ? registry.get<PostProcess>(entity) : PostProcess{},
        });
        if (!volume.unbounded)
        {
            const auto parts = math::decomposeTRS(registry.get<GlobalTransform>(entity).matrix);
            added.location = parts.location;
            added.inverseRotation = math::inverse(parts.rotation);
            added.halfSize = math::abs(parts.scale) * 0.5f;
        }
    }
    std::ranges::sort(volumes, [](const Volume& a, const Volume& b) {
        return a.priority != b.priority ? a.priority < b.priority : a.id < b.id;
    });

    // A volume's weight at 'point': 1 inside its box, falling to 0 over its blend distance outside it
    auto weight = [](const Volume& volume, math::Float3 point) -> float {
        if (volume.shape.unbounded)
            return 1.0f;
        const math::Float3 local = volume.inverseRotation * (point - volume.location);
        const float distance = math::length(math::max(math::abs(local) - volume.halfSize, math::Float3{}));
        if (distance == 0.0f)
            return 1.0f;
        return volume.shape.blendDistance > 0.0f ? std::max(0.0f, 1.0f - (distance / volume.shape.blendDistance)) : 0.0f;
    };

    for (auto& view : scene.views)
    {
        if (view.kind != render_passes::ViewKind::Main)
            continue;
        PostProcess settings = base;
        if (view.camera)
        {
            for (const Volume& volume : volumes)
            {
                if (const float t = weight(volume, view.camera->position); t > 0.0f)
                    settings = blendPostProcess(settings, volume.settings, t);
            }
        }
        view.postProcess = frameScenePostProcess(settings);
    }
}

auto blendPostProcess(const PostProcess& from, const PostProcess& to, float t) -> PostProcess
{
    const bool switched = t >= 0.5f;
    // A side without a table has none to show: its intensity counts as 0
    const bool fromLut = from.colorLut != assets::AssetRef<assets::Texture>{};
    const bool toLut = to.colorLut != assets::AssetRef<assets::Texture>{};
    const float fromIntensity = fromLut || !toLut ? from.colorLutIntensity : 0.0f;
    const float toIntensity = toLut || !fromLut ? to.colorLutIntensity : 0.0f;
    // The table that contributes more, so one an earlier blend faded out doesn't come back with the next one's intensity
    const float fromContribution = fromLut ? fromIntensity * (1.0f - t) : 0.0f;
    const float toContribution = toLut ? toIntensity * t : 0.0f;
    const bool lutSwitched = fromContribution == toContribution ? switched : toContribution > fromContribution;
    return PostProcess{
        .toneMapping = switched ? to.toneMapping : from.toneMapping,
        .exposureMode = switched ? to.exposureMode : from.exposureMode,
        .exposure = std::lerp(from.exposure, to.exposure, t),
        .exposureCompensation = std::lerp(from.exposureCompensation, to.exposureCompensation, t),
        .minExposure = std::lerp(from.minExposure, to.minExposure, t),
        .maxExposure = std::lerp(from.maxExposure, to.maxExposure, t),
        .adaptationSpeedUp = std::lerp(from.adaptationSpeedUp, to.adaptationSpeedUp, t),
        .adaptationSpeedDown = std::lerp(from.adaptationSpeedDown, to.adaptationSpeedDown, t),
        .gamma = std::lerp(from.gamma, to.gamma, t),
        .bloomIntensity = std::lerp(from.bloomIntensity, to.bloomIntensity, t),
        .bloomThreshold = std::lerp(from.bloomThreshold, to.bloomThreshold, t),
        .bloomSoftThreshold = std::lerp(from.bloomSoftThreshold, to.bloomSoftThreshold, t),
        .temperature = std::lerp(from.temperature, to.temperature, t),
        .tint = std::lerp(from.tint, to.tint, t),
        .colorFilter = math::lerp(from.colorFilter, to.colorFilter, t),
        .contrast = std::lerp(from.contrast, to.contrast, t),
        .saturation = std::lerp(from.saturation, to.saturation, t),
        .colorLut = lutSwitched ? to.colorLut : from.colorLut,
        .colorLutIntensity = std::lerp(fromIntensity, toIntensity, t),
        .vignetteIntensity = std::lerp(from.vignetteIntensity, to.vignetteIntensity, t),
        .vignetteSmoothness = std::lerp(from.vignetteSmoothness, to.vignetteSmoothness, t),
    };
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
    // A world emptied while play was paused began in Edit: physics, scripts and sounds begin once it plays
    if (!world.begun() || (mode == world::UpdateMode::Play && !world.begunInPlay()))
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
