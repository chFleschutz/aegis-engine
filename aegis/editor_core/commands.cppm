export module aegis.editor.core:commands;
import std;
import aegis.assets.data;
import aegis.math;
import aegis.reflect;
import aegis.rhi.types;
import aegis.serialize;
import aegis.ui;
import aegis.world;
import :edits;
import :error;
import :inspector;
import :ui_document;
import :undo_stack;

// The editor's structural edits: each changes the world and records an edit on the undo stack, so undo and redo
// replay it through applyEdit. They refuse entities of a scene instance (serialize::InstanceMember): those are not
// saved, so the change would be lost. The field edits (editField, resetFields, pasteFields, TransformDrag) record the
// component fields of an entity of a scene instance as overrides of its holder instead (EntityAccess::Overridable).
export namespace aegis::editor
{
/// @brief How the editor may change an entity, from the most to the least.
enum class EntityAccess
{
    Plain,       ///< An entity of the world's own scene: anything
    Overridable, ///< An entity of a scene instance: only its component fields, recorded as overrides of the holder
    Locked,      ///< An entity of an instance nested in another (or whose holder is gone): nothing
};

/// @brief How the editor may change 'entity' (valid).
[[nodiscard]] auto entityAccess(world::Registry& registry, world::Entity entity) -> EntityAccess;

/// @brief The most restrictive access among 'entities' (valid): what the editor may do to all of them; Plain for none.
[[nodiscard]] auto commonAccess(world::Registry& registry, std::span<const world::Entity> entities) -> EntityAccess;

/// @brief The fields of the component 'type' of 'entity' that its holder overrides; none unless it is Overridable.
[[nodiscard]] auto overriddenFields(world::Registry& registry, world::Entity entity, std::string_view type) -> std::vector<std::string>;

/// @brief Whether 'entity' holds a scene instance that unpackInstance takes: one that is not part of another instance and
///        whose scene is not still loading (serialize::PendingInstance).
[[nodiscard]] auto canUnpack(world::Registry& registry, world::Entity entity) -> bool;

/// @brief Whether 'type' is serialize::SceneInstance, a holder's link to its scene: it comes with the instance's entities
///        (instantiateEntity) and goes with them (destroyEntity) or as they become plain (unpackInstance), so the editor
///        neither adds nor removes it by itself.
[[nodiscard]] auto isInstanceLink(const reflect::TypeInfo& type) -> bool;

/// @brief Creates an entity named 'name', the last child of 'parent' (a root entity for a null one), with a default
///        instance of each of 'components' (registered component types with storage). One undo entry: undo removes the entity with
///        its components, redo restores it.
/// @return The entity, or an error (and nothing changed) for a parent of a scene instance, or a type that is not a
///         component with storage or is a holder's link (isInstanceLink)
[[nodiscard]] auto createEntity(const EditWorld& world, UndoStack& history, std::string name, world::Entity parent = {},
    std::span<const reflect::TypeInfo* const> components = {}) -> std::expected<world::Entity, Error>;

/// @brief Makes the entities of a scene or model instance under 'parent' (a root entity for a null one).
using CreateInstance = std::function<std::expected<world::Entity, Error>(world::Entity parent)>;

/// @brief Creates an instance through 'create' (the asset library's instantiateScene) under 'parent' and records it:
///        undo destroys the holder and its descendants, redo restores the holder with its StableId, and the holder's
///        SceneInstance recreates the instance's entities (through EditWorld::prepare).
/// @return The holder, or an error (and nothing changed) for a parent of a scene instance, a failed 'create' or an
///         instance that holds EditWorld::scene, the scene being edited, directly or through its instances (InstanceCycle)
[[nodiscard]] auto instantiateEntity(const EditWorld& world, UndoStack& history, world::Entity parent, const CreateInstance& create)
    -> std::expected<world::Entity, Error>;

/// @brief Destroys 'entity' and its descendants; undo restores them with their StableIds.
auto destroyEntity(const EditWorld& world, UndoStack& history, world::Entity entity) -> std::expected<void, Error>;

/// @brief Destroys each of 'roots' (no one a descendant of another, as selectedRoots gives them) with its descendants
///        (destroyEntity), as one undo entry ("Delete 3 entities"); one root records its own entry. A root that fails
///        is skipped and the others are still destroyed.
/// @return The first failure
auto destroyEntities(const EditWorld& world, UndoStack& history, std::span<const world::Entity> roots) -> std::expected<void, Error>;

/// @brief Copies 'roots' (no one a descendant of another, as selectedRoots gives them) and their descendants with new
///        StableIds, each right after its original among its siblings, as one undo entry ("Duplicate 2 entities").
///        The copies get their IDs together (serialize::renameSubtrees), so a reference between two of the entities, or
///        to a member of an instance one of them holds, names the copy.
/// @return The copies' roots in the order of 'roots', or an error (and nothing changed) for an entity of a scene
///         instance or a subtree that cannot be created
[[nodiscard]] auto duplicateEntities(const EditWorld& world, UndoStack& history, std::span<const world::Entity> roots)
    -> std::expected<std::vector<world::Entity>, Error>;

/// @brief Captures 'roots' (no one a descendant of another, as selectedRoots gives them) with their descendants, for
///        the clipboard (serialize::writeSubtrees): each a subtree scene with the ID 0 whose root's Transform is the
///        root's world transform (decomposed, dropping any shear), so a paste keeps it where it was in the world; the
///        descendants keep their local Transforms.
/// @return The subtrees in the order of 'roots', or an error for an entity of a scene instance (copy its holder)
[[nodiscard]] auto copySubtrees(const EditWorld& world, std::span<const world::Entity> roots)
    -> std::expected<std::vector<serialize::Scene>, Error>;

/// @brief Creates copies of 'subtrees' (from copySubtrees, read back from the clipboard) as children of 'parent' from
///        'index' on, in order (root entities for a null 'parent'), as one undo entry ("Paste 3 entities"). An entity
///        keeps its StableId if the world has no entity with it (Cut, then Paste) and gets a new one otherwise, with
///        the references between the subtrees remapped to the copies (serialize::EntityIds::NewIfUsed). Each copy's
///        root gets the local Transform that puts it at the world transform its subtree holds, below 'parent'.
/// @return The copies' roots, or an error (and nothing changed) for a parent of a scene instance or a subtree that
///         cannot be created
[[nodiscard]] auto pasteSubtrees(const EditWorld& world, UndoStack& history, world::Entity parent, std::size_t index,
    std::span<const serialize::Scene> subtrees) -> std::expected<std::vector<world::Entity>, Error>;

/// @brief Gives the parameter 'parameter' of the material file 'material' (open in EditWorld::materials) the file value
///        'value', or removes it from the file for none, and shows it in the loaded material (EditWorld::applyMaterial).
///        With 'continuous' (a drag) the next edit of the same parameter extends this one.
/// @return MissingMaterial if the file is not open, or why the loaded material refused it (nothing changed then)
auto editMaterial(const EditWorld& world, UndoStack& history, std::uint64_t material, std::string_view parameter,
    std::optional<reflect::Node> value, bool continuous = false) -> std::expected<void, Error>;

/// @brief Gives the material file 'material' (open in EditWorld::materials) the alpha mode and cull mode that pick its
///        material's variant, and shows them in the loaded material (EditWorld::applyMaterial).
/// @return MissingMaterial if the file is not open, or why the loaded material refused it (nothing changed then)
auto editMaterialModes(const EditWorld& world, UndoStack& history, std::uint64_t material, assets::AlphaMode alphaMode,
    rhi::CullMode cullMode) -> std::expected<void, Error>;

/// @brief Adds a socket on the joint 'joint' to the skeleton 'skeleton' (open in EditWorld::skeletons), with no offset and
///        named by newSocketName, after its sockets, and shows it in the loaded skeleton (EditWorld::applySockets).
/// @return The new socket's name; MissingSkeleton if the skeleton is not open or a reimport removed it, NotEditable if
///         its sockets are read-only (SkeletonDocument::editable), or why the loaded skeleton refused it (nothing
///         changed then)
[[nodiscard]] auto addSocket(const EditWorld& world, UndoStack& history, std::uint64_t skeleton, std::string_view joint)
    -> std::expected<std::string, Error>;

/// @brief Removes the socket 'socket' from the skeleton 'skeleton' (open in EditWorld::skeletons).
/// @return MissingSocket for a name the skeleton has no socket of, or the errors of addSocket
auto removeSocket(const EditWorld& world, UndoStack& history, std::uint64_t skeleton, std::string_view socket) -> std::expected<void, Error>;

/// @brief Renames the socket 'socket' of the skeleton 'skeleton' (open in EditWorld::skeletons) to 'newName'.
/// @return InvalidName for an empty name or one another socket of the skeleton has (checkSocketName), or the errors of
///         removeSocket
auto renameSocket(const EditWorld& world, UndoStack& history, std::uint64_t skeleton, std::string_view socket, std::string_view newName)
    -> std::expected<void, Error>;

/// @brief Puts the socket 'socket' of the skeleton 'skeleton' (open in EditWorld::skeletons) on the joint 'joint', keeping
///        its offset.
/// @return The errors of removeSocket
auto setSocketJoint(const EditWorld& world, UndoStack& history, std::uint64_t skeleton, std::string_view socket, std::string_view joint)
    -> std::expected<void, Error>;

/// @brief Gives the socket 'socket' of the skeleton 'skeleton' (open in EditWorld::skeletons) the offset from its joint
///        'translation', 'rotation' and 'scale'. With 'continuous' (a drag) the next offset edit of the same socket
///        extends this one, so the drag is one undo entry.
/// @return The errors of removeSocket
auto setSocketOffset(const EditWorld& world, UndoStack& history, std::uint64_t skeleton, std::string_view socket, const math::Float3& translation,
    const math::Quat& rotation, const math::Float3& scale, bool continuous = false) -> std::expected<void, Error>;

/// @brief Gives the import setting 'setting' of the foreign file 'file' (open in EditWorld::importSettings), or of the texture
///        embedded in it under the sub-asset key 'part', the value 'value'; none is the default.
/// @return MissingSettings if the file is not open or gone, NotEditable if its settings are read-only
///         (ImportSettingsDocument::editable)
auto changeImportSetting(const EditWorld& world, UndoStack& history, std::uint64_t file, std::string_view part, ImportSetting setting,
    std::optional<bool> value) -> std::expected<void, Error>;

/// @brief Gives the field 'field' of each of 'controls' (of the UI document 'document', open in EditWorld::uiDocuments)
///        'value', through the setter of the control's own registered type (ControlFieldEdit). Of several controls, only
///        the 'elements' of a vector other than a color are written (those the widget edited, All for the whole value),
///        each control keeping its others, and the edits are one undo entry; one control is given 'value' whole. With
///        'continuous' (a drag) the next edit of the same field extends it.
/// @return MissingDocument or MissingControl for a document or control that is gone, or why a control refused it (the
///         controls before it keep the value then)
auto editControlFields(const EditWorld& world, UndoStack& history, std::uint64_t document, std::span<const ui::ControlId> controls,
    std::string_view field, const reflect::Value& value, VectorElements elements, bool continuous = false) -> std::expected<void, Error>;

/// @brief Renames the control 'control' of the UI document 'document' (open in EditWorld::uiDocuments). With 'continuous'
///        (the name is still being typed) the next rename extends this one.
/// @return InvalidName for a name checkControlName refuses, MissingDocument or MissingControl (nothing changed then)
auto renameControl(const EditWorld& world, UndoStack& history, std::uint64_t document, ui::ControlId control, std::string name,
    bool continuous = false) -> std::expected<void, Error>;

/// @brief Gives the control 'control' of the UI document 'document' (open in EditWorld::uiDocuments) the theme overrides
///        'overrides' (ControlThemeEdit): one property added, changed or removed. With 'continuous' (a drag) the next
///        edit of the same control's overrides extends it.
/// @return MissingDocument or MissingControl (nothing changed then)
auto editControlTheme(const EditWorld& world, UndoStack& history, std::uint64_t document, ui::ControlId control, ui::ThemeStates overrides,
    bool continuous = false) -> std::expected<void, Error>;

/// @brief Adds a default control of the registered control type 'typeName' as the last child of 'parent' of the UI
///        document 'document' (open in EditWorld::uiDocuments; newControlEdit), as one undo entry.
/// @return The new control's ID; MissingDocument, MissingControl for a parent that is not in the document, UiFailed for a
///         type that can't be created (nothing changed then)
auto addControl(const EditWorld& world, UndoStack& history, std::uint64_t document, std::string_view typeName, ui::ControlId parent)
    -> std::expected<ui::ControlId, Error>;

/// @brief Deletes 'controls' of the UI document 'document' (selectedRoots: none inside another) with their subtrees, as one
///        undo entry ("Delete 2 controls"). A control that fails is skipped and the others are still deleted. The caller
///        prunes the ControlSelection.
/// @return The first failure: MissingDocument, MissingControl, RootControl for the root
auto deleteControls(const EditWorld& world, UndoStack& history, std::uint64_t document, std::span<const ui::ControlId> controls)
    -> std::expected<void, Error>;

/// @brief Copies 'controls' of the UI document 'document' (selectedRoots) with their subtrees, each right after its
///        control (duplicateControlEdit), as one undo entry ("Duplicate 2 controls").
/// @return The copies in the order of 'controls', or the first failure (MissingDocument, MissingControl, RootControl);
///         the copies made before it stay then
auto duplicateControls(const EditWorld& world, UndoStack& history, std::uint64_t document, std::span<const ui::ControlId> controls)
    -> std::expected<std::vector<ui::ControlId>, Error>;

/// @brief The offsets that keep 'control' where it is on screen as a child of 'newParent' (offsetsKeepingRect with the
///        rectangles of a canvas that shows the document); none keeps its offsets.
using KeepRect = std::function<std::optional<ui::Sides>(const ui::Control& control, const ui::Control& newParent)>;

/// @brief Moves 'controls' of the UI document 'document' (selectedRoots: in tree order, none inside another) as a drop on
///        'target' in 'zone' does (checkControlDrop), keeping their order, as one undo entry ("Move 2 controls"): before
///        or after 'target' the first goes there and each next one after the one before it; into it they become its
///        last children. A control that changes its parent gets the offsets 'keepRect' gives; one that stays among its
///        siblings keeps its offsets.
/// @return What checkControlDrop refuses (nothing changed then), MissingDocument, or the first move that failed
auto moveControls(const EditWorld& world, UndoStack& history, std::uint64_t document, std::span<const ui::ControlId> controls, ui::ControlId target,
    ControlDrop zone, const KeepRect& keepRect = {}) -> std::expected<void, Error>;

/// @brief Renames 'entity'. With 'continuous' (the name is still being typed) the next rename extends this one.
auto renameEntity(const EditWorld& world, UndoStack& history, world::Entity entity, std::string name, bool continuous = false)
    -> std::expected<void, Error>;

/// @brief Makes 'entity' the child of 'parent' at 'index' (see Registry::insertChild), or a root entity for a null
///        'parent', keeping its place in the world: its local Transform is recomputed below the new parent.
/// @return An error (and nothing changed) for a cycle, or a parent of a scene instance
auto moveEntity(const EditWorld& world, UndoStack& history, world::Entity entity, world::Entity parent, std::size_t index)
    -> std::expected<void, Error>;

/// @brief Moves 'entity' next to 'sibling', before or after it under the sibling's parent (a drop between two rows of
///        the hierarchy), as moveEntity does.
auto moveEntityBeside(const EditWorld& world, UndoStack& history, world::Entity entity, world::Entity sibling, bool after)
    -> std::expected<void, Error>;

/// @brief Gives 'entity' a default instance of the component 'type' (see addComponent). Refuses a holder's link
///        (isInstanceLink).
auto addComponent(const EditWorld& world, UndoStack& history, world::Entity entity, const reflect::TypeInfo& type)
    -> std::expected<void, Error>;

/// @brief Removes the entity's component 'type'; undo adds it back with its field values. Refuses a required one and a
///        holder's link (isInstanceLink), whose members would stay behind, unsaved.
auto removeComponent(const EditWorld& world, UndoStack& history, world::Entity entity, const reflect::TypeInfo& type)
    -> std::expected<void, Error>;

/// @brief Sets every field of the entity's component 'type' (or, with 'scriptIndex', its script of that number and
///        type) to the values of a default instance. One undo entry; none if they already are the defaults.
auto resetFields(const EditWorld& world, UndoStack& history, world::Entity entity, const reflect::TypeInfo& type,
    std::optional<std::size_t> scriptIndex = std::nullopt) -> std::expected<void, Error>;

/// @brief Writes the fields that 'text' (componentToText of the same type, copied from any entity) holds to the
///        entity's component 'type' or script, as resetFields does; the other fields keep their values. One undo entry.
/// @return Why 'text' does not apply (see componentFromText); nothing is changed then
auto pasteFields(const EditWorld& world, UndoStack& history, world::Entity entity, const reflect::TypeInfo& type,
    std::optional<std::size_t> scriptIndex, std::string_view text) -> std::expected<void, Error>;

/// @brief Sets 'field' of the entity's component 'type' (or, with 'scriptIndex', its script of that number and type)
///        to 'value', running world.prepare and the change hook (setField). With 'continuous' (the widget is still
///        being dragged or typed in) the next edit of the same field extends this entry, until UndoStack::seal. An edit
///        of a field that decides whether others are active (reflect::FieldInfo::activeWhen names it) records every
///        field, so undo brings back the others' values too (a Collider's sizes with its old shape).
/// @return An error (nothing changed) for a missing component, an unknown field or a value the setter rejects
auto editField(const EditWorld& world, UndoStack& history, world::Entity entity, const reflect::TypeInfo& type,
    std::optional<std::size_t> scriptIndex, std::string_view field, const reflect::Value& value, bool continuous = false)
    -> std::expected<void, Error>;

// The edits of several selected entities (the inspector's multi-edit): each is one undo entry titled for the number of
// entities ("Edit Health.value on 3 entities"); for one entity it is that entity's edit. An entity the edit fails for
// is skipped and the others are still edited; the first failure is returned. With 'scriptIndex' the field edits change
// each entity's script of that number and type, as the edits of one entity do.

/// @brief Sets 'field' of the component 'type' of each of 'entities' to 'value' (editField); of several entities, of a
///        vector other than a color only the 'elements' (those the widget edited, All for the whole value), each entity
///        keeping its others; one entity is given 'value' as it is. With 'continuous' (the widget is still being dragged)
///        the next edit of the same field on the same entities extends the entry, until UndoStack::seal.
auto editField(const EditWorld& world, UndoStack& history, std::span<const world::Entity> entities, const reflect::TypeInfo& type,
    std::optional<std::size_t> scriptIndex, std::string_view field, const reflect::Value& value, VectorElements elements, bool continuous = false)
    -> std::expected<void, Error>;

/// @brief Sets every field of the component 'type' of each of 'entities' to its default (resetFields).
auto resetFields(const EditWorld& world, UndoStack& history, std::span<const world::Entity> entities, const reflect::TypeInfo& type,
    std::optional<std::size_t> scriptIndex = std::nullopt) -> std::expected<void, Error>;

/// @brief Writes the fields 'text' holds to the component 'type' of each of 'entities' (pasteFields).
/// @return Why 'text' does not apply; nothing is changed then
auto pasteFields(const EditWorld& world, UndoStack& history, std::span<const world::Entity> entities, const reflect::TypeInfo& type,
    std::optional<std::size_t> scriptIndex, std::string_view text) -> std::expected<void, Error>;

/// @brief Gives a default instance of the component 'type' to those of 'entities' that lack it (addComponent);
///        titled for their number ("Add Health to 2 entities"). Nothing to do when all have it.
auto addComponent(const EditWorld& world, UndoStack& history, std::span<const world::Entity> entities, const reflect::TypeInfo& type)
    -> std::expected<void, Error>;

/// @brief Removes the component 'type' from each of 'entities' (removeComponent): "Remove Health from 3 entities".
auto removeComponent(const EditWorld& world, UndoStack& history, std::span<const world::Entity> entities, const reflect::TypeInfo& type)
    -> std::expected<void, Error>;

/// @brief What a gizmo drag changes of the entities it drags (draggedTransform).
enum class DragKind : std::uint8_t
{
    Move,
    Rotate,
    Scale,
};

/// @brief The local Transform a gizmo drag gives an entity that began it with 'start' and is now at the world matrix
///        'world', below a parent at 'parentGlobal'. A move changes the location, a rotation the rotation and the
///        location, a scale the scale and the location; the rest is the start's bit for bit, since the decomposition of
///        'world' (world::toLocal) gives it back with float error, or wrong where the parent shears the entity.
[[nodiscard]] auto draggedTransform(DragKind kind, const Transform& start, const GlobalTransform& parentGlobal, const math::Float4x4& world) -> Transform;

/// @brief A drag of several entities' local Transforms (the gizmo moving the selected roots), recorded as one undo
///        entry when it ends. An entity of a scene instance is recorded as overrides of its holder; a Locked one is
///        left out.
class TransformDrag
{
public:
    /// @brief Begins a drag of 'entities', keeping their Transforms; those without one or Locked are left out. 'verb' (Move,
    ///        Rotate, Scale) titles the entry of several entities: "Move 3 entities".
    TransformDrag(const EditWorld& world, std::span<const world::Entity> entities, std::string verb);

