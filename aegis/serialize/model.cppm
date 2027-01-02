export module aegis.serialize:model;
import std;
import aegis.assets.data;
import aegis.reflect;
import :error;
import :scene;

// An imported model as a scene asset (docs/asset-system.md, "Scenes are prefabs"): a glTF or OBJ file's main
// asset is the scene of its node hierarchy, instantiated like any scene.
export namespace aegis::serialize
{
// The local ID of a model's entity by its key (see modelScene). The asset library reads and records them in
// the model's sidecar, next to the IDs of its parts.
using ModelEntityId = std::function<std::uint64_t(const std::string& key)>;

// The scene `id` of a loaded model: a root entity named after the model, with its root rotation (the file's up
// axis to the engine's) and the root mesh, and an entity per node below it, with the node's name, transform and
// mesh. A mesh of one primitive goes on its entity; several become child entities, one per primitive, named
// `<name>_Submesh_<index>`. Every entity has a Transform, and a mesh entity a MeshRenderer naming the
// primitive's mesh and material by ID.
//
// A skinned model's joints are no entities (docs/adr/0017-joints-are-pose-data-not-entities.md). Each skeleton gets
// an animation::Pose on the entity of the node that parents its root joints (the model's root when they have no
// parent), or on a child entity of it named after the skeleton when several skeletons share that node; the root gets
// an animation::Animator without a clip, which drives them all. A skinned mesh's primitives get an
// animation::SkinnedMeshRenderer naming its skeleton's Pose entity instead of a MeshRenderer. A node below a joint
// that is no joint (a prop in a hand) becomes a child of the joint's Pose entity with an animation::JointAttachment to
// the joint, offset by the node's transform; its own children stay below it. A joint with a mesh gets an entity for
// the mesh, attached to the joint with no offset.
//
// Entities are keyed like sub-assets (assets::SubAssetKeys): `Entity/<node name>` (the root:
// SubAssetKeys::rootEntity), plus `/<index>` for a primitive's entity, and `Entity/#pose/<skeleton name>` for a
// Pose's own entity (SubAssetKeys::poseEntityType). `entityId` gives each key's local ID, so IDs read from the
// sidecar survive reimports. `keys` names the entities: its warning() then tells of unnamed or repeated node and
// skeleton names, which with its strict names fail with InvalidData. Fails with UnknownType if `types` lacks Transform or MeshRenderer (world::registerComponents) or, for a
// skinned model, Pose, Animator, SkinnedMeshRenderer or JointAttachment (animation::registerComponents); with
// InvalidData if a skeleton's root joints have different parent nodes or one that is a joint of another skeleton; and
// with DuplicateEntity if `entityId` gives an ID twice.
[[nodiscard]] auto modelScene(const assets::Model& model, std::uint64_t id, const reflect::TypeRegistry& types, const ModelEntityId& entityId,
    assets::SubAssetKeys& keys) -> std::expected<Scene, Error>;
}
