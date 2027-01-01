#include <doctest/doctest.h>

#include "aegis/reflect/field.h"

import std;
import aegis.math;
import aegis.reflect;

namespace math = aegis::math;

namespace
{
using namespace aegis::reflect;

enum class Gait
{
    Walk,
    Run = 4,
};

// A reference to an asset that shares a slot, as assets::AssetRef does
struct SlotRef
{
    std::uint64_t id{ 0 };
    std::shared_ptr<void> slot;
};
}

template<>
struct aegis::reflect::EnumNames<Gait>
{
    static constexpr auto values = std::to_array<std::pair<std::string_view, Gait>>({ { "Walk", Gait::Walk }, { "Run", Gait::Run } });
};

template<>
struct aegis::reflect::AssetFieldTraits<SlotRef>
{
    static auto id(const SlotRef& ref) -> std::uint64_t { return ref.id; }
    static auto make(std::uint64_t id) -> SlotRef { return SlotRef{ id, nullptr }; }
    static auto make(std::uint64_t id, std::shared_ptr<void> slot) -> SlotRef { return SlotRef{ id, std::move(slot) }; }
    static auto slot(const SlotRef& ref) -> std::shared_ptr<void> { return ref.slot; }
    static auto assetType() -> std::string_view { return "AudioClip"; }
};

namespace
{
// A class with virtual functions and a base, as a script is
class Behaviour
{
public:
    virtual ~Behaviour() = default;
    virtual void update() {}
};

class Runner : public Behaviour
{
public:
    AEGIS_FIELD(gait) Gait gait{ Gait::Walk };
    AEGIS_FIELD(speed, .min = 0.0, .max = 20.0, .unit = "m/s", .formerly = "velocity") float speed{ 6.0f };
    AEGIS_FIELD(reached, .state = true) bool reached{ false };
    int notAField{ 0 };

    void update() override { reached = true; }
};

struct Health
{
    AEGIS_FIELD(gait) Gait gait{ Gait::Walk };
    AEGIS_FIELD(speed, .min = 0.0, .max = 20.0, .unit = "m/s", .formerly = "velocity") float speed{ 6.0f };
    AEGIS_FIELD(reached, .state = true) bool reached{ false };
};

class Hidden
{
    AEGIS_FIELD(gait) Gait gait{ Gait::Walk };

protected:
    AEGIS_FIELD(speed, .min = 0.0, .max = 20.0, .unit = "m/s", .formerly = "velocity") float speed{ 6.0f };

private:
    AEGIS_FIELD(reached, .state = true) bool reached{ false };
};

// The same members without the macro
struct Bare
{
    Gait gait{ Gait::Walk };
    float speed{ 6.0f };
    bool reached{ false };
};

static_assert(std::is_aggregate_v<Health>);
static_assert(sizeof(Health) == sizeof(Bare));

auto fieldNames(const TypeInfo& info) -> std::vector<std::string>
{
    return info.fields | std::views::transform(&FieldInfo::name) | std::ranges::to<std::vector>();
}

using Names = std::vector<std::string>;

struct EveryOption
{
    AEGIS_FIELD(color, .widget = FieldWidget::Color, .min = 0.0, .max = 1.0, .step = 0.1, .unit = "cd", .readOnly = true, .tooltip = "Its tint, linear", .group = "Look", .advanced = true)
    math::Float3 color{ 1.0f };
};

struct Shape
{
    AEGIS_FIELD(gait) Gait gait{ Gait::Walk };
    AEGIS_FIELD(stride) float stride{ 1.0f };
    AEGIS_FIELD(energy) float energy{ 2.0f };

    static void describe(auto& type) { type.category("Movement").select("stride").activeWhen("gait", Gait::Run).state(); }
};

struct InheritsAll : Shape
{
};

struct AddsFields : Shape
{
    AEGIS_FIELDS_OF(Shape);
    AEGIS_FIELD(extra, .state = true) bool extra{ false };
};

struct DescribesMore : AddsFields
{
    AEGIS_FIELDS_OF(AddsFields);
    AEGIS_FIELD(last) int last{ 0 };

    static void describe(auto& type)
    {
        AddsFields::describe(type);
        type.select("energy").activeWhen("gait", Gait::Walk);
    }
};

class DerivesFromHidden : public Hidden
{
    AEGIS_FIELDS_OF(Hidden);
    AEGIS_FIELD(own) int own{ 0 };
};

class InheritsHidden : public Hidden
{
};

struct WithClip
{
    AEGIS_FIELD(clip) SlotRef clip;
    AEGIS_FIELD(volume) float volume{ 1.0f };
};

struct TwoOnOneLine
{
    AEGIS_FIELD(x) float x{ 0.0f }, y{ 0.0f };
};

struct BadMeta
{
    AEGIS_FIELD(flag, .unit = "s", .state = true) bool flag{ false };
    AEGIS_FIELD(text, .min = 1.0, .state = true, .formerly = "label") std::string text;
    AEGIS_FIELD(after) int after{ 0 };
};

struct BadFormerName
{
    AEGIS_FIELD(a) int a{ 0 };
    AEGIS_FIELD(b, .formerly = "a") int b{ 0 };
};

struct BadDescribe
{
    AEGIS_FIELD(gait) Gait gait{ Gait::Walk };
    AEGIS_FIELD(speed) float speed{ 0.0f };

