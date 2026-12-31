module aegis.test;

import std;
import aegis.world;

namespace aegis::test
{
namespace
{
// The settings of "post-process" graded warmer, slightly magenta, flatter in color and darker at the corners (#989).
class ColorGradingCheck final : public PostProcessCheck
{
public:
    ColorGradingCheck() :
        PostProcessCheck{ graded() }
    {
    }

private:
    static auto graded() -> PostProcess
    {
        auto settings = postProcessSettings();
        settings.temperature = 4000.0f;
        settings.tint = 0.15f;
        settings.contrast = 1.2f;
        settings.saturation = 0.6f;
        settings.vignetteIntensity = 0.85f;
        return settings;
    }
};

const RegisterSceneCheck<ColorGradingCheck> registered{ {
    .name = "color-grading",
    .summary = "a white balance, contrast, saturation and a vignette on the settings of post-process",
    .reference = "scene-color-grading.png",
    .paths = CheckPaths::CpuDriven,
} };
}
}
