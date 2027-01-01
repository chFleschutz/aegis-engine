module;

#include <cassert>

export module aegis.scripting:script;

import std;
import aegis.assets.data;
import aegis.platform;
import aegis.reflect;
import aegis.world;
import :game_state;
import :player_data;

export namespace aegis::scripting
{
/// @brief Instantiates scene and model assets for ScriptContext::spawn: the engine implements it over its asset
///        library and makes it each world's registry context (world::Registry::setContext<Spawner>), so
///        aegis.scripting needs no asset library
class Spawner
{
public:
    virtual ~Spawner() = default;

    /// @brief Creates an instance of the scene or model asset 'scene' in 'world' at once, held by a new entity, as a
    ///        child of 'parent' (a root entity for a null 'parent')
    /// @return The holder, or why the scene could not be instantiated ('world' is then unchanged)
    /// @note Scripts call it from any hook, also while 'world' is reset or destroyed.
    [[nodiscard]] virtual auto spawn(world::World& world, assets::AssetId scene, world::Entity parent)
        -> std::expected<world::Entity, std::string> = 0;
};

/// @brief Everything a script can reach: its entity, the entity's registry, the input, the world's time and its time
///        scale, spawning and destroying entities, finding them by ID, the world's events, save games, the game state
///        and player data, applying the player's settings, changing the input's bindings, changing the scene and ending
///        the game
///
/// This is deliberately narrow. A script gets no engine, renderer or window: what it needs beyond this is handed
/// to it through its own registered fields (the scene a spawner instantiates is an AssetRef field).
class ScriptContext
{
public:
    /// @param input What input() gives: the frame's input, or the step input in onFixedUpdate; build it with nothing
    ///        down for a world without a window
    /// @param cursor Changes the cursor mode, or null for a world without a window (setCursorMode then does nothing)
    /// @param inFixedStep Whether events() gives the fixed step's events, as in onFixedUpdate, instead of the frame's
    ScriptContext(world::Registry& registry, world::Entity entity, const platform::InputState& input, platform::Input* cursor = nullptr,
        bool inFixedStep = false) :
        m_registry(registry),
        m_entity(entity),
        m_input(input),
        m_cursor(cursor),
        m_inFixedStep(inFixedStep)
    {
    }

    /// @brief The entity the script is attached to
    [[nodiscard]] auto entity() const -> Entity { return Entity{ m_registry, m_entity }; }
    /// @brief The registry of the entity's world: spawn, destroy and find other entities here
    [[nodiscard]] auto registry() const -> world::Registry& { return m_registry; }

    /// @brief The keyboard, mouse and gamepad input of this frame (empty while a UI has captured it). In onFixedUpdate
    ///        it is the step input instead: what is down now, and as pressed, repeated, released, moved, scrolled and
    ///        typed everything since the last fixed step, so each press reaches exactly one step. What a UI has
    ///        captured, by the press or by the step, and what happens while the time scale is 0 reach none.
    [[nodiscard]] auto input() const -> const platform::InputState& { return m_input; }

    /// @brief Shows, hides or captures the cursor; does nothing in a world without a window
    auto setCursorMode(platform::CursorMode mode) const -> void
    {
        if (m_cursor)
            m_cursor->setCursorMode(mode);
    }

    /// @brief The world's time as of this update: frame delta, fixed step, alpha, elapsed time and counters
    [[nodiscard]] auto time() const -> const world::Time& { return m_registry.time(); }

    /// @brief Sets the world's time scale from its next update on (World::setTimeScale): 0 pauses the simulation,
    ///        while scripts keep running with a delta of 0; what must run on while paused (a menu) reads
    ///        time().unscaledDeltaSeconds. time().timeScale reads the scale of this update.
    /// @note Does nothing, with a warning, in a registry without a World.
    auto setTimeScale(float scale) const -> void;

    /// @brief The entity with this StableId, or a null Entity of the world
    [[nodiscard]] auto find(StableId id) const -> Entity { return Entity{ m_registry, m_registry.find(id) }; }

    /// @brief The entity 'ref' names, or a null Entity of the world for none or for an ID no entity has
    [[nodiscard]] auto find(EntityRef ref) const -> Entity { return Entity{ m_registry, m_registry.find(ref) }; }

