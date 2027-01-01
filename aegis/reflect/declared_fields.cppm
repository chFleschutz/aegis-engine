export module aegis.reflect:declared_fields;
import std;

// What AEGIS_FIELD (aegis/reflect/field.h) expands to, and how the registry reads it. Exported because the macro names
// it in the class that uses it; no other code needs it.
export namespace aegis::reflect
{
// The most fields one class can declare. Each base it brings in has its own count.
inline constexpr std::size_t maxDeclaredFields{ 250 };

template<std::size_t N>
using FieldIndex = std::integral_constant<std::size_t, N>;

// The rank of the declaredFields that counts N fields: the call `declaredFields(FieldQuery{}, { 0 })` fits every length,
// and overload resolution prefers the shortest array, so the highest count. (A chain of N base classes ranks as well,
// but the compiler walks it for every candidate: it took most of a script's compile time.)
template<std::size_t N>
    requires(N <= maxDeclaredFields)
using FieldRank = const char (&)[maxDeclaredFields + 1 - N];

// The argument that finds the declaredFields below where a class has none yet
struct FieldQuery
{
};

// The count before a class's first field. Never defined, like the macro's overloads: only their result types are read.
auto declaredFields(FieldQuery, FieldRank<0>) -> FieldIndex<0>;

namespace detail
{
// Whether T has a member of the name, its own or a base's, accessible or not: then the probe has two and finds neither.
// A final class has no probe and counts as having none.
struct MemberNames
{
    int describe;
    int declaredFields;
};

template<class T>
struct MemberProbe : T, MemberNames
{
};

template<class T>
concept Probed = std::is_class_v<T> && !std::is_final_v<T>;

template<class T>
concept HasMemberDescribe = Probed<T> && !requires { &MemberProbe<T>::describe; };

template<class T>
concept HasMemberDeclaredFields = Probed<T> && !requires { &MemberProbe<T>::declaredFields; };
}

// Reads the declared fields of a class. The macro makes it a friend, so private ones are found too.
struct FieldAccess
{
    // Calls `visitor(name, member pointer, FieldOptions)` for each declared field of T: those of the base it names with
    // AEGIS_FIELDS_OF, then its own (or, if it has none, those it inherits), in declaration order.
    template<class T, class Visitor>
    static void forEach(Visitor& visitor)
    {
        if constexpr (requires { typename T::AegisFieldsBase; })
        {
            using Base = T::AegisFieldsBase;
            static_assert(std::derived_from<T, Base> && !std::same_as<T, Base>, "AEGIS_FIELDS_OF names a class that is no public base of this one");
            forEach<Base>(visitor);
        }
        if constexpr (requires { T::declaredFields(FieldQuery{}, { 0 }); })
        {
            constexpr std::size_t count = decltype(T::declaredFields(FieldQuery{}, { 0 }))::value;
            visit<T>(visitor, std::make_index_sequence<count>{});
        }
        else
        {
            static_assert(!detail::HasMemberDeclaredFields<T>, "two bases of this class have AEGIS_FIELDs: name the one whose fields it takes with AEGIS_FIELDS_OF(Base)");
        }
    }

    // Whether T::describe(builder) compiles with the access a class with declared fields gives
    template<class T, class Builder>
    static consteval auto canDescribe() -> bool
    {
        return requires(Builder& builder) { T::describe(builder); };
    }

private:
    template<class T, class Visitor, std::size_t... I>
    static void visit(Visitor& visitor, std::index_sequence<I...>)
    {
        // A base's fields count towards the first index of a class that does not say so, and its own hide the base's
        constexpr bool complete = (requires { T::template describeField<T>(FieldIndex<I>{}, visitor); } && ...);
        static_assert(complete, "a class that declares fields, and whose base does too, needs AEGIS_FIELDS_OF(Base); before its first AEGIS_FIELD");
        if constexpr (complete)
            (T::template describeField<T>(FieldIndex<I>{}, visitor), ...);
    }
};
}
