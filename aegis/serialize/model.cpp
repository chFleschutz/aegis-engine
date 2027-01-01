module aegis.serialize;
import std;
import aegis.animation;
import aegis.assets.data;
import aegis.reflect;
import aegis.world;

namespace aegis::serialize
{
namespace
{
using namespace detail;

// The component types of a model's scene; the animation ones are only looked up for a skinned model.
struct ModelTypes
{
    const reflect::TypeInfo* transform{ nullptr };
    const reflect::TypeInfo* meshRenderer{ nullptr };
    const reflect::TypeInfo* pose{ nullptr };
    const reflect::TypeInfo* animator{ nullptr };
    const reflect::TypeInfo* skinnedMeshRenderer{ nullptr };
    const reflect::TypeInfo* jointAttachment{ nullptr };
};

// Builds the entities of one model scene, keyed like sub-assets.
class ModelSceneBuilder
{
public:
    ModelSceneBuilder(const ModelTypes& types, const ModelEntityId& entityId, assets::SubAssetKeys& keys) :
        m_types{ types },
        m_entityId{ entityId },
        m_keys{ keys }
    {
    }

    // The key of the node `position` (its index among the model's nodes) called `name`.
    auto nodeKey(std::string_view name, std::size_t position) -> std::expected<std::string, Error>
    {
        auto key = m_keys.name(assets::SubAssetKeys::entityType, name, position);
        if (!key)
            return makeError(ErrorCode::InvalidData, std::format("node {}: {}", position, key.error().message));
        return std::move(*key);
    }

    // The key of the Pose entity of the skeleton `position` called `name`.
    auto poseKey(std::string_view name, std::size_t position) -> std::expected<std::string, Error>
    {
        auto key = m_keys.name(assets::SubAssetKeys::poseEntityType, name, position);
        if (!key)
            return makeError(ErrorCode::InvalidData, std::format("skeleton {}: {}", position, key.error().message));
        return std::move(*key);
    }

    // Adds the entity `key` and returns its index in entities().
    auto add(const std::string& key, std::string name, const Transform& transform) -> std::expected<std::size_t, Error>
    {
        m_entities.push_back(SceneEntity{ .id = m_entityId(key), .name = std::move(name) });
        if (auto added = addComponent(m_entities.size() - 1, *m_types.transform, transform); !added)
            return std::unexpected{ std::move(added.error()) };
        return m_entities.size() - 1;
    }

    auto addChild(std::size_t parent, std::size_t child) -> void { m_entities[parent].children.push_back(m_entities[child].id); }

    // The local ID of the entity `index`.
    auto id(std::size_t index) const -> std::uint64_t { return m_entities[index].id; }

    // Adds `component`, of the type `type`, to the entity `index`, whose components stay sorted by type name.
    template<class T>
    auto addComponent(std::size_t index, const reflect::TypeInfo& type, const T& component) -> std::expected<void, Error>
    {
        auto saved = saveFields(type, &component);
        if (!saved)
            return std::unexpected{ std::move(saved.error()) };
        auto& components = m_entities[index].components;
        const auto at = std::ranges::upper_bound(components, std::string_view{ type.name }, {}, [](const SceneComponent& c) { return std::string_view{ c.type->name }; });
        components.insert(at, std::move(*saved));
        return {};
    }

    // Draws `mesh` on the entity `index` (keyed `key`): one primitive on the entity itself, several on child
    // entities. With `pose`, the local ID of the entity of its skeleton's Pose, the mesh is skinned.
    auto attachMesh(std::size_t index, const std::string& key, const assets::ModelGpuMesh& mesh, std::optional<std::uint64_t> pose)
        -> std::expected<void, Error>
    {
        if (mesh.primitives.size() == 1)
            return addRenderer(index, mesh.primitives[0], pose);
        const std::string name = m_entities[index].name;
        for (std::size_t sub = 0; sub < mesh.primitives.size(); ++sub)
        {
            auto child = add(assets::SubAssetKeys::withIndex(key, sub), std::format("{}_Submesh_{}", name, sub), Transform{});
            if (!child)
                return std::unexpected{ std::move(child.error()) };
            if (auto added = addRenderer(*child, mesh.primitives[sub], pose); !added)
                return added;
            addChild(index, *child);
        }
        return {};
    }

