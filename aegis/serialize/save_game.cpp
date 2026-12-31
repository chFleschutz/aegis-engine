module aegis.serialize;
import std;
import aegis.core;
import aegis.reflect;
import aegis.scripting;
import aegis.world;

namespace aegis::serialize
{
namespace
{
using reflect::Node;
using namespace detail;

constexpr std::string_view saveGameType{ "SaveGame" };

// A number of the time as files write it: the shortest text that reads back as the same value.
template<typename T>
auto numberNode(T value) -> Node
{
    return Node::makeNumber(std::format("{}", value));
}

// A member of "time": a number that reads whole into `T` (a count) or a finite value of at least 0.
template<typename T>
auto readNumber(const Node& time, std::string_view key) -> std::expected<T, Error>
{
    auto node = required(time, key, Node::Kind::Number, "the time");
    if (!node)
        return std::unexpected{ node.error() };
    const std::string& text = (*node)->text;
    T value{};
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    bool valid = result.ec == std::errc{} && result.ptr == text.data() + text.size();
    if constexpr (std::is_floating_point_v<T>)
        valid = valid && std::isfinite(value) && value >= T{ 0 };
    if (!valid)
    {
        return makeError(ErrorCode::InvalidData,
            std::format("the time's \"{}\" must be {}, not {}", key, std::is_floating_point_v<T> ? "a number of at least 0" : "a whole number of at least 0", text),
            (*node)->line);
    }
    return value;
}

auto readTime(const Node& root) -> std::expected<SaveGameTime, Error>
{
    static constexpr auto keys = std::to_array<std::string_view>({ "elapsedSeconds", "frame", "steps", "stepRemainder", "timeScale" });
    auto time = required(root, "time", Node::Kind::Object, "the save game");
    if (!time)
        return std::unexpected{ time.error() };
    if (auto checked = checkKeys(**time, keys, "the time"); !checked)
        return std::unexpected{ checked.error() };

    auto elapsed = readNumber<double>(**time, "elapsedSeconds");
    if (!elapsed)
        return std::unexpected{ elapsed.error() };
    auto frame = readNumber<std::uint64_t>(**time, "frame");
    if (!frame)
        return std::unexpected{ frame.error() };
    auto steps = readNumber<std::uint64_t>(**time, "steps");
    if (!steps)
        return std::unexpected{ steps.error() };
    auto remainder = readNumber<double>(**time, "stepRemainder");
    if (!remainder)
        return std::unexpected{ remainder.error() };
    auto scale = readNumber<float>(**time, "timeScale");
    if (!scale)
        return std::unexpected{ scale.error() };
    return SaveGameTime{ .elapsedSeconds = *elapsed, .frame = *frame, .steps = *steps, .stepRemainder = *remainder, .timeScale = *scale };
}

auto stateName(const SceneComponent& state) -> const std::string&
{
    return state.type->name;
}

// Whether `entity` holds a scene instance.
auto isHolder(const SaveGameEntity& entity) -> bool
{
    return std::ranges::any_of(entity.entity.components, [](const SceneComponent& component) { return component.type->type == typeid(SceneInstance); });
}

// An entity's "member" and "pending", which a scene file's entity does not have.
auto readMembership(const Node& node, SaveGameEntity& entity) -> std::expected<void, Error>
{
    auto member = optional(node, "member", Node::Kind::Object);
    if (!member)
        return std::unexpected{ member.error() };
    if (*member)
    {
        static constexpr auto keys = std::to_array<std::string_view>({ "holder", "localId" });
        if (auto checked = checkKeys(**member, keys, "a member"); !checked)
            return std::unexpected{ checked.error() };
        auto holderNode = required(**member, "holder", Node::Kind::String, "a member");
        if (!holderNode)
            return std::unexpected{ holderNode.error() };
        auto holder = parseId(**holderNode, "a member's \"holder\"");
        if (!holder)
            return std::unexpected{ holder.error() };
        auto localNode = required(**member, "localId", Node::Kind::String, "a member");
        if (!localNode)
            return std::unexpected{ localNode.error() };
        auto localId = parseId(**localNode, "a member's \"localId\"");
        if (!localId)
            return std::unexpected{ localId.error() };
        entity.member = InstanceMember{ .holder = *holder, .localId = *localId };
    }

    auto pending = optional(node, "pending", Node::Kind::Bool);
    if (!pending)
        return std::unexpected{ pending.error() };
    if (*pending)
    {
        if (!isHolder(entity))
            return makeError(ErrorCode::InvalidData, "only an entity with a SceneInstance is pending", (*pending)->line);
        entity.pending = (*pending)->boolean;
    }
    return {};
}

// Every member's holder is an entity of the save game with a SceneInstance.
auto checkMembers(const std::vector<SaveGameEntity>& entities) -> std::expected<void, Error>
{
    std::unordered_map<std::uint64_t, const SaveGameEntity*> byId;
    for (const SaveGameEntity& entity : entities)
        byId.emplace(entity.entity.id, &entity);
    for (const SaveGameEntity& entity : entities)
    {
        if (!entity.member)
            continue;
        const auto holder = byId.find(entity.member->holder);
        if (holder == byId.end() || !isHolder(*holder->second))
        {
            return makeError(ErrorCode::MissingEntity,
                std::format("the holder {} of the member {} is not {}", formatId(entity.member->holder), formatId(entity.entity.id),
                    holder == byId.end() ? "in the save game" : "an entity with a SceneInstance"),
                entity.entity.line);
        }
    }
    return {};
}

// The "gameState" of a save game, sorted by type name.
auto readGameState(const Node& root, const reflect::TypeRegistry& types, const TypeVersions& versions) -> std::expected<std::vector<SceneComponent>, Error>
{
    auto saved = required(root, "gameState", Node::Kind::Object, "the save game");
    if (!saved)
        return std::unexpected{ saved.error() };
    std::vector<SceneComponent> gameState;
    for (const Node& entry : (*saved)->items)
    {
        auto type = resolveType(types, versions, entry, reflect::TypeCategory::GameState);
        if (!type)
            return std::unexpected{ std::move(type.error()) };
        const auto& [info, version] = *type;
        if (scripting::isPlayerData(*info))
            return makeError(ErrorCode::InvalidData, std::format("'{}' is player data, which no save game holds", info->name), entry.line);
        if (std::ranges::contains(gameState, info, &SceneComponent::type))
            return makeError(ErrorCode::InvalidData, std::format("the game state has '{}' twice", info->name), entry.line);
        auto state = readComponent(*info, version, entry, true);
        if (!state)
            return std::unexpected{ std::move(state.error()) };
        state->fields = orderedFields(*state); // A field others depend on is set before them, wherever the file has it
        gameState.push_back(std::move(*state));
    }
    std::ranges::sort(gameState, {}, stateName);
    return gameState;
}

// A new instance of each type of `gameState` with its saved fields, the others at their defaults: what the store gets
// once nothing can fail any more.
auto createGameState(const std::vector<SceneComponent>& gameState) -> std::expected<std::vector<std::shared_ptr<void>>, Error>
{
    std::vector<std::shared_ptr<void>> created;
    for (const SceneComponent& saved : gameState)
    {
        auto object = saved.type->create();
        if (!object)
            return makeError(ErrorCode::UnknownType, object.error(), std::format("cannot create '{}'", saved.type->name), saved.fields.line);
        if (auto loaded = loadFields(saved, object->get()); !loaded)
            return std::unexpected{ std::move(loaded.error()) };
        created.push_back(std::move(*object));
    }
    return created;
}

// Gives `target`, the store's instance of `type`, every field of `source`. It stays the same instance: the game may
// hold a pointer to it, which only GameState::reset ends.
void copyFields(const reflect::TypeInfo& type, const void* source, void* target)
{
    // The inactive ones first: a setter may switch the object to the state its field belongs to, which the active ones,
    // their controller among them, then set right
    for (const bool active : { false, true })
    {
        for (const reflect::FieldInfo& field : type.fields)
        {
            if (type.isActive(source, field) != active)
                continue;
            // `source` took the saved values already, so only a default can be refused here
            if (auto set = field.setter(target, field.getter(source)); !set)
                log::warn("The game state's '{}.{}' keeps its value: {}", type.name, field.name, reflect::describe(set.error()));
        }
    }
}

// Destroys the entities a restore created when it fails, in reverse order.
class Rollback
{
public:
    explicit Rollback(world::Registry& registry) :
        m_registry{ registry }
    {
    }
    Rollback(const Rollback&) = delete;
    auto operator=(const Rollback&) -> Rollback& = delete;
    ~Rollback()
    {
        for (auto it = m_created.rbegin(); it != m_created.rend(); ++it)
            m_registry.destroyKeepingChildren(*it);
    }

