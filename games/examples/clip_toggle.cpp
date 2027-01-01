#include <aegis/reflect/field.h>

import std;
import aegis.game;

namespace examples
{
/// @brief Space cross-fades its entity's Animator between two clips (animation::crossFade): to 'second' while it plays
///        'first', to 'first' from any other clip or none
/// @note The Animator's clip says which one plays, so the script keeps no state: a restored save game toggles from the
///       clip it shows. A 'fadeSeconds' of 0 or below switches at once.
class ClipToggle : public aegis::Script
{
public:
    AEGIS_FIELD(first) aegis::AssetRef<aegis::AnimationClip> first;
    AEGIS_FIELD(second) aegis::AssetRef<aegis::AnimationClip> second;
    AEGIS_FIELD(fadeSeconds) float fadeSeconds{ 0.3f };

    static void describe(auto& type) { type.template needs<aegis::Animator>(); }

    void onUpdate(float) override
    {
        if (!input().keyPressed(aegis::Key::Space))
            return;
        const bool playsFirst = entity().get<aegis::Animator>().clip == first;
        aegis::animation::crossFade(entity(), playsFirst ? second : first, fadeSeconds);
    }
};

void registerClipToggle(aegis::GameTypes& types)
{
    types.script<ClipToggle>("ClipToggle");
}
}
