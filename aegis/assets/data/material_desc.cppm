export module aegis.assets.data:material_desc;
import std;
import aegis.math;

// A material template as its file describes it (serialize::parseTemplate) and its surface shader's parameter block
// as the build reflects it: CPU data, which aegis.assets' MaterialTemplate::create turns into a template.
export namespace aegis::assets
{
/// @brief A material parameter's type, in MaterialValue's alternative order.
enum class ParameterType
{
    Int,
    UInt,
    Float,
    Vec2,
    Vec3,
    Vec4,
    Texture,
};

/// @brief The type's name in template files and errors: "int", "uint", "float", "vec2", "vec3", "vec4", "texture".
[[nodiscard]] auto parameterTypeName(ParameterType type) -> std::string_view;

/// @brief A texture parameter's default in a template file: one of DefaultAssets' solid colours.
enum class DefaultTexture
{
    White,
    Black,
    Normal,
};

/// @brief A parameter's default as a template file gives it: MaterialValue with a DefaultTexture for a texture.
using ParameterDefault = std::variant<std::int32_t, std::uint32_t, float, math::Float2, math::Float3, math::Float4, DefaultTexture>;

/// @brief The type of the parameter whose default is 'defaultValue' (ParameterType lists the alternatives in order).
[[nodiscard]] auto parameterType(const ParameterDefault& defaultValue) -> ParameterType;

struct TemplateParameter
{
    std::string name;
    ParameterDefault defaultValue;
    // The range the editor keeps a number, or each element of a vector, in; none for no limit. Only the editor
    // clamps: a material file may hold a value outside it, and the material loads it as it is.
    std::optional<double> min;
    std::optional<double> max;
};

/// @brief A material template as its file describes it (serialize::parseTemplate): its surface shader and its
///        parameters, in the order of the surface shader's parameter block.
struct MaterialTemplateDesc
{
    std::string surface;
    std::vector<TemplateParameter> parameters;
};

/// @brief One field of a surface shader's parameter block, as the shader's reflection describes it.
struct BlockField
{
    std::string name;
    std::size_t offset{ 0 };
    std::size_t size{ 0 };
    std::optional<ParameterType> type; // None: a type no material parameter has
};

/// @brief A surface shader's parameter block as the build reflects it (shaders/surfaces/<surface>.layout.json, read
///        by serialize::parseSurfaceLayout).
struct SurfaceBlock
{
    std::vector<BlockField> fields;
    std::size_t size{ 0 };
};
}
