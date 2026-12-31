module aegis.test;

import std;
import aegis.assets;

namespace aegis::test
{
namespace
{
// The cubes of "blend" trade places, so a fixed draw order composes one of the two images wrongly.
class BlendSwapCheck final : public BlendedCubesCheck
{
public:
    BlendSwapCheck() :
        BlendedCubesCheck{ assets::AlphaMode::Blend, true }
    {
    }
};

const RegisterSceneCheck<BlendSwapCheck> registered{ {
    .name = "blend-swap",
    .summary = "the cubes of blend with the one added first behind are still drawn back to front",
    .reference = "scene-blend-swap.png",
} };
}
}
