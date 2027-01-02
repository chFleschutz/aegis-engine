export module aegis.reflect:type_info;
import std;
import :error;
import :node;
import :value;

export namespace aegis::reflect
{
// How an editor shows a field, beyond what its kind implies.
enum class FieldWidget
{
    Default,       // The kind's widget: a checkbox, a drag, a text field, a combo
    Color,         // A color picker (Vec3, Vec4; the value is linear)
    Angle,         // Radians shown as degrees (Float, Double); min, max and step stay in radians
    Slider,        // A slider between min and max, which it needs (Int, UInt, Float, Double)
    MultilineText, // A text edited over several lines (String)
};

// Editor metadata of a field. Serializers ignore it: it never changes a file. FieldOptions repeats the members.
struct FieldMeta
{
    FieldWidget widget{ FieldWidget::Default };
    // Limits and drag step of a number or of each vector component, in the field's own unit. Only for Int,
    // UInt, Float, Double and Vec2/3/4 fields. They only guide the editor's widgets: the setter does not check them,
    // so a file or a script can still store a value outside them.
    std::optional<double> min;
    std::optional<double> max;
    std::optional<double> step;
    // The unit the editor shows after a number or each vector component ("m"); none for a plain number. An Angle or a
    // rotation shows degrees without one.
    std::string unit;
    bool readOnly{ false }; // Shown, never edited
    std::string tooltip;
    // The sub-header an editor shows the field under ("Bloom"); empty for none. A group's fields are shown together, at
    // its first field's place, whatever order they are registered in.
    std::string group;
    // Rarely tuned: an editor shows it on request, or while its value differs from the type's default.
    bool advanced{ false };
};

// What AEGIS_FIELD (aegis/reflect/field.h) takes after the field's name: the members of FieldMeta, in its order and with
// its meaning, then what the builder has calls for. Not derived from FieldMeta: designated initialisers can't name a
// base's members. Every member has an initialiser, or the macro gives a -Wextra warning at each use.
struct FieldOptions
{
    FieldWidget widget{ FieldWidget::Default };
    std::optional<double> min{};
    std::optional<double> max{};
    std::optional<double> step{};
    std::string unit{};
    bool readOnly{ false };
    std::string tooltip{};
    std::string group{};
    bool advanced{ false };
    bool state{ false };    // A state field (TypeBuilder::state)
    std::string formerly{}; // An earlier name of the field, so files that use it still load (TypeBuilder::fieldAlias); empty for none

    [[nodiscard]] auto meta() const -> FieldMeta
    {
        FieldMeta result;
        // Names every member, so one added to FieldMeta alone fails to compile here
        auto& [widgetOut, minOut, maxOut, stepOut, unitOut, readOnlyOut, tooltipOut, groupOut, advancedOut] = result;
        widgetOut = widget;
        minOut = min;
        maxOut = max;
        stepOut = step;
        unitOut = unit;
        readOnlyOut = readOnly;
        tooltipOut = tooltip;
        groupOut = group;
        advancedOut = advanced;
        return result;
    }
};

// Editor metadata of a type. Serializers ignore it as well.
struct TypeMeta
{
    std::string displayName; // Empty for the registered name (see TypeInfo::displayName)
    std::string category;    // The group the editor's Add menus list it under ("Lighting"); empty for none
    bool required{ false };  // Every entity has one, and it cannot be removed (Transform)
    std::string tooltip;     // What the type does, where its name doesn't say enough; empty for none
};

// The type-erased access to the slot of an AssetRef field's reference, which the getter and setter leave out (they
// carry its ID): the asset library checks whether the reference has a slot and gives it the slot it loaded for the
// field's asset type (FieldInfo::assetType, a name: the asset type need not be complete where the field is
// registered, so it has no typeid).
struct AssetSlotAccess
{
    // Whether the reference in `object` has a slot
    std::function<bool(const void* object)> hasSlot;
    // Gives the reference in `object` the slot `slot`, keeping its ID. `slot` holds an asset of the field's asset type
    // (an assets::AssetSlot of it); another is the caller's bug.
    std::function<void(void* object, std::shared_ptr<void> slot)> setSlot;
};

// When a field means something: for the values `values` of the Enum field `field` of the same type, its controller,
// registered before it (a Collider's radius only for a sphere or a capsule shape). See TypeBuilder::activeWhen.
struct FieldCondition
{
    std::string field;
    std::vector<std::int64_t> values;
};

// One registered member: its name, kind, and type-erased accessors. The accessors take the address of
// an instance of the owning type; passing an instance of another type is the caller's bug (look the
// TypeInfo up with the same type or name you are holding the object for).
struct FieldInfo
{
    std::string name;
    FieldKind kind;
    std::vector<EnumEntry> enumEntries; // Only for FieldKind::Enum
    std::string assetType;              // Only for FieldKind::AssetRef: the asset type it accepts ("StaticMesh")
    std::string sourceType;             // Only for FieldKind::AssetRef: the type of the database entries it picks from (assetType unless it loads from another's)
    FieldMeta meta;
    // When the field is active (TypeInfo::isActive); none for always. An inactive field is neither shown nor saved,
    // but still read: its setter decides what a value written to it does. Unlike FieldMeta, it changes what a file holds.
    std::optional<FieldCondition> activeWhen;
    // A state field holds run-time state (a body's velocity) that save games keep and scene files leave out; see
    // TypeBuilder::state. Like activeWhen, it changes what a file holds.
    bool state{ false };