    static void describe(auto& type) { type.select("sped").activeWhen("gait", Gait::Run).state(); }
};

struct OnlyDescribes
{
    int value{ 0 };

    static void describe(auto& type) { type.field("value", &OnlyDescribes::value); }
};

struct Final final
{
    AEGIS_FIELD(value) int value{ 0 };

    static void describe(auto& type) { type.displayName("The last"); }
};

template<class Value>
struct Generic
{
    AEGIS_FIELD(value) Value value{};
    AEGIS_FIELD(count) int count{ 0 };
};

template<class Value>
struct DerivedGeneric : Generic<Value>
{
    AEGIS_FIELDS_OF(Generic<Value>);
    AEGIS_FIELD(own) int own{ 0 };
};

struct NoFields
{
    int value{ 0 };
};

// Checks the fields of Runner, Health and Hidden, which are the same, through the registry only
template<class T>
auto checkFields(const TypeInfo& info) -> void
{
    REQUIRE(fieldNames(info) == Names{ "gait", "speed", "reached" });
    const FieldInfo& gait = info.fields[0];
    CHECK(gait.kind == FieldKind::Enum);
    CHECK(gait.enumEntries.size() == 2);
    const FieldInfo& speed = info.fields[1];
    CHECK(speed.kind == FieldKind::Float);
    CHECK(speed.meta.min == 0.0);
    CHECK(speed.meta.max == 20.0);
    CHECK(speed.meta.unit == "m/s");
    CHECK_FALSE(speed.state);
    const FieldInfo& reached = info.fields[2];
    CHECK(reached.state);
    CHECK(reached.meta.readOnly);

    T object;
    CHECK(info.getText(&object, "gait").value() == "Walk");
    CHECK(std::get<float>(info.get(&object, "speed").value()) == 6.0f);
    CHECK(std::get<bool>(info.get(&object, "reached").value()) == false);
    REQUIRE(info.setText(&object, "gait", "Run").has_value());
    REQUIRE(info.set(&object, "velocity", 3.0f).has_value()); // By its former name
    REQUIRE(info.set(&object, "reached", true).has_value());
    CHECK(info.getText(&object, "gait").value() == "Run");
    CHECK(std::get<float>(info.get(&object, "speed").value()) == 3.0f);
    CHECK(std::get<bool>(info.get(&object, "reached").value()) == true);
}
}