    /// @brief Instantiates the scene or model asset 'scene' at once: a new entity, the holder, holds the instance, as a
    ///        child of 'parent' (a root entity for a null 'parent'), with 'transform' as its local transform. A model
    ///        file whose model has not published yet gives a holder without the model's entities: they arrive at the
    ///        frame's safe point once it has (serialize::PendingInstance).
    ///
    ///        The instance's scripts get onCreate the next time the scripts run (the next fixed step or onUpdate), so
    ///        what the caller sets on its entities before its hook returns is there by then. A script that spawns its
    ///        own scene in onCreate therefore spawns one more each time the scripts run.
    /// @return The holder, or a null Entity of the world after a warning if it created nothing: the world cannot spawn
    ///         (no World or no Spawner in the registry's context), 'parent' is not alive or the scene doesn't load. A
    ///         reference to it that must survive a save game is `EntityRef{ holder.get<StableId>() }`.
    /// @note References to components stay valid across the call. The GlobalTransforms of the instance are the identity
    ///       until the TransformSystem's next update, and what the systems before the scripts make (a Pose's joints, the
    ///       Transforms an Animator or a JointAttachment moves, a canvas's controls) comes with the world's next update.
    /// @note It works in onDestroy too: a holder spawned below the dying entity ends up a root entity, and one spawned
    ///       while the world is reset goes with the rest.
    auto spawn(assets::AssetId scene, world::Entity parent = {}, const Transform& transform = {}) const -> Entity;

    /// @brief spawn() with the ID of an asset reference: a script's AssetRef field
    template<typename T>
    auto spawn(const assets::AssetRef<T>& scene, world::Entity parent = {}, const Transform& transform = {}) const -> Entity
    {
        return spawn(scene.id(), parent, transform);
    }

    /// @brief Destroys the entity and its descendants at the start of the next update (their scripts get onDestroy
    ///        then); an entity that is gone by then is skipped (Entity::destroy). Registry::destroy does it at once.
    /// @note Does nothing, with a warning, in a registry without a World.
    auto destroy(world::Entity entity) const -> void;

    /// @brief Saves the world and the game state to the save slot 'slot' (checkSlotName) at the start of the next update,
    ///        after the changes queued before it (destroy): a deferred command, through the SaveGames in the
    ///        registry's context. The world then gets a SaveGameFinished, read in the update after.
    /// @note A load asked for in the same update (loadGame) runs first, at the frame's safe point, and its reset throws
    ///       the queued save away: the save is answered with SaveGameFinished { ok = false, message = "dropped by a
    ///       load" } in the restored world. A bad slot name, or a world that cannot save (no World or no SaveGames in
    ///       the registry's context), is answered with a SaveGameFinished that failed in the next update.
    auto saveGame(std::string_view slot) const -> void;

    /// @brief Replaces the world with the save game in the save slot 'slot' (checkSlotName) at the frame's next safe
    ///        point, never during an update: every entity and script goes, this one included. Game state (gameState)
    ///        gets its saved values back, player data stays as it is. The world then gets a SaveGameFinished, after a
    ///        load in the restored world. A missing or damaged save game leaves the world and the game state as they
    ///        are, with a SaveGameFinished that failed.
    /// @note A later loadGame for the same world before the safe point replaces this one. A bad slot name, or a world
    ///       that cannot load (no World or no SaveGames in the registry's context), is answered with a
    ///       SaveGameFinished that failed in the next update.
    auto loadGame(std::string_view slot) const -> void;

    /// @brief Replaces the world's entities with the scene file (or model file) 'scene' at the frame's next safe point,
    ///        never during an update: every entity and script goes, this one included. The world then gets a
    ///        SceneChangeFinished, after a change in the new scene. An ID the project has no scene under leaves the
    ///        world as it is, and a file that doesn't load leaves it empty, both with a SceneChangeFinished that
    ///        failed. The time scale goes back to 1; the cursor mode stays, and the world's elapsed time and steps run
    ///        on, so a script that waits counts from its own start.
    ///
    ///        To start the scene again: `if (const auto scene = context.scene()) context.loadScene(*scene);`
    /// @note A later loadScene for the same world before the safe point replaces this one. The old scene's queued saves
    ///       and its loadGame are dropped without an answer, and so is what a script asks for in its onDestroy while the
    ///       world is emptied. In the editor the file is read as last saved, without the open document's unsaved edits.
    ///       Does nothing, with a warning, in a world without SceneChanges in its registry's context.
    auto loadScene(assets::AssetId scene) const -> void;

    /// @brief loadScene() with the ID of an asset reference: a script's AssetRef field
    template<typename T>
    auto loadScene(const assets::AssetRef<T>& scene) const -> void
    {
        loadScene(scene.id());
    }

