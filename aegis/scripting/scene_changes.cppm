export module aegis.scripting:scene_changes;

import std;
import aegis.assets.data;
import aegis.world;

export namespace aegis::scripting
{
/// @brief What a world gets once a scene change its scripts asked for (ScriptContext::loadScene) has run or was
///        refused: read it with ScriptContext::events in the update after. After a change it is sent in the new scene.
struct SceneChangeFinished
{
    assets::AssetId scene;
    bool ok{ false };    // It ran; else 'message' says why not
    std::string message; // Empty when it ran
};

/// @brief What ScriptContext::loadScene, scene and quit go through: keeps what the worlds' scripts asked for and the
///        scene file each world holds. The engine makes it each world's registry context
///        (world::Registry::setContext<SceneChanges>) and runs the requests at the frame's safe point, so
///        aegis.scripting needs no engine.
/// @note It names worlds by their address: forget() one that is destroyed, after its scripts' onDestroy ran.
class SceneChanges
{
public:
    /// @brief A scene change a script asked for (requestScene), for the engine to run at the frame's safe point
    struct SceneRequest
    {
        world::World* world;
        assets::AssetId scene;
    };

    SceneChanges() = default;
    SceneChanges(const SceneChanges&) = delete;
    SceneChanges(SceneChanges&&) = delete;
    ~SceneChanges() = default;

    auto operator=(const SceneChanges&) -> SceneChanges& = delete;
    auto operator=(SceneChanges&&) -> SceneChanges& = delete;

    /// @brief Asks for replacing the entities of 'world' with the scene file 'scene' at the frame's next safe point; a
    ///        later request for the same world replaces it (the last one wins)
    void requestScene(world::World& world, assets::AssetId scene);
    /// @brief The scene changes asked for since the last call, one per world, in the order the worlds first asked
    [[nodiscard]] auto takeSceneRequests() -> std::vector<SceneRequest>;

    /// @brief Asks to end the game that 'world' runs, at the frame's next safe point
    void requestQuit(world::World& world);
    /// @brief The worlds whose scripts asked to quit since the last call, each once, in the order they first asked
    [[nodiscard]] auto takeQuits() -> std::vector<world::World*>;

    /// @brief 'world' now holds the scene file 'scene', or none (its entities come from elsewhere)
    void setScene(const world::World& world, std::optional<assets::AssetId> scene);
    /// @brief The scene file 'world' was last loaded from; none for a world whose entities come from elsewhere
    [[nodiscard]] auto scene(const world::World& world) const -> std::optional<assets::AssetId>;

    /// @brief 'world' was emptied or destroyed: forgets its scene and what its scripts asked for, without an answer
    void forget(const world::World& world);

private:
    std::vector<SceneRequest> m_requests;
    std::vector<world::World*> m_quits;
    std::unordered_map<const world::World*, assets::AssetId> m_scenes; // Only the worlds that hold a scene file
};
}
