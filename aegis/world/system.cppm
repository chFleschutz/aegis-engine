export module aegis.world:system;

import std;
import :registry;

export namespace aegis::world
{
/// @brief The part of the frame a system's onUpdate runs in. Phases run in this order; within one, systems run in
///        the order they were added.
enum class Phase
{
    PreUpdate,   ///< Before the game: input-driven work that gameplay builds on
    FixedUpdate, ///< The fixed steps: every system's onFixedUpdate, zero or more times; then the onUpdate of its systems
    Update,      ///< Scripts and gameplay; the default
    PostUpdate,  ///< After the game has written its changes: what derives from them (global transforms)
    LateUpdate   ///< After the derived data: what reads it (camera matrices)
};

class System
{
public:
    System() = default;
    virtual ~System() = default;

    /// @brief The phase onUpdate runs in (onBegin and onDetach don't depend on it)
    [[nodiscard]] virtual auto phase() const -> Phase { return Phase::Update; }
    /// @brief Whether onBegin and onUpdate also run in UpdateMode::Edit; scripts and gameplay don't
    [[nodiscard]] virtual auto runsInEdit() const -> bool { return false; }

    /// @brief World::addSystem added the system to the world that owns 'registry'
    virtual void onAttach(Registry& registry) {}
    /// @brief World::reset (a scene load, a restored save game, World's destructor) is about to empty the scene and
    ///        remove the system: every entity still exists with all its components. The system ends what it runs on
    ///        them and disconnects what onAttach connected. It is the system's last call.
    virtual void onDetach(Registry& registry) {}
    virtual void onBegin(Registry& registry) {}
    virtual void onUpdate(Registry& registry, float deltaSeconds) {}
    /// @brief Runs once per fixed step in Phase::FixedUpdate, whatever phase() says: zero or more times per update,
    ///        always with the world's step length (World::fixedStep), for physics and deterministic gameplay
    /// @note Only in UpdateMode::Play. Registry::time().alpha says how far the frame lies past the last step. Read
    ///       events here with Events::readStep, which gives each one to exactly one step.
    virtual void onFixedUpdate(Registry& registry, float stepSeconds) {}
    /// @brief A save game is about to capture the world (World::snapshotSystems): a system writes the live state it
    ///        keeps outside components (a dynamic body's velocity in the physics engine) into their state fields
    virtual void onSnapshot(Registry& registry) {}

    /// @brief Whether World::begin has called this system's onBegin
    [[nodiscard]] auto begun() const noexcept -> bool { return m_begun; }

private:
    friend class World; // Sets m_begun

    bool m_begun{ false };
};

template<typename T>
concept SystemDerived = std::derived_from<T, System>;
}