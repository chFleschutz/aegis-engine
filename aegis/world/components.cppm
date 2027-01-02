export module aegis.world:components;

import std;
export import aegis.math;
import :entity;

export namespace aegis
{
/// @brief Gives a name to the entity
struct Name
{
    std::string name = "Entity";
};

/// @brief The stable identity of an entity: a random 64-bit ID, unique within its world and never zero
/// @note entt::entity indices are reused after a destroy and can't be stored in a file, this ID can.
///       Registry::create assigns it, Registry::find looks an entity up by it, and it never changes.
struct StableId
{
    std::uint64_t value = 0;

    auto operator==(const StableId&) const -> bool = default;
};

/// @brief A field that names another entity (or its own) by its StableId, which a scene file keeps
/// @note A field type, not a component. It holds the ID only: Registry::find looks the entity up each time, so the
///       reference stays right across destroy and undo, the play world's copy and saving. A reference whose entity is
///       gone is left alone (find gives a null Entity), so undoing the delete brings the entity back to it.
struct EntityRef
{
    StableId id;

    explicit operator bool() const { return id.value != 0; }
    auto operator==(const EntityRef&) const -> bool = default;
};

/// @brief Stores the local transformation of the entity
struct Transform
{
    math::Float3 location{ 0.0f, 0.0f, 0.0f };
    math::Quat rotation = math::Quat::identity();
    math::Float3 scale{ 1.0f, 1.0f, 1.0f };

    auto forward() const -> math::Float3 { return math::forward(rotation); }
    auto right() const -> math::Float3 { return math::right(rotation); }
    auto up() const -> math::Float3 { return math::up(rotation); }
    auto matrix() const -> math::Float4x4 { return math::transformMatrix(location, rotation, scale); }
};

/// @brief Transformation of the entity in world space (including parent transforms), written by the TransformSystem
/// @note A matrix, not location, rotation and scale: a rotated child under a non-uniformly scaled parent has shear,
///       which only a matrix keeps. location(), rotation() and scale() are computed from it; rotation() and scale()
///       decompose it (dropping any shear), so prefer the matrix and its axes where they will do.
struct GlobalTransform
{
    math::Float4x4 matrix = math::Float4x4::identity();

    auto location() const -> math::Float3 { return math::Float3{ matrix.column(3) }; }
    auto rotation() const -> math::Quat { return math::decomposeTRS(matrix).rotation; }
    auto scale() const -> math::Float3 { return math::decomposeTRS(matrix).scale; }