    std::function<Value(const void* object)> getter;
    std::function<std::expected<void, Error>(void* object, const Value& value)> setter;
    // Only for an AssetRef field whose reference shares a slot (SlotAssetRef), of a member or a property alike: what
    // the setter cannot give it (the asset library loads the field's asset into it).
    std::optional<AssetSlotAccess> assetSlot;
};

enum class TypeCategory
{
    Component, // Data attached to an entity
    Script,    // Behavior attached to an entity, with its persistent state in fields
    Settings,  // Runtime tunables of a system, not attached to an entity (a render pass's Settings)
    Control,   // An element of the engine's own UI (aegis.ui), in a control tree rather than on an entity
    GameState, // Data of a game kept outside its worlds, one instance per play (scripting::GameState)
};

// Upgrades a type's saved fields (an object node, as read from a file) by one version, from n to n + 1.
using Migration = std::function<std::expected<void, Error>(Node& fields)>;

// The description of one registered type. Its address is stable for the registry's lifetime. Only its TypeBuilder
// changes it, during registration; after that the registry hands it out as const, so it is immutable in use.
struct TypeInfo
{
    std::string name;
    TypeCategory category;
    std::type_index type;
    std::vector<FieldInfo> fields; // In registration order
    TypeMeta meta;

    // The version of the type's saved form, starting at 1. Files record it per type; loading an older one
    // runs the migrations from it up to this one (see upgrade).
    std::uint32_t version{ 1 };
    // migrations[n] upgrades version n to n + 1.
    std::map<std::uint32_t, Migration> migrations;

    // Earlier names of the type (found by TypeRegistry::find) and of its fields (`old name -> name`), so
    // files written before a rename still load. Files are written with the current names.
    std::vector<std::string> aliases;
    std::map<std::string, std::string, std::less<>> fieldAliases;

    // Data a layer above reflect keeps per type, by its C++ type (the world's access to a component's
    // storage, say). See TypeBuilder::attach.
    std::map<std::type_index, std::shared_ptr<const void>> attachments;

    // For a script, the components it needs on its entity, by their C++ type (TypeBuilder::needs): it doesn't run without
    // them. TypeRegistry::neededComponents gives their descriptions.
    std::vector<std::type_index> needs;
    // What each of them must have attached: how whoever runs the script reaches them. See TypeBuilder::neededAttachment.
    std::optional<std::type_index> neededAttachment;

    // Creates a default-constructed instance, owned by the returned pointer (which destroys it as the
    // registered type). Empty when the type is not default constructible. A caller that knows the
    // registered type's base class converts it to that base: for a script, whose first base is the
    // script base class, the address is the same.
    std::function<std::shared_ptr<void>()> construct;

    // Converts a pointer to an instance of this type to a pointer to its base B, for the bases recorded
    // with TypeBuilder::base. The conversion is a real upcast, so it is right for any inheritance layout.
    std::map<std::type_index, std::function<void*(void*)>> upcasts;

    // `object` points to an instance of this type. `object` itself if B is this type; null if B is neither this type
    // nor registered as a base.
    template<class B>
    [[nodiscard]] auto as(void* object) const -> B*
    {
        if (type == std::type_index{ typeid(B) })
            return static_cast<B*>(object);
        auto it = upcasts.find(std::type_index{ typeid(B) });
        return it == upcasts.end() ? nullptr : static_cast<B*>(it->second(object));
    }

