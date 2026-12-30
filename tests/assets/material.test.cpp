#include <doctest/doctest.h>

import std;
import aegis.assets;
import aegis.math;
import aegis.rhi;

namespace math = aegis::math;

namespace
{
using aegis::assets::AlphaMode;
using aegis::assets::ErrorCode;
using aegis::assets::Material;
using aegis::assets::MaterialTemplate;
using aegis::assets::MaterialValue;
using aegis::assets::ModelMaterial;
using aegis::assets::ModelMaterialModes;
using aegis::assets::modelMaterialModes;
using aegis::assets::modelMaterialNumbers;
using aegis::assets::ModelSampler;
using aegis::assets::modelSamplerDesc;
using aegis::assets::TextureFilter;
using aegis::assets::TextureWrap;
using aegis::rhi::CullMode;
using aegis::rhi::Filter;
using aegis::rhi::Sampler;
using aegis::rhi::SamplerAddressMode;
using aegis::rhi::SamplerMipmapMode;

template<typename T>
auto readAt(const std::array<std::byte, 64>& block, std::size_t offset) -> T
{
    T value;
    std::memcpy(&value, block.data() + offset, sizeof(T));
    return value;
}
}

TEST_SUITE("assets::MaterialTemplate")
{
    TEST_CASE("packs parameters with scalar alignment, like the C++ structs shaders mirror")
    {
        MaterialTemplate pbr;
        CHECK(pbr.addParameter("metallic", 0.0f).has_value());                // 0
        CHECK(pbr.addParameter("albedo", math::Float3{ 1.0f }).has_value());  // 4: a vec3 aligns like a float
        CHECK(pbr.addParameter("roughness", 1.0f).has_value());               // 16
        CHECK(pbr.addParameter("uvScale", math::Float2{ 1.0f }).has_value()); // 20
        CHECK(pbr.addParameter("layer", std::uint32_t{ 0 }).has_value());     // 28

        CHECK(pbr.parameter("metallic")->offset == 0);
        CHECK(pbr.parameter("albedo")->offset == 4);
        CHECK(pbr.parameter("roughness")->offset == 16);
        CHECK(pbr.parameter("uvScale")->offset == 20);
        CHECK(pbr.parameter("layer")->offset == 28);
        CHECK(pbr.parameterSize() == 32);
    }

    TEST_CASE("reports unknown parameters as missing")
    {
        MaterialTemplate empty;
        CHECK(!empty.hasParameter("albedo"));
        CHECK(empty.parameter("albedo") == nullptr);
    }

    TEST_CASE("rejects a value whose type differs from the parameter's default")
    {
        MaterialTemplate pbr;
        REQUIRE(pbr.addParameter("albedo", math::Float3{ 1.0f }).has_value());
        REQUIRE(pbr.addParameter("roughness", 1.0f).has_value());

        CHECK(pbr.check("albedo", math::Float3{ 0.5f }).has_value());
        CHECK(pbr.check("roughness", 0.5f).has_value());

        // A vec4 would write 16 bytes into a 12-byte slot; an int literal selects std::int32_t and
        // would write integer bits where the shader reads a float.
        const auto vec4 = pbr.check("albedo", math::Float4{ 1.0f });
        REQUIRE(!vec4.has_value());
        CHECK(vec4.error().code == ErrorCode::InvalidArgument);
        const auto intLiteral = pbr.check("roughness", 1);
        REQUIRE(!intLiteral.has_value());
        CHECK(intLiteral.error().code == ErrorCode::InvalidArgument);
    }

    TEST_CASE("rejects a name it has no parameter for")
    {
        MaterialTemplate pbr;
        REQUIRE(pbr.addParameter("albedo", math::Float3{ 1.0f }).has_value());

        const auto typo = pbr.check("albedoo", math::Float3{ 1.0f });
        REQUIRE(!typo.has_value());
        CHECK(typo.error().code == ErrorCode::InvalidArgument);
    }

    TEST_CASE("rejects a duplicate name and keeps the first parameter's layout")
    {
        MaterialTemplate pbr;
        REQUIRE(pbr.addParameter("metallic", 0.0f).has_value());

        const auto duplicate = pbr.addParameter("metallic", math::Float4{ 1.0f });
        REQUIRE(!duplicate.has_value());
        CHECK(duplicate.error().code == ErrorCode::InvalidArgument);
        CHECK(pbr.parameterSize() == 4);
        CHECK(std::holds_alternative<float>(pbr.parameter("metallic")->defaultValue));
    }

    TEST_CASE("rejects a null default texture")
    {
        MaterialTemplate pbr;
        const auto added = pbr.addParameter("albedoMap", std::shared_ptr<aegis::assets::Texture>{});
        REQUIRE(!added.has_value());
        CHECK(added.error().code == ErrorCode::InvalidArgument);
        CHECK(!pbr.hasParameter("albedoMap"));
        CHECK(pbr.parameterSize() == 0);
    }
}

