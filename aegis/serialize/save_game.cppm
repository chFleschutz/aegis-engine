export module aegis.serialize:save_game;
import std;
import aegis.reflect;
import aegis.world;
import :error;
import :migration;
import :scene;

// Save game files (docs/asset-system.md, "Save game files"): a snapshot of a whole running world and
// the game state.
//
//     {
//       "type": "SaveGame",
//       "id": "0000000000000000",
//       "version": 2,
//       "types": { "Ball": 1, "RunState": 1, "SceneInstance": 1, "Transform": 1 },
//       "time": { "elapsedSeconds": 12.5, "frame": 750, "steps": 750, "stepRemainder": 0.004, "timeScale": 1 },
//       "gameState": { "RunState": { "level": 3, "score": 1200 } },
//       "entities": [
//         {
//           "id": "3b0f5e2a9c1d4e77",
//           "name": "Ball Prefab",
//           "children": ["8c2d41f07e9a3b15"],
//           "components": { "SceneInstance": { "scene": "5d2c8e41a7f09b36" }, "Transform": { ... } }
//         },
//         {
//           "id": "8c2d41f07e9a3b15",
//           "name": "Ball",
//           "children": [],
//           "components": { "Ball": { "mass": 2, "velocity": [0, -3, 0] }, "Transform": { ... } },
//           "member": { "holder": "3b0f5e2a9c1d4e77", "localId": "7a21e4c90d3b5f86" }
//         }
//       ]
//     }
//
// - The header as a scene file's, with the type "SaveGame" and its own layout version; its ID is zero, since a save
//   game names no asset. Types and their versions as in a scene file, upgraded through their migrations on load.
// - `time`: the world's elapsed time, frame and fixed step counts, the time gathered towards the next fixed step and
//   the time scale.
// - `gameState`: each game state type (scripting::registerGameState) but player data, by name, with every field, state
//   fields included, as a component's. New in version 2; an older file has none.
// - `entities`: every entity of the world, sorted by stable ID and written as a scene file writes them, with their
//   state fields. Unlike a scene file it holds the entities of scene instances: each has `member` (the stable ID of
//   its holder and its own local ID in the holder's scene), and `children` lists every child, members included. A
//   holder keeps its SceneInstance and overrides; one whose scene was still pending has `"pending": true`.
export namespace aegis::serialize
{
// The version of the save game layout itself (header, time, game state, entity list), apart from the versions of the
// types in it.
inline constexpr std::uint32_t saveGameVersion = 2;

// The upgrades of save game files to saveGameVersion, one per older version.
[[nodiscard]] auto saveGameMigrations() -> const FileMigrations&;

// The world's time as a save game keeps it.
struct SaveGameTime
{
    double elapsedSeconds{ 0.0 };
    std::uint64_t frame{ 0 };
    std::uint64_t steps{ 0 };
    double stepRemainder{ 0.0 }; // The time gathered towards the next fixed step (world::FixedStep::remainder)
    float timeScale{ 1.0f };
};

// An entity of a save game: its scene file entry, with its state fields and every child.
struct SaveGameEntity
{
    SceneEntity entity;
    std::optional<InstanceMember> member; // On an entity of a scene instance
    bool pending{ false };                // On a holder whose scene was still pending (PendingInstance)
};

// A snapshot of a running world and the game state: user data, not an asset. Restore it into an empty world.
struct SaveGame
{
    SaveGameTime time;
    std::vector<SceneComponent> gameState; // Sorted by type name; never player data
    std::vector<SaveGameEntity> entities;  // Sorted by stable ID
};

// Reads a save game file and checks it against the registry, as parseScene checks a scene file, and checks each member's
// holder: an entity of the file with a SceneInstance (else MissingEntity). Game state is checked as a component is, and
// player data among it fails with InvalidData. Errors carry the line they are about.
[[nodiscard]] auto parseSaveGame(std::string_view text, const reflect::TypeRegistry& types) -> std::expected<SaveGame, Error>;

// The save game file of `saveGame`: the same input gives the same bytes.
[[nodiscard]] auto writeSaveGame(const SaveGame& saveGame) -> std::expected<std::string, Error>;

// Captures the whole world: has its systems write their live state into state fields (World::snapshotSystems), then
// takes every entity (the members of scene instances included) with its registered components and scripts, state
// fields included, the world's time, and the game state of the store in the registry's context (scripting::GameState)
// without its player data; a world without a store gives none.
[[nodiscard]] auto snapshot(world::World& world, const reflect::TypeRegistry& types) -> std::expected<SaveGame, Error>;

// Creates the entities of `saveGame` in `world`, which must have none (else NotEmpty): each with its stable ID, its
// components (built complete, then `prepare`), its scripts and its children. A member gets its InstanceMember, and a
// holder's scene is never instantiated again, since its members are in the save game; a pending holder gets
// PendingInstance, so placePendingInstances creates its entities once its scene has published. Then the world gets the
// saved time, step remainder and time scale (World::restoreTime). Scripts get onCreate as after a scene load.
// Last, each game state type of `saveGame` is set in the store of the registry's context, which keeps its instance: a
// field the save game lacks gets its default, then `prepare` runs. A type the save game lacks (all of them, for one
// from before version 2) stays as it is, and a world without a store takes none. On failure nothing is left in the
// world, and the game state is as it was.
[[nodiscard]] auto restore(world::World& world, const reflect::TypeRegistry& types, const SaveGame& saveGame, const PrepareComponent& prepare = {})
    -> std::expected<void, Error>;
}
