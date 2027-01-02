#include <doctest/doctest.h>

import std;
import aegis.math;
import aegis.reflect;

namespace math = aegis::math;

namespace
{
using namespace aegis::reflect;

enum class Mode : std::uint8_t
{
    Off,
    On = 3,
};

enum Plain
{
    Low = -1,
    High = 7,
};

// A component with every supported field type.
struct Everything
{
    bool flag{ false };
    std::int8_t small{ 0 };
    std::int32_t integer{ 0 };
    std::int64_t big{ 0 };
    std::uint16_t unsignedSmall{ 0 };
    std::uint32_t unsignedInt{ 0 };
    std::uint64_t unsignedBig{ 0 };
    float real{ 0.0f };
    double precise{ 0.0 };
    std::string text;
    math::Float2 v2{ 0.0f };
    math::Float3 v3{ 0.0f };
    math::Float4 v4{ 0.0f };
    math::Quat rotation = math::Quat::identity();
    Mode mode{ Mode::Off };
    Plain plain{ Low };
};

struct Base
{
    int baseValue{ 1 };
};

struct Derived : Base
{
    float own{ 2.0f };
};

struct Rotator
{
    float speed{ 90.0f };
};

struct Unregistered
{
};
}

template<>
struct aegis::reflect::EnumNames<Mode>
{
    static constexpr auto values = std::to_array<std::pair<std::string_view, Mode>>({ { "Off", Mode::Off }, { "On", Mode::On } });
};

template<>
struct aegis::reflect::EnumNames<Plain>
{
    static constexpr auto values = std::to_array<std::pair<std::string_view, Plain>>({ { "Low", Low }, { "High", High } });
};

namespace
{
auto registerEverything(TypeRegistry& types) -> void
{
    auto builder = types.component<Everything>("Everything");
    REQUIRE(builder.has_value());
    builder->field("flag", &Everything::flag)
        .field("small", &Everything::small)
        .field("integer", &Everything::integer)
        .field("big", &Everything::big)
        .field("unsignedSmall", &Everything::unsignedSmall)
        .field("unsignedInt", &Everything::unsignedInt)
        .field("unsignedBig", &Everything::unsignedBig)
        .field("real", &Everything::real)
        .field("precise", &Everything::precise)
        .field("text", &Everything::text)
        .field("v2", &Everything::v2)
        .field("v3", &Everything::v3)
        .field("v4", &Everything::v4)
        .field("rotation", &Everything::rotation)
        .field("mode", &Everything::mode)
        .field("plain", &Everything::plain);
    REQUIRE(builder->status().has_value());
}
}

