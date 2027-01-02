#include <aegis/reflect/field.h>

import std;
import aegis.game;

namespace examples
{
/// @brief Destroys its entity and what is below it after 'seconds', and over the last 'fade' of them fades out the decals
///        and billboards on them
/// @note At the root of a prefab a script spawned (Script::spawn) it destroys the instance's holder too, which would stay
///       behind empty.
class Expire : public aegis::Script
{
public:
    AEGIS_FIELD(seconds, .min = 0.0, .step = 0.1, .unit = "s") float seconds{ 1.0f }; // How long it lives
    AEGIS_FIELD(fade, .min = 0.0, .step = 0.1, .unit = "s") float fade{ 0.0f };       // The seconds of them it fades out in
    AEGIS_FIELD(life, .state = true) aegis::Timer life;                               // State, so a restored save game goes on where it was

    void onCreate() override
    {
        if (!life.started())
            life.start(seconds);
    }

    void onUpdate(float deltaSeconds) override
    {
        const float before = opacity();
        life.tick(deltaSeconds);
        if (!life.running()) // Not only in the tick it ends: a save game can hold the entity as it waits for its destruction
        {
            expiring().destroy();
            return;
        }
        // By their ratio, so the fade starts from the opacity the scene file gives
        if (const float after = opacity(); after < before)
            scaleOpacity(after / before);
    }

private:
    // 1 until the fade starts, then down to 0 at the end
    auto opacity() const -> float { return fade > 0.0f ? std::clamp(life.left() / fade, 0.0f, 1.0f) : 1.0f; }

    void scaleOpacity(float factor) const
    {
        for (const auto part : entity().subtree())
        {
            if (auto* decal = part.tryGet<aegis::Decal>())
                decal->opacity *= factor;
            if (auto* billboard = part.tryGet<aegis::Billboard>())
                billboard->color.w *= factor;
        }
    }

    // The holder of the instance whose only root the entity is, else the entity
    auto expiring() const -> aegis::Entity
    {
        const auto holder = entity().parent();
        return holder.has<aegis::SceneInstance>() && holder.children().size() == 1 ? holder : entity();
    }
};

void registerExpire(aegis::GameTypes& types)
{
    types.script<Expire>("Expire");
}
}
