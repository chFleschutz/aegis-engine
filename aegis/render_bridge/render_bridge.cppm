export module aegis.render_bridge;

import std;
import aegis.assets;
import aegis.render_graph;
import aegis.render_passes.scene;
import aegis.world;

// Between the world and the render graph, which knows no world: the instance store follows the world's mesh
// renderers, and each frame's FrameScene is copied out of the world.

export namespace aegis
{
/// @brief The instance an InstanceBridge keeps for an entity's MeshRenderer: added and removed with the renderer,
///        on every entity of a connected world. Runtime only: scene files do not hold it.
struct RenderInstance
{
    std::optional<render_passes::InstanceId> id; // None while the renderer cannot be drawn
    // What the instance draws, which the store's Instance owns; null without one. Kept here too, as every sync compares
    // every renderer with it and the store's arrays are spread out in memory.
    const assets::StaticMesh* mesh{ nullptr };
    const assets::Material* material{ nullptr };
};

/// @brief The instance an InstanceBridge keeps for an entity's animation::SkinnedMeshRenderer, like RenderInstance for a
///        MeshRenderer. Runtime only: scene files do not hold it.
struct SkinnedRenderInstance
{
    std::optional<render_passes::InstanceId> id; // None while the renderer cannot be drawn
};

/// @brief Keeps a render_passes::InstanceStore in step with the aegis::MeshRenderer components of a world.
///        Renderers that come and go, and entities that move between the static and dynamic sets (DynamicTag),
///        are followed through the registry's signals; what an instance draws is read by sync(). Each renderer's
///        entity holds the id of its instance in a RenderInstance.
///
///        Static entities are those without an aegis::DynamicTag: sync() reads only the ones that changed
///        since the last sync, which are the new renderers, entities that became static, those tagged with
///        aegis::RenderDirtyTag (a recomputed global transform or a changed renderer), and those whose MeshRenderer has
///        another mesh or material than its instance draws, which it finds by comparing all of them, so writing the
///        component is enough (docs/adr/0023-global-transforms-follow-by-comparison.md). It reads all of them again when
///        the registry's static version moved (connect, a cleared registry, a world that began). New static entities
///        are marked dirty so the TransformSystem computes their global transforms.
///
///        It follows the world's animation::SkinnedMeshRenderers too, each with a SkinnedRenderInstance, as dynamic
///        instances whatever their DynamicTag: every sync() reads each one's Pose entity (SkinnedMeshRenderer::pose),
///        whose global transform is the instance's model matrix and whose joint matrices make its palette
///        (render_passes::detail::jointPalette). One is drawn while it has a mesh and a material and its Pose entity has
///        a global transform and a pose built for a skeleton. A pose whose palette mirrors a joint (a negative
///        determinant, which turns the triangles it skins over) is warned about once per skeleton, drawn or not.
///
///        A renderer under an aegis::ViewModel is drawn where viewModelTransform puts it. In a world that began in Play it
///        is a dynamic instance whatever its DynamicTag, as its matrix depends on the main camera's: every sync() reads it.
///
///        A renderer on or below an aegis::Hidden has no instance in a world that began in Play, whichever kind it is:
///        every sync() walks what is below each Hidden. One that shows again is added anew, without motion, and a static
///        one counts as read.
///
///        A renderer on or below an aegis::Tint is drawn with the nearest one's color and emissive (Instance::tint), in Edit
///        too: every sync() walks what is below each Tint and reads the static renderers that are drawn with another one than
///        theirs now, which stay static.
///
///        Every sync() also hands the store the materials of the world's aegis::Decals (InstanceStore::holdMaterials),
///        which are no instances: extractFrameScene copies the decals themselves.
class InstanceBridge
{
public:
    explicit InstanceBridge(render_passes::InstanceStore& store);
    InstanceBridge(const InstanceBridge&) = delete;
    InstanceBridge(InstanceBridge&&) = delete;
    ~InstanceBridge();

    auto operator=(const InstanceBridge&) -> InstanceBridge& = delete;
    auto operator=(InstanceBridge&&) -> InstanceBridge& = delete;

    /// @brief Follows the registry's mesh renderers and skinned mesh renderers, starting with the existing ones, which
    ///        the next sync() adds. Empties the store first, so a second connect never adds an instance twice.
    auto connect(world::Registry& registry) -> void;
    /// @brief Stops following the registry, removes its RenderInstance and SkinnedRenderInstance components and empties
    ///        the store.
    auto disconnect() -> void;

    /// @brief Brings the store up to date with the world, after its update: every dynamic instance (the ones under a
    ///        ViewModel included), the static ones that changed (all of them if the static version moved), and the
    ///        batches of materials whose variant changed (static instances included), and the materials of the decals. Removes every RenderDirtyTag. A renderer is drawn while it has a
    ///        mesh and a material and is not hidden (Hidden).
    auto sync() -> void;

