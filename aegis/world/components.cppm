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
    auto forward() const -> math::Float3 { return axis(1, math::world::forward<float>); }
    auto right() const -> math::Float3 { return axis(0, math::world::right<float>); }
    auto up() const -> math::Float3 { return axis(2, math::world::up<float>); }

private:
    auto axis(std::size_t column, math::Float3 fallback) const -> math::Float3
    {
        const math::Float3 direction{ matrix.column(column) };
        const float length = math::length(direction);
        return length > 0.0f ? direction / length : fallback;
    }
};

/// @brief Stores the parent entity
/// @note Use Entity::setParent to set the parent of an entity
struct Parent
{
    world::Entity entity{};
};

/// @brief Stores the next and previous sibling of the entity (for linked list)
/// @note Use Entity::addChild to add a child to an entity (siblings are automatically updated)
struct Siblings
{
    world::Entity next{};
    world::Entity prev{};
};

/// @brief Stores the children entities as the first and last child of a linked list
/// @note Use Entity::addChild to add a child to an entity
struct Children
{
    std::size_t count = 0;
    world::Entity first{};
    world::Entity last{};
};

/// @brief Tags an entity as dynamic: its global transform is recomputed every frame, after its parent's.
///
/// The static/dynamic rule: an entity without this tag is static and stays frozen after World::begin,
/// so editing its Transform changes nothing on screen by itself.
///  - Anything that moves its entity every frame (a script, an animation) must tag it.
///  - The tag may come and go at any time, World::begin or not: an entity tagged later follows its Transform
///    from the next update, and one that loses the tag gets its global transform (and its descendants') once
///    more from where its Transform puts it, then freezes there.
///  - A one-off edit of a static entity (the editor's gizmo and inspector) calls
///    Registry::markStaticDirty(entity) after changing its Transform.
///  - Creating or destroying entities and adding or removing MeshRenderer need nothing: the instance
///    bridge follows them through the registry's signals.
/// The tag does not pass down the hierarchy: tag each entity that moves on its own (descendants
/// of a moving entity follow it only if they are tagged too).
struct DynamicTag
{
};

/// @brief Marks the holder of a scene instance whose scene is still loading: it has none of the instance's entities
///        yet, and they are created below it once the scene has published, when the tag comes off.
/// @note Not registered, so a scene file never holds it (a save game keeps it as "pending"); instantiating the saved
///       holder again marks it again while the scene is still loading.
struct PendingInstance
{
};

/// @brief Marks a static entity whose global transform must be recomputed (Registry::markStaticDirty).
///        The TransformSystem recomputes it with its descendants and removes the tag.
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

/// @brief How the frame seen through a camera is finished: tone mapping, exposure, gamma, bloom, color grading and a
///        vignette. Read from the main camera's entity, the base (a main camera without one renders with these
///        defaults), and from each PostProcessVolume's entity, which blends over it in the volume's area; ignored on
///        any other entity.
/// @note Auto exposure's values are in EV: log2 of the scene's luminance, 0 being a luminance of 1.
struct PostProcess
{
    ToneMapping toneMapping = ToneMapping::Aces;
    ExposureMode exposureMode = ExposureMode::Manual;
    float exposure = 1.0f;             // Manual: the multiplier of the frame's colors
    float exposureCompensation = 0.0f; // Auto: EV added to the metered exposure (positive: brighter)
    float minExposure = -10.0f;        // Auto: the darkest scene luminance metered, in EV; darker scenes stay darker
    float maxExposure = 10.0f;         // Auto: the brightest scene luminance metered, in EV; brighter scenes stay brighter
    float adaptationSpeedUp = 3.0f;    // Auto: per second, how fast it adapts as the scene gets brighter
    float adaptationSpeedDown = 1.0f;  // Auto: per second, how fast it adapts as the scene gets darker
    float gamma = 2.2f;
    float bloomIntensity = 0.1f;
    float bloomThreshold = 0.0f;     // The brightness bloom starts at
    float bloomSoftThreshold = 0.5f; // How gradually it starts (0: a hard cut)
    // Color grading, in linear HDR after exposure and before tone mapping
    float temperature = 6500.0f;                     // Kelvin (1500 to 15000): the white light's; lower is warmer
    float tint = 0.0f;                               // -1 green to 1 magenta
    math::Float3 colorFilter = math::Float3{ 1.0f }; // A linear multiplier of each channel
    float contrast = 1.0f;                           // 0 to 2, in log2 around middle grey
    float saturation = 1.0f;                         // 0 to 2, around the luminance
    // Vignette: darkens towards the image's corners
    float vignetteIntensity = 0.0f;  // 0 to 1: how dark the corners get
    float vignetteSmoothness = 0.5f; // 0.01 to 1: how gradually it darkens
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
                          std::same_as<T, GlobalTransform> || std::same_as<T, Parent> || std::same_as<T, Siblings> ||
                          std::same_as<T, Children>;

/// @brief A component with no data (a tag): it has no storage, only presence
template<typename T>
concept TagComponent = std::is_empty_v<T>;
}
