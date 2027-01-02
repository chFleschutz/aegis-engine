module aegis.assets.data;
import std;

namespace aegis::assets
{
namespace
{
struct TypeWords
{
    std::string_view type;
    std::string_view one;
    std::string_view many;
};

// What a warning calls the parts of the types that keys have; another type keeps its own name.
constexpr std::array typeWords{
    TypeWords{ "Material", "material", "materials" },
    TypeWords{ "StaticMesh", "static mesh", "static meshes" },
    TypeWords{ "Texture", "texture", "textures" },
    TypeWords{ "Skeleton", "skeleton", "skeletons" },
    TypeWords{ "AnimationClip", "animation clip", "animation clips" },
    TypeWords{ SubAssetKeys::entityType, "entity", "entities" },
    TypeWords{ SubAssetKeys::poseEntityType, "pose entity", "pose entities" },
};

// "25 materials"
auto countOf(std::string_view type, std::size_t count) -> std::string
{
    const auto words = std::ranges::find(typeWords, type, &TypeWords::type);
    if (words == typeWords.end())
        return std::format("{} {}", count, type);
    return std::format("{} {}", count, count == 1 ? words->one : words->many);
}
}

auto escapeKeyName(std::string_view name) -> std::string
{
    std::string escaped;
    escaped.reserve(name.size());
    for (const char c : name)
    {
        if (c == '\\' || c == '/' || c == '#')
            escaped.push_back('\\');
        escaped.push_back(c);
    }
    return escaped;
}

auto SubAssetKeys::name(std::string_view type, std::string_view name, std::size_t position) -> std::expected<std::string, Error>
{
    if (name.empty())
    {
        auto key = std::format("{}/#{}", type, position);
        if (m_strictNames)
            return makeError(ErrorCode::InvalidData, std::format("{} {} has no name; its key is '{}' (strictNames)", type, position, key));
        ++badNames(type).unnamed;
        return key;
    }

    auto key = std::format("{}/{}", type, escapeKeyName(name));
    const auto count = m_seen[key]++;
    if (count == 0)
        return key;
    if (m_strictNames)
        return makeError(ErrorCode::InvalidData, std::format("{} name '{}' is used more than once (strictNames)", type, name));
    auto& bad = badNames(type);
    if (bad.repeated++ == 0)
        bad.example = name;
    return std::format("{}#{}", key, count);
}

auto SubAssetKeys::warning() const -> std::string
{
    std::string unnamed;
    std::string repeated;
    const auto append = [](std::string& list, const std::string& item) { list += list.empty() ? item : std::format(", {}", item); };
    for (const auto& bad : m_badNames)
    {
        if (bad.unnamed > 0)
            append(unnamed, countOf(bad.type, bad.unnamed));
        if (bad.repeated > 0)
            append(repeated, std::format("{} such as '{}'", countOf(bad.type, bad.repeated), bad.example));
    }
    if (unnamed.empty() && repeated.empty())
        return {};

    std::string problem;
    if (!unnamed.empty())
        problem = std::format("parts without a name ({})", unnamed);
    if (!repeated.empty())
        problem += std::format("{}parts with a repeated name ({})", problem.empty() ? "" : " and ", repeated);
    return std::format("{}; references to them follow file order until they are renamed", problem);
}

auto SubAssetKeys::badNames(std::string_view type) -> BadNames&
{
    const auto found = std::ranges::find(m_badNames, type, &BadNames::type);
    if (found != m_badNames.end())
        return *found;
    return m_badNames.emplace_back(BadNames{ .type = std::string{ type }, .example = {} });
}

auto SubAssetKeys::withIndex(std::string_view key, std::size_t index) -> std::string
{
    return std::format("{}/{}", key, index);
}

auto SubAssetKeys::isEntityKey(std::string_view key) -> bool
{
    return key.starts_with(entityType) && key.substr(entityType.size()).starts_with('/');
}

auto SubAssetKeys::typeOf(std::string_view key) -> std::string_view
{
    return key.substr(0, key.find('/'));
}
}
