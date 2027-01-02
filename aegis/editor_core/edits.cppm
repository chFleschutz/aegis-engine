export module aegis.editor.core:edits;
import std;
import aegis.assets.data;
import aegis.reflect;
import aegis.rhi.types;
import aegis.serialize;
import aegis.ui;
import aegis.world;
import :error;
import :import_settings_document;
import :inspector;
import :material_document;
import :skeleton_document;
import :ui_document;

export namespace aegis::editor
{
/// @brief One edited field, recorded through the type registry: nothing here is editor- or game-specific.
struct FieldEdit
{
    StableId entity;
    std::string type;                       ///< The registered component or script type
    std::string field;                      ///< The field's name
    std::optional<std::size_t> scriptIndex; ///< Which of the entity's scripts, for a script type
    reflect::Value oldValue;
    reflect::Value newValue;
    bool open{ false }; ///< A continuous edit (a drag) that the next edit of the same field extends

    [[nodiscard]] auto sameTarget(const FieldEdit& other) const -> bool
    {
        return entity == other.entity && type == other.type && field == other.field && scriptIndex == other.scriptIndex;
    }
};

/// @brief Every field of a component or script written at once: a gizmo drag writes the whole Transform, Reset and
///        Paste write the fields they change.
struct ComponentEdit
{
    StableId entity;
    std::string type;                       ///< The registered component or script type
    std::optional<std::size_t> scriptIndex; ///< Which of the entity's scripts, for a script type
    FieldValues oldValues;
    FieldValues newValues;
    bool open{ false }; ///< A continuous edit (a drag) that the next edit of the same component extends

    [[nodiscard]] auto sameTarget(const ComponentEdit& other) const -> bool
    {
        return entity == other.entity && type == other.type && scriptIndex == other.scriptIndex;
    }
};

/// @brief A component added with its field values, or removed (then undo adds it back with them).
struct AddComponentEdit
{
    StableId entity;
    std::string type; ///< The registered component type
    FieldValues values;
    bool remove{ false };
};

/// @brief A script attached with its field values, or detached (then undo attaches it back at its index).
struct AttachScriptEdit
{
    StableId entity;
    std::string type;       ///< The registered script type
    std::size_t index{ 0 }; ///< Its place among the entity's scripts
    FieldValues values;
    bool detach{ false };
};

/// @brief An entity's Name changed.
struct RenameEdit
{
    StableId entity;
    std::string oldName;
    std::string newName;
    bool open{ false }; ///< Still being typed: the next rename of the same entity extends it

    [[nodiscard]] auto sameTarget(const RenameEdit& other) const -> bool { return entity == other.entity; }
};

/// @brief Where an entity sits in the hierarchy, and its local Transform there.
struct HierarchyPlace
{
    std::optional<StableId> parent; ///< None for a root entity
    std::size_t index{ 0 };         ///< Among the parent's children; unused for a root
    Transform transform;            ///< The local Transform that keeps the entity where it is in the world
};

/// @brief An entity reparented or reordered among its siblings, keeping its place in the world.
struct MoveEdit
{
    StableId entity;
    HierarchyPlace oldPlace;
    HierarchyPlace newPlace;
};

/// @brief An entity and its descendants created (Create, Duplicate) or destroyed, kept as a snapshot with their
///        IDs (serialize::saveScene of the root), so undoing a destroy restores the same StableIds.
struct SubtreeEdit
{
    serialize::Scene subtree;
    StableId root;
    std::optional<StableId> parent; ///< None for a root entity
    std::size_t index{ 0 };         ///< The root's place among the parent's children
    bool destroy{ false };
};

/// @brief A parameter of a material file set, changed or removed (the material editor). It changes the editor's copy of
///        the file (MaterialDocuments) and the loaded material, not the world; Save writes the file. While the file names
///        another template (it changed on disk), undo and redo step over the edit with a warning.
struct MaterialEdit
{
    std::uint64_t material{ 0 };           ///< The material file's asset ID
    std::uint64_t templateId{ 0 };         ///< The asset ID of the template the parameter is of
    std::string file;                      ///< The file's name, for titles ("brick.material")
    std::string parameter;                 ///< The parameter's name
    std::optional<reflect::Node> oldValue; ///< None: not in the file (the template's default)
    std::optional<reflect::Node> newValue;
    bool open{ false }; ///< A continuous edit (a drag) that the next edit of the same parameter extends

