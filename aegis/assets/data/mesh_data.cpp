module aegis.assets.data;
import std;

namespace aegis::assets
{
auto quantizeSkinWeights(std::span<const JointWeight> influences) -> SkinWeights
{
    constexpr std::uint32_t one{ 65535 };

    std::vector<JointWeight> kept;
    for (const auto& influence : influences)
    {
        if (std::isfinite(influence.weight) && influence.weight > 0.0f)
            kept.push_back(influence);
    }
    std::ranges::stable_sort(kept, std::greater{}, &JointWeight::weight);
    if (kept.size() > 4)
        kept.resize(4);

    SkinWeights result;
    if (kept.empty())
    {
        result.joints[0] = influences.empty() ? std::uint16_t{ 0 } : influences.front().joint;
        result.weights[0] = static_cast<std::uint16_t>(one);
        return result;
    }

    // Summed in double, so four floats near FLT_MAX do not overflow
    double sum{ 0.0 };
    for (const auto& influence : kept)
        sum += influence.weight;
    std::uint32_t total{ 0 };
    for (std::size_t i = 0; i < kept.size(); ++i)
    {
        const auto quantized = static_cast<std::uint32_t>(std::lround(kept[i].weight / sum * one));
        result.joints[i] = kept[i].joint;
        result.weights[i] = static_cast<std::uint16_t>(quantized);
        total += quantized;
    }
    // The largest is at least a quarter of 'one', so taking or giving the rounding error of up to two never wraps it
    result.weights[0] = static_cast<std::uint16_t>(result.weights[0] + one - total);
    return result;
}
}