TEST_SUITE("reflect::TypeRegistry")
{
    TEST_CASE("finds a registered type by name and by C++ type")
    {
        TypeRegistry types;
        registerEverything(types);

        const TypeInfo* byName = types.find("Everything");
        REQUIRE(byName != nullptr);
        CHECK(byName->name == "Everything");
        CHECK(byName->category == TypeCategory::Component);
        CHECK(byName->fields.size() == 16);
        CHECK(types.find<Everything>() == byName);
        CHECK(types.find(std::type_index{ typeid(Everything) }) == byName);
    }

    TEST_CASE("does not find an unknown name or type")
    {
        TypeRegistry types;
        registerEverything(types);
        CHECK(types.find("Missing") == nullptr);
        CHECK(types.find<Unregistered>() == nullptr);
    }

    TEST_CASE("registers scripts next to components in registration order")
    {
        TypeRegistry types;
        registerEverything(types);
        auto script = types.script<Rotator>("Rotator");
        REQUIRE(script.has_value());
        script->field("speed", &Rotator::speed);

        REQUIRE(types.types().size() == 2);
        CHECK(types.types()[0]->name == "Everything");
        CHECK(types.types()[1]->name == "Rotator");
        CHECK(types.find("Rotator")->category == TypeCategory::Script);
    }

    TEST_CASE("registers settings in their own category")
    {
        TypeRegistry types;
        auto settings = types.settings<Rotator>("RotatorSettings");
        REQUIRE(settings.has_value());
        settings->field("speed", &Rotator::speed);

        const TypeInfo* info = types.find<Rotator>();
        REQUIRE(info != nullptr);
        CHECK(info->category == TypeCategory::Settings);
        Rotator rotator;
        REQUIRE(info->setText(&rotator, "speed", "2.5").has_value());
        CHECK(rotator.speed == doctest::Approx(2.5f));
    }

    TEST_CASE("registers game state in its own category")
    {
        TypeRegistry types;
        auto state = types.gameState<Rotator>("RunState");
        REQUIRE(state.has_value());
        state->field("speed", &Rotator::speed);

        const TypeInfo* info = types.find("RunState");
        REQUIRE(info != nullptr);
        CHECK(info->category == TypeCategory::GameState);
        CHECK(info->fields.size() == 1);
        CHECK(info->create().has_value());
    }

    TEST_CASE("rejects a duplicate type name")
    {
        TypeRegistry types;
        registerEverything(types);
        auto again = types.component<Rotator>("Everything");
        REQUIRE_FALSE(again.has_value());
        CHECK(again.error().code == ErrorCode::DuplicateName);
        CHECK(types.find<Rotator>() == nullptr);
        CHECK(types.types().size() == 1);
    }

    TEST_CASE("rejects a duplicate name across components and scripts")
    {
        TypeRegistry types;
        REQUIRE(types.component<Rotator>("Thing").has_value());
        auto again = types.script<Base>("Thing");
        REQUIRE_FALSE(again.has_value());
        CHECK(again.error().code == ErrorCode::DuplicateName);
    }

    TEST_CASE("rejects registering a C++ type twice")
    {
        TypeRegistry types;
        REQUIRE(types.component<Rotator>("Rotator").has_value());
        auto again = types.component<Rotator>("Spinner");
        REQUIRE_FALSE(again.has_value());
        CHECK(again.error().code == ErrorCode::DuplicateType);
        CHECK(again.error().message.contains("'Spinner'"));
        CHECK(types.find("Spinner") == nullptr);
    }

    TEST_CASE("rejects an empty type name")
    {
        TypeRegistry types;
        auto result = types.component<Rotator>("");
        REQUIRE_FALSE(result.has_value());
        CHECK(result.error().code == ErrorCode::InvalidName);
    }

    TEST_CASE("rejects a duplicate field name and keeps the first")
    {
        TypeRegistry types;
        auto builder = types.component<Derived>("Derived");
        REQUIRE(builder.has_value());
        builder->field("value", &Derived::baseValue).field("value", &Derived::own);

        REQUIRE_FALSE(builder->status().has_value());
        CHECK(builder->status().error().code == ErrorCode::DuplicateName);
        REQUIRE(types.find("Derived")->fields.size() == 1);
        CHECK(types.find("Derived")->fields[0].kind == FieldKind::Int);
    }

    TEST_CASE("registers a field declared in a base class")
    {
        TypeRegistry types;
        auto builder = types.component<Derived>("Derived");
        REQUIRE(builder.has_value());
        builder->field("baseValue", &Base::baseValue).field("own", &Derived::own);
        CHECK(builder->status().has_value());

        Derived object;
        const TypeInfo* info = types.find<Derived>();
        REQUIRE(info->set(&object, "baseValue", std::int64_t{ 9 }).has_value());
        CHECK(object.baseValue == 9);
    }

    TEST_CASE("registers a field reached through accessors")
    {
        TypeRegistry types;
        auto builder = types.component<Derived>("Derived");
        REQUIRE(builder.has_value());
        builder->property(
            "doubled",
            [](const Derived& object) { return object.own * 2.0f; },
            [](Derived& object, float value) { object.own = value / 2.0f; },
            { .min = 0.0 });
        REQUIRE(builder->status().has_value());

        const TypeInfo* info = types.find<Derived>();
        REQUIRE(info->fields.size() == 1);
        CHECK(info->fields[0].kind == FieldKind::Float);
        CHECK(info->fields[0].meta.min == 0.0);

        Derived object;
        CHECK(std::get<float>(*info->get(&object, "doubled")) == 4.0f);
        REQUIRE(info->set(&object, "doubled", 10.0f).has_value());
        CHECK(object.own == 5.0f);
        CHECK(info->set(&object, "doubled", std::string{ "text" }).error().code == ErrorCode::TypeMismatch);
    }

    TEST_CASE("rejects an accessor field under a name already taken")
    {
        TypeRegistry types;
        auto builder = types.component<Derived>("Derived");
        REQUIRE(builder.has_value());
        builder->field("own", &Derived::own).property("own", [](const Derived& object) { return object.baseValue; }, [](Derived& object, int value) { object.baseValue = value; });

        REQUIRE_FALSE(builder->status().has_value());
        CHECK(builder->status().error().code == ErrorCode::DuplicateName);
        CHECK(types.find<Derived>()->fields.size() == 1);
    }

    TEST_CASE("creates an instance of a registered type by name")
    {
        TypeRegistry types;
        registerEverything(types);
        const TypeInfo* info = types.find<Everything>();
        REQUIRE(info);
        auto created = info->create();
        REQUIRE(created);
        CHECK(info->set(created->get(), "integer", Value{ std::int64_t{ 5 } }));
        CHECK(static_cast<Everything*>(created->get())->integer == 5);
        CHECK(static_cast<Everything*>(info->create()->get()) != static_cast<Everything*>(created->get()));
    }

    TEST_CASE("cannot create a type that is not default constructible")
    {
        struct NoDefault
        {
            explicit NoDefault(int) {}
        };
        TypeRegistry types;
        REQUIRE(types.component<NoDefault>("NoDefault"));
        const auto created = types.find<NoDefault>()->create();
        REQUIRE_FALSE(created);
        CHECK(created.error().code == ErrorCode::NotConstructible);
    }

    TEST_CASE("converts an instance to a registered base, wherever the base sits")
    {
        struct First
        {
            virtual ~First() = default;
            int a{ 1 };
        };
        struct Second
        {
            virtual ~Second() = default;
            int b{ 2 };
        };
        struct Both : First, Second
        {
        };
        TypeRegistry types;
        {
            auto builder = types.component<Both>("Both");
            REQUIRE(builder);
            builder->base<First>().base<Second>();
        }
        const TypeInfo* info = types.find<Both>();
        auto both = std::make_shared<Both>();
        void* object = both.get();

        CHECK(info->as<First>(object) == static_cast<First*>(both.get()));
        CHECK(info->as<Second>(object) == static_cast<Second*>(both.get()));
        CHECK(static_cast<void*>(info->as<Second>(object)) != object); // Not the first base
        CHECK(info->as<Second>(object)->b == 2);
    }

    TEST_CASE("does not convert to a base that was not registered")
    {
        TypeRegistry types;
        REQUIRE(types.component<Derived>("Derived"));
        Derived value;
        CHECK(types.find<Derived>()->as<Base>(&value) == nullptr);
    }

    TEST_CASE("converts an instance to its own type without a registered base")
    {
        TypeRegistry types;
        REQUIRE(types.component<Derived>("Derived"));
        Derived value;
        CHECK(types.find<Derived>()->as<Derived>(&value) == &value);
    }

    TEST_CASE("describes an error")
    {
        TypeRegistry types;
        REQUIRE(types.component<Rotator>("Rotator").has_value());
        auto again = types.component<Base>("Rotator");
        REQUIRE_FALSE(again.has_value());
        CHECK(describe(again.error()).starts_with("DuplicateName: "));
    }
}

