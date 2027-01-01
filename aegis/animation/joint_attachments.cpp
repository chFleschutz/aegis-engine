module aegis.animation;

import std;
import aegis.assets.data;
import aegis.core;
import aegis.math;
import aegis.world;
import :animation_system_impl;

// The JointAttachments: AnimationSystem::Impl's part of them and the free function
namespace aegis::animation
{
namespace
{
// Where an attachment's Pose was found (attachedPose's rule)
struct AttachedPose
{
    // The Pose entity it follows; null for none
    world::Entity pose;
    // Found below its parent rather than at or above it
    bool below{ false };
    // The other Poses below its parent whose skeleton names the joint (or socket), after 'pose' in subtree order
    std::vector<world::Entity> others;
    // Whether its parent's subtree holds a Pose at all
    bool posesBelow{ false };
};

// Whether 'skeleton' has what 'attachment' follows: the socket when it names one, else the joint
auto follows(const assets::Skeleton& skeleton, const JointAttachment& attachment) -> bool
{
    if (!attachment.socket.empty())
        return std::ranges::contains(skeleton.sockets, attachment.socket, &assets::Socket::name);
    return std::ranges::contains(skeleton.joints, attachment.joint, &assets::Joint::name);
}

// The nearest Pose at or above the attachment's parent; failing that, the first in its parent's subtree, the
// attachment's own subtree left out, whose built skeleton has the joint or socket that 'target' follows
auto findAttachedPose(const world::Registry& registry, world::Entity attachment, const JointAttachment& target) -> AttachedPose
{
    AttachedPose found;
    const auto parent = registry.parent(attachment);
    for (auto above = parent; above; above = registry.parent(above))
    {
        if (registry.has<Pose>(above))
        {
            found.pose = above;
            return found;
        }
    }
    if (!parent)
        return found;

    const auto own = registry.subtree(attachment);
    for (const auto entity : registry.subtree(parent))
    {
        if (!registry.has<Pose>(entity) || std::ranges::contains(own, entity))
            continue;
        found.posesBelow = true;
        const auto& skeleton = registry.get<Pose>(entity).builtFor;
        if (!skeleton || !follows(*skeleton, target))
            continue;
        if (found.pose)
            found.others.push_back(entity);
        else
        {
            found.pose = entity;
            found.below = true;
        }
    }
    return found;
}
}

auto attachedPose(const world::Registry& registry, world::Entity attachment) -> world::Entity
{
    if (!registry.valid(attachment) || !registry.has<JointAttachment>(attachment))
        return {};
    return findAttachedPose(registry, attachment, registry.get<JointAttachment>(attachment)).pose;
}

auto AnimationSystem::Impl::followed(const JointAttachment& attachment) -> std::string
{
    return attachment.socket.empty() ? std::format("the joint '{}'", attachment.joint) : std::format("the socket '{}'", attachment.socket);
}

void AnimationSystem::Impl::warnOnce(const world::Registry& registry, world::Entity entity, const JointAttachment& attachment, std::string_view why)
{
    if (warnedAttachments.emplace(entity.id(), attachment.joint, attachment.socket).second)
        log::warn("AnimationSystem: the JointAttachment of '{}' to {} {}; it stays where its Transform puts it", registry.get<Name>(entity).name, followed(attachment), why);
}

auto AnimationSystem::Impl::resolve(const world::Registry& registry, world::Entity entity, const JointAttachment& attachment) -> Attached
{
    auto& cached = attachments[entity.id()];
    if (cached.hierarchyVersion == registry.hierarchyVersion() && cached.poseVersion == poseVersion && cached.joint == attachment.joint && cached.socket == attachment.socket)
        return cached;

    const auto found = findAttachedPose(registry, entity, attachment);
    const auto parent = registry.parent(entity);
    const bool waiting = !found.pose && parent && waitsForLoading(registry, parent);
    // A socket no Pose below has may be added to a loaded skeleton in place (the editor's skeleton editor), which
    // changes no version: search again next update
    const bool retry = waiting || (!found.pose && found.posesBelow && !attachment.socket.empty());
    // The registry's hierarchy version is never 0 once an entity exists
    cached = Attached{ .joint = attachment.joint,
        .socket = attachment.socket,
        .hierarchyVersion = retry ? 0 : registry.hierarchyVersion(),
        .poseVersion = poseVersion,
        .pose = found.pose,
        .below = found.below };
    if (!found.pose && !waiting)
        warnOnce(registry, entity, attachment, found.posesBelow ? "is in no Pose below its parent" : "has no Pose at or above its parent, or below it");
    if (!found.others.empty() && warnedAmbiguous.emplace(entity.id(), attachment.joint, attachment.socket).second)
    {
        std::string others;
        for (const auto other : found.others)
            others += std::format(", '{}'", registry.get<Name>(other).name);
        log::warn("AnimationSystem: the JointAttachment of '{}' to {} finds it in more than one Pose below its parent: on '{}'{}; it follows the first",
            registry.get<Name>(entity).name, followed(attachment), registry.get<Name>(found.pose).name, others);
    }
    return cached;
}

auto AnimationSystem::Impl::followedMatrix(const world::Registry& registry, world::Entity entity, const JointAttachment& attachment, world::Entity poseEntity)
    -> std::optional<math::Float4x4>
{
    const auto& pose = registry.get<Pose>(poseEntity);
    const auto& skeleton = *pose.builtFor;
    std::string_view joint = attachment.joint;
    auto socketOffset = math::Float4x4::identity();
    if (!attachment.socket.empty())
    {
        const auto socket = std::ranges::find(skeleton.sockets, attachment.socket, &assets::Socket::name);
        if (socket == skeleton.sockets.end())
        {
            warnOnce(registry, entity, attachment, std::format("is no socket of the Pose on '{}'", registry.get<Name>(poseEntity).name));
            return std::nullopt;
        }
        joint = socket->joint;
        socketOffset = math::transformMatrix(socket->translation, socket->rotation, socket->scale);
    }
    const auto found = std::ranges::find(skeleton.joints, joint, &assets::Joint::name);
    const auto index = static_cast<std::size_t>(found - skeleton.joints.begin());
    if (found == skeleton.joints.end() || index >= pose.matrices.size())
    {
        const auto& poseName = registry.get<Name>(poseEntity).name;
        warnOnce(registry, entity, attachment,
            attachment.socket.empty() ? std::format("names no joint of the Pose on '{}'", poseName)
                                      : std::format("sits on the joint '{}', which the Pose on '{}' has not", joint, poseName));
        return std::nullopt;
    }
    return pose.matrices[index] * socketOffset;
}

void AnimationSystem::Impl::attach(world::Registry& registry, bool edit)
{
    // Attachments that are gone
    std::erase_if(attachments, [&](const auto& entry) {
        const world::Entity entity{ entry.first };
        return !registry.valid(entity) || !registry.has<JointAttachment>(entity);
    });

    std::vector<std::pair<std::size_t, world::Entity>> attached;
    for (auto&& [id, attachment] : registry.view<JointAttachment>().each())
    {
        const world::Entity entity{ id };
        std::size_t depth = 0;
        for (auto above = registry.parent(entity); above; above = registry.parent(above))
            ++depth;
        attached.emplace_back(depth, entity);
    }
    std::ranges::sort(attached, {}, [](const auto& entry) { return entry.first; });

    for (const auto& [depth, entity] : attached)
    {
        const auto& attachment = registry.get<JointAttachment>(entity);
        const auto resolved = resolve(registry, entity, attachment);
        const auto poseEntity = resolved.pose;
        const bool below = resolved.below;
        if (!poseEntity || !registry.valid(poseEntity) || !registry.has<Pose>(poseEntity))
            continue;
        // A skeleton still loading has no joints yet
        if (!registry.get<Pose>(poseEntity).builtFor)
            continue;
        const auto followed = followedMatrix(registry, entity, attachment, poseEntity);
        if (!followed)
            continue;

        const auto offset = math::transformMatrix(attachment.translation, attachment.rotation, attachment.scale);
        const auto inPose = *followed * offset;
        const auto parent = registry.parent(entity);
        auto& transform = registry.get<Transform>(entity);
        const auto before = transform;
        if (below)
        {
            // The parent's matrix in the Pose entity's space is the inverse of the Transforms below the parent down
            // to the Pose entity's, composed: those Transforms, composed, take the joint into the parent's space
            auto poseInParent = registry.get<Transform>(poseEntity).matrix();
            for (auto above = registry.parent(poseEntity); above && above != parent; above = registry.parent(above))
                poseInParent = registry.get<Transform>(above).matrix() * poseInParent;
            const auto [location, rotation, scale] = math::decomposeTRS(poseInParent * inPose);
            transform = Transform{ .location = location, .rotation = rotation, .scale = scale };
        }
        else
        {
            // The parent's matrix in the Pose entity's space: the Transforms from the parent up to the Pose entity's,
            // that one left out, composed
            auto parentInPose = math::Float4x4::identity();
            for (auto above = parent; above && above != poseEntity; above = registry.parent(above))
                parentInPose = registry.get<Transform>(above).matrix() * parentInPose;
            transform = world::toLocal(GlobalTransform{ .matrix = parentInPose }, inPose);
        }
        moved(registry, entity, before, edit);
    }
}
}
