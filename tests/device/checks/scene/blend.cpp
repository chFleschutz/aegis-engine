module aegis.test;

import std;

namespace aegis::test
{
namespace
{
const RegisterSceneCheck<BlendedCubesCheck> registered{ {
    .name = "blend",
    .summary = "two half-transparent cubes are drawn by the forward pass alone, back to front",
    .reference = "scene-blend.png",
} };
}
}
