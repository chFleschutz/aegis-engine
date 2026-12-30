export module aegis.assets.data:material;
import std;
import :asset_types;
import :error;
import :material_desc;
import :model_data;
import aegis.math;
import aegis.rhi.types;

// The CPU side of a material: its template, parameter values and variant. It holds no GPU object: the per-frame
// parameter blocks that shaders read belong to the render passes that draw it (render_passes::InstanceStore),
// which pack them with assets::writeParameterBlock (aegis.assets, which resolves textures to their descriptors).

export namespace aegis::assets
{
enum class MaterialType
{
    Opaque,
    Transparent,
};

using MaterialValue = std::variant<std::int32_t, std::uint32_t, float, math::Float2, math::Float3, math::Float4,
    std::shared_ptr<Texture>>;

/// @brief The textures DefaultTexture names, which MaterialTemplate::create resolves a template's defaults to.
struct DefaultTextures
{
    std::shared_ptr<Texture> white;
    std::shared_ptr<Texture> black;
    std::shared_ptr<Texture> normal;
};

/// @brief The parameter names of the default PBR material (DefaultAssets::pbrTemplate, content/pbr.template), in
///        the order of its parameter block (PbrParams in shaders/surfaces/pbr.slang). Use these instead of string
///        literals: a typo then fails to compile instead of silently overriding a parameter the template does not
///        have.
namespace pbr
{
inline constexpr const char* albedo{ "albedo" };
inline constexpr const char* emissive{ "emissive" };
inline constexpr const char* emissiveStrength{ "emissiveStrength" };
inline constexpr const char* metallic{ "metallic" };
inline constexpr const char* roughness{ "roughness" };
inline constexpr const char* ambientOcclusion{ "ambientOcclusion" };
inline constexpr const char* alpha{ "alpha" };
inline constexpr const char* alphaCutoff{ "alphaCutoff" };
inline constexpr const char* albedoMap{ "albedoMap" };
inline constexpr const char* normalMap{ "normalMap" };
inline constexpr const char* metalRoughnessMap{ "metalRoughnessMap" };
inline constexpr const char* ambientOcclusionMap{ "ambientOcclusionMap" };
inline constexpr const char* emissiveMap{ "emissiveMap" };

inline constexpr std::array parameterNames{ albedo, emissive, emissiveStrength, metallic, roughness, ambientOcclusion, alpha,
    alphaCutoff, albedoMap, normalMap, metalRoughnessMap, ambientOcclusionMap, emissiveMap };
}

/// @brief The type of 'value' (ParameterType lists MaterialValue's alternatives in order).
[[nodiscard]] auto parameterType(const MaterialValue& value) -> ParameterType;

/// @brief Where a parameter lives in a material's parameter block, laid out with scalar rules
///        (C++ packing, as the new stack's shaders read blocks; see shaders/modules/README.md).
///        A texture takes 8 bytes: its SampledImageDescriptor index, then its SamplerDescriptor index.
struct MaterialParameter
{
    std::size_t offset;
    std::size_t size;
    MaterialValue defaultValue;
    // The template's range for a number or each element of a vector (TemplateParameter): the editor clamps to it,
    // setParameter does not check it.
    std::optional<double> min;
    std::optional<double> max;
};

/// @brief The parameters a kind of material has, their defaults and their block layout, and the surface shader
///        that reads them. Pipelines are not part of it: they belong to the render passes that draw the material,
///        each with its technique built for the template's surface shader.
class MaterialTemplate
{
public:
    /// @param surface The surface shader's name: shaders/surfaces/<surface>.slang, which every technique is built
    ///        with (<technique>.<surface>.spv).
    explicit MaterialTemplate(std::string surface = {}, MaterialType type = MaterialType::Opaque) :
        m_surface{ std::move(surface) },
        m_type{ type }
    {
    }

    /// @brief The template 'desc' describes, its texture defaults resolved to 'textures', checked against its surface
    ///        shader's parameter block (checkBlock).
    /// @return ErrorCode::InvalidData, naming the parameter, if 'desc' lists one twice, a texture default is null or
    ///         the parameters do not match 'block'.
    [[nodiscard]] static auto create(const MaterialTemplateDesc& desc, const SurfaceBlock& block, const DefaultTextures& textures)
        -> std::expected<MaterialTemplate, Error>;

    /// @brief Appends a parameter after the existing ones, with the range the editor keeps it in (none: no limit).
    /// @return ErrorCode::InvalidArgument if 'name' exists or a texture default is null.
    [[nodiscard]] auto addParameter(const std::string& name, MaterialValue defaultValue, std::optional<double> min = {}, std::optional<double> max = {})
        -> std::expected<void, Error>;

    [[nodiscard]] auto surface() const noexcept -> const std::string& { return m_surface; }
    [[nodiscard]] auto type() const noexcept -> MaterialType { return m_type; }
    [[nodiscard]] auto parameterSize() const noexcept -> std::size_t { return m_parameterSize; }
    [[nodiscard]] auto hasParameter(const std::string& name) const -> bool { return m_parameters.contains(name); }

    /// @return nullptr if the template has no parameter 'name'.
    [[nodiscard]] auto parameter(const std::string& name) const -> const MaterialParameter*;

    /// @brief Whether 'value' may override parameter 'name': the parameter exists, 'value' holds the
    ///        type of its default, and a texture is not null.
    /// @return ErrorCode::InvalidArgument otherwise.
    [[nodiscard]] auto check(const std::string& name, const MaterialValue& value) const -> std::expected<void, Error>;

    /// @brief Whether the parameters lay out like 'block', the surface shader's parameter block: the same names in
    ///        the same order, each at its offset with its size and type, and the same total size.
    /// @return ErrorCode::InvalidData at the first difference, naming the parameter or the shader's field.
    [[nodiscard]] auto checkBlock(const SurfaceBlock& block) const -> std::expected<void, Error>;

