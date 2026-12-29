export module aegis.rhi:context;
import std;
import :device;
import aegis.rhi.types;
import vulkan;

// GLFW's window, named here so that this interface needs neither GLFW's header nor aegis.platform, whose input and
// window interfaces would then rebuild everything that imports aegis.rhi. extern "C++" attaches the declaration to
// the global module, where glfw3.h declares the same struct (aegis/assets/data/asset_types.cppm says why).
extern "C++"
{
struct GLFWwindow;
}

export namespace aegis::rhi
{
class Context
{
public:
    struct Desc
    {
        std::string_view appName;
        /// @brief The window to present to (platform::Window::glfwWindow()). nullptr runs headless: no surface, and
        ///        no window-system instance extensions.
        GLFWwindow* window{ nullptr };
    };

    static constexpr std::uint32_t vulkanVersion{ vk::makeApiVersion(0, 1, 3, 0) };
#ifdef NDEBUG
    static constexpr bool enableValidation{ false };
#else
    static constexpr bool enableValidation{ true };
#endif

    [[nodiscard]] static auto create(const Desc& desc) -> std::expected<std::unique_ptr<Context>, Error>;

    /// @brief Number of validation-layer errors reported so far (always 0 without validation).
    ///        Lets a test harness fail on errors instead of relying on someone reading stderr.
    [[nodiscard]] static auto validationErrorCount() noexcept -> std::uint32_t;

    /// @brief Sends a validation warning through the debug messenger, which reports it like one from
    ///        the layer (through aegis::log). Lets a test check where validation messages go.
    /// @return false without validation, when there is no messenger.
    [[nodiscard]] auto submitDebugMessage(std::string_view message) const -> bool;

    Context(
        vk::raii::Context context,
        vk::raii::Instance instance,
        vk::raii::DebugUtilsMessengerEXT messenger,
        vk::raii::SurfaceKHR surface);

    [[nodiscard]] auto instance() const -> const vk::raii::Instance& { return m_instance; }
    [[nodiscard]] auto surface() const -> const vk::raii::SurfaceKHR& { return m_surface; }
    [[nodiscard]] auto headless() const noexcept -> bool { return !*m_surface; }

    [[nodiscard]] auto createDevice(const Device::Desc& desc) const
        -> std::expected<std::unique_ptr<Device>, Error>;

private:
    [[nodiscard]] static auto createInstance(
        const vk::raii::Context& context,
        const Desc& desc)
        -> std::expected<vk::raii::Instance, Error>;
    [[nodiscard]] static auto createDebugMessenger(const vk::raii::Instance& instance)
        -> std::expected<vk::raii::DebugUtilsMessengerEXT, Error>;
    [[nodiscard]] static auto createSurface(
        const vk::raii::Instance& instance,
        const Desc& desc)
        -> std::expected<vk::raii::SurfaceKHR, Error>;
    [[nodiscard]] static auto findExtensions(const Desc& desc) -> std::vector<const char*>;
    [[nodiscard]] static auto findLayers(const vk::raii::Context& context)
        -> std::expected<std::vector<const char*>, Error>;

    vk::raii::Context m_context;
    vk::raii::Instance m_instance;
    vk::raii::DebugUtilsMessengerEXT m_debugMessenger;
    vk::raii::SurfaceKHR m_surface;
};
}