    /// @brief The Transform 'entity' had when the drag began; none for an entity not in the drag.
    [[nodiscard]] auto start(StableId entity) const -> std::optional<Transform>;

    /// @brief Writes 'transform' to the local Transform of 'entity', one of the drag's, through its change hook.
    ///        Records nothing.
    /// @return An error (nothing written) for an entity not in the drag or without a Transform, or a failed write
    auto update(const EditWorld& world, world::Entity entity, const Transform& transform) -> std::expected<void, Error>;

    /// @brief Records the drag as one undo entry: each entity's Transform from before it began to now. Entities that
    ///        are gone are skipped; a drag that ends where it began records nothing.
    void end(const EditWorld& world, UndoStack& history) const;

private:
    struct Start
    {
        StableId entity;
        Transform transform; ///< When the drag began
    };

    std::vector<Start> m_starts;
    std::string m_verb;
};

/// @brief Sets the overridden fields of the component 'type' of 'entity', an Overridable entity, back to the values of
///        its instance's scene and drops their overrides. One undo entry; none if the component has no overrides.
/// @return An error (nothing changed) for an entity that is not Overridable or a scene value that cannot be read
auto revertOverrides(const EditWorld& world, UndoStack& history, world::Entity entity, const reflect::TypeInfo& type)
    -> std::expected<void, Error>;

/// @brief Unpacks the scene instance 'holder' holds: the entities of its scene become plain entities of the world
///        with the IDs and values they have (the overrides are written to them already), and the holder loses its
///        SceneInstance. The instances those entities hold stay instances. Undo links them again.
/// @return An error (nothing changed) for an entity that holds no instance, is part of one or waits for its scene (canUnpack)
auto unpackInstance(const EditWorld& world, UndoStack& history, world::Entity holder) -> std::expected<void, Error>;

/// @brief Unpacks the scene instance each of 'holders' holds (unpackInstance), as one undo entry ("Unpack 2 instances");
///        one holder records its own entry. A holder that fails is skipped and the others are still unpacked.
/// @return The first failure
auto unpackInstances(const EditWorld& world, UndoStack& history, std::span<const world::Entity> holders) -> std::expected<void, Error>;

/// @brief Attaches a new script of type 'type' to 'entity', after its other scripts, and adds the components it needs
///        (reflect::TypeBuilder::needs) that the entity lacks, as default instances. One undo entry.
/// @return An error (nothing changed) for an entity whose scripts are not the editor's to change, a type that is no
///         script, or a needed component that is not registered, that addComponent refuses or that is a singleton another
///         entity has
auto attachScript(const EditWorld& world, UndoStack& history, world::Entity entity, const reflect::TypeInfo& type)
    -> std::expected<void, Error>;

/// @brief Detaches the entity's script number 'index'; undo attaches it back there with its field values.
auto detachScript(const EditWorld& world, UndoStack& history, world::Entity entity, std::size_t index)
    -> std::expected<void, Error>;
}
