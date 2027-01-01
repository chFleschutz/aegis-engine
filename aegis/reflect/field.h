#pragma once

// Registers a field where its member is declared. Write it before the member, on the same line, in any type the
// registry takes: a script, a component, game state, player data.
//
//     class Door : public aegis::scripting::Script
//     {
//     public:
//         AEGIS_FIELD(speed, .min = 0.0, .unit = "m/s") float speed{ 6.0f };
//         AEGIS_FIELD(opened, .state = true) bool opened{ false };
//     };
//
// Registering the type (reflect::TypeRegistry, scripting::registerScript, ...) then registers its declared fields, in
// declaration order. The first argument is the member's name, which is also the field's name in files; the rest are
// designated initialisers of reflect::FieldOptions. What the options can't say goes in the type's static `describe`,
// which takes the TypeBuilder right after the fields are registered, before registerScript or registerComponent attach
// the Script base or the component's storage:
//
//     static void describe(auto& type) { type.select("radius").activeWhen("shape", Shape::Sphere); }
//
// A script names there the components it can't run without (TypeBuilder::needs), with the `template` that `auto&` asks for:
//
//     static void describe(auto& type) { type.template needs<aegis::audio::AudioSource>(); }
//
// A derived class inherits it; one with its own calls `Base::describe(type)` in it. A `describe` the registry can't call
// fails to compile (except a private one in a final class without declared fields, which can't be told from none).
//
// - One member per macro: `AEGIS_FIELD(x) float x{}, y{};` registers only `x`, and nothing checks it.
// - It works on private and protected members, and adds no data to the class: a plain struct stays an aggregate.
// - A class holds at most reflect::maxDeclaredFields of them.
// - Not in a local class, which can have no member templates.
//
// Include it before any import. It needs `import std;` and aegis.reflect's names (aegis.game exports them) where it is
// used. It is a macro because a module cannot export one (docs/adr/0024-declared-fields-repeat-their-name.md).

// clang-format off

// Each use declares an overload of declaredFields ranked above the last one, whose result counts the fields so far, and
// describeField for the index that gives, which hands the field's name, member pointer and options to a visitor.
// reflect::FieldAccess reads both. They are templates on the class, which the macro can't name.
#define AEGIS_FIELD(name, ...)                                                                                          \
    friend struct ::aegis::reflect::FieldAccess;                                                                        \
    static constexpr std::size_t aegisField_##name = decltype(declaredFields(::aegis::reflect::FieldQuery{}, { 0 }))::value;\
    static_assert(aegisField_##name < ::aegis::reflect::maxDeclaredFields, "too many AEGIS_FIELDs in one class");       \
    static auto declaredFields(::aegis::reflect::FieldQuery, ::aegis::reflect::FieldRank<aegisField_##name + 1>)        \
        -> ::aegis::reflect::FieldIndex<aegisField_##name + 1>;                                                         \
    template<class AegisOwner, class AegisVisitor>                                                                      \
    static void describeField(::aegis::reflect::FieldIndex<aegisField_##name>, AegisVisitor& visitor)                   \
    {                                                                                                                   \
        visitor(#name, &AegisOwner::name, ::aegis::reflect::FieldOptions{ __VA_ARGS__ });                               \
    }

// Brings in the declared fields of the base class `Base`, before the class's own. Write `AEGIS_FIELDS_OF(Base);` before
// the first AEGIS_FIELD of a class whose base has declared fields too; registering the type fails to compile without
// it. The exception is a class template whose base depends on its parameters (`struct D : Base<T>`): the compiler doesn't
// look into such a base, so without this line the base's fields are missing in silence. Only one base's fields come in
// this way. A class that declares no field of its own needs nothing.
#define AEGIS_FIELDS_OF(...)                                                                                            \
    friend struct ::aegis::reflect::FieldAccess;                                                                        \
    using AegisFieldsBase = __VA_ARGS__;                                                                                \
    static auto declaredFields(::aegis::reflect::FieldQuery, ::aegis::reflect::FieldRank<0>) -> ::aegis::reflect::FieldIndex<0>

// clang-format on
