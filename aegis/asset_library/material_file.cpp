module aegis.asset_library;

import std;
import aegis.assets.data;
import aegis.core;
import aegis.math;
import aegis.reflect;
import aegis.serialize;

namespace aegis
{
auto MaterialTemplates::find(assets::AssetId id) const -> std::shared_ptr<const assets::MaterialTemplate>
{
    if (id == assets::engine::pbrTemplate)
        return pbr;
    if (id == assets::engine::unlitTemplate)
        return unlit;
    return nullptr;
}
}

namespace aegis::detail
{
namespace
{
// The value of a parameter that is a T, not a texture.
template<typename T>
auto readValue(const reflect::Node& value) -> std::expected<MaterialFileParameter, AssetLibraryError>
{
    using Conversion = reflect::FieldConversion<T>;
    auto read = reflect::fromNode(Conversion::kind, value).and_then(Conversion::fromValue);
    if (!read)
        return makeError(AssetLibraryErrorCode::InvalidValue, read.error(), std::format("'{}' is not a value of the parameter's kind", value.key));
    return assets::MaterialValue{ *read };
}
}

auto materialFileTemplate(const serialize::MaterialFile& file, const MaterialTemplates& templates)
    -> std::expected<std::shared_ptr<const assets::MaterialTemplate>, AssetLibraryError>
{
    auto materialTemplate = templates.find(assets::AssetId{ file.templateId });
    if (!materialTemplate)
        return makeError(AssetLibraryErrorCode::InvalidValue, std::format("{} is not a material template", assets::AssetId{ file.templateId }));
    return materialTemplate;
}

auto materialFileParameter(std::optional<assets::ParameterType> type, const reflect::Node& value)
    -> std::expected<MaterialFileParameter, AssetLibraryError>
{
    if (!type)
        return makeError(AssetLibraryErrorCode::InvalidValue, std::format("the template has no parameter '{}'", value.key));

    switch (*type)
    {
    case assets::ParameterType::Int: return readValue<std::int32_t>(value);
    case assets::ParameterType::UInt: return readValue<std::uint32_t>(value);
    case assets::ParameterType::Float: return readValue<float>(value);
    case assets::ParameterType::Vec2: return readValue<math::Float2>(value);
    case assets::ParameterType::Vec3: return readValue<math::Float3>(value);
    case assets::ParameterType::Vec4: return readValue<math::Float4>(value);
    case assets::ParameterType::Texture: break; // Read below
    }
    auto textureId = reflect::fromNode(reflect::FieldKind::AssetRef, value);
    if (!textureId)
        return makeError(AssetLibraryErrorCode::InvalidValue, textureId.error(), std::format("'{}' names no texture", value.key));
    return assets::AssetId{ std::get<std::uint64_t>(*textureId) };
}

auto materialFileParameter(const assets::MaterialTemplate& materialTemplate, const reflect::Node& value)
    -> std::expected<MaterialFileParameter, AssetLibraryError>
{
    const auto* parameter = materialTemplate.parameter(value.key);
    return materialFileParameter(parameter ? std::optional{ assets::parameterType(parameter->defaultValue) } : std::nullopt, value);
}

auto materialFileValue(const assets::MaterialTemplate& materialTemplate, const reflect::Node& value, const MaterialTextureLoader& loadTexture)
    -> std::expected<assets::MaterialValue, AssetLibraryError>
{
    return materialFileParameter(materialTemplate, value).transform([&](MaterialFileParameter parameter) {
        return core::match(
            std::move(parameter),
            [](assets::MaterialValue converted) { return converted; },
            [&](assets::AssetId texture) { return assets::MaterialValue{ loadTexture(texture) }; });
    });
}

auto PreparedMaterialFile::textures() const -> std::vector<assets::AssetId>
{
    std::vector<assets::AssetId> ids;
    for (const auto& parameter : parameters)
    {
        if (const auto* id = std::get_if<assets::AssetId>(&parameter.value); id && !std::ranges::contains(ids, *id))
            ids.push_back(*id);
    }
    return ids;
}

auto prepareMaterialFile(const serialize::MaterialFile& file, const MaterialTemplates& templates)
    -> std::expected<PreparedMaterialFile, AssetLibraryError>
{
    auto materialTemplate = materialFileTemplate(file, templates);
    if (!materialTemplate)
        return std::unexpected{ std::move(materialTemplate.error()) };

    PreparedMaterialFile prepared{ .materialTemplate = std::move(*materialTemplate), .parameters = {}, .alphaMode = file.alphaMode, .cullMode = file.cullMode };
    for (const auto& value : file.parameters.items)
    {
        auto converted = materialFileParameter(*prepared.materialTemplate, value);
        if (!converted)
        {
            // The file's line as context: the code and the cause stay the parameter's
            converted.error().message = std::format("line {}: {}", value.line, converted.error().message);
            return std::unexpected{ std::move(converted.error()) };
        }
        prepared.parameters.push_back({ .key = value.key, .value = std::move(*converted), .line = value.line });
    }
    return prepared;
}
}