    // The scene `id` of the entities, sorted by ID.
    auto finish(std::uint64_t id) && -> std::expected<Scene, Error>
    {
        Scene scene{ .id = id, .entities = std::move(m_entities) };
        std::ranges::sort(scene.entities, {}, &SceneEntity::id);
        const auto repeated = std::ranges::adjacent_find(scene.entities, {}, &SceneEntity::id);
        if (repeated != scene.entities.end())
            return makeError(ErrorCode::DuplicateEntity, std::format("the model's entity ID {} is given twice", formatId(repeated->id)));
        return scene;
    }

private:
    auto addRenderer(std::size_t index, const assets::ModelGpuPrimitive& primitive, std::optional<std::uint64_t> pose) -> std::expected<void, Error>
    {
        if (pose)
        {
            const animation::SkinnedMeshRenderer renderer{ .mesh = primitive.mesh, .material = primitive.material, .pose = EntityRef{ StableId{ *pose } } };
            return addComponent(index, *m_types.skinnedMeshRenderer, renderer);
        }
        return addComponent(index, *m_types.meshRenderer, MeshRenderer{ .mesh = primitive.mesh, .material = primitive.material });
    }

    const ModelTypes& m_types;
    const ModelEntityId& m_entityId;
    assets::SubAssetKeys& m_keys;
    std::vector<SceneEntity> m_entities;
};

// Per skeleton of `model`, the node that parents its root joints, whose entity its Pose goes on (none: the model's
// root). Fails with InvalidData if a skeleton's root joints have different parents, or a parent that is a joint itself
// (of another skeleton), which gets no entity.
auto poseNodes(const assets::Model& model) -> std::expected<std::vector<std::optional<std::uint32_t>>, Error>
{
    std::vector<std::optional<std::uint32_t>> poseNodes;
    for (const auto& skeleton : model.skeletons)
    {
        const std::unordered_set<std::uint32_t> joints{ skeleton.jointNodes.begin(), skeleton.jointNodes.end() };
        std::optional<std::optional<std::uint32_t>> parentOfRoots; // Set by the first root joint
        for (const auto node : skeleton.jointNodes)
        {
            const auto parent = model.nodes.at(node).parent;
            bool root = true; // Whether no ancestor is a joint of the skeleton
            for (auto ancestor = parent; ancestor && root; ancestor = model.nodes.at(*ancestor).parent)
                root = !joints.contains(*ancestor);
            if (!root)
                continue;
            if (parentOfRoots && *parentOfRoots != parent)
                return makeError(ErrorCode::InvalidData, std::format("the root joints of skeleton '{}' have different parent nodes; its Pose needs one", skeleton.name));
            parentOfRoots = parent;
        }
        const auto poseNode = parentOfRoots.value_or(std::nullopt);
        if (poseNode && model.nodes.at(*poseNode).joint)
        {
            return makeError(ErrorCode::InvalidData, std::format("the root joints of skeleton '{}' are children of '{}', a joint of another skeleton; its Pose needs a node that is no joint",
                                                         skeleton.name, model.nodes.at(*poseNode).name));
        }
        poseNodes.push_back(poseNode);
    }
    return poseNodes;
}

auto findTypes(const reflect::TypeRegistry& types, bool skinned) -> std::expected<ModelTypes, Error>
{
    const ModelTypes found{
        .transform = types.find<Transform>(),
        .meshRenderer = types.find<MeshRenderer>(),
        .pose = skinned ? types.find<animation::Pose>() : nullptr,
        .animator = skinned ? types.find<animation::Animator>() : nullptr,
        .skinnedMeshRenderer = skinned ? types.find<animation::SkinnedMeshRenderer>() : nullptr,
        .jointAttachment = skinned ? types.find<animation::JointAttachment>() : nullptr,
    };
    if (!found.transform || !found.meshRenderer)
        return makeError(ErrorCode::UnknownType, "a model's scene needs Transform and MeshRenderer to be registered");
    if (skinned && (!found.pose || !found.animator || !found.skinnedMeshRenderer || !found.jointAttachment))
        return makeError(ErrorCode::UnknownType, "a skinned model's scene needs Pose, Animator, SkinnedMeshRenderer and JointAttachment to be registered");
    return found;
}
}

auto modelScene(const assets::Model& model, std::uint64_t id, const reflect::TypeRegistry& types, const ModelEntityId& entityId, assets::SubAssetKeys& keys)
    -> std::expected<Scene, Error>
{
    const auto modelTypes = findTypes(types, !model.skeletons.empty());
    if (!modelTypes)
        return std::unexpected{ modelTypes.error() };
    const auto poseNodesOf = poseNodes(model);
    if (!poseNodesOf)
        return std::unexpected{ poseNodesOf.error() };

    ModelSceneBuilder builder{ *modelTypes, entityId, keys };
    std::vector<std::size_t> poseEntities(model.skeletons.size()); // Of each skeleton
    // Adds the Pose entities of the skeletons whose root joints `node` (none: the root) parents, to its entity `index`:
    // the entity itself for one skeleton, a child per skeleton for several.
    const auto addPoses = [&](std::optional<std::uint32_t> node, std::size_t index) -> std::expected<void, Error> {
        std::vector<std::size_t> skeletons;
        for (std::size_t s = 0; s < model.skeletons.size(); ++s)
        {
            if ((*poseNodesOf)[s] == node)
                skeletons.push_back(s);
        }
        for (const auto s : skeletons)
        {
            if (skeletons.size() == 1)
            {
                poseEntities[s] = index;
                break;
            }
            const auto& name = model.skeletons[s].name;
            auto key = builder.poseKey(name, s);
            if (!key)
                return std::unexpected{ std::move(key.error()) };
            auto pose = builder.add(*key, name.empty() ? std::string{ "Pose" } : name, Transform{});
            if (!pose)
                return std::unexpected{ std::move(pose.error()) };
            builder.addChild(index, *pose);
            poseEntities[s] = *pose;
        }
        return {};
    };

    // The entities and static meshes first, then the hierarchy and skinned meshes, which can name a Pose entity added
    // after their own
    const std::string rootKey{ assets::SubAssetKeys::rootEntity };
    auto root = builder.add(rootKey, model.name, Transform{ .rotation = model.rootRotation });
    if (!root)
        return std::unexpected{ std::move(root.error()) };
    if (auto added = addPoses(std::nullopt, *root); !added)
        return std::unexpected{ std::move(added.error()) };
    if (model.rootMesh)
    {
        if (auto attached = builder.attachMesh(*root, rootKey, model.meshes.at(*model.rootMesh), std::nullopt); !attached)
            return std::unexpected{ std::move(attached.error()) };
    }

    std::vector<std::optional<std::size_t>> entities(model.nodes.size()); // Of each node; none for a joint
    std::vector<std::string> nodeKeys(model.nodes.size());
    for (std::size_t i = 0; i < model.nodes.size(); ++i)
    {
        const auto& node = model.nodes[i];
        if (node.joint && !node.mesh)
            continue;
        auto key = builder.nodeKey(node.name, i);
        if (!key)
            return std::unexpected{ std::move(key.error()) };
        // A joint's mesh follows it from an entity attached to it, which the attachment moves
        const auto transform = node.joint ? Transform{} : Transform{ .location = node.translation, .rotation = node.rotation, .scale = node.scale };
        auto entity = builder.add(*key, node.name, transform);
        if (!entity)
            return std::unexpected{ std::move(entity.error()) };
        entities[i] = *entity;
        if (auto added = addPoses(static_cast<std::uint32_t>(i), *entity); !added)
            return std::unexpected{ std::move(added.error()) };
        if (node.mesh && !node.skeleton)
        {
            if (auto attached = builder.attachMesh(*entity, *key, model.meshes.at(*node.mesh), std::nullopt); !attached)
                return std::unexpected{ std::move(attached.error()) };
        }
        nodeKeys[i] = std::move(*key);
    }

    for (std::size_t s = 0; s < model.skeletons.size(); ++s)
    {
        const animation::Pose pose{ .skeleton = model.skeletons[s].skeleton };
        if (auto added = builder.addComponent(poseEntities[s], *modelTypes->pose, pose); !added)
            return std::unexpected{ std::move(added.error()) };
    }
    if (!model.skeletons.empty())
    {
        if (auto added = builder.addComponent(*root, *modelTypes->animator, animation::Animator{}); !added)
            return std::unexpected{ std::move(added.error()) };
    }

    for (std::size_t i = 0; i < model.nodes.size(); ++i)
    {
        if (!entities[i])
            continue;
        const auto& node = model.nodes[i];
        // A joint itself (for its mesh), or a node below one: attached to the joint, a child of the joint's Pose entity
        const auto joint = node.joint ? std::optional<std::size_t>{ i } : node.parent && model.nodes.at(*node.parent).joint ? std::optional<std::size_t>{ *node.parent }
                                                                                                                            : std::nullopt;
        if (joint)
        {
            const auto& jointNode = model.nodes[*joint];
            const auto poseEntity = poseEntities.at(*jointNode.joint);
            animation::JointAttachment attachment{ .joint = jointNode.name };
            if (!node.joint)
            {
                attachment.translation = node.translation;
                attachment.rotation = node.rotation;
                attachment.scale = node.scale;
            }
            if (auto added = builder.addComponent(*entities[i], *modelTypes->jointAttachment, attachment); !added)
                return std::unexpected{ std::move(added.error()) };
            builder.addChild(poseEntity, *entities[i]);
        }
        else
        {
            builder.addChild(node.parent ? *entities.at(*node.parent) : *root, *entities[i]);
        }

        if (node.mesh && node.skeleton)
        {
            const auto pose = builder.id(poseEntities.at(*node.skeleton));
            if (auto attached = builder.attachMesh(*entities[i], nodeKeys[i], model.meshes.at(*node.mesh), pose); !attached)
                return std::unexpected{ std::move(attached.error()) };
        }
    }
    return std::move(builder).finish(id);
}
}
