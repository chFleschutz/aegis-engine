#include <doctest/doctest.h>

import std;
import aegis.assets.data;
import aegis.math;
import aegis.reflect;
import aegis.serialize;
import aegis.world;

namespace assets = aegis::assets;
namespace math = aegis::math;
namespace reflect = aegis::reflect;
namespace serialize = aegis::serialize;

namespace
{
using aegis::serialize::ErrorCode;
using aegis::serialize::readPlayerData;
using aegis::serialize::SkippedField;
using aegis::serialize::writePlayerData;

enum class Difficulty
{
    Easy,
    Hard,
};
}

template<>
struct aegis::reflect::EnumNames<Difficulty>
{
    static constexpr auto values = std::to_array<std::pair<std::string_view, Difficulty>>({
        { "Easy", Difficulty::Easy },
        { "Hard", Difficulty::Hard },
    });
};

namespace
{
// One field of every kind
struct EveryKind
{
    bool flag{ false };
    std::int32_t count{ 0 };
    std::uint64_t big{ 0 };
    float ratio{ 0.0f };
    double seconds{ 0.0 };
    std::string name;
    math::Float2 two;
    math::Float3 three;
    math::Float4 four;
    math::Quat rotation{ math::Quat::identity() };
    Difficulty difficulty{ Difficulty::Easy };
    assets::AssetRef<assets::Texture> texture;
    aegis::EntityRef entity;
    std::int32_t runs{ 0 }; // A state field
};

auto registerEveryKind(reflect::TypeRegistry& types) -> const reflect::TypeInfo&
{
    auto builder = types.gameState<EveryKind>("EveryKind");
    REQUIRE(builder);
    REQUIRE(builder->field("flag", &EveryKind::flag)
            .field("count", &EveryKind::count)
            .field("big", &EveryKind::big)
            .field("ratio", &EveryKind::ratio)
            .field("seconds", &EveryKind::seconds)
            .field("name", &EveryKind::name)
            .field("two", &EveryKind::two)
            .field("three", &EveryKind::three)
            .field("four", &EveryKind::four)
            .field("rotation", &EveryKind::rotation)
            .field("difficulty", &EveryKind::difficulty)
            .field("texture", &EveryKind::texture)
            .field("entity", &EveryKind::entity)
            .field("runs", &EveryKind::runs)
            .state()
            .status());
    return builder->info();
}

// What a game remembers of its player: at version 2, which keeps the best time in seconds, not in milliseconds
struct Progress
{
    std::int32_t level{ 1 };
    float bestSeconds{ -1.0f };
};

auto registerProgress(reflect::TypeRegistry& types) -> const reflect::TypeInfo&
{
    auto builder = types.gameState<Progress>("Progress");
    REQUIRE(builder);
    REQUIRE(builder->field("level", &Progress::level)
            .field("bestSeconds", &Progress::bestSeconds)
            .fieldAlias("stage", "level")
            .alias("Record")
            .version(2)
            .migration(1, [](reflect::Node& fields) -> std::expected<void, reflect::Error> {
                if (const auto* best = fields.find("bestMilliseconds"))
                {
                    fields.set("bestSeconds", reflect::Node::makeNumber(best->number().value_or(0.0) / 1000.0));
                    fields.remove("bestMilliseconds");
                }
                return {};
            })
            .status());
    REQUIRE(types.validate());
    return builder->info();
}

// A player data file, one line per part: the "types" on line 5 and the first of `fields` on line 7
auto progressText(std::string_view types, std::string_view fields) -> std::string
{
    return std::format("{{\n"
                       "  \"type\": \"PlayerData\",\n"
                       "  \"id\": \"0000000000000000\",\n"
                       "  \"version\": 1,\n"
                       "  \"types\": {{ {} }},\n"
                       "  \"fields\": {{\n"
                       "{}\n"
                       "  }}\n"
                       "}}\n",
        types, fields);
}
}

