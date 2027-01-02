module aegis.world;

import std;
import aegis.reflect;

namespace aegis::world
{
auto registerComponents(reflect::TypeRegistry& types) -> std::expected<void, reflect::Error>
{
    using reflect::FieldWidget;

    // The first failure: a later registration is skipped once one fails
    std::expected<void, reflect::Error> status;
    auto check = [&](const auto& builder) {
        if (!status)
            return;
        if (!builder)
            status = std::unexpected{ builder.error() };
        else if (!builder->status())
            status = builder->status();
    };

    {
        auto builder = registerComponent<Transform>(types, "Transform");
        if (builder)
        {
            builder->field("location", &Transform::location, { .step = 0.1, .unit = "m" })
                .field("rotation", &Transform::rotation)
                .field("scale", &Transform::scale, { .step = 0.01 });
        }
        check(builder);
    }
    {
        auto builder = registerComponent<DynamicTag>(types, "DynamicTag");
        if (builder)
            builder->displayName("Dynamic").category("Transform");
        check(builder);
    }
    {
        auto builder = registerSingleton<MainCamera>(types, "MainCamera");
        if (builder)
            builder->displayName("Main Camera").category("Camera");
        check(builder);
    }
    {
        auto builder = registerComponent<Camera>(types, "Camera");
        if (builder)
        {
            builder->category("Camera")
                .field("fov", &Camera::fov, { .widget = FieldWidget::Angle, .min = math::radians(1.0), .max = math::radians(179.0), .tooltip = "Vertical field of view" })
                .field("near", &Camera::near, { .min = 0.001, .step = 0.01, .tooltip = "Distance to the near clipping plane" })
                .field("far", &Camera::far, { .min = 0.001, .step = 1.0, .tooltip = "Distance to the far clipping plane" });
        }
        check(builder);
    }
    {
        auto builder = registerComponent<PostProcess>(types, "PostProcess");
        if (builder)
        {
            builder->displayName("Post Process")
                .category("Camera")
                .field("toneMapping", &PostProcess::toneMapping, { .tooltip = "How HDR colors map to the screen", .group = "Tone Mapping" })
                .field("exposureMode", &PostProcess::exposureMode, { .tooltip = "Manual: the exposure below. Auto: metered from the frame and adapted over time", .group = "Exposure" })
                .field("exposure", &PostProcess::exposure, { .widget = FieldWidget::Slider, .min = 0.1, .max = 10.0, .tooltip = "The multiplier of the frame's colors", .group = "Exposure" })
                .activeWhen("exposureMode", ExposureMode::Manual)
                .field("exposureCompensation", &PostProcess::exposureCompensation, { .widget = FieldWidget::Slider, .min = -5.0, .max = 5.0, .tooltip = "EV added to the metered exposure (positive: brighter)", .group = "Exposure" })
                .activeWhen("exposureMode", ExposureMode::Auto)
                .field("minExposure", &PostProcess::minExposure, { .widget = FieldWidget::Slider, .min = -16.0, .max = 16.0, .tooltip = "The darkest scene luminance metered, in EV (log2 of the luminance)", .group = "Exposure", .advanced = true })
                .activeWhen("exposureMode", ExposureMode::Auto)
                .field("maxExposure", &PostProcess::maxExposure, { .widget = FieldWidget::Slider, .min = -16.0, .max = 16.0, .tooltip = "The brightest scene luminance metered, in EV (log2 of the luminance)", .group = "Exposure", .advanced = true })
                .activeWhen("exposureMode", ExposureMode::Auto)
                .field("adaptationSpeedUp", &PostProcess::adaptationSpeedUp, { .min = 0.0, .step = 0.1, .tooltip = "Per second, how fast it adapts as the scene gets brighter", .group = "Exposure", .advanced = true })
                .activeWhen("exposureMode", ExposureMode::Auto)
                .field("adaptationSpeedDown", &PostProcess::adaptationSpeedDown, { .min = 0.0, .step = 0.1, .tooltip = "Per second, how fast it adapts as the scene gets darker", .group = "Exposure", .advanced = true })
                .activeWhen("exposureMode", ExposureMode::Auto)
                .field("gamma", &PostProcess::gamma, { .widget = FieldWidget::Slider, .min = 1.0, .max = 5.0, .tooltip = "Not applied to a target that encodes sRGB itself", .group = "Tone Mapping" })
                .field("bloomIntensity", &PostProcess::bloomIntensity, { .widget = FieldWidget::Slider, .min = 0.0, .max = 2.0, .group = "Bloom" })
                .field("bloomThreshold", &PostProcess::bloomThreshold, { .widget = FieldWidget::Slider, .min = 0.0, .max = 2.0, .tooltip = "The brightness bloom starts at", .group = "Bloom" })
                .field("bloomSoftThreshold", &PostProcess::bloomSoftThreshold, { .widget = FieldWidget::Slider, .min = 0.0, .max = 2.0, .tooltip = "How gradually bloom starts (0: a hard cut)", .group = "Bloom", .advanced = true })
                .field("temperature", &PostProcess::temperature, { .widget = FieldWidget::Slider, .min = 1500.0, .max = 15000.0, .unit = "K", .tooltip = "The white balance: the color temperature white light takes on (lower: warmer)", .group = "Color Grading" })
                .field("tint", &PostProcess::tint, { .widget = FieldWidget::Slider, .min = -1.0, .max = 1.0, .tooltip = "The white balance's tint: -1 green, 1 magenta", .group = "Color Grading" })
                .field("colorFilter", &PostProcess::colorFilter, { .widget = FieldWidget::Color, .tooltip = "Multiplies each channel of the frame's colors", .group = "Color Grading" })
                .field("contrast", &PostProcess::contrast, { .widget = FieldWidget::Slider, .min = 0.0, .max = 2.0, .tooltip = "Spreads the colors from middle grey (1: unchanged)", .group = "Color Grading" })
                .field("saturation", &PostProcess::saturation, { .widget = FieldWidget::Slider, .min = 0.0, .max = 2.0, .tooltip = "0: grey, 1: unchanged, 2: twice as colorful", .group = "Color Grading" })
                .field("colorLut", &PostProcess::colorLut, { .tooltip = "A color lookup table, applied after tone mapping: a graded copy of the engine's neutral_lut.png (an N²×N image), imported with sRGB off", .group = "Color Grading" })
                .field("colorLutIntensity", &PostProcess::colorLutIntensity, { .widget = FieldWidget::Slider, .min = 0.0, .max = 1.0, .tooltip = "How much of the lookup table's color replaces the frame's (0: none)", .group = "Color Grading" })
                .field("vignetteIntensity", &PostProcess::vignetteIntensity, { .widget = FieldWidget::Slider, .min = 0.0, .max = 1.0, .tooltip = "How dark the image's corners get (0: no vignette)", .group = "Vignette" })
                .field("vignetteSmoothness", &PostProcess::vignetteSmoothness, { .widget = FieldWidget::Slider, .min = 0.01, .max = 1.0, .tooltip = "How gradually the vignette darkens towards the corners", .group = "Vignette" });
        }
        check(builder);
    }
    {
        auto builder = registerComponent<AmbientLight>(types, "AmbientLight");
        if (builder)
        {
            builder->displayName("Ambient Light")
                .category("Lighting")
                .field("color", &AmbientLight::color, { .widget = FieldWidget::Color })
                .field("intensity", &AmbientLight::intensity, { .widget = FieldWidget::Slider, .min = 0.0, .max = 1.0 });
        }
        check(builder);
    }
    {
        auto builder = registerComponent<DirectionalLight>(types, "DirectionalLight");
        if (builder)
        {
            builder->displayName("Directional Light")
                .category("Lighting")
                .field("color", &DirectionalLight::color, { .widget = FieldWidget::Color })
                .field("intensity", &DirectionalLight::intensity, { .min = 0.0, .step = 0.1 })
                .field("shadowDistance", &DirectionalLight::shadowDistance, { .min = 1.0, .step = 1.0, .tooltip = "Distance in meters from the camera that the shadow covers" })
                .field("shadowBias", &DirectionalLight::shadowBias, { .min = 0.0, .step = 0.1, .tooltip = "Shadow-map texels a surface moves along its normal so it doesn't shadow itself" })
                .field("shadowCascades", &DirectionalLight::shadowCascades, { .widget = FieldWidget::Slider, .min = 1.0, .max = 4.0, .tooltip = "Shadow maps the shadow distance is split into, each sharper nearer the camera" })
                .field("shadowSplitLambda", &DirectionalLight::shadowSplitLambda, { .widget = FieldWidget::Slider, .min = 0.0, .max = 1.0, .tooltip = "How the cascades split the shadow distance: 0 into equal parts, 1 each the same factor longer than the one before" });
        }
        check(builder);
    }
    {
        auto builder = registerComponent<PointLight>(types, "PointLight");
        if (builder)
        {
            builder->displayName("Point Light")
                .category("Lighting")
                .field("color", &PointLight::color, { .widget = FieldWidget::Color })
                .field("intensity", &PointLight::intensity, { .min = 0.0, .step = 1.0 })
                .field("range", &PointLight::range, { .min = 0.01, .step = 0.1, .tooltip = "Distance in meters where the light fades to zero" })
                .field("castsShadows", &PointLight::castsShadows, { .tooltip = "Casts shadows if it is among the point lights closest to the camera that do (at most 2)" })
                .field("shadowBias", &PointLight::shadowBias, { .min = 0.0, .step = 0.1, .tooltip = "Shadow-map texels a surface moves along its normal so it doesn't shadow itself" });
        }
        check(builder);
    }
    {
        auto builder = registerComponent<SpotLight>(types, "SpotLight");
        if (builder)
        {
            builder->displayName("Spot Light")
                .category("Lighting")
                .field("color", &SpotLight::color, { .widget = FieldWidget::Color })
                .field("intensity", &SpotLight::intensity, { .min = 0.0, .step = 1.0 })
                .field("range", &SpotLight::range, { .min = 0.01, .step = 0.1, .tooltip = "Distance in meters where the light fades to zero" })
                .field("innerConeAngle", &SpotLight::innerConeAngle, { .widget = FieldWidget::Angle, .min = 0.0, .max = math::radians(90.0), .tooltip = "Angle from the axis where the light starts to fade" })
                .field("outerConeAngle", &SpotLight::outerConeAngle, { .widget = FieldWidget::Angle, .min = 0.0, .max = math::radians(90.0), .tooltip = "Angle from the axis where the light reaches zero" })
                .field("castsShadows", &SpotLight::castsShadows, { .tooltip = "Casts shadows if it is among the spot lights closest to the camera that do (at most 4)" })
                .field("shadowBias", &SpotLight::shadowBias, { .min = 0.0, .step = 0.1, .tooltip = "Shadow-map texels a surface moves along its normal so it doesn't shadow itself" });
        }
        check(builder);
    }
    {
        auto builder = registerComponent<MeshRenderer>(types, "MeshRenderer");
        if (builder)
        {
            builder->displayName("Mesh Renderer")
                .category("Rendering")
                .field("mesh", &MeshRenderer::mesh)
                .field("material", &MeshRenderer::material);
        }
        check(builder);
    }
    {
        auto builder = registerComponent<Hidden>(types, "Hidden");
        if (builder)
            builder->category("Rendering").tooltip("Draws nothing of this entity and what is below it: meshes, billboards, decals, particles, point and spot lights. Physics, scripts and sounds go on. It acts in play only: while you edit, the entity shows");
        check(builder);
    }
    {
        auto builder = registerComponent<Tint>(types, "Tint");
        if (builder)
        {
            builder->category("Rendering")
                .tooltip("Changes the look of the meshes of this entity and what is below it, without a material of their own. A Tint further down replaces it there")
                .field("color", &Tint::color, { .widget = FieldWidget::Color, .tooltip = "Multiplies the surface's color. It can only darken: Emissive brightens" })
                .field("emissive", &Tint::emissive, { .min = 0.0, .step = 0.1, .tooltip = "Red, green and blue of the light the surface gives off on top of its material's: above 1 it can bloom" });
        }
        check(builder);
    }
    {
        auto builder = registerComponent<ViewModel>(types, "ViewModel");
        if (builder)
        {
            builder->displayName("View Model")
                .category("Rendering")
                .field("fov", &ViewModel::fov, { .widget = FieldWidget::Angle, .min = math::radians(1.0), .max = math::radians(179.0), .tooltip = "Vertical field of view the meshes on this entity and below it are drawn with, whatever the main camera's is" })
                .field("depthScale", &ViewModel::depthScale, { .widget = FieldWidget::Slider, .min = 0.01, .max = 1.0, .tooltip = "Draws them this many times as far from the main camera, in front of the walls. To move with the camera, each entity held needs a Dynamic tag. The camera's near plane still clips them: lower its Near to match (at 0.3, a part 0.3 m away needs a Near below 0.09)" });
        }
        check(builder);
    }
    {
        auto builder = registerComponent<Billboard>(types, "Billboard");
        if (builder)
        {
            builder->category("Rendering")
                .field("texture", &Billboard::texture, { .tooltip = "None: a plain quad of the color" })
                .field("color", &Billboard::color, { .widget = FieldWidget::Color, .tooltip = "Multiplies the texture; its alpha is the opacity" })
                .field("intensity", &Billboard::intensity, { .min = 0.0, .step = 0.1, .tooltip = "Multiplies the color: above 1 it can bloom" })
                .field("size", &Billboard::size, { .min = 0.0, .step = 0.01, .unit = "m", .tooltip = "Width and height, times the entity's scale" })
                .field("facing", &Billboard::facing, { .tooltip = "Camera: upright on screen. Axis: a beam along the entity's forward axis, turned about it towards the camera" })
                .field("blend", &Billboard::blend, { .tooltip = "Alpha: covers by its alpha. Additive: adds its color, a glow. Premultiplied: its color already holds its alpha" });
        }
        check(builder);
    }
    {
        auto builder = registerComponent<Decal>(types, "Decal");
        if (builder)
        {
            builder->category("Rendering")
                .field("material", &Decal::material, { .tooltip = "A PBR material: its color, normal, ambient occlusion, roughness and metallic cover the surface by its alpha. An unlit one shows nothing of its color, only blackens the surface. Leave the border of its images transparent" })
                .field("opacity", &Decal::opacity, { .widget = FieldWidget::Slider, .min = 0.0, .max = 1.0, .tooltip = "Times the material's alpha" })
                .field("angleFade", &Decal::angleFade, { .widget = FieldWidget::Angle, .min = math::radians(1.0), .max = math::radians(90.0), .tooltip = "How far a surface may turn away from the projection, which runs along the entity's forward axis: the decal is full on a surface facing it and gone at this angle" })
                .field("order", &Decal::order, { .tooltip = "Where decals overlap, a higher order covers a lower one" });
        }
        check(builder);
    }
    {
        auto builder = registerSingleton<Sky>(types, "Sky");
        if (builder)
            builder->category("Rendering").field("environment", &Sky::environment);
        check(builder);
    }
    {
        auto builder = registerSingleton<HeightFog>(types, "HeightFog");
        if (builder)
        {
            builder->displayName("Height Fog")
                .category("Rendering")
                .field("color", &HeightFog::color, { .widget = FieldWidget::Color, .tooltip = "The fog's color, which it blends what is behind it towards" })
                .field("density", &HeightFog::density, { .min = 0.0, .max = 10.0, .step = 0.001, .tooltip = "Per meter at the fog's height (its entity's Z)" })
                .field("heightFalloff", &HeightFog::heightFalloff, { .min = 0.0, .max = 10.0, .step = 0.01, .tooltip = "Per meter above the fog's height: how fast it thins (0: the same density everywhere)" })
                .field("startDistance", &HeightFog::startDistance, { .min = 0.0, .step = 1.0, .unit = "m", .tooltip = "Distance from the camera with no fog" })
                .field("maxOpacity", &HeightFog::maxOpacity, { .widget = FieldWidget::Slider, .min = 0.0, .max = 1.0, .tooltip = "How much of what is behind the fog it hides at most" })
                .field("sunColor", &HeightFog::sunColor, { .widget = FieldWidget::Color, .tooltip = "The color of the glow towards the directional light", .group = "Sun" })
                .field("sunIntensity", &HeightFog::sunIntensity, { .min = 0.0, .max = 100.0, .step = 0.1, .tooltip = "How bright the glow towards the directional light is (0: none)", .group = "Sun" })
                .field("sunExponent", &HeightFog::sunExponent, { .min = 1.0, .max = 256.0, .step = 1.0, .tooltip = "How tight the glow around the directional light is", .group = "Sun" });
        }
        check(builder);
    }
    {
        auto builder = registerComponent<PostProcessVolume>(types, "PostProcessVolume");
        if (builder)
        {
            builder->displayName("Post Process Volume")
                .category("Rendering")
                .field("unbounded", &PostProcessVolume::unbounded, { .tooltip = "Covers everywhere, whatever the transform; else the unit box the transform's scale sizes" })
                .field("priority", &PostProcessVolume::priority, { .min = 0.0, .step = 1.0, .tooltip = "Volumes blend in from the lowest priority to the highest, over the main camera's Post Process" })
                .field("blendDistance", &PostProcessVolume::blendDistance, { .min = 0.0, .step = 0.1, .unit = "m", .tooltip = "Distance outside the box over which the volume's weight falls from 1 to 0" });
        }
        check(builder);
    }
    return status;
}
}
