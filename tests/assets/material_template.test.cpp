#include <doctest/doctest.h>

import std;
import aegis.assets;
import aegis.math;
import aegis.serialize;

namespace math = aegis::math;

namespace
{
using namespace aegis::assets;

// A non-null texture pointer for layouts: the template stores it and never dereferences it, and a real
// Texture needs a Device. Each call gives a distinct pointer, so tests can tell the default textures apart.
auto fakeTexture() -> std::shared_ptr<Texture>
{
    static std::array<char, 8> storage{};
    static std::size_t next{ 0 };
    return std::shared_ptr<Texture>{ std::shared_ptr<void>{}, reinterpret_cast<Texture*>(&storage[next++ % storage.size()]) };
}

auto textures() -> const DefaultTextures&
{
    static const DefaultTextures defaults{ .white = fakeTexture(), .black = fakeTexture(), .normal = fakeTexture() };
    return defaults;
}

auto readFile(const std::filesystem::path& path) -> std::string
{
    std::ifstream file{ path, std::ios::binary };
    REQUIRE_MESSAGE(file.good(), path.string());
    return { std::istreambuf_iterator<char>{ file }, {} };
}

// The unlit template: a colour and its map.
auto unlitDesc() -> MaterialTemplateDesc
{
    return {
        .surface = "unlit",
        .parameters = {
            { .name = "color", .defaultValue = math::Float3{ 1.0f } },
            { .name = "colorMap", .defaultValue = DefaultTexture::White },
        },
    };
}

// The unlit surface shader's block, as its reflection gives it.
auto unlitBlock() -> SurfaceBlock
{
    return {
        .fields = {
            { .name = "color", .offset = 0, .size = 12, .type = ParameterType::Vec3 },
            { .name = "colorMap", .offset = 12, .size = 8, .type = ParameterType::Texture },
        },
        .size = 20,
    };
}

auto blockError(const SurfaceBlock& block) -> std::string
{
    auto created = MaterialTemplate::create(unlitDesc(), block, textures());
    REQUIRE(!created.has_value());
    CHECK(created.error().code == ErrorCode::InvalidData);
    return created.error().message;
}
}

TEST_SUITE("assets::parameterType")
{
    TEST_CASE("a template file's default has the type its parameter's value has")
    {
        CHECK(parameterType(ParameterDefault{ 1 }) == ParameterType::Int);
        CHECK(parameterType(ParameterDefault{ 1u }) == ParameterType::UInt);
        CHECK(parameterType(ParameterDefault{ 1.0f }) == ParameterType::Float);
        CHECK(parameterType(ParameterDefault{ math::Float2{} }) == ParameterType::Vec2);
        CHECK(parameterType(ParameterDefault{ math::Float3{} }) == ParameterType::Vec3);
        CHECK(parameterType(ParameterDefault{ math::Float4{} }) == ParameterType::Vec4);
        CHECK(parameterType(ParameterDefault{ DefaultTexture::White }) == ParameterType::Texture);
        CHECK(parameterType(MaterialValue{ std::shared_ptr<Texture>{} }) == ParameterType::Texture);
    }
}

