export module aegis.reflect:conversion;
import std;
import aegis.math;
import :error;
import :value;

export namespace aegis::reflect
{
// Names the enumerators of an enum so it can be a field type. Specialize it for each enum:
//
//     template <> struct aegis::reflect::EnumNames<LightType>
//     {
//         static constexpr auto values = std::to_array<std::pair<std::string_view, LightType>>({
//             { "Point", LightType::Point },
//             { "Spot", LightType::Spot },
//         });
//     };
//
// The names are the save-file format, so they are written out rather than derived. An enum without a
// specialization is rejected at compile time when it is registered as a field.
template<class E>
struct EnumNames;

// The per-type conversion trait: how a C++ member type maps to a Value. A specialization provides
//
//     static constexpr FieldKind kind;
//     static auto toValue(const T&) -> Value;
//     static auto fromValue(const Value&) -> std::expected<T, Error>;
//     static auto enumEntries() -> std::vector<EnumEntry>;   // enums only
//
// fromValue is the checked direction: it returns TypeMismatch for a Value of the wrong kind and
// OutOfRange for one that does not fit (an int64 that overflows an int16, a non-enumerator).
// Supported out of the box: bool, every integer type, float, double, std::string, math::Float2/3/4,
// math::Quat, enums with EnumNames, and asset and entity references (AssetFieldTraits, EntityFieldTraits).
// A game adds a type (say an AssetId) by specializing this trait, reusing one of the existing kinds. The
// primary template is undefined, so an unsupported member type is a compile error at the `.field(...)` call.
template<class T>
struct FieldConversion;

// Marks a type as a reference to an asset, so it is a field of kind AssetRef. Specialize it next to the
// type (reflect knows no assets):
//
//     template <class T> struct aegis::reflect::AssetFieldTraits<AssetRef<T>>
//     {
//         static auto id(const AssetRef<T>& ref) -> std::uint64_t;   // 0 for none
//         static auto make(std::uint64_t id) -> AssetRef<T>;         // an unresolved reference
//         static auto assetType() -> std::string_view;              // what it accepts ("StaticMesh")
//
//         // Optional: the asset type of the database entries it picks from, when it loads from another type's
//         // entries (a "CollisionMesh" from a "StaticMesh" part); assetType() without it (FieldInfo::sourceType)
//         static auto sourceType() -> std::string_view;
//
//         // Optional, for a reference that shares a slot the asset library loads (FieldInfo::assetSlot):
//         static auto slot(const AssetRef<T>& ref) -> std::shared_ptr<void>;      // its slot, type-erased; null for none
//         static auto make(std::uint64_t id, std::shared_ptr<void> slot) -> AssetRef<T>; // a reference to a slot of T
//     };
//
// The serializer writes the ID, and the cook step finds a file's dependencies through these fields. The asset
// type is editor metadata (FieldInfo::assetType): an asset picker offers only database entries of its source type
// (FieldInfo::sourceType).
template<class T>
struct AssetFieldTraits;

// Marks a type as a reference to an entity, so it is a field of kind EntityRef. Specialize it next to the type
// (reflect knows no entities):
//
//     template <> struct aegis::reflect::EntityFieldTraits<EntityRef>
//     {
//         static auto id(const EntityRef& ref) -> std::uint64_t;   // the entity's StableId value, 0 for none
//         static auto make(std::uint64_t id) -> EntityRef;
//     };
//
// The serializer writes the ID as it writes an asset reference's.
template<class T>
struct EntityFieldTraits;

// Whether the reference type T shares a slot: its AssetFieldTraits give the optional slot access.
template<class T>
concept SlotAssetRef = requires(const T& ref, std::uint64_t id, std::shared_ptr<void> slot) {
    { AssetFieldTraits<T>::id(ref) } -> std::convertible_to<std::uint64_t>;
    { AssetFieldTraits<T>::slot(ref) } -> std::convertible_to<std::shared_ptr<void>>;
    { AssetFieldTraits<T>::make(id, std::move(slot)) } -> std::convertible_to<T>;
};

namespace detail
{
template<class T>
auto exactly(const Value& value, FieldKind kind) -> std::expected<T, Error>
{
    if (auto* held = std::get_if<T>(&value))
        return *held;
    return makeError(ErrorCode::TypeMismatch, std::format("expected a {} value", kindName(kind)));
}

// An integer Value (either alternative) narrowed to T, range-checked.
template<class T>
auto toInteger(const Value& value, FieldKind kind) -> std::expected<T, Error>
{
    auto narrow = [](auto number) -> std::expected<T, Error> {
        if (!std::in_range<T>(number))
            return makeError(ErrorCode::OutOfRange, std::format("{} does not fit the field's type", number));
        return static_cast<T>(number);
    };
    if (auto* held = std::get_if<std::int64_t>(&value))
        return narrow(*held);
    if (auto* held = std::get_if<std::uint64_t>(&value))
        return narrow(*held);
    return makeError(ErrorCode::TypeMismatch, std::format("expected a {} value", kindName(kind)));
}
}

template<>
struct FieldConversion<bool>
{
    static constexpr FieldKind kind = FieldKind::Bool;
    static auto toValue(bool v) -> Value { return v; }
    static auto fromValue(const Value& v) -> std::expected<bool, Error> { return detail::exactly<bool>(v, kind); }
};

template<class T>
    requires(std::integral<T> && !std::same_as<T, bool>)
struct FieldConversion<T>
{
    static constexpr FieldKind kind = std::signed_integral<T> ? FieldKind::Int : FieldKind::UInt;
    static auto toValue(T v) -> Value
    {
        if constexpr (std::signed_integral<T>)
            return static_cast<std::int64_t>(v);
        else
            return static_cast<std::uint64_t>(v);
    }
    static auto fromValue(const Value& v) -> std::expected<T, Error> { return detail::toInteger<T>(v, kind); }
};

template<>
struct FieldConversion<float>
{
    static constexpr FieldKind kind = FieldKind::Float;
    static auto toValue(float v) -> Value { return v; }
    static auto fromValue(const Value& v) -> std::expected<float, Error> { return detail::exactly<float>(v, kind); }
};

template<>
struct FieldConversion<double>
{
    static constexpr FieldKind kind = FieldKind::Double;
    static auto toValue(double v) -> Value { return v; }
    static auto fromValue(const Value& v) -> std::expected<double, Error> { return detail::exactly<double>(v, kind); }
};

template<>
struct FieldConversion<std::string>
{
    static constexpr FieldKind kind = FieldKind::String;
    static auto toValue(const std::string& v) -> Value { return v; }
    static auto fromValue(const Value& v) -> std::expected<std::string, Error> { return detail::exactly<std::string>(v, kind); }
};

template<>
struct FieldConversion<math::Float2>
{
    static constexpr FieldKind kind = FieldKind::Vec2;
    static auto toValue(const math::Float2& v) -> Value { return v; }
    static auto fromValue(const Value& v) -> std::expected<math::Float2, Error> { return detail::exactly<math::Float2>(v, kind); }
};

template<>
struct FieldConversion<math::Float3>
{
    static constexpr FieldKind kind = FieldKind::Vec3;
    static auto toValue(const math::Float3& v) -> Value { return v; }
    static auto fromValue(const Value& v) -> std::expected<math::Float3, Error> { return detail::exactly<math::Float3>(v, kind); }
};

template<>
struct FieldConversion<math::Float4>
{
    static constexpr FieldKind kind = FieldKind::Vec4;
    static auto toValue(const math::Float4& v) -> Value { return v; }
    static auto fromValue(const Value& v) -> std::expected<math::Float4, Error> { return detail::exactly<math::Float4>(v, kind); }
};

template<>
struct FieldConversion<math::Quat>
{
    static constexpr FieldKind kind = FieldKind::Quat;
    static auto toValue(const math::Quat& v) -> Value { return v; }
    static auto fromValue(const Value& v) -> std::expected<math::Quat, Error> { return detail::exactly<math::Quat>(v, kind); }
};

// An enum travels as the int64 of its value; EnumNames lists the valid ones.
template<class E>
    requires std::is_enum_v<E>
struct FieldConversion<E>
{
    static constexpr FieldKind kind = FieldKind::Enum;
    static auto toValue(E v) -> Value { return static_cast<std::int64_t>(std::to_underlying(v)); }
    static auto fromValue(const Value& v) -> std::expected<E, Error>
    {
        auto number = detail::toInteger<std::underlying_type_t<E>>(v, kind);
        if (!number)
            return std::unexpected{ number.error() };
        for (const auto& [name, value] : EnumNames<E>::values)
        {
            if (std::to_underlying(value) == *number)
                return value;
        }
        return makeError(ErrorCode::OutOfRange, std::format("{} is not an enumerator", *number));
    }
    static auto enumEntries() -> std::vector<EnumEntry>
    {
        std::vector<EnumEntry> entries;
        for (const auto& [name, value] : EnumNames<E>::values)
            entries.push_back({ .name = std::string{ name }, .value = static_cast<std::int64_t>(std::to_underlying(value)) });
        return entries;
    }
};

// An asset reference travels as its ID.
template<class T>
    requires requires(const T& ref, std::uint64_t id) {
        { AssetFieldTraits<T>::id(ref) } -> std::convertible_to<std::uint64_t>;
        { AssetFieldTraits<T>::make(id) } -> std::convertible_to<T>;
    }
struct FieldConversion<T>
{
    static constexpr FieldKind kind = FieldKind::AssetRef;
    static auto toValue(const T& v) -> Value { return static_cast<std::uint64_t>(AssetFieldTraits<T>::id(v)); }
    static auto fromValue(const Value& v) -> std::expected<T, Error>
    {
        auto id = detail::exactly<std::uint64_t>(v, kind);
        if (!id)
            return std::unexpected{ id.error() };
        return AssetFieldTraits<T>::make(*id);
    }
    static auto assetType() -> std::string_view { return AssetFieldTraits<T>::assetType(); }
    static auto sourceType() -> std::string_view
        requires requires { AssetFieldTraits<T>::sourceType(); }
    {
        return AssetFieldTraits<T>::sourceType();
    }
};

// An entity reference travels as the entity's StableId value.
template<class T>
    requires requires(const T& ref, std::uint64_t id) {
        { EntityFieldTraits<T>::id(ref) } -> std::convertible_to<std::uint64_t>;
        { EntityFieldTraits<T>::make(id) } -> std::convertible_to<T>;
    }
struct FieldConversion<T>
{
    static constexpr FieldKind kind = FieldKind::EntityRef;
    static auto toValue(const T& v) -> Value { return static_cast<std::uint64_t>(EntityFieldTraits<T>::id(v)); }
    static auto fromValue(const Value& v) -> std::expected<T, Error>
    {
        auto id = detail::exactly<std::uint64_t>(v, kind);
        if (!id)
            return std::unexpected{ id.error() };
        return EntityFieldTraits<T>::make(*id);
    }
};
}
