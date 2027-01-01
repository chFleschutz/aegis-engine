export module aegis.assets.data:animation_clip;
import std;
import aegis.math;

export namespace aegis::assets
{
/// @brief The property of a node that an animation channel drives.
enum class AnimationProperty
{
    Translation, // Keys are Float3 (AnimationChannel::vectors)
    Rotation,    // Keys are Quat (AnimationChannel::rotations)
    Scale,       // Keys are Float3 (AnimationChannel::vectors)
};

/// @brief How an animation channel's value goes from one key to the next (a glTF sampler's interpolation).
enum class AnimationInterpolation
{
    Step,        // Holds a key's value until the next key
    Linear,      // Linear for Float3, spherical linear for Quat
    CubicSpline, // Cubic Hermite, with an in- and an out-tangent per key
};

/// @brief One property of one node over time: its keys, as the file stores them.
struct AnimationChannel
{
    /// @brief The name of the node it drives (a ModelNode's name), which a skeleton's joint or an entity's Name binds it
    ///        to, so a clip plays on any instance or skeleton with the same names.
    std::string target;
    AnimationProperty property{ AnimationProperty::Translation };
    AnimationInterpolation interpolation{ AnimationInterpolation::Linear };
    /// @brief The keys' times in seconds, not negative and never decreasing (glTF asks for increasing times; an equal pair is
    ///        kept); at least one.
    std::vector<float> times;
    /// @brief The keys' values for a translation or a scale: node-local, in the engine's units. One per key, or three per
    ///        key for a cubic spline (in-tangent, value, out-tangent, as glTF stores them). Empty for a rotation.
    std::vector<math::Float3> vectors;
    /// @brief The keys' values for a rotation, laid out like vectors (a cubic spline's tangents are not unit
    ///        quaternions). Empty for a translation or a scale.
    std::vector<math::Quat> rotations;
};

/// @brief A named moment of an AnimationClip, such as a foot landing. Authored in the model's sidecar
///        (Sidecar::partMarkers), not imported.
struct ClipMarker
{
    /// @brief Not unique: markers of a clip that mean the same thing share a name (each foot's "Step").
    std::string name;
    /// @brief Seconds from the clip's start; finite and not negative.
    float time{ 0.0f };

    [[nodiscard]] friend auto operator==(const ClipMarker&, const ClipMarker&) -> bool = default;
};

/// @brief An animation of a model file, imported from a glTF animation: a part of its model file with the sub-asset key
///        `AnimationClip/<animation name>`. Its keys are node-local; the model's root rotation stays on its root entity
///        and is not baked into them. The asset library loads it from the model's import (AssetStore::loadModel), with
///        no device, and adds the markers its sidecar gives the part.
struct AnimationClip
{
    /// @brief The asset type's name (an asset library's AssetLoader is registered under it)
    static constexpr std::string_view assetType{ "AnimationClip" };

    /// @brief The animation's name in the file; empty if it has none.
    std::string name;
    /// @brief Its length in seconds: the latest key time of its channels (0 without channels).
    float duration{ 0.0f };
    std::vector<AnimationChannel> channels;
    /// @brief Its markers, in rising order of time (equal times in the sidecar's order), none past the duration: read from
    ///        the model's sidecar at load, not imported, so a marker edit needs no reimport
    std::vector<ClipMarker> markers{};
};
}
