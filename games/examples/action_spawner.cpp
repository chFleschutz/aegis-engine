#include <aegis/reflect/field.h>

import std;
import aegis.game;

namespace math = aegis::math;

namespace examples
{
/// @brief Spawns its prefab, a scene, each time the input action 'action' is pressed: a root entity at the spawner's
///        location plus 'offset' holds each copy
class ActionSpawner : public aegis::Script
{
public:
    AEGIS_FIELD(prefab) aegis::AssetRef<aegis::Scene> prefab;
    AEGIS_FIELD(action) std::string action{ "Spawn" };
    AEGIS_FIELD(offset) math::Float3 offset{ 0.0f }; // From the spawner's location

    void onUpdate(float) override
    {
        if (input().action(action).pressed())
            spawn(prefab, {}, { .location = entity().get<aegis::GlobalTransform>().location() + offset });
    }
};

void registerActionSpawner(aegis::GameTypes& types)
{
    types.script<ActionSpawner>("ActionSpawner");
}
}