    /// @brief The static entities the last sync() read: all of them after the static version moved, otherwise the
    ///        ones that changed since the sync before, and any the store could not hold as they are (the draw batch
    ///        limit), which every sync tries again. Comparing an unchanged renderer with its instance is no read.
    [[nodiscard]] auto staticReadCount() const noexcept -> std::size_t { return m_staticReads; }

private:
    auto onRendererConstruct(entt::registry& registry, entt::entity entity) -> void;
    auto onRendererDestroy(entt::registry& registry, entt::entity entity) -> void;
    auto onInstanceDestroy(entt::registry& registry, entt::entity entity) -> void;
    auto onSkinnedConstruct(entt::registry& registry, entt::entity entity) -> void;
    auto onSkinnedDestroy(entt::registry& registry, entt::entity entity) -> void;
    auto onSkinnedInstanceDestroy(entt::registry& registry, entt::entity entity) -> void;
    auto onDynamicConstruct(entt::registry& registry, entt::entity entity) -> void;
    auto onDynamicDestroy(entt::registry& registry, entt::entity entity) -> void;
    auto setDynamic(entt::registry& registry, entt::entity entity, bool dynamic) -> void;
    /// @brief Refreshes the static entities whose MeshRenderer was written since their instance was (isUpToDate).
    auto refreshWrittenStatics() -> void;
    /// @brief Whether the instance draws the mesh and material the renderer names now, or there is none and the renderer
    ///        cannot be drawn (without a mesh or material, or with one still loading). Leaves the transform and the tint out.
    [[nodiscard]] static auto isUpToDate(const RenderInstance& instance, const MeshRenderer& renderer) -> bool;
    /// @brief Finds the hidden entities (m_hidden) and removes their instances. The passes of sync() skip them.
    auto updateHidden() -> void;
    /// @brief Whether the last updateHidden found the entity hidden
    [[nodiscard]] auto isHidden(entt::entity entity) const -> bool;
    /// @brief Finds the renderers without a DynamicTag under a ViewModel (m_viewModelStatics) and moves the instances of
    ///        the ones that came to the dynamic set, and of the ones that left back to the static set.
    auto updateViewModelStatics() -> void;
    /// @brief Finds the tints of the renderers (m_tints) and has the static ones whose instance is drawn with another tint
    ///        read by this sync().
    auto updateTints() -> void;
    /// @brief The tint the last updateTints found for the renderer: the neutral one without a Tint at or above it
    [[nodiscard]] auto tintOf(entt::entity entity) const -> render_passes::InstanceTint;
    /// @brief Adds, updates or removes an entity's instance from its components and its tint (tintOf).
    auto refresh(RenderInstance& instance, const MeshRenderer& renderer,
        const GlobalTransform& transform, render_passes::InstanceTint tint, bool dynamic) -> void;
    /// @brief Adds, updates or removes the instance of an entity's SkinnedMeshRenderer from it and its Pose entity.
    auto refreshSkinned(SkinnedRenderInstance& instance, entt::entity entity) -> void;
    /// @brief Adds or updates 'drawn' as the instance 'id' names, which it sets on an add.
    /// @return False if the store could not hold it (warnOnce); the instance then draws what it drew before, if it exists.
    auto store(std::optional<render_passes::InstanceId>& id, render_passes::Instance drawn,
        const assets::MaterialVariant& variant, bool dynamic) -> bool;
    /// @brief Logs the first renderer the store could not hold as it is (the draw batch limit); later ones are silent.
    auto warnOnce(const render_graph::Error& error) -> void;

