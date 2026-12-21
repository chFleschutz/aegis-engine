module;
#include <cassert>

module aegis.assets.data;
import std;
import aegis.core;
import aegis.math;
import aegis.rhi.types;

namespace aegis::assets
{
namespace
{
auto typeName(const MaterialValue& value) -> std::string_view
{
    return parameterTypeName(parameterType(value));
}

// The parameter's value for 'defaultValue' from a template file: a DefaultTexture becomes its texture.
auto resolve(const ParameterDefault& defaultValue, const DefaultTextures& textures) -> MaterialValue
{
    return std::visit(
        [&]<typename T>(const T& value) -> MaterialValue {
            if constexpr (std::is_same_v<T, DefaultTexture>)
            {
                switch (value)
                {
                case DefaultTexture::White: return textures.white;
                case DefaultTexture::Black: return textures.black;
                case DefaultTexture::Normal: return textures.normal;
                }
                return std::shared_ptr<Texture>{};
            }
            else
            {
                return value;
            }
        },
        defaultValue);
}

auto isNullTexture(const MaterialValue& value) -> bool
{
    const auto* texture = std::get_if<std::shared_ptr<Texture>>(&value);
    return texture && !*texture;
}
}

auto parameterType(const MaterialValue& value) -> ParameterType
{
    static_assert(std::variant_size_v<MaterialValue> == static_cast<std::size_t>(ParameterType::Texture) + 1);
    return static_cast<ParameterType>(value.index());
}

namespace detail
{
auto scalarAlignment(const MaterialValue& /*value*/) -> std::size_t
{
    // Scalar layout aligns a vector like its components: every parameter type here has 4-byte ones.
    return 4;
}

auto scalarSize(const MaterialValue& value) -> std::size_t
{
    return std::visit(
        []<typename T>(const T&) -> std::size_t {
            if constexpr (std::is_same_v<T, std::shared_ptr<Texture>>)
                return sizeof(rhi::TextureDescriptor);
            else
                return sizeof(T);
        },
        value);
}
}

auto MaterialTemplate::create(const MaterialTemplateDesc& desc, const SurfaceBlock& block, const DefaultTextures& textures)
    -> std::expected<MaterialTemplate, Error>
{
    MaterialTemplate materialTemplate{ desc.surface };
    for (const auto& parameter : desc.parameters)
    {
        if (auto added = materialTemplate.addParameter(parameter.name, resolve(parameter.defaultValue, textures), parameter.min, parameter.max); !added)
            return makeError(ErrorCode::InvalidData, added.error().message);
    }
    if (auto checked = materialTemplate.checkBlock(block); !checked)
        return std::unexpected{ checked.error() };
    return materialTemplate;
}

auto MaterialTemplate::addParameter(const std::string& name, MaterialValue defaultValue, std::optional<double> min, std::optional<double> max)
    -> std::expected<void, Error>
{
    if (m_parameters.contains(name))
        return makeError(ErrorCode::InvalidArgument, std::format("Material parameter '{}' already exists", name));
    if (isNullTexture(defaultValue))
        return makeError(ErrorCode::InvalidArgument, std::format("Material parameter '{}' needs a default texture", name));

    const auto offset = core::alignTo(m_parameterSize, detail::scalarAlignment(defaultValue));
    const auto size = detail::scalarSize(defaultValue);
    m_parameterSize = offset + size;
    m_parameters.emplace(name, MaterialParameter{ .offset = offset, .size = size, .defaultValue = std::move(defaultValue), .min = min, .max = max });
    return {};
}

auto MaterialTemplate::parameter(const std::string& name) const -> const MaterialParameter*
{
    const auto found = m_parameters.find(name);
    return found != m_parameters.end() ? &found->second : nullptr;
}

auto MaterialTemplate::check(const std::string& name, const MaterialValue& value) const -> std::expected<void, Error>
{
    const auto* parameter = this->parameter(name);
    if (!parameter)
        return makeError(ErrorCode::InvalidArgument, std::format("Material has no parameter '{}'", name));
    if (parameter->defaultValue.index() != value.index())
    {
        return makeError(ErrorCode::InvalidArgument, std::format("Material parameter '{}' is a {}, not a {}", name,
                                                         typeName(parameter->defaultValue), typeName(value)));
    }
    if (isNullTexture(value))
        return makeError(ErrorCode::InvalidArgument, std::format("Material parameter '{}' needs a texture, not null", name));
    return {};
}

auto MaterialTemplate::checkBlock(const SurfaceBlock& block) const -> std::expected<void, Error>
{
    std::vector<std::pair<const std::string*, const MaterialParameter*>> ordered;
    ordered.reserve(m_parameters.size());
    for (const auto& [name, parameter] : m_parameters)
        ordered.emplace_back(&name, &parameter);
    std::ranges::sort(ordered, {}, [](const auto& entry) { return entry.second->offset; });

    for (std::size_t i = 0; i < ordered.size(); ++i)
    {
        const auto& name = *ordered[i].first;
        const auto& parameter = *ordered[i].second;
        const auto type = parameterType(parameter.defaultValue);
        if (i >= block.fields.size())
            return makeError(ErrorCode::InvalidData, std::format("parameter '{}' is not in the parameter block of surface shader '{}'", name, m_surface));

        const auto& field = block.fields[i];
        if (field.name != name)
        {
            return makeError(ErrorCode::InvalidData, std::format("parameter '{}' (offset {}) is where surface shader '{}' has '{}'",
                                                         name, parameter.offset, m_surface, field.name));
        }
        if (field.offset != parameter.offset)
        {
            return makeError(ErrorCode::InvalidData, std::format("parameter '{}' is at offset {}, surface shader '{}' reads it at {}",
                                                         name, parameter.offset, m_surface, field.offset));
        }
        if (field.type != type)
        {
            const auto shaderType = field.type ? std::format("a {}", parameterTypeName(*field.type)) : std::string{ "a type no parameter has" };
            return makeError(ErrorCode::InvalidData, std::format("parameter '{}' is a {}, surface shader '{}' reads {}",
                                                         name, parameterTypeName(type), m_surface, shaderType));
        }
        if (field.size != parameter.size)
        {
            return makeError(ErrorCode::InvalidData, std::format("parameter '{}' takes {} bytes, surface shader '{}' reads {}",
                                                         name, parameter.size, m_surface, field.size));
        }
    }
    if (block.fields.size() > ordered.size())
    {
        const auto& field = block.fields[ordered.size()];
        return makeError(ErrorCode::InvalidData, std::format("surface shader '{}' reads '{}' (offset {}), which the template has no parameter for",
                                                     m_surface, field.name, field.offset));
    }
    if (block.size != m_parameterSize)
    {
        return makeError(ErrorCode::InvalidData, std::format("the parameters take {} bytes, the parameter block of surface shader '{}' {}",
                                                     m_parameterSize, m_surface, block.size));
    }
    return {};
}

extern "C++" // Material is attached to the global module (:asset_types)
{
auto Material::create(std::shared_ptr<const MaterialTemplate> materialTemplate) -> std::shared_ptr<Material>
{
    return std::make_shared<Material>(std::move(materialTemplate));
}

Material::Material(std::shared_ptr<const MaterialTemplate> materialTemplate) :
    m_template{ std::move(materialTemplate) }
{
    assert(m_template && "A material needs a template");
}

auto Material::setAlphaMode(AlphaMode mode) noexcept -> void
{
    m_alphaMode = mode;
    ++m_changeCount;
}

auto Material::setCullMode(rhi::CullMode mode) noexcept -> void
{
    m_cullMode = mode;
    ++m_changeCount;
}

auto Material::copy() const -> std::shared_ptr<Material>
{
    auto material = create(m_template);
    material->m_overrides = m_overrides;
    material->m_alphaMode = m_alphaMode;
    material->m_cullMode = m_cullMode;
    return material;
}

auto Material::setParameter(const std::string& name, MaterialValue value) -> std::expected<void, Error>
{
    if (auto valid = m_template->check(name, value); !valid)
        return valid;

    m_overrides.insert_or_assign(name, std::move(value));
    ++m_changeCount;
    return {};
}

auto Material::setOverrides(std::unordered_map<std::string, MaterialValue> overrides) -> std::expected<void, Error>
{
    for (const auto& [name, value] : overrides)
    {
        if (auto valid = m_template->check(name, value); !valid)
            return valid;
    }
    m_overrides = std::move(overrides);
    ++m_changeCount;
    return {};
}

auto Material::parameter(const std::string& name) const -> const MaterialValue*
{
    if (const auto found = m_overrides.find(name); found != m_overrides.end())
        return &found->second;

    const auto* parameter = m_template->parameter(name);
    return parameter ? &parameter->defaultValue : nullptr;
}
}
}