    [[nodiscard]] auto sameTarget(const MaterialEdit& other) const -> bool { return material == other.material && templateId == other.templateId && parameter == other.parameter; }
};

/// @brief The alpha mode and cull mode of a material file changed: the variant its material draws with. Stepped over like a
///        MaterialEdit while the file names another template.
struct MaterialModeEdit
{
    std::uint64_t material{ 0 };   ///< The material file's asset ID
    std::uint64_t templateId{ 0 }; ///< The asset ID of the template the file named
    std::string file;              ///< The file's name, for titles ("brick.material")
    assets::AlphaMode oldAlphaMode{ assets::AlphaMode::Opaque };
    assets::AlphaMode newAlphaMode{ assets::AlphaMode::Opaque };
    rhi::CullMode oldCullMode{ rhi::CullMode::Back };
    rhi::CullMode newCullMode{ rhi::CullMode::Back };
};

/// @brief What a SocketEdit changes, for titles.
enum class SocketChange
{
    Add,
    Remove,
    Rename,
    Joint,  ///< The joint the socket sits on
    Offset, ///< Its translation, rotation or scale
};

/// @brief A socket of a skeleton added, removed, renamed, moved to another joint or given another offset (the skeleton
///        editor), each side all of the skeleton's sockets. It changes the editor's copy of them (SkeletonDocuments) and
///        the loaded skeleton, not the world; Save writes them to the model's sidecar. While the skeleton is removed
///        (SkeletonDocument::removed), undo and redo step over the edit with a warning.
struct SocketEdit
{
    std::uint64_t skeleton{ 0 }; ///< The skeleton's asset ID
    std::string file;            ///< The model file's name, for titles ("Fox.gltf")
    SocketChange change{ SocketChange::Offset };
    std::string socket; ///< The socket's name, for titles (before a rename)
    std::vector<assets::Socket> oldSockets;
    std::vector<assets::Socket> newSockets;
    bool open{ false }; ///< A continuous edit (a drag) that the next edit of the same socket extends

    [[nodiscard]] auto sameTarget(const SocketEdit& other) const -> bool
    {
        return skeleton == other.skeleton && change == other.change && socket == other.socket;
    }
};

/// @brief An import setting of a foreign file, or of a texture embedded in it, changed (the texture and the model editor).
///        It changes the editor's copy (ImportSettingsDocuments), not the world or the loaded asset; Save writes it to the
///        file's sidecar and reimports the file. While the file is gone (ImportSettingsDocument::removed), undo and redo step
///        over the edit with a warning.
struct ImportSettingsEdit
{
    std::uint64_t asset{ 0 }; ///< The file's main asset ID
    std::string file;         ///< The file's name, for titles ("painting.png")
    std::string part;         ///< The embedded texture's sub-asset key; empty for the file's own setting
    ImportSetting setting{ ImportSetting::Srgb };
    std::optional<bool> oldValue; ///< None for the default
    std::optional<bool> newValue;
};

/// @brief Fields of a component of a scene instance's entity set as overrides (an edit of the entity records one), or
///        set back to the values of the instance's scene (Revert). The holder's serialize::SceneInstance keeps the
///        overrides, so saving writes them.
struct OverrideEdit
{
    StableId holder;
    std::uint64_t localId{ 0 }; ///< The entity's ID in the instance's scene (serialize::InstanceMember::localId)
    StableId entity;
    std::string type;                       ///< The registered component type
    FieldValues oldValues;                  ///< The fields the edit changes, before it; for a field that decides about
                                            ///< others (a Collider's shape) also those active before it, in the type's order
    FieldValues newValues;                  ///< The fields the edit changes, after it: a subset of the old side's
    std::vector<std::string> oldOverridden; ///< Which of those fields had an override before
    std::vector<std::string> newOverridden; ///< Which have one after: all of them for an edit, none for a revert
    bool open{ false };                     ///< A continuous edit (a drag) that the next edit of the same fields extends