    /// @brief The scene file the world was last loaded from; none for a world built from a description, one a save
    ///        game was loaded into (it doesn't record its scene) and an editor document never saved
    [[nodiscard]] auto scene() const -> std::optional<assets::AssetId>;

    /// @brief Asks to end the game at the frame's next safe point: the runtime exits after that frame, the editor stops
    ///        play. A scene change asked for in the same frame is refused.
    /// @note Does nothing, with a warning, in a world without SceneChanges in its registry's context.
    auto quit() const -> void;

    /// @brief The game's one instance of T (registerGameState), which every world shares and a scene change leaves alone:
    ///        read and write it directly. A save game keeps its registered fields. T must be registered as game
    ///        state, and the world needs a GameState in its registry's context (the engine's worlds have it).
    /// @note Ask for it again where it is used instead of keeping the reference: GameState::reset replaces the instance.
    template<typename T>
    [[nodiscard]] auto gameState() const -> T&
    {
        auto* store = m_registry.context<GameState>();
        assert(store && "Cannot get game state: The world has no GameState");
        auto* state = store->get<T>();
        assert(state && "Cannot get game state: The type is not registered with registerGameState");
        return *state;
    }

    /// @brief The game's one instance of T (registerPlayerData), which outlasts the run: read and write it directly, then
    ///        ask for its file to be written (savePlayerData). A change that isn't saved ends with the run, or with the
    ///        play in the editor. T must be registered as player data, and the world needs a GameState in its registry's
    ///        context (the engine's worlds have it).
    /// @note As with gameState, ask for it again where it is used instead of keeping the reference.
    template<typename T>
    [[nodiscard]] auto playerData() const -> T&
    {
        auto* store = m_registry.context<GameState>();
        assert(store && "Cannot get player data: The world has no GameState");
        auto* data = store->getPlayerData<T>();
        assert(data && "Cannot get player data: The type is not registered with registerPlayerData");
        return *data;
    }

    /// @brief Writes the player data T to its file at the frame's next safe point, as it is then: once, however often it
    ///        was asked for. The world then gets a PlayerDataSaved. Ask when the data matters (the end of a run): what was
    ///        saved survives a crash.
    /// @note The files are written before the safe point's quits, scene changes and loads: a world that changes its scene
    ///       in the same frame loses the PlayerDataSaved, but the file is written, and so it is after a quit or the
    ///       window's close button. What a script asks for in its onDestroy is written too, but not once the run has ended
    ///       and the engine goes. In a world that cannot save (no World or no PlayerDataSaves in the registry's context)
    ///       the PlayerDataSaved that failed comes in the next update.
    template<typename T>
    auto savePlayerData() const -> void
    {
        const auto* store = m_registry.context<GameState>();
        assert(store && "Cannot save player data: The world has no GameState");
        const auto* type = store->playerDataType(std::type_index{ typeid(T) });
        assert(type && "Cannot save player data: The type is not registered with registerPlayerData");
        savePlayerData(*type);
    }

    /// @brief savePlayerData() for the type described by 'type'
    auto savePlayerData(const reflect::TypeInfo& type) const -> void;

    /// @brief Applies the player's settings (the engine's player data PlayerSettings, aegis.game), as they are then, at the
    ///        frame's next safe point: the window's mode, the present mode, the frame limit and the buses' volumes. An
    ///        options menu changes `playerData<PlayerSettings>()`, applies, and saves with
    ///        `savePlayerData<PlayerSettings>()`, which applying doesn't do. A scene change or load asked for in the same
    ///        frame doesn't drop it.
    /// @note Does nothing in the editor, whose window, timing and volumes are not the player's, and headless it applies only
    ///       the volumes. In a world without PlayerSettingsRequests in its registry's context it does nothing but warn.
    auto applyPlayerSettings() const -> void;

    /// @brief Replaces the inputs of the input action 'name' at the frame's next safe point, for every world:
    ///        'sources' is its whole list, so a menu that changes one slot passes the others too
    ///        (`input().map().action(name)`; actionNames lists the actions). A menu that asks for a key reads it with
    ///        `input().firstPressed()`. One input may serve several actions. The runtime keeps the actions and axes that
    ///        differ from the project's in `input.json` beside the save games, for its next run; in the editor a change
    ///        lasts until the next play. A scene change or load asked for in the same frame doesn't drop it.
    /// @note An unknown name, or an input without a name (platform::inputSourceName), changes nothing but logs a warning,
    ///       and so does any call in a world without InputBindingRequests in its registry's context.
    auto setActionBindings(std::string_view name, std::vector<platform::InputSource> sources) const -> void;

