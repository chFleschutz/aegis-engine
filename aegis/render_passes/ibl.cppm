export module aegis.render_passes:ibl;
import std;
import aegis.render_graph;
import aegis.assets;
import aegis.rhi;

export namespace aegis::render_passes
{
/// @brief An environment baking on the GPU (Ibl::bake): its cube and lighting maps, which a submit the CPU did not wait
///        for writes. It holds the equirectangular texture the bake reads until take(). Main thread only, as the device.
class PendingBake
{
public:
    /// @brief Whether the GPU finished the bake, without waiting (render_graph::PendingSubmit::done).
    [[nodiscard]] auto done() const -> bool { return m_submit.done(); }
    /// @brief Waits until the GPU finished the bake.
    /// @return False if the wait failed (a lost device).
    auto wait() const -> bool { return m_submit.wait(); }
    /// @brief The environment, once the bake is done (it waits for it otherwise), and lets the equirectangular texture
    ///        go. Once: a second take fails.
    [[nodiscard]] auto take() -> std::expected<std::shared_ptr<assets::Environment>, render_graph::Error>;

private:
    friend class Ibl; // Ibl::bake makes it

    PendingBake(std::shared_ptr<const assets::Texture> equirect, std::shared_ptr<assets::Environment> environment,
        render_graph::PendingSubmit submit);

    std::shared_ptr<const assets::Texture> m_equirect;  // What the bake reads; null once taken
    std::shared_ptr<assets::Environment> m_environment; // What it writes; null once taken
    render_graph::PendingSubmit m_submit;               // Last, so it goes first: it waits for the bake
};

/// @brief Image-based lighting precomputation on the GPU: environment cube maps from HDR images,
///        their diffuse irradiance and specular prefiltered maps, and the BRDF lookup table (which
///        does not depend on an environment).
///        Each call records, submits and waits, but bake, which does not wait; the results are in
///        ResourceState::shaderRead(ShaderStage::All).
class Ibl
{
public:
    static constexpr std::uint32_t irradianceSize{ 32 };
    static constexpr std::uint32_t prefilteredSize{ 128 };
    static constexpr std::uint32_t prefilteredMipLevels{ 5 }; // Roughness 0, 0.25, ..., 1
    static constexpr std::uint32_t brdfLutSize{ 512 };

    [[nodiscard]] static auto create(rhi::Device& device) -> std::expected<Ibl, render_graph::Error>;

    /// @brief An environment around an existing cube map (e.g. a solid-color default).
    [[nodiscard]] auto environmentFrom(std::shared_ptr<assets::Texture> cube) -> std::expected<std::shared_ptr<assets::Environment>, render_graph::Error>;

    /// @brief Bakes the environment of 'equirect': its cube with all its mips, the irradiance and the prefiltered maps,
    ///        recorded into one command buffer and submitted once, without waiting (render_graph::submitPending).
    ///        'equirect' must not be null.
    [[nodiscard]] auto bake(std::shared_ptr<const assets::Texture> equirect) -> std::expected<PendingBake, render_graph::Error>;

    [[nodiscard]] auto cubeFromEquirectangular(const assets::Texture& equirect)
        -> std::expected<std::shared_ptr<assets::Texture>, render_graph::Error>;
    [[nodiscard]] auto irradiance(const assets::Texture& cube) -> std::expected<std::shared_ptr<assets::Texture>, render_graph::Error>;
    [[nodiscard]] auto prefiltered(const assets::Texture& cube) -> std::expected<std::shared_ptr<assets::Texture>, render_graph::Error>;
    [[nodiscard]] auto brdfLut() -> std::expected<std::shared_ptr<assets::Texture>, render_graph::Error>;

private:
    Ibl(rhi::Device& device, rhi::Pipeline equirectToCube, rhi::Pipeline irradiance, rhi::Pipeline prefilter,
        rhi::Pipeline brdfLut);

    /// @brief A storage view (2D array over all layers) of one mip, freed by the caller.
    [[nodiscard]] auto storageView(const assets::Texture& texture, std::uint32_t mipLevel)
        -> std::expected<rhi::ImageViewHandle, render_graph::Error>;

    /// @brief A map a step writes, with the storage views of its first mips, which the caller frees once the step is
    ///        submitted (freeViews: the device keeps them until the GPU is done).
    struct Target
    {
        std::shared_ptr<assets::Texture> texture;
        std::vector<rhi::ImageViewHandle> views; // Mip 0 first
    };
    /// @brief The cube map 'name' of 'size' with 'mipLevels' mips, and storage views of its first 'views' mips.
    [[nodiscard]] auto target(std::string_view name, std::uint32_t size, std::uint32_t mipLevels, std::uint32_t views)
        -> std::expected<Target, render_graph::Error>;
    auto freeViews(const Target& target) -> void;

    // Each step's recording leaves its output in ResourceState::shaderRead(ShaderStage::All), which orders the dispatch
    // of the next step recorded after it.
    auto recordCube(const rhi::CommandBuffer& cmd, const assets::Texture& equirect, const Target& cube) const -> void;
    auto recordIrradiance(const rhi::CommandBuffer& cmd, const assets::Texture& cube, const Target& map) const -> void;
    auto recordPrefiltered(const rhi::CommandBuffer& cmd, const assets::Texture& cube, const Target& map) const -> void;

    rhi::Device* m_device;
    rhi::Pipeline m_equirectToCube;
    rhi::Pipeline m_irradiance;
    rhi::Pipeline m_prefilter;
    rhi::Pipeline m_brdfLut;
};
}
