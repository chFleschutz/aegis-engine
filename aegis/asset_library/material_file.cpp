module aegis.asset_library;

import std;
import aegis.assets;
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

auto materialFileValue(const assets::MaterialTemplate& materialTemplate, const reflect::Node& value, const MaterialTextureLoader& loadTexture)
    -> std::expected<assets::MaterialValue, std::string>
{
    const auto* parameter = materialTemplate.parameter(value.key);
    if (!parameter)
        return std::unexpected{ std::format("the template has no parameter '{}'", value.key) };

    return std::visit(
        [&](const auto& defaultValue) -> std::expected<assets::MaterialValue, std::string> {
            using T = std::decay_t<decltype(defaultValue)>;
            if constexpr (std::same_as<T, std::shared_ptr<assets::Texture>>)
            {
                auto textureId = reflect::fromNode(reflect::FieldKind::AssetRef, value);
                if (!textureId)
                    return std::unexpected{ std::format("'{}': {}", value.key, reflect::describe(textureId.error())) };
                return loadTexture(assets::AssetId{ std::get<std::uint64_t>(*textureId) });
            }
            else
            {
                using Conversion = reflect::FieldConversion<T>;
                auto read = reflect::fromNode(Conversion::kind, value).and_then(Conversion::fromValue);
                if (!read)
                    return std::unexpected{ std::format("'{}': {}", value.key, reflect::describe(read.error())) };
                return *read;
            }
        },
        parameter->defaultValue);
}
}