TEST_SUITE("assets::MaterialTemplate::create")
{
    TEST_CASE("lays the parameters out in the file's order and names its surface shader")
    {
        auto created = MaterialTemplate::create(unlitDesc(), unlitBlock(), textures());
        REQUIRE(created.has_value());
        CHECK(created->surface() == "unlit");
        CHECK(created->parameter("color")->offset == 0);
        CHECK(created->parameter("colorMap")->offset == 12);
        CHECK(created->parameterSize() == 20);
    }

    TEST_CASE("keeps each parameter's range")
    {
        auto desc = unlitDesc();
        desc.parameters[0].min = 0.0;
        desc.parameters[0].max = 1.0;
        auto created = MaterialTemplate::create(desc, unlitBlock(), textures());
        REQUIRE(created.has_value());
        CHECK(created->parameter("color")->min == 0.0);
        CHECK(created->parameter("color")->max == 1.0);
        CHECK_FALSE(created->parameter("colorMap")->min.has_value());
        CHECK_FALSE(created->parameter("colorMap")->max.has_value());
    }

    TEST_CASE("resolves texture defaults to the default textures they name")
    {
        MaterialTemplateDesc desc{
            .surface = "maps",
            .parameters = {
                { .name = "a", .defaultValue = DefaultTexture::White },
                { .name = "b", .defaultValue = DefaultTexture::Black },
                { .name = "c", .defaultValue = DefaultTexture::Normal },
            },
        };
        const SurfaceBlock block{
            .fields = {
                { .name = "a", .offset = 0, .size = 8, .type = ParameterType::Texture },
                { .name = "b", .offset = 8, .size = 8, .type = ParameterType::Texture },
                { .name = "c", .offset = 16, .size = 8, .type = ParameterType::Texture },
            },
            .size = 24,
        };
        auto created = MaterialTemplate::create(desc, block, textures());
        REQUIRE(created.has_value());
        const auto texture = [&](const char* name) { return std::get<std::shared_ptr<Texture>>(created->parameter(name)->defaultValue); };
        CHECK(texture("a") == textures().white);
        CHECK(texture("b") == textures().black);
        CHECK(texture("c") == textures().normal);
    }

    TEST_CASE("rejects a parameter listed twice")
    {
        auto desc = unlitDesc();
        desc.parameters.push_back({ .name = "color", .defaultValue = 1.0f });
        auto created = MaterialTemplate::create(desc, unlitBlock(), textures());
        REQUIRE(!created.has_value());
        CHECK(created.error().code == ErrorCode::InvalidData);
        CHECK(created.error().message.contains("'color'"));
    }

    TEST_CASE("rejects a texture default with no texture behind it")
    {
        auto created = MaterialTemplate::create(unlitDesc(), unlitBlock(), DefaultTextures{});
        REQUIRE(!created.has_value());
        CHECK(created.error().message.contains("'colorMap'"));
    }
}

TEST_SUITE("assets::MaterialTemplate::checkBlock")
{
    TEST_CASE("names a parameter the shader has another field for")
    {
        auto block = unlitBlock();
        block.fields[0].name = "tint";
        CHECK(blockError(block) == "parameter 'color' (offset 0) is where surface shader 'unlit' has 'tint'");
    }

    TEST_CASE("names a parameter the shader reads at another offset")
    {
        auto block = unlitBlock();
        block.fields[1].offset = 16;
        block.size = 24;
        CHECK(blockError(block) == "parameter 'colorMap' is at offset 12, surface shader 'unlit' reads it at 16");
    }

    TEST_CASE("names a parameter the shader reads as another type")
    {
        auto block = unlitBlock();
        block.fields[0].type = ParameterType::Float;
        CHECK(blockError(block) == "parameter 'color' is a vec3, surface shader 'unlit' reads a float");

        block.fields[0].type = std::nullopt;
        CHECK(blockError(block) == "parameter 'color' is a vec3, surface shader 'unlit' reads a type no parameter has");
    }

    TEST_CASE("names a parameter the shader reads with another size")
    {
        auto block = unlitBlock();
        block.fields[1].size = 16;
        CHECK(blockError(block) == "parameter 'colorMap' takes 8 bytes, surface shader 'unlit' reads 16");
    }

    TEST_CASE("names a parameter missing from the shader's block")
    {
        auto block = unlitBlock();
        block.fields.pop_back();
        block.size = 12;
        CHECK(blockError(block) == "parameter 'colorMap' is not in the parameter block of surface shader 'unlit'");
    }

    TEST_CASE("names a field the template has no parameter for")
    {
        auto block = unlitBlock();
        block.fields.push_back({ .name = "strength", .offset = 20, .size = 4, .type = ParameterType::Float });
        block.size = 24;
        CHECK(blockError(block) == "surface shader 'unlit' reads 'strength' (offset 20), which the template has no parameter for");
    }

    TEST_CASE("rejects a block of another size")
    {
        auto block = unlitBlock();
        block.size = 32;
        CHECK(blockError(block) == "the parameters take 20 bytes, the parameter block of surface shader 'unlit' 32");
    }
}

