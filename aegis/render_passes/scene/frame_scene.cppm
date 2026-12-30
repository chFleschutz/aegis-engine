module;
#include <cassert>

export module aegis.render_passes.scene:frame_scene;
import std;
import aegis.assets;
import aegis.math;
import aegis.rhi;
import :instance_store;

export namespace aegis::render_passes
{
/// @brief post_process.slang's tone mapping modes (the 'toneMappingMode' switch).
enum class ToneMapping : std::int32_t
{
    Reinhard = 0,
    Aces = 1,
};

/// @brief Where PostProcessingPass takes the exposure from.
enum class ExposureMode
{
    Manual, // FrameScene::PostProcess::exposure
    Auto,   // "Exposure", metered and adapted by AutoExposurePass
};

/// @brief How a sprite blends over what is behind it (sprite.slang's BLEND_* constants).
enum class SpriteBlend : std::uint32_t
{
    Alpha = 0,         // Straight alpha, covers by it
    Additive = 1,      // Straight alpha, covers nothing
    Premultiplied = 2, // The rgb already holds the alpha
};

/// @brief What a view is for. Each kind renders with its own passes (addScenePasses).
enum class ViewKind
{
    Main,   // The scene through a camera, lit and post-processed into its "Final"
    Shadow, // The depth of the scene seen from a light, into its "Depth" (or its tile of "ShadowAtlas"): a shadow map
            // a main view's lighting samples
};

/// @brief What the passes draw of the world in one frame: the instances, the views (each a camera with its
///        post-processing settings), the lights, the sprites, the decals, the sky's environment and the fog. Cameras, lights, sprites, decals,
///        environment and fog are copied out of the world once per frame (aegis::extractFrameScene); the instances are not copied, the store follows the world
///        as it changes (aegis::InstanceBridge). Passes read it instead of the ECS, and tests build one by hand.
struct FrameScene
{
    /// @brief A camera with this frame's matrices.
    struct Camera
    {
        math::Float4x4 view = math::Float4x4::identity();
        math::Float4x4 projection = math::Float4x4::identity();
        math::Float3 position{ 0.0f };
        /// @brief The camera jumped since the last frame (another camera, another world): nothing of earlier frames
        ///        carries over (CameraData::previousViewProjection is this frame's).
        bool cut{ false };
    };

    struct AmbientLight
    {
        math::Float3 color{ 1.0f };
        float intensity{ 1.0f };
    };

    struct DirectionalLight
    {
        math::Float3 color{ 1.0f };
        float intensity{ 1.0f };
        math::Float3 direction{ 0.0f, 0.0f, 1.0f }; // World space, normalized: towards the light
        float shadowDistance{ 50.0f };              // Meters from the camera its shadow covers (shadowCascadeSplits)
        float shadowBias{ 1.0f };                   // Shadow-map texels a shaded point moves along its normal
        std::uint32_t shadowCascades{ 4 };          // Shadow maps the distance is split into, 1 to maxShadowCascades
        float shadowSplitLambda{ 0.75f };           // 1: logarithmic splits, 0: uniform (shadowCascadeSplits)
    };

    struct PointLight
    {
        math::Float3 position{ 0.0f };
        math::Float3 color{ 1.0f };
        float intensity{ 1.0f };
        float range{ 20.0f };       // Meters; the light fades to zero there
        bool castsShadows{ false }; // Whether it competes for a point light's shadow views (selectShadowedPointLights)
        float shadowBias{ 1.0f };   // Shadow-map texels a shaded point moves along its normal
        /// @brief The index in 'views' of the first of the six point shadow views it casts its shadow through, one per
        ///        cube face in pointShadowFaceDirection's order, one after another (fitShadowViews); none: it is unshadowed this
        ///        frame.
        std::optional<std::uint32_t> shadowView;
    };

    struct SpotLight
    {
        math::Float3 position{ 0.0f };
        math::Float3 direction{ 0.0f, 0.0f, 1.0f }; // World space, normalized: where the cone points
        math::Float3 color{ 1.0f };
        float intensity{ 1.0f };
        float range{ 20.0f };                         // Meters; the light fades to zero there
        float innerConeAngle{ 0.0f };                 // Radians from the axis where the light starts to fade
        float outerConeAngle{ math::radians(45.0f) }; // Radians from the axis where it reaches zero
        bool castsShadows{ false };                   // Whether it competes for a spot shadow view (selectShadowedSpotLights)
        float shadowBias{ 1.0f };                     // Shadow-map texels a shaded point moves along its normal
        /// @brief The index in 'views' of the spot shadow view it casts its shadow through (fitShadowViews); none: it
        ///        is unshadowed this frame.
        std::optional<std::uint32_t> shadowView;
    };