TEST_SUITE("reflect::AEGIS_FIELD")
{
    TEST_CASE("registers the declared fields of a script, a component, game state and private members")
    {
        TypeRegistry types;
        REQUIRE(types.script<Runner>("Runner").value().status().has_value());
        REQUIRE(types.component<Health>("Health").value().status().has_value());
        REQUIRE(types.gameState<Hidden>("Hidden").value().status().has_value());
        REQUIRE(types.validate().has_value());
        checkFields<Runner>(*types.find("Runner"));
        checkFields<Health>(*types.find("Health"));
        checkFields<Hidden>(*types.find("Hidden"));
    }

    TEST_CASE("a plain struct keeps its designated initialisers")
    {
        const Health health{ .gait = Gait::Run, .speed = 2.0f };
        CHECK(health.gait == Gait::Run);
        CHECK(health.speed == 2.0f);
        CHECK_FALSE(health.reached);
    }

    TEST_CASE("every option reaches the field's metadata")
    {
        TypeRegistry types;
        REQUIRE(types.component<EveryOption>("EveryOption").value().status().has_value());
        const FieldMeta& meta = types.find<EveryOption>()->findField("color")->meta;
        CHECK(meta.widget == FieldWidget::Color);
        CHECK(meta.min == 0.0);
        CHECK(meta.max == 1.0);
        CHECK(meta.step == 0.1);
        CHECK(meta.unit == "cd");
        CHECK(meta.readOnly);
        CHECK(meta.tooltip == "Its tint, linear");
        CHECK(meta.group == "Look");
        CHECK(meta.advanced);
    }

    TEST_CASE("explicit calls add to the declared fields, and the same name twice fails")
    {
        TypeRegistry types;
        auto builder = types.component<Health>("Health");
        REQUIRE(builder.has_value());
        builder->property("double", [](const Health& health) { return health.speed * 2.0f; }, [](Health& health, float value) { health.speed = value / 2.0f; });
        REQUIRE(builder->status().has_value());
        CHECK(fieldNames(*types.find<Health>()) == Names{ "gait", "speed", "reached", "double" });
        builder->field("speed", &Health::speed);
        CHECK(builder->status().error().code == ErrorCode::DuplicateName);
        CHECK(types.find<Health>()->fields.size() == 4);
    }

    TEST_CASE("a declared asset reference gives its slot access")
    {
        TypeRegistry types;
        REQUIRE(types.component<WithClip>("WithClip").value().status().has_value());
        const FieldInfo& clip = *types.find<WithClip>()->findField("clip");
        CHECK(clip.kind == FieldKind::AssetRef);
        CHECK(clip.assetType == "AudioClip");
        REQUIRE(clip.assetSlot);
        CHECK_FALSE(types.find<WithClip>()->findField("volume")->assetSlot);

        WithClip object{ .clip = { .id = 0x12, .slot = nullptr } };
        CHECK_FALSE(clip.assetSlot->hasSlot(&object));
        const auto slot = std::make_shared<int>(7);
        clip.assetSlot->setSlot(&object, slot);
        CHECK(object.clip.id == 0x12);
        CHECK(object.clip.slot == slot);
    }

    TEST_CASE("one macro registers one member")
    {
        TypeRegistry types;
        REQUIRE(types.component<TwoOnOneLine>("TwoOnOneLine").value().status().has_value());
        CHECK(fieldNames(*types.find<TwoOnOneLine>()) == Names{ "x" });
    }

    TEST_CASE("works in a class template and a final class, and a type without declared fields has none")
    {
        TypeRegistry types;
        REQUIRE(types.component<Generic<float>>("Generic").value().status().has_value());
        REQUIRE(types.component<Final>("Final").value().status().has_value());
        REQUIRE(types.component<NoFields>("NoFields").value().status().has_value());
        CHECK(fieldNames(*types.find("Generic")) == Names{ "value", "count" });
        CHECK(types.find("Generic")->fields[0].kind == FieldKind::Float);
        CHECK(fieldNames(*types.find("Final")) == Names{ "value" });
        CHECK(types.find("Final")->displayName() == "The last");
        CHECK(types.find("NoFields")->fields.empty());
    }

    TEST_CASE("an option that does not fit fails like the builder's own call, and the other fields register")
    {
        TypeRegistry types;
        auto builder = types.component<BadMeta>("BadMeta");
        REQUIRE(builder.has_value()); // The type itself is registered
        CHECK(builder->status().error().code == ErrorCode::InvalidMeta);
        CHECK(builder->status().error().message.contains("text"));
        CHECK(types.validate().error().code == ErrorCode::InvalidMeta);
        const TypeInfo& info = *types.find<BadMeta>();
        CHECK(fieldNames(info) == Names{ "flag", "after" });
        CHECK(info.findField("flag")->state);
        CHECK_FALSE(info.findField("after")->state);
        CHECK(info.findField("label") == nullptr);
    }

    TEST_CASE("a former name that another field has fails with DuplicateName")
    {
        TypeRegistry types;
        CHECK(types.component<BadFormerName>("BadFormerName").value().status().error().code == ErrorCode::DuplicateName);
        CHECK(types.validate().error().code == ErrorCode::DuplicateName);
    }
}

TEST_SUITE("reflect::AEGIS_FIELDS_OF")
{
    TEST_CASE("a derived class gets its base's fields first, then its own")
    {
        TypeRegistry types;
        REQUIRE(types.component<AddsFields>("AddsFields").value().status().has_value());
        const TypeInfo& info = *types.find<AddsFields>();
        REQUIRE(fieldNames(info) == Names{ "gait", "stride", "energy", "extra" });
        AddsFields object;
        REQUIRE(info.set(&object, "energy", 5.0f).has_value());
        REQUIRE(info.set(&object, "extra", true).has_value());
        CHECK(object.energy == 5.0f);
        CHECK(object.extra);

        REQUIRE(types.component<DescribesMore>("DescribesMore").value().status().has_value());
        CHECK(fieldNames(*types.find<DescribesMore>()) == Names{ "gait", "stride", "energy", "extra", "last" });
    }

    TEST_CASE("a derived class without fields of its own has its base's")
    {
        TypeRegistry types;
        REQUIRE(types.component<InheritsAll>("InheritsAll").value().status().has_value());
        CHECK(fieldNames(*types.find<InheritsAll>()) == Names{ "gait", "stride", "energy" });
    }

    TEST_CASE("a class template names a base that depends on its parameter")
    {
        TypeRegistry types;
        REQUIRE(types.component<DerivedGeneric<float>>("DerivedGeneric").value().status().has_value());
        CHECK(fieldNames(*types.find("DerivedGeneric")) == Names{ "value", "count", "own" });
    }

    TEST_CASE("a base's private fields come in too")
    {
        TypeRegistry types;
        REQUIRE(types.component<DerivesFromHidden>("DerivesFromHidden").value().status().has_value());
        REQUIRE(types.component<InheritsHidden>("InheritsHidden").value().status().has_value());
        CHECK(fieldNames(*types.find<DerivesFromHidden>()) == Names{ "gait", "speed", "reached", "own" });
        checkFields<InheritsHidden>(*types.find<InheritsHidden>());
    }
}

