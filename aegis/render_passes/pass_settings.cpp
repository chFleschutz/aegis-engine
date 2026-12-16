module;
#include <cassert>

module aegis.render_passes;
import std;
import aegis.reflect;
import aegis.render_graph;

namespace aegis::render_passes
{
namespace
{
// The registry of the pass settings, and why it is not usable: its registration's first error, or else validate's
struct PassSettingsTypes
{
    reflect::TypeRegistry types;
    std::expected<void, reflect::Error> status;
};

auto registerPassSettings() -> PassSettingsTypes
{
    PassSettingsTypes result;
    auto& types = result.types;
    // Keeps the first registration that failed; a builder's errors reach validate through the registry
    auto check = [&](const auto& builder) {
        if (result.status && !builder)
            result.status = std::unexpected{ builder.error() };
    };

    {
        auto temporalAa = types.settings<TemporalAaPass::Settings>("TemporalAaSettings");
        if (temporalAa)
        {
            temporalAa->displayName("Temporal AA")
                .field("enabled", &TemporalAaPass::Settings::enabled)
                .field("currentWeight", &TemporalAaPass::Settings::currentWeight, { .widget = reflect::FieldWidget::Slider, .min = 0.01, .max = 1.0 });
        }
        check(temporalAa);
    }
    {
        auto ambientOcclusion = types.settings<AmbientOcclusionPass::Settings>("AmbientOcclusionSettings");
        if (ambientOcclusion)
        {
            ambientOcclusion->displayName("Ambient Occlusion")
                .field("enabled", &AmbientOcclusionPass::Settings::enabled)
                .field("radius", &AmbientOcclusionPass::Settings::radius, { .min = 0.05, .max = 5.0, .step = 0.05 })
                .field("intensity", &AmbientOcclusionPass::Settings::intensity, { .widget = reflect::FieldWidget::Slider, .min = 0.0, .max = 4.0 })
                .field("sliceCount", &AmbientOcclusionPass::Settings::sliceCount, { .min = 1.0, .max = static_cast<double>(maxAmbientOcclusionSlices) });
        }
        check(ambientOcclusion);
    }
    {
        auto lighting = types.settings<LightingPass::Settings>("LightingSettings");
        if (lighting)
        {
            lighting->displayName("Lighting")
                .field("ambientOcclusionFactor", &LightingPass::Settings::ambientOcclusionFactor, { .min = 0.0, .max = 1.0, .step = 0.01 })
                .field("viewMode", &LightingPass::Settings::viewMode)
                .field("clusteredLights", &LightingPass::Settings::clusteredLights);
        }
        check(lighting);
    }
    {
        auto bloom = types.settings<BloomPass::Settings>("BloomSettings");
        if (bloom)
        {
            bloom->displayName("Bloom")
                .field("downsampleScale", &BloomPass::Settings::downsampleScale, { .widget = reflect::FieldWidget::Slider, .min = 0.0, .max = 2.0 })
                .field("upsampleScale", &BloomPass::Settings::upsampleScale, { .widget = reflect::FieldWidget::Slider, .min = 0.0, .max = 2.0 });
        }
        check(bloom);
    }
    {
        auto culling = types.settings<CullingPass::Settings>("CullingSettings");
        if (culling)
            culling->displayName("Culling").field("occlusion", &CullingPass::Settings::occlusion);
        check(culling);
    }
    if (result.status)
        result.status = types.validate();
    return result;
}

auto passSettings() -> const PassSettingsTypes&
{
    static const PassSettingsTypes settings = registerPassSettings();
    return settings;
}
}

auto passSettingsTypes() -> const reflect::TypeRegistry&
{
    return passSettings().types;
}

auto validatePassSettingsTypes() -> std::expected<void, reflect::Error>
{
    return passSettings().status;
}

namespace detail
{
auto passSettings(std::type_index type, void* object) -> render_graph::PassSettings
{
    const auto* info = passSettingsTypes().find(type);
    assert(info && "A pass's settings type is registered in passSettingsTypes");
    return render_graph::PassSettings{ .type = *info, .object = object };
}
}
}
