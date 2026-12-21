export module aegis.assets.data:skeleton;
import std;
import aegis.math;

export namespace aegis::assets
{
/// @brief One joint of a Skeleton: a node of the model file that a skin moves vertices with.
struct Joint
{
    /// @brief Its node's name, which an animation clip's channel names it by.
    std::string name;
    /// @brief Index into Skeleton::joints of its parent: the nearest ancestor node that is a joint of the same skeleton.
    ///        None for a root. Always lower than the joint's own index.
    std::optional<std::uint32_t> parent;
    /// @brief The bind pose: its node's local transform in the file, the values an animation clip's keys replace.
    math::Float3 translation{ 0.0f };
    math::Quat rotation = math::Quat::identity();
    math::Float3 scale{ 1.0f };
    /// @brief From its parent joint's space to the space its translation, rotation and scale are in: the local transforms
    ///        of the non-joint nodes between them, composed parent side first. The identity when its node is a child of
    ///        its parent joint's node, and for a root.
    math::Float4x4 parentOffset = math::Float4x4::identity();
    /// @brief From the space of the meshes it skins to the joint's own space in the bind pose (glTF's
    ///        inverseBindMatrices); identity if the file gives none.
    math::Float4x4 inverseBind = math::Float4x4::identity();
    /// @brief How far its weighted vertices reach around it in the bind pose: the largest distance from the joint's bind
    ///        position (the translation of inverseBind's inverse) to a vertex with a weight on it, over every mesh the
    ///        skeleton skins; 0 if it weights none. Bounds the deformed mesh.
    float radius{ 0.0f };
};

/// @brief A named attachment point of a Skeleton: a joint and an offset from it, so the entities that hold a prop at
///        the same place name the socket instead of repeating the joint and the offset (JointAttachment::socket).
///        Authored in the model's sidecar (Sidecar::partSockets), not imported.
struct Socket
{
    std::string name;
    /// @brief The name of the joint it sits on, as Joint::name
    std::string joint;
    /// @brief The offset from the joint, in the joint's space
    math::Float3 translation{ 0.0f };
    math::Quat rotation = math::Quat::identity();
    math::Float3 scale{ 1.0f };

    [[nodiscard]] friend auto operator==(const Socket&, const Socket&) -> bool = default;
};

/// @brief A skinned model's joints, imported from a glTF skin: a part of its model file with the sub-asset key
///        `Skeleton/<skin name>`. The asset library loads it from the model's import (AssetStore::loadModel), with no
///        device, and adds the sockets its sidecar gives the part.
struct Skeleton
{
    /// @brief The asset type's name (an asset library's AssetLoader is registered under it)
    static constexpr std::string_view assetType{ "Skeleton" };

    /// @brief The skin's name in the file; empty if it has none.
    std::string name;
    /// @brief In palette order, the order SkinWeights::joints index: a parent before its children.
    std::vector<Joint> joints;
    /// @brief Its sockets, in the sidecar's order, names unique: read from the model's sidecar at load, not imported, so
    ///        a socket edit needs no reimport
    std::vector<Socket> sockets;
};
}