    // The matrix's normalized axes; an axis scaled to zero falls back to the world's
    auto forward() const -> math::Float3 { return axis(1, math::worldForward); }
    auto right() const -> math::Float3 { return axis(0, math::worldRight); }
    auto up() const -> math::Float3 { return axis(2, math::worldUp); }

private:
    auto axis(std::size_t column, math::Float3 fallback) const -> math::Float3
    {
        const math::Float3 direction{ matrix.column(column) };
        const float length = math::length(direction);
        return length > 0.0f ? direction / length : fallback;
    }
};

/// @brief The Transform that the entity's GlobalTransform was last computed from, which the TransformSystem compares with
///        the Transform to find the entities that moved
/// @note Registry::create gives every entity one. Not registered, so no scene file or save game holds it.
struct ComputedTransform
{
    Transform transform;
    bool changed{ false }; // Only within a TransformSystem's update: the global transform is to be computed again
};

/// @brief Stores the parent entity
/// @note Use Entity::setParent (Registry::setParent) to set the parent of an entity
struct Parent
{
    world::Entity entity{};
};

/// @brief Stores the next and previous sibling of the entity (for linked list)
/// @note Use Registry::addChild to add a child to an entity (siblings are automatically updated)
struct Siblings
{
    world::Entity next{};
    world::Entity prev{};
};

/// @brief Stores the children entities as the first and last child of a linked list
/// @note Use Registry::addChild to add a child to an entity
struct Children
{
    std::size_t count = 0;
    world::Entity first{};
    world::Entity last{};
};

/// @brief Tags an entity that moves in most frames: the instance bridge keeps its instance in the dynamic set, which it
///        reads in every sync.
///
/// It doesn't decide whether an entity moves: writing the Transform of any entity moves it, with everything below it, from
/// the TransformSystem's next update on (docs/adr/0023-global-transforms-follow-by-comparison.md).
///  - Without the tag an entity is static: its instance is in the static set and read again only in the frames it moves.
///    The changed static instances upload as one range from the first to the last, so what moves in most frames is better
///    tagged, and what moves now and then (a door) better left untagged.
///  - The tag may come and go at any time. It does not pass down the hierarchy: what hangs below a tagged entity follows
///    it all the same, as a static entity unless it is tagged too.
/// @note An entity with a static body (a physics::Collider and no physics::RigidBody) is drawn where it is moved, but its
///       body stays.
struct DynamicTag
{
};

/// @brief Hides its entity and everything below it: no mesh or skinned mesh (nor its shadow), billboard, decal, particle,
///        point light or spot light of theirs is drawn. Scripts set it with Entity::setHidden.
///
/// Everything but drawing goes on: physics, scripts, animation, sounds and the particles' simulation, and rays still hit
/// the entity. What belongs to the whole picture stays too: the directional and the ambient light, Sky, HeightFog,
/// PostProcess and cameras. So does a UiCanvas, which has a 'visible' of its own.
/// @note It acts only in a world that began in Play (world::Time::beganIn): the editor shows the entity while it edits.
/// @note The tag may come and go at any time, and the next frame shows the change. What shows again has no motion in its
///       first frame.
struct Hidden
{
};

/// @brief Marks the holder of a scene instance whose scene is still loading: it has none of the instance's entities
///        yet, and they are created below it once the scene has published, when the tag comes off.
/// @note Not registered, so a scene file never holds it (a save game keeps it as "pending"); instantiating the saved
///       holder again marks it again while the scene is still loading.
struct PendingInstance
{
};

/// @brief Marks an entity whose global transform must be recomputed though its Transform may be the same
///        (Registry::markStaticDirty): a new one, one whose parent changed. The TransformSystem recomputes it with its
///        descendants and removes the tag.
struct StaticDirtyTag
{
};

/// @brief Marks a static entity whose rendering must be read again: the TransformSystem leaves it on each entity whose
///        global transform it recomputed, and a changed MeshRenderer on its entity. The instance bridge reads the
///        tagged entities at its next sync and removes the tag. Runtime only: scene files do not hold it.
struct RenderDirtyTag
{
};

struct AmbientLight
{
    math::Float3 color = { 1.0f, 1.0f, 1.0f };
    float intensity = 0.1f;
};

/// @brief Light from infinitely far away (the sun) in the direction of the entity's transform's forward: it shines
///        along -forward. Shadowed near the camera
struct DirectionalLight
{
    math::Float3 color = { 1.0f, 1.0f, 1.0f };
    float intensity = 1.0f;
    float shadowDistance = 50.0f;     // Meters from the camera that its shadow covers
    float shadowBias = 1.0f;          // Shadow-map texels a shaded point moves along its normal against self-shadowing
    std::uint32_t shadowCascades = 4; // Shadow maps the shadow distance is split into, 1 to 4
    float shadowSplitLambda = 0.75f;  // How the cascades split the distance: 1 logarithmic, 0 uniform
};

/// @brief Light shining from the entity's location in all directions
struct PointLight
{
    math::Float3 color = { 1.0f, 1.0f, 1.0f };
    float intensity = 100.0f;
    float range = 20.0f;       // Meters; the light fades to zero there
    bool castsShadows = false; // Whether it competes for one of the frame's shadowed point lights
    float shadowBias = 1.0f;   // Shadow-map texels a shaded point moves along its normal against self-shadowing
};

/// @brief Light shining from the entity's location in a cone along its transform's forward
struct SpotLight
{
    math::Float3 color = { 1.0f, 1.0f, 1.0f };
    float intensity = 100.0f;
    float range = 20.0f;                         // Meters; the light fades to zero there
    float innerConeAngle = 0.0f;                 // Radians from the axis where the light starts to fade
    float outerConeAngle = math::radians(45.0f); // Radians from the axis where it reaches zero
    bool castsShadows = false;                   // Whether it competes for one of the frame's shadowed spot lights
    float shadowBias = 1.0f;                     // Shadow-map texels a shaded point moves along its normal against self-shadowing
};

/// @brief Tags the camera the scene is viewed through (the first entity with it and a Camera wins)
/// @note World::setMainCamera moves the tag, so one entity carries it
struct MainCamera
{
};

/// @brief Holds a camera to view the scene: its lens, as the scene file saves it
/// @note Its run-time data is the entity's CameraMatrices
struct Camera
{
    float fov = math::radians(60.0f);
    float near = 0.1f;
    float far = 1000.0f;
};

/// @brief What a Camera's entity views the scene through, rebuilt at run time and never saved: the Registry adds it
///        with a Camera and removes it with one
struct CameraMatrices
{
    float aspect = 1.0f; // Of what the camera renders into, written by whoever renders it (the engine for the main camera)

