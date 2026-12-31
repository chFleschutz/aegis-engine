module aegis.test;

import std;

namespace aegis::test
{
namespace
{
// The frame of "post-process" through the engine's neutral color lookup table: unchanged but for rounding, which may move
// more pixels by 1 than a reference's root mean square allows, so it is compared with that check's frame.
class ColorLutNeutralCheck final : public PostProcessCheck
{
public:
    ColorLutNeutralCheck() :
        PostProcessCheck{ postProcessSettings(), "neutral_lut.png" }
    {
    }
};

const RegisterSceneCheck<ColorLutNeutralCheck> registered{ {
    .name = "color-lut-neutral",
    .summary = "the neutral color lookup table changes the frame of post-process by rounding alone",
    .sameFrameAs = "post-process",
    .paths = CheckPaths::CpuDriven,
} };
}
}