TEST_SUITE("reflect::TypeInfo")
{
    TEST_CASE("gets every field type by name")
    {
        TypeRegistry types;
        registerEverything(types);
        Everything object;
        object.flag = true;
        object.small = -5;
        object.integer = -70000;
        object.big = -5'000'000'000;
        object.unsignedSmall = 65535;
        object.unsignedInt = 4'000'000'000u;
        object.unsignedBig = 18'000'000'000'000'000'000ull;
        object.real = 1.5f;
        object.precise = 0.1;
        object.text = "hello world";
        object.v2 = { 1.0f, 2.0f };
        object.v3 = { 1.0f, 2.0f, 3.0f };
        object.v4 = { 1.0f, 2.0f, 3.0f, 4.0f };
        object.rotation = aegis::math::Quat::fromXyzw(0.5f, 0.5f, 0.5f, 0.5f);
        object.mode = Mode::On;
        object.plain = High;

        const TypeInfo* info = types.find<Everything>();
        auto get = [&](std::string_view field) { return info->get(&object, field); };

        CHECK(std::get<bool>(*get("flag")) == true);
        CHECK(std::get<std::int64_t>(*get("small")) == -5);
        CHECK(std::get<std::int64_t>(*get("integer")) == -70000);
        CHECK(std::get<std::int64_t>(*get("big")) == -5'000'000'000);
        CHECK(std::get<std::uint64_t>(*get("unsignedSmall")) == 65535);
        CHECK(std::get<std::uint64_t>(*get("unsignedInt")) == 4'000'000'000u);
        CHECK(std::get<std::uint64_t>(*get("unsignedBig")) == 18'000'000'000'000'000'000ull);
        CHECK(std::get<float>(*get("real")) == 1.5f);
        CHECK(std::get<double>(*get("precise")) == 0.1);
        CHECK(std::get<std::string>(*get("text")) == "hello world");
        CHECK(std::get<math::Float2>(*get("v2")).y == 2.0f);
        CHECK(std::get<math::Float3>(*get("v3")).z == 3.0f);
        CHECK(std::get<math::Float4>(*get("v4")).w == 4.0f);
        CHECK(std::get<math::Quat>(*get("rotation")).w == 0.5f);
        CHECK(std::get<std::int64_t>(*get("mode")) == 3);
        CHECK(std::get<std::int64_t>(*get("plain")) == 7);
    }

    TEST_CASE("sets every field type by name")
    {
        TypeRegistry types;
        registerEverything(types);
        Everything object;
        const TypeInfo* info = types.find<Everything>();
        auto set = [&](std::string_view field, Value value) { CHECK(info->set(&object, field, value).has_value()); };

        set("flag", true);
        set("small", std::int64_t{ -5 });
        set("integer", std::int64_t{ -70000 });
        set("big", std::int64_t{ -5'000'000'000 });
        set("unsignedSmall", std::uint64_t{ 65535 });
        set("unsignedInt", std::uint64_t{ 4'000'000'000u });
        set("unsignedBig", std::uint64_t{ 18'000'000'000'000'000'000ull });
        set("real", 1.5f);
        set("precise", 0.1);
        set("text", std::string{ "hello world" });
        set("v2", math::Float2{ 1.0f, 2.0f });
        set("v3", math::Float3{ 1.0f, 2.0f, 3.0f });
        set("v4", math::Float4{ 1.0f, 2.0f, 3.0f, 4.0f });
        set("rotation", aegis::math::Quat::fromXyzw(0.5f, 0.5f, 0.5f, 0.5f));
        set("mode", std::int64_t{ 3 });
        set("plain", std::int64_t{ -1 });

        CHECK(object.flag == true);
        CHECK(object.small == -5);
        CHECK(object.integer == -70000);
        CHECK(object.big == -5'000'000'000);
        CHECK(object.unsignedSmall == 65535);
        CHECK(object.unsignedInt == 4'000'000'000u);
        CHECK(object.unsignedBig == 18'000'000'000'000'000'000ull);
        CHECK(object.real == 1.5f);
        CHECK(object.precise == 0.1);
        CHECK(object.text == "hello world");
        CHECK(object.v2.y == 2.0f);
        CHECK(object.v3.z == 3.0f);
        CHECK(object.v4.w == 4.0f);
        CHECK(object.rotation.w == 0.5f);
        CHECK(object.mode == Mode::On);
        CHECK(object.plain == Low);
    }

    TEST_CASE("accepts either integer alternative for an integer field")
    {
        TypeRegistry types;
        registerEverything(types);
        Everything object;
        const TypeInfo* info = types.find<Everything>();
        CHECK(info->set(&object, "integer", std::uint64_t{ 12 }).has_value());
        CHECK(object.integer == 12);
        CHECK(info->set(&object, "unsignedInt", std::int64_t{ 13 }).has_value());
        CHECK(object.unsignedInt == 13);
    }

    TEST_CASE("rejects a value of the wrong kind and leaves the field unchanged")
    {
        TypeRegistry types;
        registerEverything(types);
        Everything object;
        object.real = 2.0f;
        const TypeInfo* info = types.find<Everything>();

        auto result = info->set(&object, "real", std::string{ "nope" });
        REQUIRE_FALSE(result.has_value());
        CHECK(result.error().code == ErrorCode::TypeMismatch);
        CHECK(object.real == 2.0f);
        CHECK(info->set(&object, "flag", std::int64_t{ 1 }).error().code == ErrorCode::TypeMismatch);
        CHECK(info->set(&object, "v3", math::Float2{ 1.0f }).error().code == ErrorCode::TypeMismatch);
    }

    TEST_CASE("rejects an integer that does not fit the field")
    {
        TypeRegistry types;
        registerEverything(types);
        Everything object;
        const TypeInfo* info = types.find<Everything>();
        CHECK(info->set(&object, "small", std::int64_t{ 200 }).error().code == ErrorCode::OutOfRange);
        CHECK(info->set(&object, "unsignedSmall", std::int64_t{ -1 }).error().code == ErrorCode::OutOfRange);
        CHECK(info->set(&object, "integer", std::uint64_t{ 1ull << 40 }).error().code == ErrorCode::OutOfRange);
        CHECK(object.small == 0);
    }

    TEST_CASE("rejects a value that is not an enumerator")
    {
        TypeRegistry types;
        registerEverything(types);
        Everything object;
        const TypeInfo* info = types.find<Everything>();
        CHECK(info->set(&object, "mode", std::int64_t{ 1 }).error().code == ErrorCode::OutOfRange);
        CHECK(object.mode == Mode::Off);
    }

    TEST_CASE("reports an unknown field")
    {
        TypeRegistry types;
        registerEverything(types);
        Everything object;
        const TypeInfo* info = types.find<Everything>();
        CHECK(info->findField("missing") == nullptr);
        CHECK(info->get(&object, "missing").error().code == ErrorCode::UnknownField);
        CHECK(info->set(&object, "missing", true).error().code == ErrorCode::UnknownField);
        CHECK(info->getText(&object, "missing").error().code == ErrorCode::UnknownField);
        CHECK(info->setText(&object, "missing", "1").error().code == ErrorCode::UnknownField);
    }

    TEST_CASE("describes enum fields with their enumerators")
    {
        TypeRegistry types;
        registerEverything(types);
        const FieldInfo* mode = types.find<Everything>()->findField("mode");
        REQUIRE(mode != nullptr);
        CHECK(mode->kind == FieldKind::Enum);
        REQUIRE(mode->enumEntries.size() == 2);
        CHECK(mode->enumEntries[1].name == "On");
        CHECK(mode->enumEntries[1].value == 3);
    }
}

TEST_SUITE("reflect::text")
{
    // Sets `field` from `text`, reads it back as text, and expects the same text.
    TEST_CASE("round-trips every field type through text")
    {
        struct Case
        {
            std::string_view field;
            std::string_view text;
        };
        constexpr auto cases = std::to_array<Case>({
            { "flag", "true" },
            { "small", "-5" },
            { "integer", "-70000" },
            { "big", "-5000000000" },
            { "unsignedSmall", "65535" },
            { "unsignedInt", "4000000000" },
            { "unsignedBig", "18000000000000000000" },
            { "real", "1.5" },
            { "real", "0.1" },
            { "precise", "0.1" },
            { "precise", "-1e+300" },
            { "text", "hello world" },
            { "text", "" },
            { "v2", "1 2.5" },
            { "v3", "1 2 3" },
            { "v4", "1 2 3 4" },
            { "rotation", "0.1 0.2 0.3 0.4" },
            { "mode", "On" },
            { "plain", "Low" },
        });

        TypeRegistry types;
        registerEverything(types);
        const TypeInfo* info = types.find<Everything>();

        for (const auto& c : cases)
        {
            CAPTURE(c.field);
            CAPTURE(c.text);
            Everything object;
            REQUIRE(info->setText(&object, c.field, c.text).has_value());
            auto text = info->getText(&object, c.field);
            REQUIRE(text.has_value());
            CHECK(*text == c.text);
        }
    }

    TEST_CASE("reads a quaternion as x y z w")
    {
        TypeRegistry types;
        registerEverything(types);
        Everything object;
        REQUIRE(types.find<Everything>()->setText(&object, "rotation", "1 2 3 4").has_value());
        CHECK(object.rotation.x == 1.0f);
        CHECK(object.rotation.y == 2.0f);
        CHECK(object.rotation.z == 3.0f);
        CHECK(object.rotation.w == 4.0f);
    }

    TEST_CASE("writes the text of a set value")
    {
        TypeRegistry types;
        registerEverything(types);
        Everything object;
        object.mode = Mode::On;
        object.v3 = { 1.0f, 2.5f, -3.0f };
        object.flag = true;
        const TypeInfo* info = types.find<Everything>();
        CHECK(*info->getText(&object, "mode") == "On");
        CHECK(*info->getText(&object, "v3") == "1 2.5 -3");
        CHECK(*info->getText(&object, "flag") == "true");
    }

    TEST_CASE("rejects text that does not parse")
    {
        TypeRegistry types;
        registerEverything(types);
        Everything object;
        const TypeInfo* info = types.find<Everything>();
        CHECK(info->setText(&object, "flag", "yes").error().code == ErrorCode::ParseError);
        CHECK(info->setText(&object, "integer", "12x").error().code == ErrorCode::ParseError);
        CHECK(info->setText(&object, "integer", "").error().code == ErrorCode::ParseError);
        CHECK(info->setText(&object, "real", "abc").error().code == ErrorCode::ParseError);
        CHECK(info->setText(&object, "v3", "1 2").error().code == ErrorCode::ParseError);
        CHECK(info->setText(&object, "v3", "1 2 3 4").error().code == ErrorCode::ParseError);
        CHECK(info->setText(&object, "mode", "Sideways").error().code == ErrorCode::ParseError);
    }

    TEST_CASE("rejects text that does not fit the field")
    {
        TypeRegistry types;
        registerEverything(types);
        Everything object;
        const TypeInfo* info = types.find<Everything>();
        CHECK(info->setText(&object, "small", "200").error().code == ErrorCode::OutOfRange);
        CHECK(info->setText(&object, "unsignedSmall", "-1").error().code == ErrorCode::ParseError);
        CHECK(info->setText(&object, "big", "99999999999999999999").error().code == ErrorCode::OutOfRange);
    }

    TEST_CASE("rejects text of a number no file can hold")
    {
        TypeRegistry types;
        registerEverything(types);
        Everything object;
        const TypeInfo* info = types.find<Everything>();
        for (const std::string_view text : { "nan", "inf", "-inf", "infinity" })
        {
            CAPTURE(text);
            CHECK(info->setText(&object, "real", text).error().code == ErrorCode::OutOfRange);
        }
        CHECK(info->setText(&object, "v3", "1 nan 3").error().code == ErrorCode::OutOfRange);
        CHECK(fromText(FieldKind::Double, "inf").error().code == ErrorCode::OutOfRange);
        CHECK(fromText(FieldKind::Quat, "0 0 0 nan").error().code == ErrorCode::OutOfRange);
    }
}

namespace
{
// Stands in for assets::AssetRef<T>: reflect only needs the ID and a way to make one from it.
struct FakeRef
{
    std::uint64_t id{ 0 };
};

struct Holder
{
    FakeRef mesh;
};

// Stands in for an assets::AssetRef<T> that shares a slot: its traits give the slot access too.
struct FakeSlotRef
{
    std::uint64_t id{ 0 };
    std::shared_ptr<void> slot;
};

struct SlotHolder
{
    FakeSlotRef mesh;
    FakeSlotRef hidden; // Reached through a property
    float scale{ 1.0f };
};
}

template<>
struct aegis::reflect::AssetFieldTraits<FakeSlotRef>
{
    static auto id(const FakeSlotRef& ref) -> std::uint64_t { return ref.id; }
    static auto make(std::uint64_t id) -> FakeSlotRef { return FakeSlotRef{ id, nullptr }; }
    static auto make(std::uint64_t id, std::shared_ptr<void> slot) -> FakeSlotRef { return FakeSlotRef{ id, std::move(slot) }; }
    static auto slot(const FakeSlotRef& ref) -> std::shared_ptr<void> { return ref.slot; }
    static auto assetType() -> std::string_view { return "StaticMesh"; }
};

template<>
struct aegis::reflect::AssetFieldTraits<FakeRef>
{
    static auto id(const FakeRef& ref) -> std::uint64_t { return ref.id; }
    static auto make(std::uint64_t id) -> FakeRef { return FakeRef{ id }; }
    static auto assetType() -> std::string_view { return "StaticMesh"; }
};

namespace
{
// Stands in for an assets::AssetRef<T> whose asset type loads from another type's database entries.
struct FakeSourceRef
{
    std::uint64_t id{ 0 };
};

struct SourceHolder
{
    FakeSourceRef collision;
    FakeSourceRef hidden; // Reached through a property
};
}

template<>
struct aegis::reflect::AssetFieldTraits<FakeSourceRef>
{
    static auto id(const FakeSourceRef& ref) -> std::uint64_t { return ref.id; }
    static auto make(std::uint64_t id) -> FakeSourceRef { return FakeSourceRef{ id }; }
    static auto assetType() -> std::string_view { return "CollisionMesh"; }
    static auto sourceType() -> std::string_view { return "StaticMesh"; }
};

TEST_SUITE("reflect::AssetRef")
{
    TEST_CASE("an asset reference field is written as its ID")
    {
        TypeRegistry types;
        auto builder = types.component<Holder>("Holder");
        REQUIRE(builder.has_value());
        builder->field("mesh", &Holder::mesh);
        REQUIRE(builder->status().has_value());

        const TypeInfo* info = types.find<Holder>();
        const FieldInfo* mesh = info->findField("mesh");
        REQUIRE(mesh != nullptr);
        CHECK(mesh->kind == FieldKind::AssetRef);
        CHECK(mesh->assetType == "StaticMesh");
        CHECK(mesh->sourceType == "StaticMesh"); // Its traits name no source type: its own

        Holder holder{ FakeRef{ 0xa3f09c2e4b1d7788ULL } };
        CHECK(info->getText(&holder, "mesh").value() == "a3f09c2e4b1d7788");

        Holder other;
        REQUIRE(info->setText(&other, "mesh", "00000000000000ab").has_value());
        CHECK(other.mesh.id == 0xab);
    }

    TEST_CASE("an empty reference is empty text and parses back")
    {
        TypeRegistry types;
        auto builder = types.component<Holder>("Holder");
        builder->field("mesh", &Holder::mesh);
        const TypeInfo* info = types.find<Holder>();

        Holder holder;
        CHECK(info->getText(&holder, "mesh").value().empty());
        holder.mesh.id = 5;
        REQUIRE(info->setText(&holder, "mesh", "").has_value());
        CHECK(holder.mesh.id == 0);
    }

    TEST_CASE("rejects asset IDs of the wrong width or case")
    {
        TypeRegistry types;
        auto builder = types.component<Holder>("Holder");
        builder->field("mesh", &Holder::mesh);
        const TypeInfo* info = types.find<Holder>();

        Holder holder;
        CHECK_FALSE(info->setText(&holder, "mesh", "abc").has_value());
        CHECK_FALSE(info->setText(&holder, "mesh", "A3F09C2E4B1D7788").has_value());
        CHECK_FALSE(info->setText(&holder, "mesh", "a3f09c2e4b1d778g").has_value());
    }

    TEST_CASE("a reference that shares a slot gives its slot access for a field and a property, keeping its ID")
    {
        TypeRegistry types;
        auto builder = types.component<SlotHolder>("SlotHolder");
        REQUIRE(builder.has_value());
        builder->field("mesh", &SlotHolder::mesh)
            .property("hidden", [](const SlotHolder& object) { return object.hidden; }, [](SlotHolder& object, FakeSlotRef ref) { object.hidden = std::move(ref); })
            .field("scale", &SlotHolder::scale);
        REQUIRE(builder->status().has_value());
        const TypeInfo* info = types.find<SlotHolder>();
        CHECK_FALSE(info->findField("scale")->assetSlot);

        for (const auto* name : { "mesh", "hidden" })
        {
            CAPTURE(name);
            const FieldInfo* field = info->findField(name);
            REQUIRE(field->assetSlot);
            CHECK(field->assetType == "StaticMesh");

            SlotHolder holder{ .mesh = FakeSlotRef{ 0x12, nullptr }, .hidden = FakeSlotRef{ 0x12, nullptr } };
            CHECK_FALSE(field->assetSlot->hasSlot(&holder));
            const auto slot = std::make_shared<int>(7);
            field->assetSlot->setSlot(&holder, slot);
            CHECK(field->assetSlot->hasSlot(&holder));
            const FakeSlotRef& ref = std::string_view{ name } == "mesh" ? holder.mesh : holder.hidden;
            CHECK(ref.id == 0x12);
            CHECK(ref.slot == slot);
        }
    }

    TEST_CASE("a reference whose traits name a source type records it for a field and a property")
    {
        TypeRegistry types;
        auto builder = types.component<SourceHolder>("SourceHolder");
        REQUIRE(builder.has_value());
        builder->field("collision", &SourceHolder::collision)
            .property("hidden", [](const SourceHolder& object) { return object.hidden; }, [](SourceHolder& object, FakeSourceRef ref) { object.hidden = ref; });
        REQUIRE(builder->status().has_value());
        for (const auto* name : { "collision", "hidden" })
        {
            CAPTURE(name);
            const FieldInfo* field = types.find<SourceHolder>()->findField(name);
            REQUIRE(field != nullptr);
            CHECK(field->assetType == "CollisionMesh");
            CHECK(field->sourceType == "StaticMesh");
        }
    }

    TEST_CASE("a reference without a slot has no slot access")
    {
        TypeRegistry types;
        auto builder = types.component<Holder>("Holder");
        builder->field("mesh", &Holder::mesh);
        CHECK_FALSE(types.find<Holder>()->findField("mesh")->assetSlot);
    }

    TEST_CASE("an integer value is not an asset reference")
    {
        TypeRegistry types;
        auto builder = types.component<Holder>("Holder");
        builder->field("mesh", &Holder::mesh);
        const TypeInfo* info = types.find<Holder>();

        Holder holder;
        CHECK_FALSE(info->set(&holder, "mesh", std::int64_t{ 5 }).has_value());
        CHECK(info->set(&holder, "mesh", std::uint64_t{ 5 }).has_value());
    }
}

namespace
{
// Stands in for aegis::EntityRef: reflect only needs the ID and a way to make one from it.
struct FakeEntityRef
{
    std::uint64_t id{ 0 };
};

struct Sensor
{
    FakeEntityRef target;
};
}

template<>
struct aegis::reflect::EntityFieldTraits<FakeEntityRef>
{
    static auto id(const FakeEntityRef& ref) -> std::uint64_t { return ref.id; }
    static auto make(std::uint64_t id) -> FakeEntityRef { return FakeEntityRef{ id }; }
};

namespace
{
auto registerSensor(TypeRegistry& types) -> const TypeInfo*
{
    auto builder = types.component<Sensor>("Sensor");
    REQUIRE(builder.has_value());
    builder->field("target", &Sensor::target);
    REQUIRE(builder->status().has_value());
    return types.find<Sensor>();
}
}

TEST_SUITE("reflect::EntityRef")
{
    TEST_CASE("an entity reference field is written as its ID")
    {
        TypeRegistry types;
        const TypeInfo* info = registerSensor(types);
        const FieldInfo* target = info->findField("target");
        REQUIRE(target != nullptr);
        CHECK(target->kind == FieldKind::EntityRef);
        CHECK(target->assetType.empty());
        CHECK_FALSE(target->assetSlot);

        Sensor sensor{ FakeEntityRef{ 0x1c5e09b7f3a8d264ULL } };
        CHECK(info->getText(&sensor, "target").value() == "1c5e09b7f3a8d264");

        Sensor other;
        REQUIRE(info->setText(&other, "target", "00000000000000ab").has_value());
        CHECK(other.target.id == 0xab);
    }

    TEST_CASE("an empty entity reference is empty text and parses back")
    {
        TypeRegistry types;
        const TypeInfo* info = registerSensor(types);

        Sensor sensor;
        CHECK(info->getText(&sensor, "target").value().empty());
        sensor.target.id = 5;
        REQUIRE(info->setText(&sensor, "target", "").has_value());
        CHECK(sensor.target.id == 0);
    }

    TEST_CASE("rejects entity IDs of the wrong width or case and leaves the field unchanged")
    {
        TypeRegistry types;
        const TypeInfo* info = registerSensor(types);

        Sensor sensor{ FakeEntityRef{ 7 } };
        CHECK(info->setText(&sensor, "target", "abc").error().code == ErrorCode::ParseError);
        CHECK(info->setText(&sensor, "target", "1C5E09B7F3A8D264").error().code == ErrorCode::ParseError);
        CHECK(info->setText(&sensor, "target", "1c5e09b7f3a8d26g").error().code == ErrorCode::ParseError);
        CHECK(sensor.target.id == 7);
    }

    TEST_CASE("an integer value is not an entity reference")
    {
        TypeRegistry types;
        const TypeInfo* info = registerSensor(types);

        Sensor sensor;
        CHECK(info->set(&sensor, "target", std::int64_t{ 5 }).error().code == ErrorCode::TypeMismatch);
        REQUIRE(info->set(&sensor, "target", std::uint64_t{ 5 }).has_value());
        CHECK(std::get<std::uint64_t>(info->get(&sensor, "target").value()) == 5);
    }
}

TEST_SUITE("reflect::TypeMeta")
{
    TEST_CASE("a type has no metadata until the builder sets it")
    {
        TypeRegistry types;
        REQUIRE(types.component<Rotator>("Rotator").has_value());
        const TypeInfo* info = types.find<Rotator>();
        CHECK(info->displayName() == "Rotator");
        CHECK(info->meta.category.empty());
        CHECK(info->meta.tooltip.empty());
        CHECK_FALSE(info->meta.required);
    }

    TEST_CASE("the builder sets the display name, category, tooltip and required flag")
    {
        TypeRegistry types;
        auto builder = types.component<Rotator>("Rotator");
        REQUIRE(builder.has_value());
        builder->displayName("Spinning Thing").category("Motion").tooltip("Turns its entity").required().field("speed", &Rotator::speed);
        REQUIRE(builder->status().has_value());

        const TypeInfo* info = types.find("Rotator");
        CHECK(info->displayName() == "Spinning Thing");
        CHECK(info->meta.category == "Motion");
        CHECK(info->meta.tooltip == "Turns its entity");
        CHECK(info->meta.required);
        CHECK(types.find("Spinning Thing") == nullptr); // Not a name it is found by
    }
}

TEST_SUITE("reflect::FieldMeta")
{
    TEST_CASE("a field keeps the metadata it was registered with")
    {
        TypeRegistry types;
        auto builder = types.component<Everything>("Everything");
        REQUIRE(builder.has_value());
        builder->field("real", &Everything::real, { .widget = FieldWidget::Angle, .min = 0.0, .max = 3.0, .step = 0.5, .readOnly = true, .tooltip = "How far" })
            .field("v3", &Everything::v3, { .widget = FieldWidget::Color })
            .field("integer", &Everything::integer, { .widget = FieldWidget::Slider, .min = -5.0, .max = 5.0 })
            .field("text", &Everything::text);
        REQUIRE(builder->status().has_value());

        const TypeInfo* info = types.find<Everything>();
        const FieldMeta& real = info->findField("real")->meta;
        CHECK(real.widget == FieldWidget::Angle);
        CHECK(real.min == 0.0);
        CHECK(real.max == 3.0);
        CHECK(real.step == 0.5);
        CHECK(real.readOnly);
        CHECK(real.tooltip == "How far");
        CHECK(info->findField("v3")->meta.widget == FieldWidget::Color);
        CHECK(info->findField("integer")->meta.widget == FieldWidget::Slider);

        const FieldInfo* text = info->findField("text");
        CHECK(text->meta.widget == FieldWidget::Default);
        CHECK_FALSE(text->meta.min.has_value());
        CHECK_FALSE(text->meta.readOnly);
        CHECK(text->assetType.empty());
    }

    TEST_CASE("metadata does not change how a field is read or written")
    {
        TypeRegistry types;
        auto builder = types.component<Rotator>("Rotator");
        REQUIRE(builder.has_value());
        builder->field("speed", &Rotator::speed, { .widget = FieldWidget::Slider, .min = 0.0, .max = 10.0, .readOnly = true });
        const TypeInfo* info = types.find<Rotator>();

        Rotator rotator; // 90, outside the slider's range
        CHECK(info->getText(&rotator, "speed").value() == "90");
        REQUIRE(info->set(&rotator, "speed", 42.0f).has_value()); // readOnly is for the editor
        CHECK(rotator.speed == 42.0f);
    }

    TEST_CASE("rejects a widget that does not fit the field's kind")
    {
        TypeRegistry types;
        auto builder = types.component<Everything>("Everything");
        REQUIRE(builder.has_value());
        builder->field("real", &Everything::real, { .widget = FieldWidget::Color });
        CHECK(builder->status().error().code == ErrorCode::InvalidMeta);
        CHECK(types.find<Everything>()->findField("real") == nullptr);

        for (auto widget : { FieldWidget::Angle, FieldWidget::Slider })
        {
            TypeRegistry other;
            auto vector = other.component<Everything>("Everything");
            REQUIRE(vector.has_value());
            vector->field("v3", &Everything::v3, { .widget = widget, .min = 0.0, .max = 1.0 });
            CHECK(vector->status().error().code == ErrorCode::InvalidMeta);
        }
    }

    TEST_CASE("takes a MultilineText widget on a String field only")
    {
        TypeRegistry types;
        auto builder = types.component<Everything>("Everything");
        REQUIRE(builder.has_value());
        builder->field("text", &Everything::text, { .widget = FieldWidget::MultilineText });
        REQUIRE(builder->status().has_value());
        CHECK(types.find<Everything>()->findField("text")->meta.widget == FieldWidget::MultilineText);

        builder->field("real", &Everything::real, { .widget = FieldWidget::MultilineText });
        REQUIRE_FALSE(builder->status().has_value());
        CHECK(builder->status().error().code == ErrorCode::InvalidMeta);
        CHECK(builder->status().error().message.contains("a MultilineText widget needs a String field"));
        CHECK(types.find<Everything>()->findField("real") == nullptr);
    }

    TEST_CASE("rejects limits that do not fit")
    {
        auto status = [](FieldMeta meta, bool onText = false) {
            TypeRegistry types;
            auto builder = types.component<Everything>("Everything");
            REQUIRE(builder.has_value());
            if (onText)
                builder->field("text", &Everything::text, std::move(meta));
            else
                builder->field("precise", &Everything::precise, std::move(meta));
            return builder->status();
        };
        CHECK(status({ .min = 2.0, .max = 1.0 }).error().code == ErrorCode::InvalidMeta);
        CHECK(status({ .step = 0.0 }).error().code == ErrorCode::InvalidMeta);
        CHECK(status({ .widget = FieldWidget::Slider, .min = 0.0 }).error().code == ErrorCode::InvalidMeta);
        CHECK(status({ .max = 1.0 }, true).error().code == ErrorCode::InvalidMeta);
        CHECK(status({ .min = 1.0, .max = 1.0, .step = 0.25 }).has_value());
    }
}

TEST_SUITE("reflect::conditions")
{
    TEST_CASE("a field without a condition is always active")
    {
        TypeRegistry types;
        auto builder = types.component<Everything>("Everything");
        REQUIRE(builder.has_value());
        builder->field("mode", &Everything::mode).field("real", &Everything::real);
        REQUIRE(builder->status().has_value());
        const auto& info = *types.find<Everything>();
        CHECK_FALSE(info.findField("real")->activeWhen.has_value());
        Everything object;
        CHECK(info.isActive(&object, *info.findField("real")));
        CHECK(info.isActive(&object, *info.findField("mode")));
    }

    TEST_CASE("a field with a condition is active for its controller's values only")
    {
        TypeRegistry types;
        auto builder = types.component<Everything>("Everything");
        REQUIRE(builder.has_value());
        builder->field("mode", &Everything::mode)
            .field("plain", &Everything::plain)
            .field("real", &Everything::real)
            .activeWhen("mode", Mode::On)
            .field("precise", &Everything::precise)
            .activeWhen("plain", Low, High)
            .field("text", &Everything::text);
        REQUIRE(builder->status().has_value());
        const auto& info = *types.find<Everything>();
        const auto& real = *info.findField("real");
        REQUIRE(real.activeWhen.has_value());
        CHECK(real.activeWhen->field == "mode");
        CHECK(real.activeWhen->values == std::vector<std::int64_t>{ 3 });
        CHECK(info.findField("precise")->activeWhen->values == std::vector<std::int64_t>{ -1, 7 });
        CHECK_FALSE(info.findField("text")->activeWhen.has_value());

        Everything object{ .mode = Mode::Off };
        CHECK_FALSE(info.isActive(&object, real));
        object.mode = Mode::On;
        CHECK(info.isActive(&object, real));
        CHECK(info.isActive(&object, *info.findField("precise")));
        CHECK(info.isActive(&object, *info.findField("text")));
    }

    TEST_CASE("rejects a condition before any field")
    {
        TypeRegistry types;
        auto builder = types.component<Everything>("Everything");
        REQUIRE(builder.has_value());
        builder->activeWhen("mode", Mode::On).field("mode", &Everything::mode).field("real", &Everything::real);
        CHECK(builder->status().error().code == ErrorCode::InvalidMeta);
        CHECK_FALSE(types.find<Everything>()->findField("real")->activeWhen.has_value());
    }

    TEST_CASE("rejects a controller that is not a field registered before")
    {
        auto status = [](bool later) {
            TypeRegistry types;
            auto builder = types.component<Everything>("Everything");
            REQUIRE(builder.has_value());
            builder->field("real", &Everything::real).activeWhen(later ? "mode" : "missing", Mode::On).field("mode", &Everything::mode);
            CHECK_FALSE(types.find<Everything>()->findField("real")->activeWhen.has_value());
            return builder->status();
        };
        CHECK(status(false).error().code == ErrorCode::InvalidMeta);
        CHECK(status(true).error().code == ErrorCode::InvalidMeta);

        // Nor the field itself
        TypeRegistry types;
        auto builder = types.component<Everything>("Everything");
        REQUIRE(builder.has_value());
        builder->field("mode", &Everything::mode).activeWhen("mode", Mode::On);
        CHECK(builder->status().error().code == ErrorCode::InvalidMeta);
        CHECK_FALSE(types.find<Everything>()->findField("mode")->activeWhen.has_value());
    }

    TEST_CASE("rejects a controller that is not an Enum field")
    {
        TypeRegistry types;
        auto builder = types.component<Everything>("Everything");
        REQUIRE(builder.has_value());
        builder->field("integer", &Everything::integer).field("real", &Everything::real).activeWhen("integer", Mode::On);
        CHECK(builder->status().error().code == ErrorCode::InvalidMeta);
        CHECK_FALSE(types.find<Everything>()->findField("real")->activeWhen.has_value());
    }

    TEST_CASE("rejects a value that is none of the controller's enumerators, and a second condition")
    {
        TypeRegistry types;
        auto builder = types.component<Everything>("Everything");
        REQUIRE(builder.has_value());
        builder->field("mode", &Everything::mode).field("real", &Everything::real).activeWhen("mode", Mode::On, Mode{ 1 });
        CHECK(builder->status().error().code == ErrorCode::InvalidMeta);
        CHECK_FALSE(types.find<Everything>()->findField("real")->activeWhen.has_value());

        TypeRegistry other;
        auto twice = other.component<Everything>("Everything");
        REQUIRE(twice.has_value());
        twice->field("mode", &Everything::mode).field("real", &Everything::real).activeWhen("mode", Mode::On).activeWhen("mode", Mode::Off);
        CHECK(twice->status().error().code == ErrorCode::InvalidMeta);
        CHECK(other.find<Everything>()->findField("real")->activeWhen->values == std::vector<std::int64_t>{ 3 });
    }

    TEST_CASE("a condition after a failed field call does nothing and keeps the first error")
    {
        TypeRegistry types;
        auto builder = types.component<Everything>("Everything");
        REQUIRE(builder.has_value());
        builder->field("mode", &Everything::mode)
            .field("real", &Everything::real)
            .field("real", &Everything::precise)
            .activeWhen("mode", Mode::On);
        CHECK(builder->status().error().code == ErrorCode::DuplicateName);
        // The condition did not attach to the field before the failed call
        CHECK_FALSE(types.find<Everything>()->findField("real")->activeWhen.has_value());
    }
}

TEST_SUITE("reflect::state fields")
{
    TEST_CASE("a state field is listed with state set and read-only, after a field and after a property")
    {
        TypeRegistry types;
        auto builder = types.component<Derived>("Derived");
        REQUIRE(builder.has_value());
        builder->field("baseValue", &Derived::baseValue)
            .state()
            .property(
                "doubled",
                [](const Derived& object) { return object.own * 2.0f; },
                [](Derived& object, float value) { object.own = value / 2.0f; })
            .state()
            .field("own", &Derived::own);
        REQUIRE(builder->status().has_value());

        const TypeInfo& info = *types.find<Derived>();
        for (const std::string_view name : { "baseValue", "doubled" })
        {
            CAPTURE(name);
            CHECK(info.findField(name)->state);
            CHECK(info.findField(name)->meta.readOnly);
        }
        CHECK_FALSE(info.findField("own")->state);
        CHECK_FALSE(info.findField("own")->meta.readOnly);
    }

    TEST_CASE("a state field may also have a condition")
    {
        TypeRegistry types;
        auto builder = types.component<Everything>("Everything");
        REQUIRE(builder.has_value());
        builder->field("mode", &Everything::mode).field("real", &Everything::real).activeWhen("mode", Mode::On).state();
        REQUIRE(builder->status().has_value());
        const FieldInfo& real = *types.find<Everything>()->findField("real");
        CHECK(real.state);
        CHECK(real.activeWhen.has_value());
    }

    TEST_CASE("rejects state before any field")
    {
        TypeRegistry types;
        auto builder = types.component<Everything>("Everything");
        REQUIRE(builder.has_value());
        builder->state().field("real", &Everything::real);
        CHECK(builder->status().error().code == ErrorCode::InvalidMeta);
        CHECK_FALSE(types.find<Everything>()->findField("real")->state);
    }

    TEST_CASE("state after a failed field call does nothing and keeps the first error")
    {
        TypeRegistry types;
        auto builder = types.component<Everything>("Everything");
        REQUIRE(builder.has_value());
        builder->field("real", &Everything::real).field("real", &Everything::precise).state();
        CHECK(builder->status().error().code == ErrorCode::DuplicateName);
        // It did not attach to the field before the failed call
        CHECK_FALSE(types.find<Everything>()->findField("real")->state);
    }
}

TEST_SUITE("reflect::TypeRegistry::validate")
{
    TEST_CASE("accepts a registry whose builders all succeeded")
    {
        TypeRegistry types;
        REQUIRE(types.component<Rotator>("Rotator")->field("speed", &Rotator::speed).status().has_value());
        REQUIRE(types.script<Derived>("Derived")->field("own", &Derived::own).status().has_value());
        CHECK(types.validate().has_value());
    }

    TEST_CASE("reports a failed field call after the builder is gone, naming the type")
    {
        TypeRegistry types;
        {
            auto builder = types.component<Derived>("Derived");
            REQUIRE(builder.has_value());
            builder->field("value", &Derived::baseValue).field("value", &Derived::own);
        }

        const auto validated = types.validate();
        REQUIRE_FALSE(validated.has_value());
        CHECK(validated.error().code == ErrorCode::DuplicateName);
        CHECK(validated.error().message.contains("'Derived'"));
    }

    TEST_CASE("reports a failed alias and metadata that does not fit")
    {
        {
            TypeRegistry types;
            REQUIRE(types.component<Rotator>("Rotator").has_value());
            REQUIRE(types.component<Derived>("Derived").has_value());
            types.component<Base>("Base")->alias("Rotator");
            CHECK(types.validate().error().code == ErrorCode::DuplicateName);
        }
        {
            TypeRegistry types;
            REQUIRE(types.component<Rotator>("Rotator").has_value());
            types.component<Derived>("Derived")->field("own", &Derived::own, { .widget = FieldWidget::Color });
            const auto validated = types.validate();
            REQUIRE_FALSE(validated.has_value());
            CHECK(validated.error().code == ErrorCode::InvalidMeta);
            CHECK(validated.error().message.contains("'Derived'"));
        }
    }

    TEST_CASE("reports a type's first error, also across copies of its builder")
    {
        TypeRegistry types;
        auto builder = types.component<Derived>("Derived");
        REQUIRE(builder.has_value());
        auto copy = *builder;
        builder->field("own", &Derived::own, { .widget = FieldWidget::Color }); // InvalidMeta first
        copy.field("value", &Derived::baseValue).field("value", &Derived::own); // Then DuplicateName in the copy
        CHECK(copy.status().error().code == ErrorCode::DuplicateName);
        CHECK(types.validate().error().code == ErrorCode::InvalidMeta);
    }

    TEST_CASE("reports the first type with a builder error, in registration order")
    {
        TypeRegistry types;
        REQUIRE(types.component<Rotator>("Rotator").has_value());
        types.component<Derived>("Derived")->field("own", &Derived::own, { .widget = FieldWidget::Angle, .min = 2.0, .max = 1.0 });
        types.component<Base>("Base")->fieldAlias("old", "missing");
        const auto validated = types.validate();
        REQUIRE_FALSE(validated.has_value());
        CHECK(validated.error().message.contains("'Derived'"));
    }
}

namespace
{
// What the world's ComponentStorage is to a real registry
struct Storage
{
};

struct Health
{
    float value{ 100.0f };
};

struct Armor
{
};

struct Guard
{
    static void describe(auto& type) { type.template needs<Health>(); }
};

// Adds to what its base needs, which it names once more
struct Knight : Guard
{
    static void describe(auto& type)
    {
        Guard::describe(type);
        type.template needs<Armor, Health>();
    }
};
}

TEST_SUITE("reflect::TypeBuilder::needs")
{
    TEST_CASE("gives the needed components in order, each once, whenever they are registered")
    {
        TypeRegistry types;
        REQUIRE(types.script<Knight>("Knight")->neededAttachment<Storage>().status().has_value());
        types.component<Armor>("Armor")->attach(Storage{});
        types.component<Health>("Health")->attach(Storage{});

        CHECK(types.validate().has_value());
        const auto needed = types.neededComponents(*types.find("Knight"));
        REQUIRE(needed.has_value());
        CHECK(*needed == std::vector{ types.find("Health"), types.find("Armor") });
    }

    TEST_CASE("a script without needs has none")
    {
        TypeRegistry types;
        REQUIRE(types.script<Rotator>("Rotator").has_value());
        const auto needed = types.neededComponents(*types.find("Rotator"));
        REQUIRE(needed.has_value());
        CHECK(needed->empty());
    }

    TEST_CASE("validate rejects a component that is not registered, naming the script and the component")
    {
        TypeRegistry types;
        REQUIRE(types.script<Guard>("Guard").has_value());
        const auto validated = types.validate();
        REQUIRE_FALSE(validated.has_value());
        CHECK(validated.error().code == ErrorCode::UnknownType);
        CHECK(validated.error().message.contains("'Guard'"));
        CHECK(validated.error().message.contains("Health"));
    }

    TEST_CASE("validate rejects a component without the attachment the script's runner needs")
    {
        TypeRegistry types;
        REQUIRE(types.script<Guard>("Guard")->neededAttachment<Storage>().status().has_value());
        auto health = types.component<Health>("Health");
        REQUIRE(health.has_value());
        const auto validated = types.validate();
        REQUIRE_FALSE(validated.has_value());
        CHECK(validated.error().code == ErrorCode::UnknownType);
        CHECK(validated.error().message.contains("'Health'"));

        health->attach(Storage{});
        CHECK(types.validate().has_value());
    }

    TEST_CASE("validate rejects a needed type of another category")
    {
        TypeRegistry types;
        REQUIRE(types.script<Guard>("Guard").has_value());
        REQUIRE(types.settings<Health>("Health").has_value());
        CHECK(types.validate().error().code == ErrorCode::UnknownType);
    }

    TEST_CASE("only a script needs components")
    {
        TypeRegistry types;
        auto builder = types.component<Guard>("Guard");
        REQUIRE(builder.has_value());
        CHECK(builder->status().error().code == ErrorCode::InvalidMeta);
        CHECK(builder->info().needs.empty());
        CHECK(types.validate().error().code == ErrorCode::InvalidMeta);
    }
}