    /// @brief A textured quad drawn in the world, turned to the camera, unlit (SpriteRenderSystem).
    struct Sprite
    {
        math::Float3 position{ 0.0f }; // World space: its center
        /// @brief World space, normalized: what its height runs along, the quad turning about it towards the camera;
        ///        zero: it faces the camera, lying in the view's plane.
        math::Float3 axis{ 0.0f };
        math::Float2 size{ 1.0f };                     // Meters: width, height
        math::Float4 color{ 1.0f };                    // Linear, the intensity in it; multiplies the texture
        math::Float4 uvRect{ 0.0f, 0.0f, 1.0f, 1.0f }; // The part of the texture shown: its offset (xy) and scale (zw)
        std::optional<rhi::TextureDescriptor> texture; // None: a plain quad of 'color'
        SpriteBlend blend{ SpriteBlend::Alpha };
    };

    /// @brief A material projected onto the opaque surfaces inside a box, by DecalPass. The box runs from -0.5 to 0.5 on
    ///        each axis of its own space and projects along that space's +Y.
    struct Decal
    {
        math::Float4x4 model = math::Float4x4::identity();        // Places the box in the world
        math::Float4x4 inverseModel = math::Float4x4::identity(); // The world in the box
        /// @brief Has a template, and is one of the store's heldMaterials(), which keep its parameter block.
        std::shared_ptr<const assets::Material> material;
        float opacity{ 1.0f };                   // 0 to 1, times the material's alpha
        float angleFade{ math::radians(60.0f) }; // Radians between a surface and the projection at which it has faded out
        std::int32_t order{ 0 };                 // The passes draw 'decals' as they are sorted, not by this
    };

    /// @brief The sky's image-based lighting; a texture the environment lacks is empty.
    struct Environment
    {
        std::optional<rhi::TextureDescriptor> irradiance;
        std::optional<rhi::TextureDescriptor> prefiltered;
        std::optional<rhi::TextureDescriptor> skybox;
    };

    /// @brief The world's height fog (aegis::HeightFog), which the lighting applies to everything a main view draws
    ///        lit, the sky and the sprites (fog::apply in shaders/modules/fog.slang).
    struct Fog
    {
        math::Float3 color{ 0.5f, 0.6f, 0.7f }; // Linear
        float density{ 0.02f };                 // Per meter, at 'height'
        float height{ 0.0f };                   // World Z, meters
        float heightFalloff{ 0.2f };            // Per meter above 'height' (0: uniform)
        float startDistance{ 0.0f };            // Meters from the camera with no fog
        float maxOpacity{ 1.0f };
        math::Float3 sunColor{ 1.0f, 0.9f, 0.7f }; // Scattered from the directional light, when there is one
        float sunIntensity{ 0.0f };
        float sunExponent{ 8.0f };
    };

    /// @brief How the frame is finished: tone mapping, exposure, gamma, bloom, color grading and a vignette (BloomPass,
    ///        PostProcessingPass). The defaults are the settings of a camera without an aegis::PostProcess.
    struct PostProcess
    {
        ToneMapping toneMapping{ ToneMapping::Aces };
        ExposureMode exposureMode{ ExposureMode::Manual };
        float exposure{ 1.0f };
        // Auto exposure (AutoExposurePass), in EV: log2 of the scene's luminance
        float exposureCompensation{ 0.0f }; // Added to the metered exposure
        float minExposure{ -10.0f };        // The clamp of the metered luminance
        float maxExposure{ 10.0f };
        float adaptationSpeedUp{ 3.0f };   // Per second, as the scene gets brighter
        float adaptationSpeedDown{ 1.0f }; // Per second, as the scene gets darker
        float gamma{ 2.2f };
        float bloomIntensity{ 0.1f };
        float bloomThreshold{ 0.0f };
        float bloomSoftThreshold{ 0.5f };
        // Color grading (PostProcessingPass), in linear HDR after exposure and before tone mapping; each at its
        // default leaves the frame as it is
        float temperature{ 6500.0f };     // Kelvin: the white light's (whiteBalance)
        float tint{ 0.0f };               // -1 green to 1 magenta
        math::Float3 colorFilter{ 1.0f }; // A linear multiplier of each channel
        float contrast{ 1.0f };           // In log2 around middleGrey
        float saturation{ 1.0f };         // Around the Rec. 709 luminance
        // The color lookup table (PostProcessingPass), in display space after tone mapping: none leaves the frame as it is
        std::optional<rhi::TextureDescriptor> colorLut;
        std::uint32_t colorLutSize{ 0 };  // Its N (render_passes::colorLutSize)
        float colorLutIntensity{ 1.0f };  // 0 to 1: how much of the table's color replaces the frame's
        float vignetteIntensity{ 0.0f };  // How dark the corners get
        float vignetteSmoothness{ 0.5f }; // How gradually it darkens
    };

