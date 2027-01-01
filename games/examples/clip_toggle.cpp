import std;
import aegis.game;
import aegis.platform; // The keys, which aegis.game doesn't name

namespace
{
/// @brief Space cross-fades its entity's Animator between two clips (animation::crossFade): to 'second' while it plays
///        'first', to 'first' from any other clip or none
/// @note The Animator's clip says which one plays, so the script keeps no state: a restored save game toggles from the
///       clip it shows. A 'fadeSeconds' of 0 or below switches at once.
class ClipToggle : public aegis::scripting::Script
{
public:
    aegis::assets::AssetRef<aegis::assets::AnimationClip> first;  // A registered field
    aegis::assets::AssetRef<aegis::assets::AnimationClip> second; // A registered field
    float fadeSeconds{ 0.3f };                                    // A registered field

    static void describe(auto& type) { type.template needs<aegis::animation::Animator>(); }

    void onUpdate(aegis::scripting::ScriptContext& context, float) override
    {
        if (!context.input().keyPressed(aegis::platform::Key::Space))
            return;

        const bool playsFirst = context.get<aegis::animation::Animator>().clip == first;
        aegis::animation::crossFade(context.registry(), context.entity(), playsFirst ? second : first, fadeSeconds);
    }
};
}

namespace examples
{
auto registerClipToggle(aegis::reflect::TypeRegistry& types) -> std::expected<void, aegis::reflect::Error>
{
    return aegis::scripting::registerScript<ClipToggle>(types, "ClipToggle").and_then([](auto builder) {
        return builder.field("first", &ClipToggle::first).field("second", &ClipToggle::second).field("fadeSeconds", &ClipToggle::fadeSeconds).status();
    });
}
}
