module;
// <compare>: MSVC needs it wherever Vulkan-Hpp's defaulted operator<=> is instantiated.

export module aegis.renderer;
import std;
export import :error;
import aegis.rhi;
import aegis.platform;

export namespace aegis::renderer
{
class Renderer
{
public:
    /// @brief Render targets the renderer owns, used instead of a swapchain when there is no window.
    struct Offscreen
    {
        rhi::Extent2D extent{ 0, 0 };
        rhi::Format format{ rhi::Format::RGBA8_UNORM };
    };

    struct Desc
    {
        rhi::Context& context;
        rhi::Device& device;
        /// @brief nullptr renders offscreen: no swapchain, so no acquire and no present.
        const platform::Window* window{ nullptr };
        Offscreen offscreen{}; // Used only without a window
        /// @brief The present mode to ask the window's surface for (Renderer::presentMode gives the one in use).
        rhi::PresentMode presentMode{ rhi::PresentMode::Mailbox };
    };

    struct FrameContext
    {
        rhi::CommandBuffer commandBuffer;
        rhi::Semaphore imageAvailable;
        std::uint64_t timelineValue{ 0 };
    };

    /// @brief What a frame callback records into. 'cmd' is already begun and 'target' is in
    ///        ResourceState::colorAttachment; the callback must leave it there. The renderer records
    ///        the transitions around the callback and ends the command buffer.
    struct FrameInfo
    {
        rhi::CommandBuffer& cmd;
        rhi::ImageViewHandle target;
        std::uint32_t frameIndex;
        rhi::Extent2D extent;
    };

    static constexpr std::uint32_t maxFramesInFlight{ 2 };

    [[nodiscard]] static auto create(const Desc& desc) -> std::expected<std::unique_ptr<Renderer>, Error>;

    /// @brief Waits for the GPU first: the frame command buffers and semaphores may still be in use.
    ~Renderer();

    [[nodiscard]] auto offscreen() const noexcept -> bool { return !m_swapchain; }
    [[nodiscard]] auto extent() const noexcept -> rhi::Extent2D { return m_extent; }
    [[nodiscard]] auto targetFormat() const noexcept -> rhi::Format { return m_targetFormat; }

    /// @brief The present mode in use: the one asked for or, where the surface lacks it, Fifo. Offscreen nothing is
    ///        presented, and it is Desc's.
    [[nodiscard]] auto presentMode() const noexcept -> rhi::PresentMode { return m_swapchain ? m_swapchain->presentMode() : m_presentMode; }

    /// @brief Asks for another present mode: needsResize() is then true, and the next resize() recreates the swapchain
    ///        with it. Offscreen, nothing.
    auto setPresentMode(rhi::PresentMode mode) noexcept -> void;

    /// @brief The offscreen target of frame slot 'frameIndex'. Offscreen only.
    [[nodiscard]] auto offscreenTarget(std::uint32_t frameIndex) const -> const rhi::Texture&;

    /// @brief The milliseconds the last renderFrame spent blocked rather than working: waiting for the frame slot's
    ///        previous submission (the GPU), for a swapchain image and for the present (the display). A frame's time
    ///        less this is the CPU's.
    [[nodiscard]] auto waitMs() const noexcept -> double { return m_waitMs; }

    [[nodiscard]] auto needsResize() const noexcept -> bool
    {
        return m_needsResize || (m_swapchain && m_swapchain->needsRecreation());
    }

    /// @brief Renders and presents one frame. A frame skipped because the swapchain is out of date is
    ///        not an error (needsResize() is then true); any error returned is fatal: stop rendering.
    [[nodiscard]] auto renderFrame(const std::function<void(const FrameInfo&)>& drawFunc) noexcept
        -> std::expected<void, Error>;

    /// @brief Recreates the swapchain, with the present mode asked for (offscreen: the targets). Textures that follow its extent are the
    ///        owner's to recreate with the new extent(), e.g. render_graph::FrameGraph::resized.
    /// @note An error leaves the swapchain or the targets half replaced: it is fatal.
    [[nodiscard]] auto resize(rhi::Extent2D newSize) -> std::expected<void, Error>;

private:
    Renderer(rhi::Context& context,
        rhi::Device& device,
        std::optional<rhi::Swapchain>&& swapchain,
        rhi::Extent2D extent,
        rhi::Format targetFormat,
        rhi::PresentMode presentMode,
        rhi::CommandPool&& commandPool,
        std::vector<FrameContext>&& frameContext);

    [[nodiscard]] static auto createFrameContext(
        const rhi::Device& device,
        const rhi::CommandPool& pool) noexcept
        -> std::expected<std::vector<FrameContext>, Error>;

    auto createOffscreenTargets() -> std::expected<void, Error>;

    auto beginFrame() noexcept -> std::expected<FrameInfo, Error>;
    auto endFrame() noexcept -> std::expected<void, Error>;

    rhi::Context& m_context;
    rhi::Device& m_device;
    std::optional<rhi::Swapchain> m_swapchain;    // nullopt when offscreen
    std::vector<rhi::Texture> m_offscreenTargets; // One per frame in flight; empty with a swapchain
    rhi::Extent2D m_extent;
    rhi::Format m_targetFormat;
    rhi::PresentMode m_presentMode; // The one asked for; the swapchain knows the one in use
    rhi::CommandPool m_commandPool;
    std::vector<FrameContext> m_frameContext;
    std::uint32_t m_currentFrame{ 0 };
    bool m_needsResize{ false };
    bool m_zeroExtent{ false }; // The last resize() was to a zero extent: renderFrame skips
    double m_waitMs{ 0.0 };     // See waitMs
};
}