    /// @brief setActionBindings() for the bindings of the input axis 'name' (`input().map().axis(name)`). Keep the 'scale'
    ///        of a binding whose inputs change: -1 inverts a stick.
    /// @note Refused too: a gamepad axis in a pair, and a scale that is 0 or not finite.
    auto setAxisBindings(std::string_view name, std::vector<platform::AxisBinding> bindings) const -> void;

    /// @brief Gives every input action and axis the project's bindings again at the frame's next safe point, and removes
    ///        the player's `input.json`, which a run that keeps no bindings (the editor's) leaves alone
    auto resetInputBindings() const -> void;

    /// @brief Sends 'event' to every script and system of the world: they read it during the next update, and in the
    ///        first fixed step from then on. An event emitted in an update that could run no step (time().timeScale is 0, or
    ///        an editor paused the play) reaches no fixed step.
    template<world::Event T>
    auto emit(T event) const -> void
    {
        m_registry.events().emit(std::move(event));
    }

    /// @brief The events of type T emitted during the previous update, in the order they were emitted. In onFixedUpdate
    ///        it is those that became readable since the last fixed step instead, so each event reaches exactly one step,
    ///        whether the frame ran no step or several. What was emitted before a pause waits for the first step after it;
    ///        what is emitted in a paused update reaches none.
    /// @note A script that reads the same type in onFixedUpdate and in onUpdate gets each event in both.
    template<world::Event T>
    [[nodiscard]] auto events() const -> std::span<const T>
    {
        const auto& events = std::as_const(m_registry).events();
        return m_inFixedStep ? events.template readStep<T>() : events.template read<T>();
    }

    /// @brief Returns true if the entity has all components of type T...
    template<typename... T>
    [[nodiscard]] auto has() const -> bool
    {
        return m_registry.has<T...>(m_entity);
    }

    /// @brief Returns a reference to the entity's component of type T (it must have one)
    template<typename T>
    [[nodiscard]] auto get() const -> T&
    {
        return m_registry.get<T>(m_entity);
    }

    /// @brief Adds a component of type T to the entity and returns a reference to it
    template<typename T, typename... Args>
    auto add(Args&&... args) const -> T&
    {
        return m_registry.add<T>(m_entity, std::forward<Args>(args)...);
    }

private:
    world::Registry& m_registry;
    world::Entity m_entity;
    const platform::InputState& m_input;
    platform::Input* m_cursor;
    bool m_inFixedStep;
};

/// @brief Behavior attached to an entity, with the fixed hooks onCreate, onFixedUpdate, onUpdate and onDestroy
///
/// A script holds its entity (entity()) from attachScript on, so everything it does, in a hook or in a method of its
/// own, goes through its protected members. Another script finds it with Entity::script<T>() and calls its public
/// methods, also before its onCreate: they act on their own entity, and see the input and the events of the hook that is
/// running, whoever's it is. The members assert on a script that isn't attached, so a constructor can't use them. A
/// field named like a member hides it: with a field `quit`, the script calls `Script::quit()`.
///
/// This is deliberately narrow. A script gets no engine, renderer or window: what it needs beyond this is handed
/// to it through its own registered fields (the scene a spawner instantiates is an AssetRef field).
///
/// A script is created by its registered name (reflect::TypeRegistry::script), so its persistent state
/// belongs in registered fields: that is what a scene file saves and the editor shows. onCreate runs again after a
/// save game is restored, as after a scene load, so a script keeps in state fields (`.state = true`) whatever
/// its onCreate must not redo or must not read from the restored world: a flag that it already acted once, a value it
/// took from a component that changes at run time, and the entities it created, which a restore brings back (a script
/// that creates entities in every onCreate would double them). Anything else (cached values) is rebuilt in onCreate.
/// Register it with registerScript, which records the Script base the system needs.
///
/// A script that can't work without some component on its entity names it in its `describe`
/// (`type.template needs<audio::AudioSource>()`, reflect::TypeBuilder::needs). Then none of its hooks is called while the
/// entity lacks it, so they use the component without a check; a method that another script calls still has to check.
class Script
{
public:
    Script() = default;
    Script(const Script&) = delete;
    Script& operator=(const Script&) = delete;
    virtual ~Script() = default;