    // The name an editor shows: the metadata's display name, or the registered name.
    [[nodiscard]] auto displayName() const -> std::string_view
    {
        return meta.displayName.empty() ? std::string_view{ name } : std::string_view{ meta.displayName };
    }

    // Creates an instance of the type, or fails with ErrorCode::NotConstructible.
    [[nodiscard]] auto create() const -> std::expected<std::shared_ptr<void>, Error>
    {
        if (!construct)
            return makeError(ErrorCode::NotConstructible, std::format("type '{}' is not default constructible", name));
        return construct();
    }

    // The data attached as X, or null.
    template<class X>
    [[nodiscard]] auto attachment() const -> const X*
    {
        auto it = attachments.find(std::type_index{ typeid(X) });
        return it == attachments.end() ? nullptr : static_cast<const X*>(it->second.get());
    }

    // The field named `fieldName` or, failing that, the field it is an alias of.
    [[nodiscard]] auto findField(std::string_view fieldName) const -> const FieldInfo*
    {
        for (const auto& field : fields)
        {
            if (field.name == fieldName)
                return &field;
        }
        if (auto alias = fieldAliases.find(fieldName); alias != fieldAliases.end())
            return findField(alias->second);
        return nullptr;
    }

    // Whether `field` (one of this type's fields) means something for `object`, an instance of this type: it has no
    // condition, or its controller holds one of the condition's values.
    [[nodiscard]] auto isActive(const void* object, const FieldInfo& field) const -> bool
    {
        if (!field.activeWhen)
            return true;
        const FieldInfo* controller = findField(field.activeWhen->field);
        if (!controller)
            return true;
        const Value value = controller->getter(object);
        const auto* number = std::get_if<std::int64_t>(&value);
        return number && std::ranges::contains(field.activeWhen->values, *number);
    }

    // Brings `fields` (an object node of this type, saved at version `from`) up to the current version, one
    // migration at a time. Fails with UnsupportedVersion for version 0, a version newer than this one or a
    // missing step; a failing migration's error is returned as it is.
    [[nodiscard]] auto upgrade(Node& fields, std::uint32_t from) const -> std::expected<void, Error>
    {
        if (from == 0 || from > version)
        {
            return makeError(ErrorCode::UnsupportedVersion,
                std::format("type '{}' has no version {} (the current one is {})", name, from, version));
        }
        for (std::uint32_t step = from; step < version; ++step)
        {
            auto migration = migrations.find(step);
            if (migration == migrations.end())
                return makeError(ErrorCode::UnsupportedVersion, std::format("type '{}' has no migration from version {}", name, step));
            if (auto migrated = migration->second(fields); !migrated)
                return migrated;
        }
        return {};
    }

    // By-name access to a field of `object`, an instance of this type.
    [[nodiscard]] auto get(const void* object, std::string_view fieldName) const -> std::expected<Value, Error>
    {
        const FieldInfo* field = findField(fieldName);
        if (!field)
            return unknownField(fieldName);
        return field->getter(object);
    }

    [[nodiscard]] auto set(void* object, std::string_view fieldName, const Value& value) const -> std::expected<void, Error>
    {
        const FieldInfo* field = findField(fieldName);
        if (!field)
            return unknownField(fieldName);
        return field->setter(object, value);
    }

    // The same through the text form (see toText / fromText): what a serializer reads and writes.
    [[nodiscard]] auto getText(const void* object, std::string_view fieldName) const -> std::expected<std::string, Error>
    {
        const FieldInfo* field = findField(fieldName);
        if (!field)
            return unknownField(fieldName);
        return toText(field->kind, field->getter(object), field->enumEntries);
    }

    [[nodiscard]] auto setText(void* object, std::string_view fieldName, std::string_view text) const -> std::expected<void, Error>
    {
        const FieldInfo* field = findField(fieldName);
        if (!field)
            return unknownField(fieldName);
        auto value = fromText(field->kind, text, field->enumEntries);
        if (!value)
            return std::unexpected{ value.error() };
        return field->setter(object, *value);
    }

private:
    [[nodiscard]] auto unknownField(std::string_view fieldName) const -> std::unexpected<Error>
    {
        return makeError(ErrorCode::UnknownField, std::format("type '{}' has no field '{}'", name, fieldName));
    }
};
}