    void add(world::Entity entity) { m_created.push_back(entity); }
    void commit() { m_created.clear(); }

private:
    world::Registry& m_registry;
    std::vector<world::Entity> m_created;
};
}

auto saveGameMigrations() -> const FileMigrations&
{
    static const FileMigrations migrations{
        // Version 2 added the game state: none in an older file, so a restore leaves it as it is
        { 1, [](Node& root) -> std::expected<void, Error> {
             root.set("gameState", Node::makeObject());
             return {};
         } },
    };
    return migrations;
}

auto parseSaveGame(std::string_view text, const reflect::TypeRegistry& types) -> std::expected<SaveGame, Error>
{
    static constexpr auto keys = std::to_array<std::string_view>({ "type", "id", "version", "types", "time", "gameState", "entities" });
    static constexpr auto entityKeys = std::to_array<std::string_view>({ "member", "pending" });

    auto root = parseJson(text);
    if (!root)
        return std::unexpected{ root.error() };
    if (auto header = readHeader(*root, saveGameType, saveGameVersion, keys, saveGameMigrations(), true); !header)
        return std::unexpected{ header.error() };
    auto versions = readTypeTable(*root, types, "the save game");
    if (!versions)
        return std::unexpected{ versions.error() };

    SaveGame saveGame;
    auto time = readTime(*root);
    if (!time)
        return std::unexpected{ time.error() };
    saveGame.time = *time;
    auto gameState = readGameState(*root, types, *versions);
    if (!gameState)
        return std::unexpected{ std::move(gameState.error()) };
    saveGame.gameState = std::move(*gameState);

    auto entityList = required(*root, "entities", Node::Kind::Array, "the save game");
    if (!entityList)
        return std::unexpected{ entityList.error() };
    std::vector<const Node*> childLists; // Each entity's "children" node, for the lines of errors about them
    std::unordered_set<std::uint64_t> ids;
    for (const Node& node : (*entityList)->items)
    {
        auto entity = readEntity(node, types, *versions, entityKeys, true);
        if (!entity)
            return std::unexpected{ entity.error() };
        if (!ids.insert(entity->id).second)
            return makeError(ErrorCode::DuplicateEntity, std::format("the entity {} is listed twice", formatId(entity->id)), entity->line);
        SaveGameEntity saved{ .entity = std::move(*entity) };
        if (auto read = readMembership(node, saved); !read)
            return std::unexpected{ read.error() };
        childLists.push_back(node.find("children"));
        saveGame.entities.push_back(std::move(saved));
    }

    std::vector<SceneEntity> hierarchy;
    hierarchy.reserve(saveGame.entities.size());
    for (const SaveGameEntity& entity : saveGame.entities)
        hierarchy.push_back(SceneEntity{ .id = entity.entity.id, .children = entity.entity.children, .line = entity.entity.line });
    if (auto checked = checkHierarchy(hierarchy, childLists); !checked)
        return std::unexpected{ checked.error() };
    if (auto checked = checkMembers(saveGame.entities); !checked)
        return std::unexpected{ checked.error() };

    std::ranges::sort(saveGame.entities, {}, [](const SaveGameEntity& entity) { return entity.entity.id; });
    return saveGame;
}

auto writeSaveGame(const SaveGame& saveGame) -> std::expected<std::string, Error>
{
    std::map<std::string, std::uint32_t> typeVersions;
    for (const SaveGameEntity& entity : saveGame.entities)
        addTypeVersions(entity.entity, typeVersions);
    for (const SceneComponent& state : saveGame.gameState)
        typeVersions.emplace(state.type->name, state.type->version);

    Node root = writeHeader(saveGameType, 0, saveGameVersion);
    Node& table = root.add("types", Node::makeObject());
    for (const auto& [name, version] : typeVersions)
        table.add(name, Node::makeNumber(std::to_string(version)));

    Node& time = root.add("time", Node::makeObject());
    time.add("elapsedSeconds", numberNode(saveGame.time.elapsedSeconds));
    time.add("frame", numberNode(saveGame.time.frame));
    time.add("steps", numberNode(saveGame.time.steps));
    time.add("stepRemainder", numberNode(saveGame.time.stepRemainder));
    time.add("timeScale", numberNode(saveGame.time.timeScale));

    std::vector<const SceneComponent*> states;
    for (const SceneComponent& state : saveGame.gameState)
        states.push_back(&state);
    std::ranges::sort(states, {}, [](const SceneComponent* state) { return std::string_view{ stateName(*state) }; });
    Node& gameState = root.add("gameState", Node::makeObject());
    for (const SceneComponent* state : states)
        gameState.add(state->type->name, orderedFields(*state));

    std::vector<const SaveGameEntity*> sorted;
    for (const SaveGameEntity& entity : saveGame.entities)
        sorted.push_back(&entity);
    std::ranges::sort(sorted, {}, [](const SaveGameEntity* entity) { return entity->entity.id; });

    Node& entities = root.add("entities", Node::makeArray());
    for (const SaveGameEntity* entity : sorted)
    {
        Node& node = entities.push(entityNode(entity->entity));
        if (entity->member)
        {
            Node& member = node.add("member", Node::makeObject());
            member.add("holder", Node::makeString(formatId(entity->member->holder)));
            member.add("localId", Node::makeString(formatId(entity->member->localId)));
        }
        if (entity->pending)
            node.add("pending", Node::makeBool(true));
    }
    return writeJson(root);
}

auto snapshot(world::World& world, const reflect::TypeRegistry& types) -> std::expected<SaveGame, Error>
{
    world.snapshotSystems();

    world::Registry& registry = world.registry();
    const auto stored = storedComponents(types);
    SaveGame saveGame;
    for (const auto handle : registry.view<StableId>())
    {
        const world::Entity entity{ handle };
        auto saved = saveEntity(registry, types, stored, entity, true);
        if (!saved)
            return std::unexpected{ std::move(saved.error()) };
        SaveGameEntity captured{ .entity = std::move(*saved), .pending = registry.has<PendingInstance>(entity) };
        if (registry.has<InstanceMember>(entity))
            captured.member = registry.get<InstanceMember>(entity);
        saveGame.entities.push_back(std::move(captured));
    }
    std::ranges::sort(saveGame.entities, {}, [](const SaveGameEntity& entity) { return entity.entity.id; });

    const world::Time& time = world.time();
    saveGame.time = SaveGameTime{
        .elapsedSeconds = time.elapsedSeconds,
        .frame = time.frame,
        .steps = time.steps,
        .stepRemainder = world.fixedStep().remainder(),
        .timeScale = world.timeScale(),
    };

    if (auto* store = registry.context<scripting::GameState>())
    {
        std::expected<void, Error> captured;
        store->forEach([&](const reflect::TypeInfo& type, void* object) {
            if (!captured || scripting::isPlayerData(type))
                return;
            if (auto state = saveFields(type, object, true))
                saveGame.gameState.push_back(std::move(*state));
            else
                captured = std::unexpected{ std::move(state.error()) };
        });
        if (!captured)
            return std::unexpected{ std::move(captured.error()) };
        std::ranges::sort(saveGame.gameState, {}, stateName);
    }
    return saveGame;
}

auto restore(world::World& world, const reflect::TypeRegistry& types, const SaveGame& saveGame, const PrepareComponent& prepare) -> std::expected<void, Error>
{
    world::Registry& registry = world.registry();
    if (registry.entityCount() > 0)
        return makeError(ErrorCode::NotEmpty, "a save game is restored only into a world without entities");
    if (auto checked = checkMembers(saveGame.entities); !checked)
        return checked;
    const auto gameState = createGameState(saveGame.gameState);
    if (!gameState)
        return std::unexpected{ gameState.error() };

    Rollback rollback{ registry };
    std::vector<bool> applied; // No holder's overrides: a member's values are its own
    for (const SaveGameEntity& saved : saveGame.entities)
    {
        const std::uint64_t id = saved.entity.id;
        const world::Entity entity = registry.createWithId(id, saved.entity.name);
        if (!entity)
            return makeError(ErrorCode::DuplicateEntity, std::format("the world already has an entity {}", formatId(id)), saved.entity.line);
        rollback.add(entity);
        if (saved.member)
            registry.add<InstanceMember>(entity, *saved.member);
        if (auto added = addComponents(registry, types, prepare, saved.entity, entity, id, {}, applied, nullptr); !added)
            return added;
        if (saved.pending && registry.has<SceneInstance>(entity))
            registry.add<PendingInstance>(entity);
    }

    for (const SaveGameEntity& saved : saveGame.entities)
    {
        const world::Entity parent = registry.find(StableId{ saved.entity.id });
        for (const std::uint64_t childId : saved.entity.children)
        {
            const world::Entity child = registry.find(StableId{ childId });
            if (!child)
                return makeError(ErrorCode::MissingEntity, std::format("the child {} is not in the save game", formatId(childId)), saved.entity.line);
            if (registry.parent(child))
                return makeError(ErrorCode::DuplicateEntity, std::format("{} is listed as a child twice", formatId(childId)), saved.entity.line);
            if (!registry.addChild(parent, child))
                return makeError(ErrorCode::Cycle, std::format("{} is its own ancestor", formatId(saved.entity.id)), saved.entity.line);
        }
    }

    rollback.commit();
    world::Time time;
    time.elapsedSeconds = saveGame.time.elapsedSeconds;
    time.frame = saveGame.time.frame;
    time.steps = saveGame.time.steps;
    time.timeScale = saveGame.time.timeScale;
    world.restoreTime(time, saveGame.time.stepRemainder);

    if (auto* store = registry.context<scripting::GameState>())
    {
        for (const auto& [saved, created] : std::views::zip(saveGame.gameState, *gameState))
        {
            void* object = store->find(saved.type->type);
            if (!object)
                continue; // Registered after the store was made
            copyFields(*saved.type, created.get(), object);
            if (prepare)
                prepare(*saved.type, object);
        }
    }
    return {};
}
}