    /// @brief Called once, before the script's first onFixedUpdate or onUpdate (the entity and its other components exist)
    virtual void onCreate() {}
    /// @brief Called once per fixed step of the world, zero or more times per frame and before onUpdate, with the
    ///        step's length in seconds: for physics and gameplay that must not depend on the frame rate
    /// @note time() holds the world's time, alpha included. input() is the step input: a press is seen by the first step
    ///       after it, and by no other, whether the frame ran no step or several. events() gives each event to one step
    ///       in the same way.
    virtual void onFixedUpdate(float stepSeconds) {}
    /// @brief Called every frame with the time of the last frame in seconds
    virtual void onUpdate(float deltaSeconds) {}
    /// @brief Called once when the entity is destroyed or the scene is reset, with the entity still intact
    /// @note Only for scripts that got onCreate, and not while the entity lacks a component the script needs: a script that
    ///       must clean up without it doesn't name it in `needs`
    virtual void onDestroy() {}

    /// @name The hooks' older form, with a context. What runs the scripts calls these, and each calls the hook above
    ///       unless a script overrides it: of a hook that a script overrides in both forms, this one runs alone.
    /// @{
    virtual void onCreate(ScriptContext& context) { onCreate(); }
    virtual void onFixedUpdate(ScriptContext& context, float stepSeconds) { onFixedUpdate(stepSeconds); }
    virtual void onUpdate(ScriptContext& context, float deltaSeconds) { onUpdate(deltaSeconds); }
    virtual void onDestroy(ScriptContext& context) { onDestroy(); }
    /// @}

protected:
    /// @brief The entity the script is attached to; its components are `entity().get<T>()`
    [[nodiscard]] auto entity() const -> Entity
    {
        assert(m_entity.id() && "Cannot use a script's members: it is not attached to an entity");
        return m_entity;
    }

    /// @brief The registry of the entity's world, for the calls that take one: `physics::raycast(world(), ...)`
    [[nodiscard]] auto world() const -> world::Registry& { return entity().registry(); }

    /// @brief The keyboard, mouse and gamepad input of this frame (empty while a UI has captured it). While an
    ///        onFixedUpdate runs it is the step input instead: what is down now, and as pressed, repeated, released,
    ///        moved, scrolled and typed everything since the last fixed step, so each press reaches exactly one step.
    ///        What a UI has captured, by the press or by the step, and what happens while the time scale is 0 reach none.
    /// @note In a world without a ScriptSystem nothing is down.
    [[nodiscard]] auto input() const -> const platform::InputState&;

    /// @brief Shows, hides or captures the cursor; does nothing in a world without a window
    void setCursorMode(platform::CursorMode mode) const;

    /// @brief The world's time as of this update: frame delta, fixed step, alpha, elapsed time and counters
    [[nodiscard]] auto time() const -> const world::Time& { return world().time(); }

    /// @brief Sets the world's time scale from its next update on (World::setTimeScale): 0 pauses the simulation,
    ///        while scripts keep running with a delta of 0; what must run on while paused (a menu) reads
    ///        time().unscaledDeltaSeconds. time().timeScale reads the scale of this update.
    /// @note Does nothing, with a warning, in a registry without a World.
    void setTimeScale(float scale) const;

    /// @brief The entity with this StableId, or a null Entity of the world
    [[nodiscard]] auto find(StableId id) const -> Entity { return makeContext().find(id); }

    /// @brief The entity 'ref' names, or a null Entity of the world for none or for an ID no entity has
    [[nodiscard]] auto find(EntityRef ref) const -> Entity { return makeContext().find(ref); }

    /// @brief The first entity that has all components of type T..., or a null Entity of the world if none does
    template<typename... T>
        requires(sizeof...(T) > 0)
    [[nodiscard]] auto find() const -> Entity
    {
        auto& registry = world();
        return Entity{ registry, registry.template first<T...>() };
    }

    /// @brief Every entity that has all components of type T..., as they are now: a loop over them may create, change or
    ///        destroy them. find<T...>() gives the first of them.
    template<typename... T>
        requires(sizeof...(T) > 0)
    [[nodiscard]] auto findAll() const -> std::vector<Entity>
    {
        auto& registry = world();
        std::vector<Entity> entities;
        for (const auto entity : std::as_const(registry).template view<T...>())
            entities.push_back(Entity{ registry, world::Entity{ entity } });
        return entities;
    }

    /// @brief Creates an empty entity named 'name' at once, a root entity with 'transform' as its local transform
    auto create(std::string_view name, const Transform& transform = {}) const -> Entity;

