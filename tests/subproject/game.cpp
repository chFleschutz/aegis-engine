#include <aegis/launch/game_module.h>

import std;
import aegis.game;

namespace
{
/// @brief The default camera, lights and sky
class SubScene : public aegis::SceneDescription
{
public:
    void initialize(aegis::SceneContext& context) override
    {
        aegis::addDefaults(context);
    }
};

auto onStartup(aegis::GameContext& context) -> std::expected<void, aegis::EngineError>
{
    context.loadScene<SubScene>();
    return {};
}
}

AEGIS_GAME_MODULE({ .name = "Sub", .onStartup = onStartup })