    // Written by the CameraSystem from the entity's GlobalTransform, the Camera and the aspect
    math::Float4x4 view = math::Float4x4::identity();
    math::Float4x4 inverseView = math::Float4x4::identity();
    math::Float4x4 projection = math::Float4x4::identity();
};

/// @brief How PostProcess maps the frame's HDR colors to the screen
enum class ToneMapping
{
    Reinhard,
    Aces,
};

/// @brief Where PostProcess's exposure comes from
enum class ExposureMode
{
    Manual, // The fixed 'exposure' multiplier
    Auto,   // Auto exposure: metered from the frame and adapted over time towards middle grey
};

/// @brief Fog that thins with height: the lighting blends what a view sees towards its color with the distance and
///        height between the camera and each point (fog::apply in shaders/modules/fog.slang). The fog's height is its
///        entity's world Z (its GlobalTransform's location). A world uses its first entity with one and a
///        GlobalTransform; another is ignored.
struct HeightFog
{
    math::Float3 color = { 0.5f, 0.6f, 0.7f };    // Linear
    float density = 0.02f;                        // Per meter, at the fog's height
    float heightFalloff = 0.2f;                   // Per meter above it: how fast it thins (0: the same density everywhere)
    float startDistance = 0.0f;                   // Meters from the camera with no fog
    float maxOpacity = 1.0f;                      // 0 to 1: how much of a point the fog hides at most
    math::Float3 sunColor = { 1.0f, 0.9f, 0.7f }; // The light the fog scatters towards the camera from the directional light
    float sunIntensity = 0.0f;                    // 0: no scattering
    float sunExponent = 8.0f;                     // How tight the glow around the sun is
};

/// @brief A component of the entity's own bookkeeping: Registry::create gives every entity one and the registry
///        relies on it until the entity is destroyed, so Registry::remove refuses it at compile time. Whether the
///        editor may remove a registered component is its metadata's say instead (reflect::TypeMeta::required).
template<typename T>
concept EntityComponent = std::same_as<T, Name> || std::same_as<T, StableId> || std::same_as<T, Transform> ||
                          std::same_as<T, GlobalTransform> || std::same_as<T, ComputedTransform> || std::same_as<T, Parent> ||
                          std::same_as<T, Siblings> || std::same_as<T, Children>;

/// @brief A component with no data (a tag): it has no storage, only presence
template<typename T>
concept TagComponent = std::is_empty_v<T>;
}