TEST_SUITE("assets::detail::scalar")
{
    using aegis::assets::detail::scalarAlignment;
    using aegis::assets::detail::scalarSize;

    TEST_CASE("values take their C++ size and align to 4 bytes")
    {
        CHECK(scalarSize(MaterialValue{ 1.0f }) == 4);
        CHECK(scalarSize(MaterialValue{ math::Float2{} }) == 8);
        CHECK(scalarSize(MaterialValue{ math::Float3{} }) == 12);
        CHECK(scalarSize(MaterialValue{ math::Float4{} }) == 16);
        CHECK(scalarAlignment(MaterialValue{ math::Float3{} }) == 4);
        CHECK(scalarAlignment(MaterialValue{ std::int32_t{ 1 } }) == 4);
    }

    TEST_CASE("a texture is two 32-bit descriptor indices")
    {
        const MaterialValue texture{ std::shared_ptr<aegis::assets::Texture>{} };
        CHECK(scalarSize(texture) == 8);
        CHECK(scalarAlignment(texture) == 4);
    }
}

TEST_SUITE("assets::detail::writeParameters")
{
    using aegis::assets::detail::writeParameters;

    TEST_CASE("writes defaults, and overrides where given")
    {
        MaterialTemplate pbr;
        CHECK(pbr.addParameter("metallic", 0.25f).has_value());
        CHECK(pbr.addParameter("albedo", math::Float3{ 1.0f, 2.0f, 3.0f }).has_value());

        std::array<std::byte, 64> block{};
        writeParameters(pbr, {}, block);
        CHECK(readAt<float>(block, 0) == 0.25f);
        CHECK(readAt<float>(block, 4) == 1.0f);
        CHECK(readAt<float>(block, 12) == 3.0f);

        const std::unordered_map<std::string, MaterialValue> overrides{ { "metallic", 0.75f } };
        writeParameters(pbr, overrides, block);
        CHECK(readAt<float>(block, 0) == 0.75f);
        CHECK(readAt<float>(block, 8) == 2.0f);
    }
}

TEST_SUITE("assets::Material")
{
    auto makeTemplate() -> std::shared_ptr<const MaterialTemplate>
    {
        auto materialTemplate = std::make_shared<MaterialTemplate>();
        REQUIRE(materialTemplate->addParameter("metallic", 0.25f).has_value());
        REQUIRE(materialTemplate->addParameter("albedo", math::Float3{ 1.0f }).has_value());
        return materialTemplate;
    }

    TEST_CASE("every setter moves the change count on")
    {
        const auto material = Material::create(makeTemplate());
        auto count = material->changeCount();

        REQUIRE(material->setParameter("metallic", 0.5f).has_value());
        CHECK(material->changeCount() > count);
        count = material->changeCount();

        REQUIRE(material->setOverrides({ { "albedo", math::Float3{ 0.5f } } }).has_value());
        CHECK(material->changeCount() > count);
        count = material->changeCount();

        material->setAlphaMode(AlphaMode::Blend);
        CHECK(material->changeCount() > count);
        count = material->changeCount();

        material->setCullMode(CullMode::None);
        CHECK(material->changeCount() > count);
    }

    TEST_CASE("a rejected value leaves the material and its change count unchanged")
    {
        const auto material = Material::create(makeTemplate());
        const auto count = material->changeCount();

        CHECK(!material->setParameter("metallic", 1).has_value());
        CHECK(!material->setParameter("missing", 1.0f).has_value());
        CHECK(!material->setOverrides({ { "albedo", 1.0f } }).has_value());

        CHECK(material->changeCount() == count);
        CHECK(material->overrides().empty());
    }

    TEST_CASE("a copy has the template, overrides and variant and changes on its own")
    {
        const auto material = Material::create(makeTemplate());
        REQUIRE(material->setParameter("metallic", 0.5f).has_value());
        material->setAlphaMode(AlphaMode::Mask);
        material->setCullMode(CullMode::Front);

        const auto copy = material->copy();
        REQUIRE(copy != material);
        CHECK(copy->variant() == material->variant());
        CHECK(*copy->parameter<float>("metallic") == 0.5f);

        REQUIRE(copy->setParameter("metallic", 1.0f).has_value());
        CHECK(*material->parameter<float>("metallic") == 0.5f);
    }
}

TEST_SUITE("assets::writeParameterBlock")
{
    TEST_CASE("writes the material's overrides over its template's defaults")
    {
        auto materialTemplate = std::make_shared<MaterialTemplate>();
        REQUIRE(materialTemplate->addParameter("metallic", 0.25f).has_value());
        REQUIRE(materialTemplate->addParameter("albedo", math::Float3{ 1.0f, 2.0f, 3.0f }).has_value());
        const auto material = Material::create(materialTemplate);
        REQUIRE(material->setParameter("albedo", math::Float3{ 4.0f, 5.0f, 6.0f }).has_value());

        std::array<std::byte, 64> block{};
        aegis::assets::writeParameterBlock(*material, block);
        CHECK(readAt<float>(block, 0) == 0.25f);
        CHECK(readAt<float>(block, 4) == 4.0f);
        CHECK(readAt<float>(block, 12) == 6.0f);
    }
}

