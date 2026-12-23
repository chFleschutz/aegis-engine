export module aegis.serialize:player_data;
import std;
import aegis.reflect;
import :error;

// Player data files (docs/asset-system.md, "Player data files"): one object a game keeps between its runs.
//
//     {
//       "type": "PlayerData",
//       "id": "0000000000000000",
//       "version": 1,
//       "types": { "Progress": 2 },
//       "fields": { "bestSeconds": 41.5, "level": 3 }
//     }
//
// - The header as a save game's, with the type "PlayerData" and its own layout version; its ID is zero, since the file
//   names no asset. `types` has the object's one type and its version.
// - `fields`: every field of the object, state fields included, as a component's in a save game; a field that is
//   inactive (reflect::TypeInfo::isActive) is left out, as there.
export namespace aegis::serialize
{
// The version of the player data layout itself (header, fields), apart from the type's own version.
inline constexpr std::uint32_t playerDataVersion = 1;

// A field of a player data file that its type doesn't have: a newer build of the game wrote it, or the game dropped it.
struct SkippedField
{
    std::string name;
    std::uint32_t line{ 0 }; // In the file; 0 for one a migration added

    auto operator==(const SkippedField&) const -> bool = default;
};

// The player data file of `object`, an instance of `type`: the same input gives the same bytes. Fails with InvalidValue
// for a value a file can't hold (text that is not UTF-8).
[[nodiscard]] auto writePlayerData(const reflect::TypeInfo& type, const void* object) -> std::expected<std::string, Error>;

// Reads a player data file into `object`, an instance of `type`. A field the file lacks keeps the value `object` has, and
// one the type doesn't have is skipped. The file may name the type by an earlier name (TypeInfo::aliases), and an older
// version of the type goes through its migrations; a newer one fails with UnsupportedVersion, since its fields may mean
// something else. A file of another type fails with WrongType. Errors carry the line they are about; `object` may then
// hold some of the file's fields.
// Returns the fields it skipped, in the file's order.
[[nodiscard]] auto readPlayerData(std::string_view text, const reflect::TypeInfo& type, void* object) -> std::expected<std::vector<SkippedField>, Error>;
}
