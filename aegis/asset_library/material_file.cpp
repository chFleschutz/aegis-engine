module aegis.asset_library;

import std;
import aegis.assets.data;
import aegis.core;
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
auto materialFileTemplate(const serialize::MaterialFile& file, const MaterialTemplates& templates)
    -> std::expected<std::shared_ptr<const assets::MaterialTemplate>, AssetLibraryError>
{
    auto materialTemplate = templates.find(assets::AssetId{ file.templateId });
    if (!materialTemplate)
        return makeError(AssetLibraryErrorCode::InvalidValue, std::format("{} is not a material template", assets::AssetId{ file.templateId }));
    return materialTemplate;
}

auto materialFileParameter(const assets::MaterialTemplate& materialTemplate, const reflect::Node& value)
    -> std::expected<MaterialFileParameter, AssetLibraryError>
{
    const auto* parameter = materialTemplate.parameter(value.key);
    if (!parameter)
        return makeError(AssetLibraryErrorCode::InvalidValue, std::format("the template has no parameter '{}'", value.key));

    return std::visit(
        [&](const auto& defaultValue) -> std::expected<MaterialFileParameter, AssetLibraryError> {
            using T = std::decay_t<decltype(defaultValue)>;
            if constexpr (std::same_as<T, std::shared_ptr<assets::Texture>>)
            {
                auto textureId = reflect::fromNode(reflect::FieldKind::AssetRef, value);
                if (!textureId)
                    return makeError(AssetLibraryErrorCode::InvalidValue, textureId.error(), std::format("'{}' names no texture", value.key));
                return assets::AssetId{ std::get<std::uint64_t>(*textureId) };
            }
            else
            {
                using Conversion = reflect::FieldConversion<T>;
                auto read = reflect::fromNode(Conversion::kind, value).and_then(Conversion::fromValue);
                if (!read)
                    return makeError(AssetLibraryErrorCode::InvalidValue, read.error(), std::format("'{}' is not a value of the parameter's kind", value.key));
                return assets::MaterialValue{ *read };
            }
        },
        parameter->defaultValue);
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
