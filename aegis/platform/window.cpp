module;
#include <cassert>

#include "GLFW/glfw3.h"

module aegis.platform;

import std;
import aegis.core;

namespace aegis::platform
{
namespace
{
// GLFW is process-wide state: the first window initializes it, the last one terminates it.
detail::InitRefCount s_glfwUsers;
detail::GlfwErrorCapture s_glfwErrors;

auto onGlfwError(int code, const char* description) -> void
{
    s_glfwErrors.record(code, description ? description : "");
}

auto initGlfw() -> bool
{
    glfwSetErrorCallback(onGlfwError); // Before glfwInit: that is where "no display" is reported
    return glfwInit() == GLFW_TRUE;
}
}

auto Window::create(const Desc& desc) -> std::expected<Window, Error>
{
    (void)s_glfwErrors.take(); // Forget anything older, it is not why this call fails
    if (!s_glfwUsers.acquire(initGlfw))
        return std::unexpected{ detail::initError(s_glfwErrors.take()) };

    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
    glfwWindowHint(GLFW_RESIZABLE, GLFW_TRUE);
    glfwWindowHint(GLFW_AUTO_ICONIFY, GLFW_FALSE); // A fullscreen window stays up while another monitor has the focus
    // On Windows a window that opens in fullscreen is hidden until it covers the monitor, so it doesn't flash up
    // windowed. X11 places a window only when it shows, and Wayland shows none before its first frame.
    const bool startsHidden = desc.mode == WindowMode::Fullscreen && glfwGetPlatform() == GLFW_PLATFORM_WIN32;
    glfwWindowHint(GLFW_VISIBLE, startsHidden ? GLFW_FALSE : GLFW_TRUE);

    const std::string title{ desc.title }; // GLFW reads a null-terminated string
    GLFWwindow* handle = glfwCreateWindow(static_cast<int>(desc.width),
        static_cast<int>(desc.height),
        title.c_str(),
        nullptr,
        nullptr);
    if (!handle)
    {
        s_glfwUsers.release(glfwTerminate);
        return std::unexpected{ detail::windowError(s_glfwErrors.take()) };
    }

    Window window{ handle, desc };
    if (desc.mode == WindowMode::Fullscreen)
    {
        window.setMode(WindowMode::Fullscreen);
        window.resetResized(); // Nobody has used the first size yet
    }
    if (startsHidden)
    {
        glfwShowWindow(handle); // For a window that stayed windowed: covering a monitor shows it, but without the focus
        glfwFocusWindow(handle);
    }
    return window;
}

Window::Window(GLFWwindow* window, const Desc& desc) :
    m_window{ window },
    m_width{ desc.width },
    m_height{ desc.height },
    m_screenWidth{ desc.width },
    m_screenHeight{ desc.height },
    m_title{ desc.title }
{
    glfwGetWindowContentScale(m_window, &m_contentScale, nullptr);

    glfwSetWindowUserPointer(m_window, this);
    // Framebuffer size, not window size: it is what a swapchain must match, and update() reads it too.
    glfwSetFramebufferSizeCallback(m_window, onFramebufferResize);
    glfwSetKeyCallback(m_window, onKey);
    glfwSetMouseButtonCallback(m_window, onMouseButton);
    glfwSetCursorPosCallback(m_window, onCursorPos);
    glfwSetScrollCallback(m_window, onScroll);
    // Here with the others, before the engine's ImGui backend installs its own: that one chains to the callbacks it finds
    glfwSetCharCallback(m_window, onChar);
    glfwSetWindowContentScaleCallback(m_window, onContentScale);
    glfwSetWindowCloseCallback(m_window, onClose);
}

Window::Window(Window&& other) noexcept :
    m_window{ std::exchange(other.m_window, nullptr) },
    m_width{ other.m_width },
    m_height{ other.m_height },
    m_screenWidth{ other.m_screenWidth },
    m_screenHeight{ other.m_screenHeight },
    m_windowed{ other.m_windowed },
    m_wasResized{ other.m_wasResized },
    m_contentScale{ other.m_contentScale },
    m_title{ std::move(other.m_title) },
    m_keyHandler{ std::move(other.m_keyHandler) },
    m_contentScaleHandler{ std::move(other.m_contentScaleHandler) },
    m_closeHandler{ std::move(other.m_closeHandler) },
    m_events{ std::move(other.m_events) }
{
    if (m_window)
        glfwSetWindowUserPointer(m_window, this);
}

Window::~Window()
{
    if (m_window)
    {
        glfwDestroyWindow(m_window);
        s_glfwUsers.release(glfwTerminate);
    }
}

auto Window::shouldClose() const -> bool
{
    return glfwWindowShouldClose(m_window);
}

auto Window::setTitle(std::string_view title) -> void
{
    m_title = title; // Also the null-terminated string GLFW reads
    glfwSetWindowTitle(m_window, m_title.c_str());
}

auto Window::setIcon(std::uint32_t width, std::uint32_t height, std::span<const std::byte> rgba) -> void
{
    assert(width > 0 && height > 0 && rgba.size() == std::size_t{ width } * height * 4);
    if (glfwGetPlatform() == GLFW_PLATFORM_WAYLAND)
        return; // GLFW would report it as an error; the compositor takes the icon from the desktop entry
    // GLFW copies the pixels before it returns and never writes them
    const GLFWimage image{ .width = static_cast<int>(width), .height = static_cast<int>(height), .pixels = reinterpret_cast<unsigned char*>(const_cast<std::byte*>(rgba.data())) };
    glfwSetWindowIcon(m_window, 1, &image);
}

auto Window::setMode(WindowMode mode) -> void
{
    if (mode == this->mode())
        return;
    if (glfwGetWindowAttrib(m_window, GLFW_ICONIFIED))
        glfwRestoreWindow(m_window); // A minimized window has no place to remember or to cover a monitor from

    if (mode == WindowMode::Windowed)
    {
        glfwSetWindowMonitor(m_window, nullptr, m_windowed.x, m_windowed.y, m_windowed.width, m_windowed.height, GLFW_DONT_CARE);
        readSize();
        return;
    }

    std::vector<GLFWmonitor*> monitors;
    std::vector<detail::ScreenRect> rects;
    int count{ 0 };
    GLFWmonitor** const connected = glfwGetMonitors(&count);
    for (int i = 0; i < count; ++i)
    {
        const GLFWvidmode* const video = glfwGetVideoMode(connected[i]);
        if (!video)
            continue;
        detail::ScreenRect rect{ .width = video->width, .height = video->height };
        glfwGetMonitorPos(connected[i], &rect.x, &rect.y);
        monitors.push_back(connected[i]);
        rects.push_back(rect);
    }
    if (monitors.empty())
    {
        log::warn("The window stays windowed: no monitor to cover");
        return;
    }

    detail::ScreenRect current;
    glfwGetWindowPos(m_window, &current.x, &current.y); // (0, 0) on Wayland
    glfwGetWindowSize(m_window, &current.width, &current.height);
    // X11's window manager may not have answered the last switch to Windowed yet: the window still covers its monitor,
    // and what it goes back to stays as it was
    const bool stillCovers = std::ranges::any_of(rects, [&current](const detail::ScreenRect& monitor) {
        return monitor.x == current.x && monitor.y == current.y && monitor.width == current.width && monitor.height == current.height;
    });
    if (m_windowed.width == 0 || !stillCovers)
        m_windowed = current;
    // GLFW takes no size of 0, which a window dragged down to its title bar has
    m_windowed.width = std::max(m_windowed.width, 1);
    m_windowed.height = std::max(m_windowed.height, 1);
    const auto index = detail::monitorOf(m_windowed, rects);
    // The mode the monitor is in, so GLFW switches none. Its refresh rate too: for any rate, GLFW takes the highest.
    const GLFWvidmode* const video = glfwGetVideoMode(monitors[index]);
    glfwSetWindowMonitor(m_window, monitors[index], 0, 0, video->width, video->height, video->refreshRate);
    readSize();
}

auto Window::mode() const -> WindowMode
{
    return glfwGetWindowMonitor(m_window) ? WindowMode::Fullscreen : WindowMode::Windowed;
}

auto Window::clipboardText() const -> std::string
{
    // Null when the clipboard holds no text, which GLFW also reports as an error: not one of ours
    const char* text = glfwGetClipboardString(m_window);
    return text ? std::string{ text } : std::string{};
}

auto Window::setClipboardText(std::string_view text) -> void
{
    const std::string terminated{ text }; // GLFW reads a null-terminated string
    glfwSetClipboardString(m_window, terminated.c_str());
}

auto Window::close() -> void
{
    glfwSetWindowShouldClose(m_window, GLFW_TRUE);
}

auto Window::update() -> void
{
    glfwPollEvents();
    readSize();
}

auto Window::readSize() -> void
{
    int width, height;
    glfwGetFramebufferSize(m_window, &width, &height);
    m_width = static_cast<std::uint32_t>(width);
    m_height = static_cast<std::uint32_t>(height);
    glfwGetWindowSize(m_window, &width, &height);
    m_screenWidth = static_cast<std::uint32_t>(width);
    m_screenHeight = static_cast<std::uint32_t>(height);
}

auto Window::toPixels(CursorPosition cursor) const -> CursorPosition
{
    // A minimized window has no size to scale by
    if (m_screenWidth == 0 || m_screenHeight == 0)
        return cursor;
    return { cursor.x * m_width / m_screenWidth, cursor.y * m_height / m_screenHeight };
}

auto Window::waitEvents() -> void
{
    glfwWaitEvents();
}

auto Window::onFramebufferResize(GLFWwindow* glfwWindow, int newWidth, int newHeight) -> void
{
    const auto window = static_cast<Window*>(glfwGetWindowUserPointer(glfwWindow));
    window->m_width = static_cast<std::uint32_t>(newWidth);
    window->m_height = static_cast<std::uint32_t>(newHeight);
    window->m_wasResized = true;
}

auto Window::onKey(GLFWwindow* glfwWindow, int key, int /*scancode*/, int action, int mods) -> void
{
    const auto window = static_cast<Window*>(glfwGetWindowUserPointer(glfwWindow));
    window->m_events.emplace_back(KeyEvent{ static_cast<Key>(key), static_cast<KeyAction>(action), static_cast<Modifiers>(mods) });
    if (window->m_keyHandler)
        window->m_keyHandler(key, action, mods);
}

auto Window::onMouseButton(GLFWwindow* glfwWindow, int button, int action, int mods) -> void
{
    const auto window = static_cast<Window*>(glfwGetWindowUserPointer(glfwWindow));
    window->m_events.emplace_back(
        MouseButtonEvent{ static_cast<MouseButton>(button), static_cast<KeyAction>(action), static_cast<Modifiers>(mods) });
}

auto Window::onCursorPos(GLFWwindow* glfwWindow, double x, double y) -> void
{
    const auto window = static_cast<Window*>(glfwGetWindowUserPointer(glfwWindow));
    window->m_events.emplace_back(CursorEvent{ x, y });
}

auto Window::onScroll(GLFWwindow* glfwWindow, double x, double y) -> void
{
    const auto window = static_cast<Window*>(glfwGetWindowUserPointer(glfwWindow));
    window->m_events.emplace_back(ScrollEvent{ x, y });
}

auto Window::onChar(GLFWwindow* glfwWindow, unsigned int codepoint) -> void
{
    const auto window = static_cast<Window*>(glfwGetWindowUserPointer(glfwWindow));
    window->m_events.emplace_back(CharEvent{ static_cast<char32_t>(codepoint) });
}

auto Window::onContentScale(GLFWwindow* glfwWindow, float x, float /*y*/) -> void
{
    // One scale: the platforms GLFW supports scale both axes alike.
    const auto window = static_cast<Window*>(glfwGetWindowUserPointer(glfwWindow));
    window->m_contentScale = x;
    if (window->m_contentScaleHandler)
        window->m_contentScaleHandler(x);
}

auto Window::onClose(GLFWwindow* glfwWindow) -> void
{
    // GLFW has already set the close flag; a refusal clears it again.
    const auto window = static_cast<Window*>(glfwGetWindowUserPointer(glfwWindow));
    if (window->m_closeHandler && !window->m_closeHandler())
        glfwSetWindowShouldClose(glfwWindow, GLFW_FALSE);
}
}
