module;

#include <cassert>

// Only the ECS headers: entt.hpp pulls in entt::meta, which crashes clang -O3 against libstdc++
#include <entt/entity/entity.hpp>
#include <entt/entity/registry.hpp>
#include <entt/entity/view.hpp>

// aegis.world: the entities, their components and the systems that run them.
//
// Partitions:
//   :entity            world::Entity, an entity's bare ID, and the EnTT names the world exports.
//   :game_entity       aegis::Entity, the entity that knows its world, which games use.
//   :events            Events, a world's event queues.
//   :components        The core components: Name, StableId, Transform, the hierarchy, Camera, the lights and fog.
//   :render_components MeshRenderer, Billboard, Decal, Sky and PostProcess, which name assets, ViewModel and PostProcessVolume.
//   :registry          Registry: the entities' storage, the hierarchy and the StableId lookup; warnOnce.
//   :system            System, Phase and UpdateMode.
//   :time              FixedStep, the accumulator of the fixed steps, and Time, a world's time.
//   :timer             Timer, a wait that a script ticks and a save game keeps.
//   :types             The registered components, reachable without naming their type (ComponentStorage).
//   :transform_system  TransformSystem: the global transforms, from the hierarchy.
//   :camera_system     CameraSystem: the cameras' matrices.
//   :view_model        viewModelTransform: where an entity under a ViewModel is drawn.
export module aegis.world;

import std;
import aegis.core;
import aegis.math;
export import :camera_system;
export import :components;
export import :entity;
export import :events;
export import :game_entity;
export import :registry;
export import :render_components;
export import :system;
export import :time;
export import :timer;
export import :transform_system;
export import :types;
export import :view_model;

export namespace aegis::world
{
/// @brief World contains all entities and systems, and the clock it runs by
class World
{
public:
    /// @brief Makes itself its registry's context (Registry::context<World>()), so scripts and free functions that
    ///        hold only the registry can defer() changes
    World() { m_registry.setContext<World>(*this); }
    World(const World&) = delete;
    World(World&&) = delete;
    ~World() { reset(); }

    auto operator=(const World&) -> World& = delete;
    auto operator=(World&&) -> World& = delete;

    [[nodiscard]] auto registry() -> Registry& { return m_registry; }
    /// @brief Hands out the delta time of the world's updates, apart from any other world's: a wall clock with a clamp
    ///        by default; assign core::FrameClock::fixed(step) for a deterministic run. Whoever updates the world ticks it.
    /// @note reset() keeps it: the clock belongs to the world, not to the scene in it.
    [[nodiscard]] auto clock() -> core::FrameClock& { return m_clock; }
    /// @brief The world's time as of its last update: frame delta, fixed step, alpha, elapsed time and counters
    /// @note The same as registry().time(), where systems and scripts read it. reset() keeps it.
    [[nodiscard]] auto time() const -> const Time& { return m_registry.time(); }
    /// @brief The length of the world's fixed steps (default 1/60 s) and the most one update runs (default 8)
    /// @note reset() keeps it, with the time gathered towards the next step.
    [[nodiscard]] auto fixedStep() -> FixedStep& { return m_fixedStep; }
    /// @brief The factor the world's frame deltas run at from its next update on (1 by default): it scales the delta
    ///        before the fixed steps advance and before it reaches Time and the systems, so 0 pauses the simulation
    ///        while systems and scripts still update, with a delta of 0
    /// @note A negative scale (or NaN) is clamped to 0, with a warning. The scale is run-time state: no scene file
    ///       saves it (a save game does), and reset() sets it back to 1, so a reset world never stays paused.
    void setTimeScale(float scale);
    [[nodiscard]] auto timeScale() const -> float { return m_timeScale; }
    /// @brief The entity with the MainCamera tag, the first ambient light and the first directional light
    /// @note These are queries, not stored entities: they read as null once the entity is destroyed
    ///       (or loses the component), and a scene file needs no special case for them.
    [[nodiscard]] auto mainCamera() const -> Entity { return m_registry.first<MainCamera>(); }
    [[nodiscard]] auto ambientLight() const -> Entity { return m_registry.first<AmbientLight>(); }
    [[nodiscard]] auto directionalLight() const -> Entity { return m_registry.first<DirectionalLight>(); }

    /// @brief Makes the entity the main camera: it gets the MainCamera tag, which moves off any other entity
    void setMainCamera(Entity camera);

