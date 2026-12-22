export module aegis.serialize:ui_document;
import std;
import aegis.reflect;
import aegis.ui;
import :error;

// UI document files (`.ui`, docs/adr/0016-own-retained-ui-for-games-and-editor.md):
//
//     {
//       "type": "UiDocument",
//       "id": "4f1a9c0e7b2d5836",
//       "version": 1,
//       "types": { "Control": 1, "Row": 1 },
//       "root": {
//         "id": "0a3e5c7b9d1f2468",
//         "name": "Root",
//         "type": "Control",
//         "fields": { "visible": true, "anchorLeft": 0, ... },
//         "themeOverrides": { "normal": { "colors": { "fontColor": [1, 0.8, 0, 1] }, "fontSize": 24 } },
//         "children": [
//           { "id": "6b8d0f2a4c6e8a1c", "name": "Hud", "type": "Row", "fields": { ..., "separation": 4 }, "children": [] }
//         ]
//       }
//     }
//
// - The header: the file type, the document's asset ID, the version of this layout, and the version of every control
//   type the document uses. Older type versions are upgraded through the type's migrations when the file is read
//   (reflect::TypeInfo, as for components); a version newer than the registered type is an error.
// - One root control, its children nested in sibling order. Each control has a control ID (not zero, unique in the
//   document) and a name (not empty, without '/', unique among its siblings), so a control path names at most one
//   control.
// - A control's fields are written by their current names, every active field in registration order. Reading accepts
//   earlier type and field names (aliases), any order and missing fields (they keep their defaults); unknown types,
//   unknown fields and unknown keys are errors. "fields" and "children" may be left out.
// - A control's "themeOverrides" are its own theme properties (ui::Control::themeOverrides), in the layout of one entry
//   of a theme file without "base" (`.theme`, :theme): states, then "colors", "constants", "font", "fontSize" and
//   "styleBoxes". Font and texture references are asset IDs, or null for none; whoever loads the document resolves
//   them. The key is optional and written only for a control that has overrides.
// - The writer emits the keys in the order above, so reading and writing a file it wrote gives the same bytes.
export namespace aegis::serialize
{
// The version of the UI document layout itself (header, control nesting), apart from the control types' versions.
inline constexpr std::uint32_t uiDocumentVersion = 1;

// One control of a UI document, with its subtree.
struct UiControl
{
    std::uint64_t id{ 0 }; // Its control ID
    std::string name;
    const reflect::TypeInfo* type{ nullptr }; // A registered control type
    reflect::Node fields;                     // An object node at the type's current version, by current field names
    ui::ThemeStates themeOverrides;           // Its own theme properties (ui::Control::themeOverrides); empty for none
    std::vector<UiControl> children;          // In sibling order
    std::uint32_t line{ 0 };                  // Where the control starts in the file it was read from; 0 if none
};

// A UI document asset: a control tree as a file holds it, checked against the type registry. Never live; instantiate
// it into a control tree.
struct UiDocument
{
    static constexpr std::string_view assetType{ "UiDocument" }; // For the editor (reflect::FieldInfo::assetType)

    std::uint64_t id{ 0 };
    UiControl root;
};

// Reads a UI document and checks it against the registry: its layout, every control type and field, every value's
// kind, the control IDs (not zero, unique) and the names (not empty, without '/', unique among siblings).
// Errors carry the line they are about.
[[nodiscard]] auto parseUiDocument(std::string_view text, const reflect::TypeRegistry& types) -> std::expected<UiDocument, Error>;

// The file of `document`: the same input gives the same bytes.
[[nodiscard]] auto writeUiDocument(const UiDocument& document) -> std::expected<std::string, Error>;

// Creates `control` and its subtree: each control by its registered type (the ui::ControlFactory of UiControl::type),
// with its control ID and name, its fields set through reflection in registration order, its theme overrides (their
// font and texture references by ID only), and its children in order. Fails with UnknownType for a type that cannot be
// created and InvalidValue for a value its field's setter refuses, at the control's or the field's line.
[[nodiscard]] auto instantiateControl(const UiControl& control, const reflect::TypeRegistry& types)
    -> std::expected<std::unique_ptr<ui::Control>, Error>;

// Creates the document's controls as a control tree, with its root as the tree's root (instantiateControl).
[[nodiscard]] auto instantiate(const UiDocument& document, const reflect::TypeRegistry& types) -> std::expected<ui::ControlTree, Error>;

// Captures `control` and its subtree: each control by its registered type (that of the control object itself), its
// control ID, name, active fields, theme overrides and children. Fails with UnknownType for a control whose type is not
// registered as a control, InvalidData for a zero control ID or a bad name and DuplicateControl for an ID used twice in
// the subtree or a sibling name used twice: what parseUiDocument would refuse.
[[nodiscard]] auto saveControl(const ui::Control& control, const reflect::TypeRegistry& types) -> std::expected<UiControl, Error>;

// Captures `tree` as the UI document `id`, its root and the root's subtree by saveControl.
[[nodiscard]] auto saveUiDocument(const ui::ControlTree& tree, const reflect::TypeRegistry& types, std::uint64_t id)
    -> std::expected<UiDocument, Error>;
}