TEST_SUITE("assets::modelMaterialModes")
{
    TEST_CASE("an opaque single-sided material is opaque and back-face culled")
    {
        CHECK(modelMaterialModes(ModelMaterial{}) == ModelMaterialModes{ .alphaMode = AlphaMode::Opaque, .cullMode = CullMode::Back });
    }

    TEST_CASE("a masked double-sided material is masked and culls nothing")
    {
        const ModelMaterial material{ .alphaMode = AlphaMode::Mask, .doubleSided = true };
        CHECK(modelMaterialModes(material) == ModelMaterialModes{ .alphaMode = AlphaMode::Mask, .cullMode = CullMode::None });
    }

    TEST_CASE("a blended material blends")
    {
        const ModelMaterial material{ .alphaMode = AlphaMode::Blend };
        CHECK(modelMaterialModes(material) == ModelMaterialModes{ .alphaMode = AlphaMode::Blend, .cullMode = CullMode::Back });
    }
}

TEST_SUITE("assets::modelMaterialNumbers")
{
    TEST_CASE("a model material's numbers are values of the PBR parameters they belong to")
    {
        namespace pbr = aegis::assets::pbr;
        const ModelMaterial material{
            .baseColor = { 0.1f, 0.2f, 0.3f, 0.4f },
            .metallic = 0.6f,
            .roughness = 0.7f,
            .emissive = { 1.0f, 0.5f, 0.25f },
            .emissiveStrength = 5.0f,
            .alphaCutoff = 0.8f,
        };
        const auto numbers = modelMaterialNumbers(material);
        CHECK(numbers.size() == 7);
        CHECK(std::get<math::Float3>(numbers.at(pbr::albedo)) == math::Float3{ 0.1f, 0.2f, 0.3f });
        CHECK(std::get<float>(numbers.at(pbr::alpha)) == 0.4f);
        CHECK(std::get<float>(numbers.at(pbr::alphaCutoff)) == 0.8f);
        CHECK(std::get<float>(numbers.at(pbr::metallic)) == 0.6f);
        CHECK(std::get<float>(numbers.at(pbr::roughness)) == 0.7f);
        CHECK(std::get<math::Float3>(numbers.at(pbr::emissive)) == math::Float3{ 1.0f, 0.5f, 0.25f });
        CHECK(std::get<float>(numbers.at(pbr::emissiveStrength)) == 5.0f);
    }
}

TEST_SUITE("assets::modelSamplerDesc")
{
    TEST_CASE("the default sampler is the default rhi sampler")
    {
        const auto desc = modelSamplerDesc(ModelSampler{});
        const Sampler::Desc defaults{};
        CHECK(desc.addressMode == defaults.addressMode);
        CHECK(desc.magFilter == defaults.magFilter);
        CHECK(desc.minFilter == defaults.minFilter);
        CHECK(desc.mipmapMode == defaults.mipmapMode);
        CHECK(desc.maxAnisotropy == defaults.maxAnisotropy);
        CHECK(desc.maxLod == defaults.maxLod);
    }

    TEST_CASE("clamps to the edge and filters as the sampler names")
    {
        // MetalRoughSpheres.gltf's sampler.
        const auto desc = modelSamplerDesc({ .wrapU = TextureWrap::ClampToEdge, .wrapV = TextureWrap::ClampToEdge, .magFilter = TextureFilter::Linear, .minFilter = TextureFilter::Nearest, .mipmapFilter = TextureFilter::Linear });
        CHECK(desc.addressMode == SamplerAddressMode::ClampToEdge);
        CHECK(desc.magFilter == Filter::Linear);
        CHECK(desc.minFilter == Filter::Nearest);
        CHECK(desc.mipmapMode == SamplerMipmapMode::Linear);
        CHECK(desc.maxLod == Sampler::LodClampNone);
    }

    TEST_CASE("a nearest filter turns anisotropy off and linear filters keep it")
    {
        CHECK(modelSamplerDesc({ .magFilter = TextureFilter::Nearest }).maxAnisotropy <= 1.0f);
        CHECK(modelSamplerDesc({ .minFilter = TextureFilter::Nearest }).maxAnisotropy <= 1.0f);
        CHECK(modelSamplerDesc({ .mipmapFilter = TextureFilter::Nearest }).maxAnisotropy == Sampler::Desc{}.maxAnisotropy);
    }

    TEST_CASE("no mipmap filter reads the base level only")
    {
        const auto desc = modelSamplerDesc({ .mipmapFilter = std::nullopt });
        CHECK(desc.maxLod == 0.0f);
        CHECK(modelSamplerDesc({ .mipmapFilter = TextureFilter::Nearest }).mipmapMode == SamplerMipmapMode::Nearest);
    }

    TEST_CASE("wraps every axis like U")
    {
        CHECK(modelSamplerDesc({ .wrapU = TextureWrap::MirroredRepeat, .wrapV = TextureWrap::ClampToEdge }).addressMode == SamplerAddressMode::MirroredRepeat);
        CHECK(modelSamplerDesc({ .wrapU = TextureWrap::Repeat, .wrapV = TextureWrap::ClampToEdge }).addressMode == SamplerAddressMode::Repeat);
    }
}
