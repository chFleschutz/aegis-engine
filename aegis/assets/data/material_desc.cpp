module aegis.assets.data;
import std;

namespace aegis::assets
{
auto parameterTypeName(ParameterType type) -> std::string_view
{
    switch (type)
    {
    case ParameterType::Int: return "int";
    case ParameterType::UInt: return "uint";
    case ParameterType::Float: return "float";
    case ParameterType::Vec2: return "vec2";
    case ParameterType::Vec3: return "vec3";
    case ParameterType::Vec4: return "vec4";
    case ParameterType::Texture: return "texture";
    }
    return "unknown";
}

auto parameterType(const ParameterDefault& defaultValue) -> ParameterType
{
    static_assert(std::variant_size_v<ParameterDefault> == static_cast<std::size_t>(ParameterType::Texture) + 1);
    return static_cast<ParameterType>(defaultValue.index());
}
}