TEST_SUITE("serialize::player_data")
{
    TEST_CASE("every field kind and state fields come back from the file")
    {
        reflect::TypeRegistry types;
        const auto& type = registerEveryKind(types);
        const EveryKind saved{
            .flag = true,
            .count = -7,
            .big = 0xFFFF'FFFF'FFFF'FFFFull,
            .ratio = 0.1f,
            .seconds = 41.0625,
            .name = "J\u00f6rg \"Ace\"\n",
            .two = { 1.0f, 2.0f },
            .three = { 3.0f, 4.0f, 5.0f },
            .four = { 6.0f, 7.0f, 8.0f, 9.0f },
            .rotation = math::Quat::fromXyzw(0.0f, 1.0f, 0.0f, 0.0f),
            .difficulty = Difficulty::Hard,
            .texture = assets::AssetRef<assets::Texture>{ assets::AssetId{ 0x5d2c } },
            .entity = aegis::EntityRef{ aegis::StableId{ 0x3b0f } },
            .runs = 12,
        };
        const auto text = writePlayerData(type, &saved);
        REQUIRE(text);

        EveryKind read;
        const auto skipped = readPlayerData(*text, type, &read);
        REQUIRE_MESSAGE(skipped, serialize::describe(skipped.error()));
        CHECK(skipped->empty());
        CHECK(read.flag);
        CHECK(read.count == saved.count);
        CHECK(read.big == saved.big);
        CHECK(read.ratio == saved.ratio);
        CHECK(read.seconds == saved.seconds);
        CHECK(read.name == saved.name);
        CHECK(read.two == saved.two);
        CHECK(read.three == saved.three);
        CHECK(read.four == saved.four);
        CHECK(read.rotation == saved.rotation);
        CHECK(read.difficulty == Difficulty::Hard);
        CHECK(read.texture.id() == saved.texture.id());
        CHECK(read.entity == saved.entity);
        CHECK(read.runs == 12);
    }

    TEST_CASE("the file has the engine's header with the ID 0, then the type with its version and its fields")
    {
        reflect::TypeRegistry types;
        const auto& type = registerProgress(types);
        const Progress saved{ .level = 3, .bestSeconds = 41.5f };
        CHECK(writePlayerData(type, &saved).value() == "{\n"
                                                       "  \"type\": \"PlayerData\",\n"
                                                       "  \"id\": \"0000000000000000\",\n"
                                                       "  \"version\": 1,\n"
                                                       "  \"types\": {\n"
                                                       "    \"Progress\": 2\n"
                                                       "  },\n"
                                                       "  \"fields\": {\n"
                                                       "    \"level\": 3,\n"
                                                       "    \"bestSeconds\": 41.5\n"
                                                       "  }\n"
                                                       "}\n");
    }

    TEST_CASE("text that is not UTF-8 is not written")
    {
        reflect::TypeRegistry types;
        const auto& type = registerEveryKind(types);
        const EveryKind saved{ .name = "\xff" };
        const auto text = writePlayerData(type, &saved);
        REQUIRE_FALSE(text);
        CHECK(text.error().code == ErrorCode::InvalidValue);
    }

    TEST_CASE("a field the file lacks keeps its default")
    {
        reflect::TypeRegistry types;
        const auto& type = registerProgress(types);
        Progress read;
        const auto skipped = readPlayerData(progressText(R"("Progress": 2)", R"("level": 4)"), type, &read);
        REQUIRE_MESSAGE(skipped, serialize::describe(skipped.error()));
        CHECK(read.level == 4);
        CHECK(read.bestSeconds == -1.0f);
    }

    TEST_CASE("fields the type doesn't have are skipped and reported with their lines, and the others are read")
    {
        reflect::TypeRegistry types;
        const auto& type = registerProgress(types);
        Progress read;
        const auto text = progressText(R"("Progress": 2)", "\"medals\": [1, 2],\n\"level\": 4,\n\"ghost\": { \"file\": \"a\" }");
        const auto skipped = readPlayerData(text, type, &read);
        REQUIRE_MESSAGE(skipped, serialize::describe(skipped.error()));
        CHECK(*skipped == std::vector<SkippedField>{ { .name = "medals", .line = 7 }, { .name = "ghost", .line = 9 } });
        CHECK(read.level == 4);
    }

    TEST_CASE("an older version goes through the type's migrations")
    {
        reflect::TypeRegistry types;
        const auto& type = registerProgress(types);
        Progress read;
        const auto skipped = readPlayerData(progressText(R"("Progress": 1)", R"("bestMilliseconds": 41500)"), type, &read);
        REQUIRE_MESSAGE(skipped, serialize::describe(skipped.error()));
        CHECK(skipped->empty());
        CHECK(read.bestSeconds == 41.5f);
    }

    TEST_CASE("a file under earlier names of the type and of a field is read")
    {
        reflect::TypeRegistry types;
        const auto& type = registerProgress(types);
        Progress read;
        const auto skipped = readPlayerData(progressText(R"("Record": 2)", R"("stage": 6)"), type, &read);
        REQUIRE_MESSAGE(skipped, serialize::describe(skipped.error()));
        CHECK(read.level == 6);
    }

    TEST_CASE("text that is not a player data file of the type fails with its line")
    {
        struct Case
        {
            std::string_view name;
            std::string text;
            ErrorCode code;
            std::uint32_t line;
        };
        const auto cases = std::to_array<Case>({
            { "broken JSON", "{\n  \"type\": \"PlayerData\",\n  oops\n}\n", ErrorCode::Syntax, 3 },
            { "another file type", "{\n  \"type\": \"SaveGame\",\n  \"id\": \"0000000000000000\",\n  \"version\": 1\n}\n", ErrorCode::WrongType, 2 },
            { "another type", progressText(R"("Settings": 2)", R"("level": 4)"), ErrorCode::WrongType, 5 },
            { "no type", progressText("", R"("level": 4)"), ErrorCode::InvalidData, 5 },
            { "two types", progressText(R"("Progress": 2, "Settings": 1)", R"("level": 4)"), ErrorCode::InvalidData, 5 },
            { "a newer version", progressText(R"("Progress": 3)", R"("level": 4)"), ErrorCode::UnsupportedVersion, 6 },
            { "a value of another kind", progressText(R"("Progress": 2)", "\"level\": 4,\n\"bestSeconds\": \"fast\""), ErrorCode::InvalidValue, 8 },
            { "a value that doesn't fit", progressText(R"("Progress": 2)", R"("level": 99999999999)"), ErrorCode::InvalidValue, 7 },
        });
        reflect::TypeRegistry types;
        const auto& type = registerProgress(types);
        for (const auto& c : cases)
        {
            CAPTURE(c.name);
            Progress read;
            const auto result = readPlayerData(c.text, type, &read);
            REQUIRE_FALSE(result);
            CAPTURE(serialize::describe(result.error()));
            CHECK(result.error().code == c.code);
            CHECK(result.error().line == c.line);
        }
    }
}