    /// @brief Instantiates the scene or model asset 'scene' at once: a new entity, the holder, holds the instance, as a
    ///        child of 'parent' (a root entity for a null 'parent'), with 'transform' as its local transform. A model
    ///        file whose model has not published yet gives a holder without the model's entities: they arrive at the
    ///        frame's safe point once it has (serialize::PendingInstance).
    ///
    ///        The instance's scripts get onCreate the next time the scripts run (the next fixed step or onUpdate), so
    ///        what the caller sets on its entities before its hook returns is there by then. A script that spawns its
    ///        own scene in onCreate therefore spawns one more each time the scripts run.
    /// @return The holder, or a null Entity of the world after a warning if it created nothing: the world cannot spawn
    ///         (no World or no Spawner in the registry's context), 'parent' is not alive or the scene doesn't load. A
    ///         reference to it that must survive a save game is `EntityRef{ holder.get<StableId>() }`.
    /// @note References to components stay valid across the call. The GlobalTransforms of the instance are the identity
    ///       until the TransformSystem's next update, and what the systems before the scripts make (a Pose's joints, the
    ///       Transforms an Animator or a JointAttachment moves, a canvas's controls) comes with the world's next update.
    /// @note It works in onDestroy too: a holder spawned below the dying entity ends up a root entity, and one spawned
    ///       while the world is reset goes with the rest.
    auto spawn(assets::AssetId scene, Entity parent = {}, const Transform& transform = {}) const -> Entity;

    /// @brief spawn() with the ID of an asset reference: a script's AssetRef field
    template<typename T>
    auto spawn(const assets::AssetRef<T>& scene, Entity parent = {}, const Transform& transform = {}) const -> Entity
    {
        return spawn(scene.id(), parent, transform);
    }

    /// @brief Sends 'event' to every script and system of the world: they read it during the next update, and in the
    ///        first fixed step from then on. An event emitted in an update that could run no step (time().timeScale is 0, or
    ///        an editor paused the play) reaches no fixed step.
    template<world::Event T>
    void emit(T event) const
    {
        makeContext().emit(std::move(event));
    }

    /// @brief The events of type T emitted during the previous update, in the order they were emitted. While the world
    ///        runs a fixed step it is those that became readable since the last one instead (Events::readCurrent), so each
    ///        event reaches exactly one step, whether the frame ran no step or several. What was emitted before a pause
    ///        waits for the first step after it; what is emitted in a paused update reaches none.
    /// @note A script that reads the same type in onFixedUpdate and in onUpdate gets each event in both, and so does one
    ///       that reads it in an onCreate called just before its first fixed step, and in that step.
    template<world::Event T>
    [[nodiscard]] auto events() const -> std::span<const T>
    {
        return std::as_const(world()).events().template readCurrent<T>();
    }

    /// @brief Saves the world and the game state to the save slot 'slot' (checkSlotName) at the start of the next update,
    ///        after the changes queued before it (Entity::destroy): a deferred command, through the SaveGames in the
    ///        registry's context. The world then gets a SaveGameFinished, read in the update after.
    /// @note A load asked for in the same update (loadGame) runs first, at the frame's safe point, and its reset throws
    ///       the queued save away: the save is answered with SaveGameFinished { ok = false, message = "dropped by a
    ///       load" } in the restored world. A bad slot name, or a world that cannot save (no World or no SaveGames in
    ///       the registry's context), is answered with a SaveGameFinished that failed in the next update.
    void saveGame(std::string_view slot) const;

    /// @brief Replaces the world with the save game in the save slot 'slot' (checkSlotName) at the frame's next safe
    ///        point, never during an update: every entity and script goes, this one included. Game state (gameState)
    ///        gets its saved values back, player data stays as it is. The world then gets a SaveGameFinished, after a
    ///        load in the restored world. A missing or damaged save game leaves the world and the game state as they
    ///        are, with a SaveGameFinished that failed.
    /// @note A later loadGame for the same world before the safe point replaces this one. A bad slot name, or a world
    ///       that cannot load (no World or no SaveGames in the registry's context), is answered with a
    ///       SaveGameFinished that failed in the next update.
    void loadGame(std::string_view slot) const;