    [[nodiscard]] auto parameters() const noexcept -> const std::unordered_map<std::string, MaterialParameter>&
    {
        return m_parameters;
    }

private:
    std::string m_surface;
    MaterialType m_type;
    std::unordered_map<std::string, MaterialParameter> m_parameters;
    std::size_t m_parameterSize{ 0 };
};

/// @brief What decides how a material draws: its template, alpha mode and cull mode. Materials with the same variant
///        draw in one draw batch (render_passes::InstanceStore) with the same pipelines. The template's
///        default is opaque and back-face culled.
struct MaterialVariant
{
    std::shared_ptr<const MaterialTemplate> materialTemplate;
    AlphaMode alphaMode{ AlphaMode::Opaque };
    rhi::CullMode cullMode{ rhi::CullMode::Back };

    auto operator==(const MaterialVariant&) const -> bool = default;

    /// @brief For unordered containers: hashes the template by address.
    struct Hash
    {
        [[nodiscard]] auto operator()(const MaterialVariant& variant) const noexcept -> std::size_t
        {
            auto hash = std::hash<const MaterialTemplate*>{}(variant.materialTemplate.get());
            hash ^= (static_cast<std::size_t>(variant.alphaMode) << 1) ^ (static_cast<std::size_t>(variant.cullMode) << 4);
            return hash;
        }
    };
};

extern "C++" // Declared in :asset_types, which attaches it to the global module
{
/// @brief A template's parameters with per-material overrides, and its variant. CPU state only: whoever draws the
///        material keeps its parameter block on the GPU (render_passes::InstanceStore), rewriting it when
///        changeCount() moved on.
class Material
{
public:
    /// @brief The asset type's name, for the editor (reflect::FieldInfo::assetType)
    static constexpr std::string_view assetType{ AssetTypeName<Material>::value };

    [[nodiscard]] static auto create(std::shared_ptr<const MaterialTemplate> materialTemplate) -> std::shared_ptr<Material>;

    /// @brief Use create: materials are shared, and whoever draws one knows it by its address.
    explicit Material(std::shared_ptr<const MaterialTemplate> materialTemplate);
    Material(const Material&) = delete;
    Material(Material&&) = delete;
    ~Material() = default;

    auto operator=(const Material&) -> Material& = delete;
    auto operator=(Material&&) -> Material& = delete;

    [[nodiscard]] auto materialTemplate() const noexcept -> const std::shared_ptr<const MaterialTemplate>&
    {
        return m_template;
    }

    /// @brief The material's variant: its template with its alpha and cull mode.
    [[nodiscard]] auto variant() const -> MaterialVariant { return { m_template, m_alphaMode, m_cullMode }; }
    [[nodiscard]] auto alphaMode() const noexcept -> AlphaMode { return m_alphaMode; }
    [[nodiscard]] auto cullMode() const noexcept -> rhi::CullMode { return m_cullMode; }
    /// @brief Changes the variant. The material's instances move to the new variant's draw batch at the next
    ///        sync (render_passes::InstanceStore::syncVariants).
    auto setAlphaMode(AlphaMode mode) noexcept -> void;
    auto setCullMode(rhi::CullMode mode) noexcept -> void;

    /// @brief A new material with this one's template, variant and overrides: what an object changes on its own
    ///        instead of the shared one.
    [[nodiscard]] auto copy() const -> std::shared_ptr<Material>;

    /// @brief Overrides the template's default.
    /// @return ErrorCode::InvalidArgument, leaving the material unchanged, if MaterialTemplate::check
    ///         rejects 'value'.
    [[nodiscard]] auto setParameter(const std::string& name, MaterialValue value) -> std::expected<void, Error>;

    /// @brief Replaces every override with 'overrides': the parameters it leaves out take the template's default again
    ///        (the editor reapplying a material file).
    /// @return ErrorCode::InvalidArgument, leaving the material unchanged, if MaterialTemplate::check rejects a value.
    [[nodiscard]] auto setOverrides(std::unordered_map<std::string, MaterialValue> overrides) -> std::expected<void, Error>;

    /// @brief The overrides set: parameters it leaves out take the template's default.
    [[nodiscard]] auto overrides() const noexcept -> const std::unordered_map<std::string, MaterialValue>& { return m_overrides; }

    /// @brief The override if set, otherwise the template's default.
    /// @return nullptr if the template has no parameter 'name'.
    [[nodiscard]] auto parameter(const std::string& name) const -> const MaterialValue*;

    /// @return nullptr if the template has no parameter 'name', or it does not hold a T.
    template<typename T>
    [[nodiscard]] auto parameter(const std::string& name) const -> const T*
    {
        const auto* value = parameter(name);
        return value ? std::get_if<T>(value) : nullptr;
    }

    /// @brief Counts the changes: every setter that succeeds moves it on, so a copy of the parameter block made at
    ///        one count is current as long as the count stays.
    [[nodiscard]] auto changeCount() const noexcept -> std::uint64_t { return m_changeCount; }

private:
    std::shared_ptr<const MaterialTemplate> m_template;
    std::unordered_map<std::string, MaterialValue> m_overrides;
    AlphaMode m_alphaMode{ AlphaMode::Opaque };
    rhi::CullMode m_cullMode{ rhi::CullMode::Back };
    std::uint64_t m_changeCount{ 0 };
};
}
}

export namespace aegis::assets::detail
{
[[nodiscard]] auto scalarAlignment(const MaterialValue& value) -> std::size_t;
[[nodiscard]] auto scalarSize(const MaterialValue& value) -> std::size_t;
}
