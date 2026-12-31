module aegis.test;

import std;

namespace aegis::test
{
namespace
{
// The settings of "post-process" through the samples' warm color lookup table (#990), after tone mapping: warmer, with
// crushed blacks.
class ColorLutCheck final : public PostProcessCheck
{
public:
    ColorLutCheck() :
        PostProcessCheck{ postProcessSettings(), "materials/textures/warm_lut.png" }
    {
    }
};

const RegisterSceneCheck<ColorLutCheck> registered{ {
    .name = "color-lut",
    .summary = "a warm color lookup table on the settings of post-process",
    .reference = "scene-color-lut.png",
    .paths = CheckPaths::CpuDriven,
} };
}
}
