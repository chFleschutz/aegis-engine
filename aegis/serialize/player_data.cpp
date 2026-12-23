module aegis.serialize;
import std;
import aegis.reflect;

namespace aegis::serialize
{
namespace
{
using reflect::Node;
using namespace detail;

constexpr std::string_view playerDataType{ "PlayerData" };

// The version of `type` the file's "types" gives: its one entry, under the type's name or an earlier one.
auto readTypeVersion(const Node& root, const reflect::TypeInfo& type) -> std::expected<std::uint32_t, Error>
{
    auto table = required(root, "types", Node::Kind::Object, "the player data");
    if (!table)
        return std::unexpected{ table.error() };
    if ((*table)->items.size() != 1)
        return makeError(ErrorCode::InvalidData, std::format("\"types\" must name the one type of the player data, not {}", (*table)->items.size()), (*table)->line);
    const Node& entry = (*table)->items.front();
    if (entry.key != type.name && !std::ranges::contains(type.aliases, entry.key))
        return makeError(ErrorCode::WrongType, std::format("the player data is a '{}', not a '{}'", entry.key, type.name), entry.line);
    return parseVersion(entry, std::format("the version of '{}'", entry.key));
}
}

auto writePlayerData(const reflect::TypeInfo& type, const void* object) -> std::expected<std::string, Error>
{
    auto saved = saveFields(type, object, true);
    if (!saved)
        return std::unexpected{ std::move(saved.error()) };
    Node root = writeHeader(playerDataType, 0, playerDataVersion);
    root.add("types", Node::makeObject()).add(type.name, Node::makeNumber(std::to_string(type.version)));
    root.add("fields", std::move(saved->fields));
    return writeJson(root);
}

auto readPlayerData(std::string_view text, const reflect::TypeInfo& type, void* object) -> std::expected<std::vector<SkippedField>, Error>
{
    static constexpr auto keys = std::to_array<std::string_view>({ "type", "id", "version", "types", "fields" });

    auto root = parseJson(text);
    if (!root)
        return std::unexpected{ root.error() };
    if (auto header = readHeader(*root, playerDataType, playerDataVersion, keys, {}, true); !header)
        return std::unexpected{ header.error() };
    auto version = readTypeVersion(*root, type);
    if (!version)
        return std::unexpected{ version.error() };
    auto fields = required(*root, "fields", Node::Kind::Object, "the player data");
    if (!fields)
        return std::unexpected{ fields.error() };

    std::vector<SkippedField> skipped;
    auto saved = readComponent(type, *version, **fields, true, [&skipped](const Node& field) { skipped.push_back({ .name = field.key, .line = field.line }); });
    if (!saved)
        return std::unexpected{ std::move(saved.error()) };
    saved->fields = orderedFields(*saved); // A field others depend on is set before them, wherever the file has it
    if (auto loaded = loadFields(*saved, object); !loaded)
        return std::unexpected{ std::move(loaded.error()) };
    return skipped;
}
}