    /// @brief Adds a system of type T and makes it the registry's context (Registry::context<T>()), where scripts and
    ///        free functions that hold only the registry find it, then calls its onAttach
    /// @note A world holds at most one system of each type: adding a second T asserts. reset() removes the context
    ///       with the system.
    template<SystemDerived T, typename... Args>
        requires std::constructible_from<T, Args...>
    void addSystem(Args&&... args)
    {
        assert(m_registry.context<T>() == nullptr && "World::addSystem: a world holds one system of each type");
        auto system = std::make_unique<T>(std::forward<Args>(args)...);
        m_registry.setContext<T>(*system);
        auto& attached = m_systems.emplace_back(Attached{
            .system = std::move(system),
            .eraseContext = [](Registry& registry) { registry.eraseContext<T>(); },
        });
        attached.system->onAttach(m_registry);
    }

    /// @brief Queues a change of the entities for the start of the next update
    /// @note For scripts and systems, which run while the world updates: destroying an entity or removing a component
    ///       there would take it from under what still uses it. Creating entities and adding components moves no
    ///       component, so a script does that at once (Script::spawn). The commands run in order, before any
    ///       system.
    void defer(std::function<void(Registry&)> command) { m_deferred.push_back(std::move(command)); }

    /// @brief Starts the systems that run in 'mode', which Time::mode then reads. Time::beganIn reads Play from the first
    ///        begin in Play on, also when a paused play is emptied and begins again in Edit.
    /// @note Each call runs their onBegin again; begun() tells whether one ran since the last reset().
    void begin(UpdateMode mode = UpdateMode::Play);
    /// @brief Whether begin() has run since the world was made or last reset
    [[nodiscard]] auto begun() const noexcept -> bool { return m_begun; }
    /// @brief Whether begin() has run in UpdateMode::Play since then: false for a world that began in Edit, whose
    ///        systems that only play still wait for their onBegin
    [[nodiscard]] auto begunInPlay() const noexcept -> bool { return m_begunInPlay; }

    /// @brief Swaps the event queues, applies the deferred commands, advances the time, then runs the systems of
    ///        'mode' phase by phase
    /// @note In UpdateMode::Play, Phase::FixedUpdate runs every system's onFixedUpdate once per fixed step the
    ///       frame completes (FixedStep::advance); Edit runs no steps, and neither does a time scale of 0. The
    ///       systems get 'deltaSeconds' times the time scale. Each step ends the events' fixed-step read
    ///       (Events::readStep), so the next one gets only new events.
    void update(float deltaSeconds, UpdateMode mode = UpdateMode::Play);

    /// @brief Has every system write the live state it keeps outside components into their state fields
    ///        (System::onSnapshot), so a save game captures the whole world from its entities
    void snapshotSystems();

    /// @brief Gives the world a saved time (a restored save game's): its elapsed time, frame and step counts and time
    ///        scale, and 'stepRemainder', the time gathered towards the next fixed step (FixedStep::remainder)
    /// @note The frame deltas read 0 until the next update; the time scale is clamped as setTimeScale does.
    void restoreTime(const Time& time, double stepRemainder);

    /// @brief Empties the scene: every system's onDetach, in the order they were added, ends what it runs (scripts get
    ///        onDestroy) while the entities still exist; then every entity is removed, then every system with its
    ///        registry context
    /// @note Slots, StableIds and the events go with the entities. The registry's destroy listeners and entt signals
    ///       stay: a system that adds one removes it in its onDetach. The scene can be filled again afterwards
    ///       (systems included), and begun() and begunInPlay() read false. The time scale goes back to 1; the clock,
    ///       the time and the fixed step stay.
    void reset();

private:
    [[nodiscard]] static auto runs(const System& system, UpdateMode mode) -> bool
    {
        return mode == UpdateMode::Play || system.runsInEdit();
    }

    /// @brief Whether an update in 'mode' can run fixed steps
    [[nodiscard]] auto canStep(UpdateMode mode) const -> bool { return mode == UpdateMode::Play && m_timeScale > 0.0f; }

    void applyDeferred();

    struct Attached
    {
        std::unique_ptr<System> system;
        void (*eraseContext)(Registry&); // Removes the system as its registry's context
    };

    Registry m_registry;
    std::vector<std::function<void(Registry&)>> m_deferred;
    std::vector<Attached> m_systems;
    core::FrameClock m_clock{ core::FrameClock::clamped() };
    FixedStep m_fixedStep;
    float m_timeScale{ 1.0f };
    bool m_eventsReachSteps{ true }; // Whether the last begin or update could run fixed steps: what is emitted from then on waits for one
    bool m_begun{ false };
    bool m_begunInPlay{ false };
    bool m_played{ false }; // It began in Play at least once; reset() keeps it, as a play stays one across a scene change
};
}