    [[nodiscard]] auto sameTarget(const OverrideEdit& other) const -> bool
    {
        return entity == other.entity && type == other.type && std::ranges::equal(newValues, other.newValues, {}, &FieldValue::field, &FieldValue::field);
    }
};

/// @brief One entity of an unpacked scene instance, with what made it part of the instance.
struct UnpackedMember
{
    StableId entity;
    serialize::InstanceMember member;
};

/// @brief A scene instance unpacked: the entities of its own scene became plain entities of the world (those of the
///        instances it holds stay theirs), and the holder lost its SceneInstance with the overrides. The world looks
///        the same; undo links them again.
struct UnpackEdit
{
    StableId holder;
    serialize::SceneInstance instance; ///< The holder's, with its overrides
    std::vector<UnpackedMember> members;
};

/// @brief One field of a control of a UI document, written through the setter of the control's registered type (that of
///        the control object, as serialize::saveUiDocument finds it). It changes the editor's copy of the document
///        (EditedUiDocuments), not the world; Save writes the file.
struct ControlFieldEdit
{
    std::uint64_t document{ 0 }; ///< The UI document's asset ID
    std::string file;            ///< The file's name, for messages ("hud.ui")
    ui::ControlId control;
    std::string name;  ///< The control's name when the edit was recorded, for titles
    std::string type;  ///< The control's type name when the edit was recorded, for titles
    std::string field; ///< The field's name
    reflect::Value oldValue;
    reflect::Value newValue;
    bool open{ false }; ///< A continuous edit (a drag) that the next edit of the same field extends

    [[nodiscard]] auto sameTarget(const ControlFieldEdit& other) const -> bool
    {
        return document == other.document && control == other.control && field == other.field;
    }
};

/// @brief A control of a UI document renamed. Applying it fails for a name checkControlName refuses.
struct ControlRenameEdit
{
    std::uint64_t document{ 0 }; ///< The UI document's asset ID
    std::string file;            ///< The file's name, for messages ("hud.ui")
    ui::ControlId control;
    std::string oldName;
    std::string newName;
    bool open{ false }; ///< Still being typed: the next rename of the same control extends it

    [[nodiscard]] auto sameTarget(const ControlRenameEdit& other) const -> bool { return document == other.document && control == other.control; }
};

/// @brief A control of a UI document and its subtree added (Add, Duplicate) or removed (Delete), kept as a snapshot with
///        their control IDs and names (serialize::saveControl), so undoing a delete restores the same ones. Applying it
///        fails for the root, for a control ID the document has already and for a name a sibling has.
struct ControlSubtreeEdit
{
    std::uint64_t document{ 0 }; ///< The UI document's asset ID
    std::string file;            ///< The file's name, for messages ("hud.ui")
    ui::ControlId parent;        ///< The control the subtree's root is a child of
    std::size_t index{ 0 };      ///< The root's place among the parent's children
    serialize::UiControl subtree;
    bool remove{ false };
    std::string duplicateOf; ///< The name of the control a duplicate copies, for titles; empty for an add or a delete
};

/// @brief A control of a UI document moved to another parent or another place among its siblings
///        (ui::ControlTree::moveControl), with its offsets set to each side's. Applying it fails for the root, a move
///        into the control's own subtree and a name the new siblings have.
struct ControlMoveEdit
{
    std::uint64_t document{ 0 }; ///< The UI document's asset ID
    std::string file;            ///< The file's name, for messages ("hud.ui")
    ui::ControlId control;
    std::string name; ///< The control's name when the edit was recorded, for titles
    ui::ControlId oldParent;
    std::size_t oldIndex{ 0 }; ///< Among the old parent's children, counted without the control
    ui::Sides oldOffsets;
    ui::ControlId newParent;
    std::size_t newIndex{ 0 }; ///< Among the new parent's children, counted without the control
    ui::Sides newOffsets;
};

/// @brief The theme overrides of a control of a UI document (ui::Control::themeOverrides) changed: a property added,
///        changed or removed, each side the whole set. It changes the editor's copy of the document (EditedUiDocuments);
///        Save writes them.
struct ControlThemeEdit
{
    std::uint64_t document{ 0 }; ///< The UI document's asset ID
    std::string file;            ///< The file's name, for messages ("hud.ui")
    ui::ControlId control;
    std::string name; ///< The control's name when the edit was recorded, for titles
    ui::ThemeStates oldOverrides;
    ui::ThemeStates newOverrides;
    bool open{ false }; ///< A continuous edit (a drag) that the next edit of the same control's overrides extends