// The engine content's template files (serialize::parseTemplate) against what aegis.assets makes of them.
TEST_SUITE("engine material templates")
{
    using aegis::serialize::parseSurfaceLayout;
    using aegis::serialize::parseTemplate;

#ifdef AEGIS_TEST_SHADER_DIR // The shaders are built (COMPILE_SHADERS)
    // The engine content's templates against the layouts the build reflects from their surface shaders: what
    // DefaultAssets::create checks at startup, here without a Device.
    TEST_CASE("each matches its surface shader's parameter block")
    {
        for (const auto* name : { "pbr", "unlit" })
        {
            CAPTURE(name);
            auto file = parseTemplate(readFile(std::filesystem::path{ AEGIS_TEST_CONTENT_DIR } / std::format("{}.template", name)));
            REQUIRE(file.has_value());
            CHECK(file->desc.surface == name);
            auto block = parseSurfaceLayout(readFile(std::filesystem::path{ AEGIS_TEST_SHADER_DIR } / "surfaces" / std::format("{}.layout.json", name)));
            REQUIRE(block.has_value());

            auto materialTemplate = MaterialTemplate::create(file->desc, *block, textures());
            CHECK_MESSAGE(materialTemplate.has_value(), (materialTemplate ? std::string{} : describe(materialTemplate.error())));
        }
    }

#endif

    TEST_CASE("the PBR template has the parameters the pbr names list")
    {
        auto file = parseTemplate(readFile(std::filesystem::path{ AEGIS_TEST_CONTENT_DIR } / "pbr.template"));
        REQUIRE(file.has_value());
        const auto names = file->desc.parameters | std::views::transform(&TemplateParameter::name) | std::ranges::to<std::vector>();
        CHECK(names == std::vector<std::string>{ std::from_range, pbr::parameterNames });
    }

    TEST_CASE("the strength of a surface's own light follows its color and is 1 by default")
    {
        const auto check = [](const char* file, std::string_view color, std::string_view strength) {
            CAPTURE(file);
            const auto parsed = parseTemplate(readFile(std::filesystem::path{ AEGIS_TEST_CONTENT_DIR } / file));
            REQUIRE(parsed.has_value());
            const auto& parameters = parsed->desc.parameters;
            const auto found = std::ranges::find(parameters, strength, &TemplateParameter::name);
            REQUIRE(found != parameters.end());
            REQUIRE(found != parameters.begin());
            CHECK(std::prev(found)->name == color);
            const auto* value = std::get_if<float>(&found->defaultValue);
            REQUIRE(value != nullptr);
            CHECK(*value == 1.0f);
        };
        check("pbr.template", pbr::emissive, pbr::emissiveStrength);
        check("unlit.template", "color", "intensity");
    }

    TEST_CASE("the PBR template limits its unit-range numbers to 0 and 1")
    {
        auto file = parseTemplate(readFile(std::filesystem::path{ AEGIS_TEST_CONTENT_DIR } / "pbr.template"));
        REQUIRE(file.has_value());
        constexpr std::array unitRange{ pbr::metallic, pbr::roughness, pbr::ambientOcclusion, pbr::alpha, pbr::alphaCutoff };
        for (const auto& parameter : file->desc.parameters)
        {
            CAPTURE(parameter.name);
            const bool limited = std::ranges::contains(unitRange, std::string_view{ parameter.name });
            CHECK(parameter.min == (limited ? std::optional{ 0.0 } : std::nullopt));
            CHECK(parameter.max == (limited ? std::optional{ 1.0 } : std::nullopt));
        }
    }
}