    /// @brief Replaces the world's entities with the scene file (or model file) 'scene' at the frame's next safe point,
    ///        never during an update: every entity and script goes, this one included. The world then gets a
    ///        SceneChangeFinished, after a change in the new scene. An ID the project has no scene under leaves the
    ///        world as it is, and a file that doesn't load leaves it empty, both with a SceneChangeFinished that
    ///        failed. The time scale goes back to 1; the cursor mode stays, and the world's elapsed time and steps run
    ///        on, so a script that waits counts from its own start.
    ///
    ///        To start the scene again: `if (const auto current = scene()) loadScene(*current);`
    /// @note A later loadScene for the same world before the safe point replaces this one. The old scene's queued saves
    ///       and its loadGame are dropped without an answer, and so is what a script asks for in its onDestroy while the
    ///       world is emptied. In the editor the file is read as last saved, without the open document's unsaved edits.
    ///       Does nothing, with a warning, in a world without SceneChanges in its registry's context.
    void loadScene(assets::AssetId scene) const;

    /// @brief loadScene() with the ID of an asset reference: a script's AssetRef field
    template<typename T>
    void loadScene(const assets::AssetRef<T>& scene) const
    {
        loadScene(scene.id());
    }

    /// @brief The scene file the world was last loaded from; none for a world built from a description, one a save
    ///        game was loaded into (it doesn't record its scene) and an editor document never saved
    [[nodiscard]] auto scene() const -> std::optional<assets::AssetId>;

    /// @brief Asks to end the game at the frame's next safe point: the runtime exits after that frame, the editor stops
    ///        play. A scene change asked for in the same frame is refused.
    /// @note Does nothing, with a warning, in a world without SceneChanges in its registry's context.
    void quit() const;

    /// @brief The game's one instance of T (registerGameState), which every world shares and a scene change leaves alone:
    ///        read and write it directly. A save game keeps its registered fields. T must be registered as game
    ///        state, and the world needs a GameState in its registry's context (the engine's worlds have it).
    /// @note Ask for it again where it is used instead of keeping the reference: GameState::reset replaces the instance.
    template<typename T>
    [[nodiscard]] auto gameState() const -> T&
    {
        return makeContext().template gameState<T>();
    }

    /// @brief The game's one instance of T (registerPlayerData), which outlasts the run: read and write it directly, then
    ///        ask for its file to be written (savePlayerData). A change that isn't saved ends with the run, or with the
    ///        play in the editor. T must be registered as player data, and the world needs a GameState in its registry's
    ///        context (the engine's worlds have it).
    /// @note As with gameState, ask for it again where it is used instead of keeping the reference.
    template<typename T>
    [[nodiscard]] auto playerData() const -> T&
    {
        return makeContext().template playerData<T>();
    }

    /// @brief Writes the player data T to its file at the frame's next safe point, as it is then: once, however often it
    ///        was asked for. The world then gets a PlayerDataSaved. Ask when the data matters (the end of a run): what was
    ///        saved survives a crash.
    /// @note The files are written before the safe point's quits, scene changes and loads: a world that changes its scene
    ///       in the same frame loses the PlayerDataSaved, but the file is written, and so it is after a quit or the
    ///       window's close button. What a script asks for in its onDestroy is written too, but not once the run has ended
    ///       and the engine goes. In a world that cannot save (no World or no PlayerDataSaves in the registry's context)
    ///       the PlayerDataSaved that failed comes in the next update.
    template<typename T>
    void savePlayerData() const
    {
        makeContext().template savePlayerData<T>();
    }

    /// @brief Applies the player's settings (the engine's player data PlayerSettings, aegis.game), as they are then, at the
    ///        frame's next safe point: the window's mode, the present mode, the frame limit and the buses' volumes. An
    ///        options menu changes `playerData<PlayerSettings>()`, applies, and saves with
    ///        `savePlayerData<PlayerSettings>()`, which applying doesn't do. A scene change or load asked for in the same
    ///        frame doesn't drop it.
    /// @note Does nothing in the editor, whose window, timing and volumes are not the player's, and headless it applies only
    ///       the volumes. In a world without PlayerSettingsRequests in its registry's context it does nothing but warn.
    void applyPlayerSettings() const;

    /// @brief Replaces the inputs of the input action 'name' at the frame's next safe point, for every world:
    ///        'sources' is its whole list, so a menu that changes one slot passes the others too
    ///        (`input().map().action(name)`; actionNames lists the actions). A menu that asks for a key reads it with
    ///        `input().firstPressed()`. One input may serve several actions. The runtime keeps the actions and axes that
    ///        differ from the project's in `input.json` beside the save games, for its next run; in the editor a change
    ///        lasts until the next play. A scene change or load asked for in the same frame doesn't drop it.
    /// @note An unknown name, or an input without a name (platform::inputSourceName), changes nothing but logs a warning,
    ///       and so does any call in a world without InputBindingRequests in its registry's context.
    void setActionBindings(std::string_view name, std::vector<platform::InputSource> sources) const;