TEST_SUITE("reflect::describe")
{
    TEST_CASE("select puts a condition and state on a declared field")
    {
        TypeRegistry types;
        REQUIRE(types.component<Shape>("Shape").value().status().has_value());
        const TypeInfo& info = *types.find<Shape>();
        CHECK(info.meta.category == "Movement");
        const FieldInfo& stride = *info.findField("stride");
        REQUIRE(stride.activeWhen.has_value());
        CHECK(stride.activeWhen->field == "gait");
        CHECK(stride.activeWhen->values == std::vector<std::int64_t>{ 4 });
        CHECK(stride.state);
        CHECK_FALSE(info.findField("energy")->activeWhen.has_value());
        CHECK_FALSE(info.findField("energy")->state);

        Shape object;
        CHECK_FALSE(info.isActive(&object, stride));
        object.gait = Gait::Run;
        CHECK(info.isActive(&object, stride));
    }

    TEST_CASE("a derived class keeps its base's conditions, and one that describes itself adds to them")
    {
        TypeRegistry types;
        REQUIRE(types.component<InheritsAll>("InheritsAll").value().status().has_value());
        REQUIRE(types.component<AddsFields>("AddsFields").value().status().has_value());
        REQUIRE(types.component<DescribesMore>("DescribesMore").value().status().has_value());
        for (const auto* name : { "InheritsAll", "AddsFields", "DescribesMore" })
        {
            CAPTURE(name);
            CHECK(types.find(name)->findField("stride")->activeWhen.has_value());
        }
        CHECK_FALSE(types.find("AddsFields")->findField("energy")->activeWhen.has_value());
        CHECK(types.find("DescribesMore")->findField("energy")->activeWhen->values == std::vector<std::int64_t>{ 0 });
    }

    TEST_CASE("runs for a type without declared fields")
    {
        TypeRegistry types;
        REQUIRE(types.component<OnlyDescribes>("OnlyDescribes").value().status().has_value());
        CHECK(fieldNames(*types.find<OnlyDescribes>()) == Names{ "value" });
    }

    TEST_CASE("its errors are the builder's")
    {
        TypeRegistry types;
        auto builder = types.component<BadDescribe>("BadDescribe");
        REQUIRE(builder.has_value());
        CHECK(builder->status().error().code == ErrorCode::UnknownField);
        CHECK(types.validate().error().code == ErrorCode::UnknownField);
        // What was chained on the failed select changed no field
        CHECK(std::ranges::none_of(types.find<BadDescribe>()->fields, [](const FieldInfo& field) { return field.activeWhen || field.state; }));
    }

    TEST_CASE("leaves no field selected for what is chained on the builder")
    {
        TypeRegistry types;
        auto builder = types.component<Health>("Health");
        REQUIRE(builder.has_value());
        builder->state();
        CHECK(builder->status().error().code == ErrorCode::InvalidMeta);
        CHECK_FALSE(types.find<Health>()->findField("speed")->state);

        TypeRegistry other;
        auto described = other.component<Shape>("Shape");
        REQUIRE(described.has_value());
        described->activeWhen("gait", Gait::Run);
        CHECK(described->status().error().code == ErrorCode::InvalidMeta);
        CHECK_FALSE(other.find<Shape>()->findField("energy")->activeWhen.has_value());
    }

    TEST_CASE("select needs a controller registered before the selected field, and ends at the next field")
    {
        TypeRegistry types;
        auto builder = types.component<Bare>("Bare");
        REQUIRE(builder.has_value());
        builder->field("speed", &Bare::speed).field("gait", &Bare::gait).select("speed").activeWhen("gait", Gait::Run);
        CHECK(builder->status().error().code == ErrorCode::InvalidMeta);
        CHECK_FALSE(types.find<Bare>()->findField("speed")->activeWhen.has_value());
        builder->select("gait").field("reached", &Bare::reached).state();
        CHECK(types.find<Bare>()->findField("reached")->state);
        CHECK_FALSE(types.find<Bare>()->findField("gait")->state);
    }
}
