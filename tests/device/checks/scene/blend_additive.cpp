module aegis.test;

import std;
import aegis.assets;

namespace aegis::test
{
namespace
{
// The cubes of "blend" add their light instead, so the helmet and each other brighten, in any order.
class BlendAdditiveCheck final : public BlendedCubesCheck
{
public:
    BlendAdditiveCheck() :
        BlendedCubesCheck{ assets::AlphaMode::Additive }
    {
    }
};

const RegisterSceneCheck<BlendAdditiveCheck> registered{ {
    .name = "blend-additive",
    .summary = "two cubes add their light to the helmet and to each other",
    .reference = "scene-blend-additive.png",
} };
}
}