    /// @brief setActionBindings() for the bindings of the input axis 'name' (`input().map().axis(name)`). Keep the 'scale'
    ///        of a binding whose inputs change: -1 inverts a stick.
    /// @note Refused too: a gamepad axis in a pair, and a scale that is 0 or not finite.
    void setAxisBindings(std::string_view name, std::vector<platform::AxisBinding> bindings) const;

    /// @brief Gives every input action and axis the project's bindings again at the frame's next safe point, and removes
    ///        the player's `input.json`, which a run that keeps no bindings (the editor's) leaves alone
    void resetInputBindings() const;

private:
    friend auto attachScript(world::Registry& registry, const reflect::TypeRegistry& types, world::Entity entity, std::string_view name)
        -> std::expected<Script*, reflect::Error>;

    /// @brief The context of its entity with the input that is current now, which most members call
    /// @note It asks the registry for the ScriptSystem each time: a script may be attached before the system is added.
    [[nodiscard]] auto makeContext() const -> ScriptContext;

    Entity m_entity; // Null until attachScript binds it
};

/// @brief A script attached to an entity
struct ScriptEntry
{
    enum class State : std::uint8_t
    {
        Attached,  // onCreate not called yet
        Created,   // Running
        Destroyed, // onDestroy was called (or the script never ran)
    };

    /// @brief A component the script needs on its entity to run (reflect::TypeBuilder::needs)
    struct Need
    {
        std::string component;                                      // Its registered name
        std::function<void*(world::Registry&, world::Entity)> find; // Its world::ComponentStorage::find
        bool warned{ false };                                       // The ScriptSystem logged that the entity lacks it
    };

    std::string name; // Its registered name
    std::shared_ptr<Script> script;
    void* object{ nullptr }; // The script as its registered type: the address its TypeInfo's fields take
    State state{ State::Attached };
    std::vector<Need> needs;
};

/// @brief The scripts of an entity, in attach order. The ScriptSystem runs them.
/// @note The scripts end with the entity: Registry::destroy and World::reset call onDestroy first.
struct Scripts
{
    Scripts() = default;
    Scripts(const Scripts&) = delete;
    Scripts(Scripts&&) = default;
    auto operator=(const Scripts&) -> Scripts& = delete;
    auto operator=(Scripts&&) -> Scripts& = default;

    std::vector<ScriptEntry> entries;
};

/// @brief What Entity::script<T>() calls, which finds it by argument-dependent lookup: the first script attached to
///        'entity' that is a T or derives from it, or null
template<class T>
    requires std::derived_from<T, Script>
[[nodiscard]] auto findScript(const Entity& entity, std::type_identity<T>) -> T*
{
    if (const auto* scripts = entity.tryGet<Scripts>())
    {
        for (const auto& entry : scripts->entries)
        {
            if (auto* found = dynamic_cast<T*>(entry.script.get()))
                return found;
        }
    }
    return nullptr;
}
}

export namespace aegis::scripting
{
/// @brief Registers T as a script named `name` (see reflect::TypeRegistry::script) and records its Script
///        base, and that the components it needs must have a world::ComponentStorage. T declares its persistent fields with AEGIS_FIELD (aegis/reflect/field.h), or add them to the builder it
///        returns.
template<class T>
    requires std::derived_from<T, Script>
[[nodiscard]] auto registerScript(reflect::TypeRegistry& types, std::string_view name) -> std::expected<reflect::TypeBuilder<T>, reflect::Error>
{
    auto builder = types.script<T>(name);
    if (builder)
        builder->template base<Script>().template neededAttachment<world::ComponentStorage>();
    return builder;
}

/// @brief Attaches a new script, created by its registered name, to the entity
/// @return The script (owned by the entity's Scripts component), or an error if the name is not
///         registered (UnknownType), is no script (WrongCategory), cannot be created or needs a component that is not
///         registered with a world::ComponentStorage (UnknownType)
/// @note The entity may lack what the script needs: the script then waits for it (ScriptSystem).
/// @note onCreate runs when the ScriptSystem next updates (or at World::begin), not here. The script holds its entity
///       from here on, so its methods can be called before that.
auto attachScript(world::Registry& registry, const reflect::TypeRegistry& types, world::Entity entity, std::string_view name)
    -> std::expected<Script*, reflect::Error>;
}