    [[nodiscard]] auto sameTarget(const ControlThemeEdit& other) const -> bool { return document == other.document && control == other.control; }
};

/// @brief One entry of the undo history: any edit the editor makes.
using Edit = std::variant<FieldEdit, ComponentEdit, AddComponentEdit, AttachScriptEdit, RenameEdit, MoveEdit, SubtreeEdit, MaterialEdit, MaterialModeEdit, OverrideEdit,
    UnpackEdit, ControlFieldEdit, ControlRenameEdit, ControlSubtreeEdit, ControlMoveEdit, ControlThemeEdit, SocketEdit, ImportSettingsEdit>;

/// @brief Which side of an edit to write.
enum class EditSide
{
    Old, ///< Undo
    New, ///< Redo
};

/// @brief Gives a loaded material the parameters of its edited file (the asset library's applyMaterialFile).
using ApplyMaterial = std::function<std::expected<void, Error>(const MaterialDocument& document)>;

/// @brief Gives a loaded skeleton the sockets of its edited document (the asset library's setSkeletonSockets).
using ApplySockets = std::function<std::expected<void, Error>(const SkeletonDocument& document)>;

/// @brief The world edits apply to, with the type registry they are recorded through, and the material files, skeletons,
///        import settings and UI documents they edit.
struct EditWorld
{
    const reflect::TypeRegistry& types;
    world::Registry& registry;
    PrepareField prepare{};                             ///< Finishes a written or created component (the asset library resolves its references)
    MaterialDocuments* materials{ nullptr };            ///< The material files a MaterialEdit or MaterialModeEdit changes; none refuses them
    ApplyMaterial applyMaterial{};                      ///< Shows a changed material file in its loaded material; none changes only the file
    EditedUiDocuments* uiDocuments{ nullptr };          ///< The UI documents the control edits change; none refuses them
    SkeletonDocuments* skeletons{ nullptr };            ///< The skeletons a SocketEdit changes; none refuses them
    ApplySockets applySockets{};                        ///< Shows a skeleton's changed sockets in the loaded skeleton; none changes only the document
    ImportSettingsDocuments* importSettings{ nullptr }; ///< The import settings an ImportSettingsEdit changes; none refuses them
    std::uint64_t scene{ 0 };                           ///< The scene asset the world is saved as, which no instance may hold; 0 for none yet
};

/// @brief What 'edit' does, for messages: "Health.value", "add Health", "destroy 'Lamp'".
[[nodiscard]] auto describe(const Edit& edit) -> std::string;

/// @brief What 'edit' does, for a menu item ("Undo Move 'Helmet'"): a verb, what it changed and the name of its
///        entity in 'registry' (left out when the entity is gone or unnamed). A Transform edit of only its location,
///        rotation or scale is a Move, Rotate or Scale, as the gizmo's modes call them.
[[nodiscard]] auto editTitle(const Edit& edit, const world::Registry& registry) -> std::string;

/// @brief What an undo entry does, for a menu item: the title of the group that recorded it, or else editTitle of its
///        first edit (an entry recorded outside a group has one); empty for no edits.
[[nodiscard]] auto entryTitle(std::span<const Edit> edits, std::string_view groupTitle, const world::Registry& registry) -> std::string;

/// @brief The values of every registered field of 'object', an instance of 'type'.
[[nodiscard]] auto fieldValues(const reflect::TypeInfo& type, const void* object) -> FieldValues;

/// @brief Whether two values are the same.
[[nodiscard]] auto sameValue(const reflect::Value& a, const reflect::Value& b) -> bool;
[[nodiscard]] auto sameValues(const FieldValues& a, const FieldValues& b) -> bool;

/// @brief Writes one side of 'edit' to the world through the type registry, with the component's change hook, as
///        the editor's own edits do. An edit of a document that its loaded asset refuses (EditWorld::applyMaterial,
///        applySockets) fails; one that no longer fits its document (a material of another template now, a skeleton or
///        file marked removed) is stepped over with a warning.
/// @return Why it no longer applies (the entity, component or script is gone, a type or field is not registered,
///         a restored ID is taken); nothing is changed then, except the fields a component edit wrote before the
///         one that failed
[[nodiscard]] auto applyEdit(const EditWorld& world, const Edit& edit, EditSide side) -> std::expected<void, Error>;

/// @brief An edit of an undo entry that no longer applies (applyEdits).
struct EditFailure
{
    std::string edit; // describe(edit)
    Error error;
};

/// @brief Writes one side of every edit of an undo entry (UndoStack::nextUndo, nextRedo): the old sides last to first,
///        the new sides first to last. At the first edit that no longer applies it rolls back, best effort: it writes
///        the other side of that edit if it is a component or override edit (which may have written some of its
///        fields; every other kind changes nothing when it fails), then of each edit written before it, in the
///        opposite order, so the world is as before the call. An edit that its loaded asset refuses (its file is gone or
///        broken on disk) applies with a warning: the document has the value, and the asset takes it when it loads again.
/// @return Empty when every edit applied; else why the failing edit no longer applies, followed by any edit whose
///         rollback failed too
[[nodiscard]] auto applyEdits(const EditWorld& world, std::span<const Edit> edits, EditSide side) -> std::vector<EditFailure>;

/// @brief Adds a default control of the registered control type 'typeName' (ui::createControl) to the UI document
///        'document', as the child of 'parent' at 'index': it is named by uniqueChildName from the type's name and has a
///        new control ID (newControlId).
/// @return MissingControl for a parent that is not in the document; UiFailed for a type that can't be created;
///         SerializeFailed if the new control can't be captured
[[nodiscard]] auto newControlEdit(const reflect::TypeRegistry& types, const EditedUiDocument& document, std::string_view typeName, ui::ControlId parent,
    std::size_t index) -> std::expected<ControlSubtreeEdit, Error>;

/// @brief Copies 'control' of the UI document 'document' and its subtree, inserted right after it: every control ID of
///        the copy is a new one, and its root is renamed by uniqueChildName from the control's name. Of several controls
///        (selectedRoots), make each edit after applying the one before, so the copies keep their order and their names.
/// @return RootControl for the root; MissingControl for a control that is not in the document; SerializeFailed if the
///         control can't be captured
[[nodiscard]] auto duplicateControlEdit(const reflect::TypeRegistry& types, const EditedUiDocument& document, ui::ControlId control)
    -> std::expected<ControlSubtreeEdit, Error>;

/// @brief Removes 'control' of the UI document 'document' and its subtree, kept as a snapshot for undo.
/// @return RootControl for the root; MissingControl for a control that is not in the document; SerializeFailed if the
///         control can't be captured
[[nodiscard]] auto deleteControlEdit(const reflect::TypeRegistry& types, const EditedUiDocument& document, ui::ControlId control)
    -> std::expected<ControlSubtreeEdit, Error>;

/// @brief Moves 'control' of the UI document 'document' to 'newParent', before its child at 'newIndex' (counted without
///        'control'), with 'newOffsets' (offsetsKeepingRect's keep its place on screen; its current offsets leave them
///        unchanged). The old side is where it is now.
/// @return RootControl for the root; MissingControl for a control or parent that is not in the document
[[nodiscard]] auto moveControlEdit(const EditedUiDocument& document, ui::ControlId control, ui::ControlId newParent, std::size_t newIndex,
    const ui::Sides& newOffsets) -> std::expected<ControlMoveEdit, Error>;
}
