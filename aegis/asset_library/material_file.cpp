module aegis.asset_library;

import std;
import aegis.assets.data;
import aegis.core;
import aegis.reflect;
import aegis.serialize;

namespace aegis::detail
{
auto materialFileTemplate(const serialize::MaterialFile& file, std::shared_ptr<const assets::MaterialTemplate> pbrTemplate)
    -> std::expected<std::shared_ptr<const assets::MaterialTemplate>, std::string>
{
    if (assets::AssetId{ file.templateId } != assets::engine::pbrTemplate)
        return std::unexpected{ std::format("{} is not a material template", assets::AssetId{ file.templateId }) };
    return pbrTemplate;
}

auto materialFileParameter(const assets::MaterialTemplate& materialTemplate, const reflect::Node& value)
    -> std::expected<MaterialFileParameter, std::string>
{
    const auto* parameter = materialTemplate.parameter(value.key);
    if (!parameter)
        return std::unexpected{ std::format("the template has no parameter '{}'", value.key) };

    return std::visit(
        [&](const auto& defaultValue) -> std::expected<MaterialFileParameter, std::string> {
            using T = std::decay_t<decltype(defaultValue)>;
            if constexpr (std::same_as<T, std::shared_ptr<assets::Texture>>)
            {
                auto textureId = reflect::fromNode(reflect::FieldKind::AssetRef, value);
                if (!textureId)
                    return std::unexpected{ std::format("'{}': {}", value.key, reflect::describe(textureId.error())) };
                return assets::AssetId{ std::get<std::uint64_t>(*textureId) };
            }
            else
            {
                using Conversion = reflect::FieldConversion<T>;
                auto read = reflect::fromNode(Conversion::kind, value).and_then(Conversion::fromValue);
                if (!read)
                    return std::unexpected{ std::format("'{}': {}", value.key, reflect::describe(read.error())) };
                return assets::MaterialValue{ *read };
            }
        },
        parameter->defaultValue);
}

auto materialFileValue(const assets::MaterialTemplate& materialTemplate, const reflect::Node& value, const MaterialTextureLoader& loadTexture)
    -> std::expected<assets::MaterialValue, std::string>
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

auto prepareMaterialFile(const serialize::MaterialFile& file, std::shared_ptr<const assets::MaterialTemplate> pbrTemplate)
    -> std::expected<PreparedMaterialFile, std::string>
{
    auto materialTemplate = materialFileTemplate(file, std::move(pbrTemplate));
    if (!materialTemplate)
        return std::unexpected{ std::move(materialTemplate.error()) };

    PreparedMaterialFile prepared{ .materialTemplate = std::move(*materialTemplate), .parameters = {}, .alphaMode = file.alphaMode, .cullMode = file.cullMode };
    for (const auto& value : file.parameters.items)
    {
        auto converted = materialFileParameter(*prepared.materialTemplate, value);
        if (!converted)
            return std::unexpected{ std::format("line {}: {}", value.line, converted.error()) };
        prepared.parameters.push_back({ .key = value.key, .value = std::move(*converted), .line = value.line });
    }
    return prepared;
}
}
