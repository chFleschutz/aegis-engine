#include <doctest/doctest.h>

import std;
import aegis.asset_library;
import aegis.assets;
import aegis.math;
import aegis.reflect;
import aegis.rhi.types;
import aegis.serialize;

namespace
{
using namespace aegis;
using assets::AssetId;

// A non-null texture pointer the template stores and never dereferences (a real Texture needs a device). The pointers
// repeat every 8 calls; a test that compares them makes fewer.
auto fakeTexture() -> std::shared_ptr<assets::Texture>
{
    static std::array<char, 8> storage{};
    static std::size_t next{ 0 };
    return std::shared_ptr<assets::Texture>{ std::shared_ptr<void>{}, reinterpret_cast<assets::Texture*>(&storage[next++ % storage.size()]) };
}

// The unlit template: a colour, its map and a cutoff.
auto unlitTemplate() -> std::shared_ptr<const assets::MaterialTemplate>
{
    static const auto created = [] {
        const assets::DefaultTextures textures{ .white = fakeTexture(), .black = fakeTexture(), .normal = fakeTexture() };
        assets::MaterialTemplateDesc desc{
            .surface = "unlit",
            .parameters = {
                { .name = "color", .defaultValue = math::Float3{ 1.0f } },
                { .name = "colorMap", .defaultValue = assets::DefaultTexture::White },
                { .name = "cutoff", .defaultValue = 0.5f },
            },
        };
        const assets::SurfaceBlock block{
            .fields = {
                { .name = "color", .offset = 0, .size = 12, .type = assets::ParameterType::Vec3 },
                { .name = "colorMap", .offset = 12, .size = 8, .type = assets::ParameterType::Texture },
                { .name = "cutoff", .offset = 20, .size = 4, .type = assets::ParameterType::Float },
            },
            .size = 24,
        };
        auto materialTemplate = assets::MaterialTemplate::create(desc, block, textures);
        REQUIRE(materialTemplate);
        return std::make_shared<const assets::MaterialTemplate>(std::move(*materialTemplate));
    }();
    return created;
}

// The library's templates: the one above as the unlit template, and a PBR template without parameters.
auto templates() -> const MaterialTemplates&
{
    static const MaterialTemplates both{
        .pbr = std::make_shared<assets::MaterialTemplate>("pbr"),
        .unlit = std::const_pointer_cast<assets::MaterialTemplate>(unlitTemplate()),
    };
    return both;
}

// The parameter values of a material file of the unlit template with 'parameters' (the members' text).
auto fileOf(std::string_view parameters, AssetId templateId = assets::engine::unlitTemplate) -> serialize::MaterialFile
{
    auto file = serialize::parseMaterial(std::format(R"({{ "type": "Material", "id": "00000000000000bb", "version": 1, "template": "{:016x}", "parameters": {{ {} }} }})",
        templateId.value, parameters));
    REQUIRE(file);
    return std::move(*file);
}

auto noTextures(AssetId) -> std::shared_ptr<assets::Texture>
{
    FAIL("no texture is loaded");
    return nullptr;
}
}

TEST_SUITE("detail::materialFileTemplate")
{
    TEST_CASE("the IDs of the engine content's templates name the given ones")
    {
        const auto pbr = detail::materialFileTemplate(fileOf("", assets::engine::pbrTemplate), templates());
        REQUIRE(pbr);
        CHECK(*pbr == templates().pbr);
        const auto unlit = detail::materialFileTemplate(fileOf("", assets::engine::unlitTemplate), templates());
        REQUIRE(unlit);
        CHECK(*unlit == templates().unlit);
    }

    TEST_CASE("another ID is no template, named in the error")
    {
        const auto found = detail::materialFileTemplate(fileOf("", AssetId{ 0xcc }), templates());
        REQUIRE_FALSE(found);
        CHECK(found.error().code == AssetLibraryErrorCode::InvalidValue);
        CHECK(found.error().message.contains(std::format("{}", AssetId{ 0xcc })));
    }
}

