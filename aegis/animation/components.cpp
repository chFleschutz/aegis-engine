module aegis.animation;

import std;
import aegis.assets.data;
import aegis.reflect;
import aegis.world;

namespace aegis::animation
{
auto registerComponents(reflect::TypeRegistry& types) -> std::expected<void, reflect::Error>
{
    auto pose = world::registerComponent<Pose>(types, "Pose");
    if (!pose)
        return std::unexpected{ pose.error() };
    pose->category("Animation").field("skeleton", &Pose::skeleton, { .tooltip = "The skeleton whose joints it poses" });
    if (auto status = pose->status(); !status)
        return status;

    auto animator = world::registerComponent<Animator>(types, "Animator");
    if (!animator)
        return std::unexpected{ animator.error() };
    animator->category("Animation")
        .field("clip", &Animator::clip, { .tooltip = "The animation clip it plays" })
        .field("blendClip", &Animator::blendClip, { .tooltip = "A second clip that plays in step with the first, both at the same share of their length" })
        .field("blend", &Animator::blend, { .min = 0.0, .max = 1.0, .step = 0.05, .tooltip = "The share of the blend clip: 0 plays the clip alone, 1 the blend clip alone" })
        .field("speed", &Animator::speed, { .step = 0.05, .tooltip = "1 plays the clip at its own speed, negative backwards" })
        .field("loop", &Animator::loop, { .tooltip = "Starts over at the end instead of stopping there" })
        .field("playOnBegin", &Animator::playOnBegin, { .tooltip = "Starts playing when the world begins playing, or when it is added to a playing world" })
        .field("time", &Animator::time, { .unit = "s" })
        .state()
        .field("playing", &Animator::playing)
        .state()
        .field("stateSet", &Animator::stateSet)
        .state();
    if (auto status = animator->status(); !status)
        return status;

    auto attachment = world::registerComponent<JointAttachment>(types, "JointAttachment");
    if (!attachment)
        return std::unexpected{ attachment.error() };
    attachment->displayName("Joint Attachment")
        .category("Animation")
        .field("joint", &JointAttachment::joint, { .tooltip = "The joint it follows, of the nearest Pose at or above its parent, else of the first Pose below its parent that has it; not read while a socket is set" })
        .field("socket", &JointAttachment::socket, { .tooltip = "The socket of the Pose's skeleton it follows, at the socket's offset; when set, it wins over the joint" })
        .field("translation", &JointAttachment::translation, { .step = 0.01, .unit = "m", .tooltip = "The offset from the joint (or the socket), in its space" })
        .field("rotation", &JointAttachment::rotation)
        .field("scale", &JointAttachment::scale, { .step = 0.01 });
    if (auto status = attachment->status(); !status)
        return status;

    auto renderer = world::registerComponent<SkinnedMeshRenderer>(types, "SkinnedMeshRenderer");
    if (!renderer)
        return std::unexpected{ renderer.error() };
    renderer->displayName("Skinned Mesh Renderer")
        .category("Animation")
        .field("mesh", &SkinnedMeshRenderer::mesh)
        .field("material", &SkinnedMeshRenderer::material)
        .field("pose", &SkinnedMeshRenderer::pose, { .tooltip = "The entity whose Pose moves the mesh's joints" });
    return renderer->status();
}
}
