// aegis.reflect: the type registry.
//
// A runtime description of every type that can be saved, shown in an editor or scripted. A type is
// registered by an explicit, stable name (the name is the save-file format, so it is never derived
// from the C++ class name), followed by one `.field(...)` call per persistent member:
//
//     aegis::reflect::TypeRegistry types;
//     types.component<PointLight>("PointLight")
//         .field("color", &PointLight::color)
//         .field("intensity", &PointLight::intensity);
//
// Built-in components and a game's own types register through this same API.
//
// A type can instead declare its fields beside their members with AEGIS_FIELD (aegis/reflect/field.h): registering it
// registers them, then calls its static `describe(auto& type)` for what the macro can't say. Explicit calls still add
// to them (docs/adr/0024-declared-fields-repeat-their-name.md):
//
//     struct PointLight
//     {
//         AEGIS_FIELD(intensity, .min = 0.0, .unit = "W") float intensity{ 1.0f };
//     };
//
// The editor's metadata goes on the same builder: per type a display name, a category, a tooltip and
// `required`, per field a FieldMeta (a widget hint, limits, read-only, a tooltip). Serializers ignore it, so it never
// changes a file:
//
//     types.component<PointLight>("PointLight")
//         .displayName("Point Light")
//         .category("Lighting")
//         .field("color", &PointLight::color, { .widget = FieldWidget::Color })
//         .field("intensity", &PointLight::intensity, { .min = 0.0, .step = 1.0 });
//
// Saved forms change over time, so each type has its own version (1 until it is raised) and one
// migration per step, which upgrades the saved fields from version n to n + 1 on load. A renamed type
// or field keeps its old name as an alias, so files written before the rename still load:
//
//     types.component<PointLight>("PointLight")
//         .field("color", &PointLight::color)
//         .field("intensity", &PointLight::intensity)
//         .version(2)
//         .migration(1, [](Node& fields) { ...; return std::expected<void, Error>{}; })
//         .alias("OmniLight")
//         .fieldAlias("power", "intensity");
//
// A builder keeps its first error in status() and goes on. Once registration is finished, `types.validate()`
// checks the whole registry: every builder's first error, and migrations that run without a gap up to each type's
// version. The engine validates its own types and a game's; whoever builds another registry validates it too.
//
// Layers (each its own partition):
//   :error       Error / ErrorCode / makeError / describe.
//   :value       FieldKind, the type-erased Value, and its text form (toText / fromText).
//   :node        Node, a JSON-shaped tree of values (what serializers and migrations work on), and a
//                field value's node form (toNode / fromNode).
//   :conversion  FieldConversion<T>, the per-type trait that maps a C++ member type to a Value, and
//                EnumNames<E>, the opt-in name table that makes an enum a field type.
//   :type_info   FieldInfo and TypeInfo: the immutable description of one registered type.
//   :declared_fields  What AEGIS_FIELD expands to, and FieldAccess, which reads it.
//   :registry    TypeRegistry and TypeBuilder<T>: registration and lookup by name or C++ type.
//
// Not built yet, but the shape leaves room: TypeInfo holds fields only, and a `functions` list (name,
// parameter and result FieldKinds, a Value-based invoker) can sit beside it for a scripting VM without
// changing registration or lookup.
//
// This module depends only on aegis.math (for its vector and quaternion field types): not on scene, EnTT or rhi.
export module aegis.reflect;

export import :conversion;
export import :declared_fields;
export import :error;
export import :node;
export import :registry;
export import :type_info;
export import :value;
