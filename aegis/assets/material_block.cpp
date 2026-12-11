module;
#include <cassert>

module aegis.assets;
import std;
import aegis.rhi;

namespace aegis::assets
{
auto writeParameterBlock(const Material& material, std::span<std::byte> block) -> void
{
    detail::writeParameters(*material.materialTemplate(), material.overrides(), block);
}

namespace detail
{
auto writeParameters(const MaterialTemplate& materialTemplate,
    const std::unordered_map<std::string, MaterialValue>& overrides, std::span<std::byte> block) -> void
{
    assert(block.size() >= materialTemplate.parameterSize() && "Parameter block too small");

    for (const auto& [name, parameter] : materialTemplate.parameters())
    {
        const auto found = overrides.find(name);
        const auto& value = found != overrides.end() ? found->second : parameter.defaultValue;
        auto* dst = block.data() + parameter.offset;

        std::visit(
            [&]<typename T>(const T& v) {
                if constexpr (std::is_same_v<T, std::shared_ptr<Texture>>)
                {
                    constexpr auto invalid = ~std::uint32_t{ 0 };
                    const auto descriptor = v ? v->descriptor() : rhi::TextureDescriptor{ { invalid }, { invalid } };
                    std::memcpy(dst, &descriptor, sizeof(descriptor));
                }
                else
                {
                    std::memcpy(dst, &v, sizeof(T));
                }
            },
            value);
    }
}
}
}