TEST_SUITE("detail::materialFileValue")
{
    TEST_CASE("reads a value as the kind of the parameter's default")
    {
        const auto file = fileOf(R"("color": [0.25, 0.5, 0.75], "cutoff": 0.25)");
        REQUIRE(file.parameters.items.size() == 2);
        for (const auto& value : file.parameters.items)
        {
            CAPTURE(value.key);
            const auto converted = detail::materialFileValue(*unlitTemplate(), value, noTextures);
            REQUIRE(converted);
            if (value.key == "color")
            {
                const auto* color = std::get_if<math::Float3>(&*converted);
                REQUIRE(color);
                CHECK(color->x == 0.25f);
                CHECK(color->y == 0.5f);
                CHECK(color->z == 0.75f);
            }
            else
            {
                CHECK(std::get<float>(*converted) == 0.25f);
            }
        }
    }

    TEST_CASE("a texture loads by its ID")
    {
        const auto file = fileOf(R"("colorMap": "00000000000000dd")");
        const auto texture = fakeTexture();
        std::vector<AssetId> loaded;
        const auto load = [&](AssetId id) {
            loaded.push_back(id);
            return texture;
        };
        const auto converted = detail::materialFileValue(*unlitTemplate(), file.parameters.items.at(0), load);
        REQUIRE(converted);
        CHECK(std::get<std::shared_ptr<assets::Texture>>(*converted) == texture);
        CHECK(loaded == std::vector<AssetId>{ AssetId{ 0xdd } });
    }

    TEST_CASE("a parameter the template lacks is an error naming it")
    {
        const auto file = fileOf(R"("roughness": 0.5)");
        const auto converted = detail::materialFileValue(*unlitTemplate(), file.parameters.items.at(0), noTextures);
        REQUIRE_FALSE(converted);
        CHECK(converted.error().code == AssetLibraryErrorCode::InvalidValue);
        CHECK(converted.error().message.contains("no parameter 'roughness'"));
    }

    TEST_CASE("a value of another kind is an error naming the parameter")
    {
        for (const std::string_view parameters : { R"("cutoff": [1, 2, 3])", R"("colorMap": 7)" })
        {
            CAPTURE(parameters);
            const auto file = fileOf(parameters);
            const auto& value = file.parameters.items.at(0);
            const auto converted = detail::materialFileValue(*unlitTemplate(), value, noTextures);
            REQUIRE_FALSE(converted);
            CHECK(converted.error().code == AssetLibraryErrorCode::InvalidValue);
            CHECK(converted.error().message.starts_with(std::format("'{}' ", value.key)));
            CHECK(converted.error().reflect); // Why the value could not be read
        }
    }
}

TEST_SUITE("detail::prepareMaterialFile")
{
    TEST_CASE("converts every parameter and keeps a texture as the ID it names")
    {
        auto file = fileOf(R"("color": [0.25, 0.5, 0.75], "colorMap": "00000000000000dd", "cutoff": 0.25)");
        file.alphaMode = assets::AlphaMode::Mask;
        file.cullMode = rhi::CullMode::None;
        const auto prepared = detail::prepareMaterialFile(file, templates());
        REQUIRE(prepared);
        CHECK(prepared->materialTemplate == unlitTemplate());
        CHECK(prepared->alphaMode == assets::AlphaMode::Mask);
        CHECK(prepared->cullMode == rhi::CullMode::None);
        REQUIRE(prepared->parameters.size() == 3);
        for (const auto& parameter : prepared->parameters)
        {
            CAPTURE(parameter.key);
            CHECK(parameter.line != 0);
            if (parameter.key == "colorMap")
                CHECK(std::get<AssetId>(parameter.value) == AssetId{ 0xdd });
            else if (parameter.key == "cutoff")
                CHECK(std::get<float>(std::get<assets::MaterialValue>(parameter.value)) == 0.25f);
            else
                CHECK(std::holds_alternative<math::Float3>(std::get<assets::MaterialValue>(parameter.value)));
        }
    }

    TEST_CASE("textures lists each texture ID once, in the file's order")
    {
        detail::PreparedMaterialFile prepared{ .materialTemplate = unlitTemplate() };
        for (const auto value : { detail::MaterialFileParameter{ AssetId{ 0xee } }, detail::MaterialFileParameter{ assets::MaterialValue{ 1.0f } },
                 detail::MaterialFileParameter{ AssetId{ 0xdd } }, detail::MaterialFileParameter{ AssetId{ 0xee } } })
            prepared.parameters.push_back({ .key = "any", .value = value });
        CHECK(prepared.textures() == std::vector<AssetId>{ AssetId{ 0xee }, AssetId{ 0xdd } });
    }

    TEST_CASE("an unknown template is the template's error")
    {
        const auto prepared = detail::prepareMaterialFile(fileOf(R"("cutoff": 0.25)", AssetId{ 0xcc }), templates());
        REQUIRE_FALSE(prepared);
        CHECK(prepared.error().message.contains(std::format("{}", AssetId{ 0xcc })));
    }

    TEST_CASE("a bad parameter fails the file, naming its line and key")
    {
        const auto file = fileOf(R"("cutoff": 0.25, "roughness": 0.5)");
        const auto prepared = detail::prepareMaterialFile(file, templates());
        REQUIRE_FALSE(prepared);
        CHECK(prepared.error().code == AssetLibraryErrorCode::InvalidValue);
        CHECK(prepared.error().message == std::format("line {}: the template has no parameter 'roughness'", file.parameters.items.at(1).line));
    }
}
