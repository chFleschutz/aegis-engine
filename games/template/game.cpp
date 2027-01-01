#include <aegis/launch/game_module.h>

import std;
import aegis.game;

namespace
{
/// @brief A scene with the default camera, lights and sky, and a cube at the origin
class TemplateScene : public aegis::SceneDescription
{
public:
    /// @brief All objects in a scene are created here
    void initialize(aegis::SceneContext& context) override
    {
        [[maybe_unused]] auto& [scene, types, assets] = context;
        aegis::addDefaults(context);
        using namespace aegis;

        // Create your scene here

        // A cube at the origin shows that the scene renders; delete it once your scene has its own objects
        if (auto cube = aegis::instantiate(context, aegis::assets::engine::cube); !cube)
        {
            aegis::log::error("Failed to add the cube: {}", aegis::describe(cube.error()));
        }
    }
};

/// @brief List your components and scripts here: `types.script<Door>("Door");`
void registerTypes([[maybe_unused]] aegis::GameTypes& types)
{
}

auto onStartup(aegis::GameContext& context) -> std::expected<void, aegis::EngineError>
{
    context.loadScene<TemplateScene>();
    return {};
}
}

AEGIS_GAME_MODULE({ .name = "Template", .registerTypes = registerTypes, .onStartup = onStartup })