    /// @brief One rendering of the world in the frame: its scene passes run in a frame graph scope of its name, with
    ///        resources of their own (ViewContext::index picks the view by its index in 'views').
    struct View
    {
        std::string name;
        /// @brief None: the world has no camera to render through, and the view's passes draw nothing.
        std::optional<Camera> camera;
        /// @brief The extent its textures have; none: the output's (the window, or the offscreen target).
        std::optional<rhi::Extent2D> extent;
        ViewKind kind{ ViewKind::Main };
        /// @brief A main view's: the index in 'views' of the first of the directional light's shadow views (its
        ///        cascades, maxShadowCascades of them one after another) that its lighting samples (ViewPlan::View::shadow);
        ///        none: it is lit unshadowed.
        std::optional<std::uint32_t> shadow;
        /// @brief A spot or point shadow view's: the tile of "ShadowAtlas" it draws into (shadowAtlasTile), in texels;
        ///        none: it draws into its own "Depth".
        std::optional<rhi::Rect2D> tile;
        /// @brief A main view's post-processing settings (aegis::resolvePostProcess: the main camera's, with the
        ///        post-process volumes at the view's camera blended over them); a shadow view keeps the defaults, and
        ///        nothing reads them.
        PostProcess postProcess;
    };

    const InstanceStore& instances;
    /// @brief The view plan's (ViewPlan::sceneViews), so a view's index is its index in the plan.
    std::vector<View> views;
    std::optional<AmbientLight> ambientLight;
    std::optional<DirectionalLight> directionalLight;
    std::vector<PointLight> pointLights;
    std::vector<SpotLight> spotLights;
    /// @brief In no particular order: each main view sorts them by its own camera.
    std::vector<Sprite> sprites;
    /// @brief In the order they are drawn, a later one over an earlier one.
    std::vector<Decal> decals;
    Environment environment;
    /// @brief None: no fog.
    std::optional<Fog> fog;
    /// @brief Seconds since the last frame, unscaled by any world's time scale or pause (what the engine's clock
    ///        ticked): what time-based effects such as auto exposure advance by.
    float deltaSeconds{ 0.0f };

    /// @brief The camera of the view at 'view' in views; none without one, or past the end.
    [[nodiscard]] auto camera(std::uint32_t view) const -> std::optional<Camera>
    {
        return view < views.size() ? views[view].camera : std::nullopt;
    }
};

/// @brief The sizes N a color lookup table may have (colorLutSize).
inline constexpr std::uint32_t colorLutMinSize{ 2 };
inline constexpr std::uint32_t colorLutMaxSize{ 64 };

/// @brief The size of the color lookup table in an image of 'extent' (FrameScene::PostProcess::colorLut): N for an N²×N
///        image of an N×N×N table (N slices side by side, red across a slice, green down it, blue picking the slice)
///        with N from colorLutMinSize to colorLutMaxSize; none otherwise.
[[nodiscard]] auto colorLutSize(rhi::Extent2D extent) -> std::optional<std::uint32_t>;

/// @brief Where the passes that read the frame scene find it. Whoever builds the graph owns one, hands it to those
///        passes (DefaultPassesDesc::scene) and points it at each frame's scene (bind) around FrameGraph::prepare
///        and execute; the frame graph itself never sees the scene.
class FrameSceneSource
{
public:
    /// @brief Keeps the source pointed at a scene until it ends, then points it back where it was.
    class [[nodiscard]] Scope
    {
    public:
        Scope(const Scope&) = delete;
        Scope(Scope&&) = delete;
        ~Scope() { m_source.m_current = m_previous; }

        auto operator=(const Scope&) -> Scope& = delete;
        auto operator=(Scope&&) -> Scope& = delete;

    private:
        friend class FrameSceneSource;

        Scope(FrameSceneSource& source, const FrameScene& scene) :
            m_source{ source },
            m_previous{ source.m_current }
        {
            m_source.m_current = &scene;
        }

        FrameSceneSource& m_source;
        const FrameScene* m_previous;
    };

    FrameSceneSource() = default;
    FrameSceneSource(const FrameSceneSource&) = delete;
    FrameSceneSource(FrameSceneSource&&) = delete;
    ~FrameSceneSource() = default;

    auto operator=(const FrameSceneSource&) -> FrameSceneSource& = delete;
    auto operator=(FrameSceneSource&&) -> FrameSceneSource& = delete;

    /// @brief Points the source at 'scene' for as long as the returned scope lives.
    [[nodiscard]] auto bind(const FrameScene& scene) -> Scope { return Scope{ *this, scene }; }
    auto bind(const FrameScene&& scene) -> Scope = delete;

    /// @brief Whether a scene is bound.
    [[nodiscard]] auto bound() const noexcept -> bool { return m_current != nullptr; }
    /// @brief The bound scene. Only while one is bound: in FrameGraph::prepare and execute.
    [[nodiscard]] auto current() const -> const FrameScene&
    {
        assert(m_current && "No frame scene is bound: bind one around FrameGraph::prepare and execute");
        return *m_current;
    }

private:
    const FrameScene* m_current{ nullptr };
};
}

export namespace aegis::render_passes::names
{
// The view the world renders through when the shell asks for none: the main camera, presented. Its resources are
// scoped to it like any view's ("Main/Depth", see scopedName).
inline constexpr std::string_view mainView{ "Main" };
}