    render_passes::InstanceStore& m_store;
    world::Registry* m_registry{ nullptr };
    std::optional<std::uint64_t> m_syncedVersion; // The static version sync() last read the static entities at
    std::vector<entt::entity> m_dirty;            // New static renderers and entities that became static, since the last sync
    // Sorted: the entities without a DynamicTag whose instance is dynamic for a ViewModel above, as of the last sync
    std::vector<entt::entity> m_viewModelStatics;
    std::vector<entt::entity> m_hidden; // Sorted: the entities with a Hidden and all below them, as of the last sync
    // Sorted by entity: the renderers on and below a Tint with the nearest one's, as of the last sync
    std::vector<std::pair<entt::entity, render_passes::InstanceTint>> m_tints;
    std::size_t m_staticReads{ 0 }; // The static entities the last sync() read
    bool m_warned{ false };         // A renderer could not be stored as it is; logged once
    // The skeletons whose pose mirrored a joint, warned about once each; weak, so a warned skeleton can still unload
    std::set<std::weak_ptr<assets::Skeleton>, std::owner_less<>> m_mirrorWarned;
};

/// @brief The FrameScene of a world whose transforms and camera matrices are current (after its update):
///        one view, names::mainView, through the main camera if it has a Camera and a GlobalTransform, with its settings
///        resolved (resolvePostProcess), the ambient and directional light, every point light, a sprite for each aegis::Billboard with a
///        GlobalTransform (under an aegis::ViewModel, placed by viewModelTransform and sized with it) and for each live particle of a particles::ParticleEmitter whose texture is not still loading, a decal for each aegis::Decal with a GlobalTransform whose material has loaded and
///        whose box has a volume (sorted by Decal::order, then by entity), the environment of the first
///        aegis::Sky (see skyEnvironment: 'fallbackSky' when the Sky names no environment or its slot is pending), the
///        first aegis::HeightFog with a GlobalTransform (its height that transform's Z), 'instances' (kept by an
///        InstanceBridge) and 'deltaSeconds' (the engine's unscaled frame time). In a world that began in Play the point
///        and spot lights, sprites and decals on or below an aegis::Hidden are left out. Reads the world, never writes it.
[[nodiscard]] auto extractFrameScene(world::World& world, const render_passes::InstanceStore& instances,
    float deltaSeconds, const assets::Environment* fallbackSky = nullptr) -> render_passes::FrameScene;

/// @brief The environment 'sky' is drawn with: 'fallbackSky' (the default environment, if given) when the Sky names
///        no environment or its slot is pending (a load that finishes later), else the one it names. A reference with an
///        ID but without a slot, which no load fills, draws none. Null when there is nothing to draw.
[[nodiscard]] auto skyEnvironment(const Sky& sky, const assets::Environment* fallbackSky) -> const assets::Environment*;

/// @brief Sets the post-processing settings of each main view of 'scene' from 'world', at the view's camera's position:
///        the base, the main camera's PostProcess (the defaults without one, or when the main camera's entity has a
///        PostProcessVolume, which makes it a volume), with each PostProcessVolume of a positive weight there blended over
///        it (blendPostProcess) by priority from the lowest to the highest, equal priorities by StableId. A main view
///        without a camera gets the base alone, and a shadow view's settings stay as they are. The color lookup table is
///        the blended settings' once its texture has loaded and its extent is one render_passes::colorLutSize accepts;
///        none while it is pending or failed, and none with a warning, once per asset, for another extent. Reads the
///        world, never writes it; main thread only.
auto resolvePostProcess(world::World& world, render_passes::FrameScene& scene) -> void;

/// @brief The settings a fraction 't' of the way from 'from' to 'to': every float and vector field lerps (std::lerp and
///        math::lerp, so 'to' exactly at t == 1), and toneMapping and exposureMode take 'to''s from t >= 0.5. The color
///        lookup table is one side's, never a mix: the one that contributes more, 'from''s colorLutIntensity times 1 - t
///        against 'to''s times t, and on a tie 'to''s from t >= 0.5. A side without a table contributes 0, and its
///        colorLutIntensity counts as 0 when the other side has one. A field added to PostProcess blends here too.
[[nodiscard]] auto blendPostProcess(const PostProcess& from, const PostProcess& to, float t) -> PostProcess;

/// @brief The worlds an app holds, each with the instances drawn of it: an InstanceStore of its own, which an
///        InstanceBridge keeps in step with the world. A world is set up (its systems added) when it is created and
///        when it is reset, and it begins (World::begin) with its first update after that, in that update's mode.
///        A world is named by reference, valid until it is destroyed.
class Worlds
{
public:
    /// @brief Adds the systems of a new or reset world.
    using Setup = std::function<void(world::World& world)>;

    explicit Worlds(Setup setup);
    Worlds(const Worlds&) = delete;
    Worlds(Worlds&&) = delete;
    ~Worlds();

    auto operator=(const Worlds&) -> Worlds& = delete;
    auto operator=(Worlds&&) -> Worlds& = delete;

    /// @brief A new, empty world, set up, with instances of its own.
    [[nodiscard]] auto create() -> world::World&;
    /// @brief Destroys 'world', one of these, with its instances. Its systems end what they run while its entities
    ///        still exist (World::reset).
    auto destroy(world::World& world) -> void;
    /// @brief Empties 'world', one of these (World::reset), and sets it up again, ready for a scene's entities. It
    ///        begins again with its next update.
    auto reset(world::World& world) -> void;
    /// @brief Updates 'world', one of these, by 'deltaSeconds' in 'mode' (World::update), beginning it in 'mode' first
    ///        if this is its first update, or its first in Play, since it was created or reset.
    auto update(world::World& world, float deltaSeconds, world::UpdateMode mode) -> void;
    /// @brief Brings the instances of 'world', one of these, up to date with it (InstanceBridge::sync), after its update.
    auto sync(world::World& world) -> void;

    [[nodiscard]] auto contains(const world::World& world) const -> bool;
    /// @brief The worlds, in the order they were created.
    [[nodiscard]] auto all() -> std::vector<world::World*>;
    /// @brief The instances of 'world', one of these, as its last sync() left them.
    [[nodiscard]] auto instances(const world::World& world) -> render_passes::InstanceStore&;

private:
    struct Entry
    {
        world::World world;
        render_passes::InstanceStore instances;
        InstanceBridge bridge{ instances }; // Goes first, disconnecting from the world while it exists
    };

    [[nodiscard]] auto entry(const world::World& world) -> Entry&;

    Setup m_setup;
    std::vector<std::unique_ptr<Entry>> m_entries;
};
}
