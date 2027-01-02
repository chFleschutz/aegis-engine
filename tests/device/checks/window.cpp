module;

#ifdef _WIN32
// Win32 only to synthesize DPI and close messages for verifyWindow; other platforms skip those parts.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#define GLFW_EXPOSE_NATIVE_WIN32
#endif
#include <GLFW/glfw3.h>
#ifdef _WIN32
#include <GLFW/glfw3native.h>
#endif

module aegis.test;

import std;
import aegis.platform;
import aegis.renderer;
import aegis.rhi;

namespace aegis::test
{
namespace
{
// The size of the monitor a fullscreen window covers; nothing for a windowed one.
auto coveredMonitor(const platform::Window& window) -> std::optional<std::pair<std::uint32_t, std::uint32_t>>
{
    GLFWmonitor* const monitor = glfwGetWindowMonitor(window.glfwWindow());
    const GLFWvidmode* const video = monitor ? glfwGetVideoMode(monitor) : nullptr;
    if (!video)
        return std::nullopt;
    return std::pair{ static_cast<std::uint32_t>(video->width), static_cast<std::uint32_t>(video->height) };
}

auto placeOf(const platform::Window& window) -> std::pair<int, int>
{
    std::pair<int, int> place;
    glfwGetWindowPos(window.glfwWindow(), &place.first, &place.second);
    return place;
}

auto nameOf(rhi::PresentMode mode) -> std::string_view
{
    switch (mode)
    {
    case rhi::PresentMode::Mailbox: return "mailbox";
    case rhi::PresentMode::Fifo: return "fifo";
    case rhi::PresentMode::Immediate: return "immediate";
    }
    std::unreachable();
}

// stepResize's frames between a resize and its check: at least a few drawn at the new size, at most as many as leave
// both resizes done in the first sixth of a 600-frame run.
constexpr std::uint32_t resizeSettleFrames{ 5 };
constexpr std::uint32_t resizeWaitFrames{ 45 };
}

// Checks the window's title, content scale and close veto. The scale changes and close requests are
// synthetic Win32 messages run through the real event loop, so no one has to move the window to
// another monitor or click its close button.
auto Harness::verifyWindow() -> std::expected<void, std::string>
{
    const std::string originalTitle{ m_window->title() };
    m_window->setTitle("aegis-test: window check");
    const std::string_view glfwTitle{ glfwGetWindowTitle(m_window->glfwWindow()) };
    const bool titleSet = m_window->title() == "aegis-test: window check" && glfwTitle == m_window->title();
    m_window->setTitle(originalTitle);
    if (!titleSet)
        return std::unexpected{ std::format("Window: title '{}' (GLFW '{}') after setTitle", m_window->title(), glfwTitle) };

    const float originalScale = m_window->contentScale();
    if (!(originalScale > 0.0f))
        return std::unexpected{ std::format("Window: content scale {} is not positive", originalScale) };

#ifndef _WIN32
    std::println("Window verified: title (content scale changes and close veto are only checked on Win32)");
    return {};
#else
    const auto hwnd = glfwGetWin32Window(m_window->glfwWindow());

    // WM_DPICHANGED carries the new DPI and a suggested rectangle; the current one keeps the window as is.
    std::vector<float> reported;
    m_window->setContentScaleHandler([&reported](float scale) { reported.push_back(scale); });
    const auto changeDpi = [this, hwnd](WORD dpi) {
        RECT rect{};
        GetWindowRect(hwnd, &rect);
        SendMessageW(hwnd, WM_DPICHANGED, MAKEWPARAM(dpi, dpi), reinterpret_cast<LPARAM>(&rect));
        return m_window->contentScale();
    };
    const float scale125 = changeDpi(120);
    const float scale150 = changeDpi(144);
    const auto originalDpi = static_cast<WORD>(std::lround(originalScale * USER_DEFAULT_SCREEN_DPI));
    const float restoredScale = changeDpi(originalDpi);
    m_window->setContentScaleHandler({});
    m_window->update(); // The resizes the messages may have caused

    // A close request (the close button sends WM_CLOSE) that the handler refuses, then one it accepts.
    std::uint32_t asked{ 0 };
    bool allow{ false };
    m_window->setCloseHandler([&asked, &allow] { ++asked; return allow; });
    PostMessageW(hwnd, WM_CLOSE, 0, 0);
    m_window->update();
    const bool vetoed = asked == 1 && !m_window->shouldClose();
    allow = true;
    PostMessageW(hwnd, WM_CLOSE, 0, 0);
    m_window->update();
    const bool accepted = asked == 2 && m_window->shouldClose();
    glfwSetWindowShouldClose(m_window->glfwWindow(), GLFW_FALSE);
    allow = false;
    m_window->close(); // The app's own close, after a prompt: not put to the handler
    const bool closed = asked == 2 && m_window->shouldClose();
    m_window->setCloseHandler({});
    glfwSetWindowShouldClose(m_window->glfwWindow(), GLFW_FALSE); // Keep running the frames

    if (scale125 != 1.25f || scale150 != 1.5f || restoredScale != originalScale)
        return std::unexpected{ std::format("Window: content scale {} at 120 DPI, {} at 144 DPI, {} restored (was {})",
            scale125, scale150, restoredScale, originalScale) };
    if (reported != std::vector{ 1.25f, 1.5f, originalScale })
        return std::unexpected{ std::format("Window: content scale handler got {}, expected [1.25, 1.5, {}]", reported, originalScale) };
    if (!vetoed || !accepted || !closed)
        return std::unexpected{
            std::format("Window: close handler asked {} times (vetoed close kept the window {}, accepted closed it {}, close() closed it {})",
                asked, vetoed, accepted, closed)
        };

    std::println("Window verified: title, content scale and its change handler (125%, 150%), close veto");
    return {};
#endif
}

// Opens a second window in fullscreen (Window::Desc::mode) and switches it to its windowed size.
auto Harness::verifyOpensFullscreen() -> std::expected<void, std::string>
{
    using Extent = std::pair<std::uint32_t, std::uint32_t>;
    constexpr Extent windowed{ 320, 240 };
    auto window = platform::Window::create({
        .title = "Fullscreen Test Window",
        .width = windowed.first,
        .height = windowed.second,
        .mode = platform::WindowMode::Fullscreen,
    });
    if (!window)
        return std::unexpected{ std::format("Failed to create a fullscreen window: {}", platform::describe(window.error())) };

    // Win32 resizes at once, X11 and Wayland when the window manager answers
    const auto reaches = [&window](Extent extent) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{ 2 };
        while (window->extent() != extent && std::chrono::steady_clock::now() < deadline)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds{ 5 });
            window->update();
        }
        return window->extent() == extent;
    };

    const auto monitor = coveredMonitor(*window);
    if (!monitor || window->mode() != platform::WindowMode::Fullscreen)
        return std::unexpected{ "Window: one created in fullscreen covers no monitor" };
    if (!reaches(*monitor))
        return std::unexpected{ std::format("Window: created in fullscreen at {}, its monitor has {}", window->extent(), *monitor) };

    window->setMode(platform::WindowMode::Windowed);
    if (window->mode() != platform::WindowMode::Windowed || !reaches(windowed))
        return std::unexpected{ std::format("Window: created in fullscreen, then windowed at {}, expected {}", window->extent(), windowed) };

#ifdef _WIN32
    // The switch resizes at once: a frame that goes on after it reads one size, not the framebuffer's new one with the
    // window's old one
    window->setMode(platform::WindowMode::Fullscreen);
    if (const auto pixels = window->toPixels({ 100.0, 100.0 }); pixels.x != 100.0 || pixels.y != 100.0)
        return std::unexpected{ std::format("Window: the cursor (100, 100) is at pixel ({}, {}) after the switch to fullscreen", pixels.x, pixels.y) };
    window->setMode(platform::WindowMode::Windowed);
    // Dragged down to its title bar, a window has no height to go back to
    glfwSetWindowSize(window->glfwWindow(), 320, 0);
    window->setMode(platform::WindowMode::Fullscreen);
    window->setMode(platform::WindowMode::Windowed);
    if (window->mode() != platform::WindowMode::Windowed)
        return std::unexpected{ "Window: one without a height doesn't come back from fullscreen" };
#endif

    std::println("Fullscreen window verified: opened at {}, windowed at {}", *monitor, windowed);
    return {};
}

auto Harness::switchesMode() const -> bool
{
    return m_window && m_options.frames >= 6; // Enough for a frame of each mode before each check
}

// Before 'frame' renders: the middle third of a windowed run is in fullscreen. The last frame in it must have the
// monitor's size and the run's last frame the first size again.
auto Harness::stepMode(std::uint32_t frame) -> std::expected<void, std::string>
{
    if (!switchesMode())
        return {};

    const auto enter = m_options.frames / 3;
    const auto leave = 2 * enter;
    const std::pair rendered{ m_renderer->extent().x, m_renderer->extent().y };
    if (frame == enter)
    {
        m_windowedExtent = m_window->extent();
        m_windowedPlace = placeOf(*m_window);
        m_window->setMode(platform::WindowMode::Fullscreen);
    }
    else if (frame == leave)
    {
        const auto monitor = coveredMonitor(*m_window);
        if (!monitor)
            return std::unexpected{ "the window covers no monitor in fullscreen" };
        if (m_window->extent() != *monitor || rendered != *monitor)
            return std::unexpected{ std::format("in fullscreen the window has {} and the renderer {}, the monitor {}",
                m_window->extent(), rendered, *monitor) };
        std::println("Fullscreen verified: {} to {}", m_windowedExtent, *monitor);
        m_window->setMode(platform::WindowMode::Windowed);
    }
    else if (frame + 1 == m_options.frames)
    {
        if (m_window->mode() != platform::WindowMode::Windowed || m_window->extent() != m_windowedExtent || rendered != m_windowedExtent)
            return std::unexpected{ std::format("back from fullscreen the window has {} and the renderer {}, before it {}",
                m_window->extent(), rendered, m_windowedExtent) };
#ifdef _WIN32
        // Elsewhere the window manager has the last word on the place, and Wayland tells none
        if (placeOf(*m_window) != m_windowedPlace)
            return std::unexpected{ std::format("back from fullscreen the window is at {}, before it at {}",
                placeOf(*m_window), m_windowedPlace) };
#endif
        m_modeVerified = true;
        std::println("Windowed mode verified: back to {}", m_windowedExtent);
    }
    return {};
}

// Before 'frame' renders: a run that switches the window's mode also asks for each present mode in turn, away from those
// switches: Mailbox from the start, Immediate in the window, Fifo in fullscreen, then Mailbox again. The frames before
// each step must have used the mode asked for, or Fifo on a surface without it. Fifo goes last, so a request that is
// ignored can't pass as the fallback.
auto Harness::stepPresentMode(std::uint32_t frame) -> std::expected<void, std::string>
{
    if (!switchesMode())
        return {};

    const auto step = m_options.frames / 6;
    std::optional<rhi::PresentMode> next;
    if (frame == step)
        next = rhi::PresentMode::Immediate;
    else if (frame == 3 * step)
        next = rhi::PresentMode::Fifo;
    else if (frame == 5 * step)
        next = rhi::PresentMode::Mailbox;
    if (!next)
        return {};

    const auto used = m_renderer->presentMode();
    if (used != m_askedPresentMode && used != rhi::PresentMode::Fifo)
        return std::unexpected{ std::format("asked for the present mode {}, the renderer uses {}", nameOf(m_askedPresentMode), nameOf(used)) };
    std::println("Present mode verified: asked for {}, got {}", nameOf(m_askedPresentMode), nameOf(used));
    m_presentModesVerified = m_askedPresentMode == rhi::PresentMode::Fifo;
    m_askedPresentMode = *next;
    m_renderer->setPresentMode(*next);
    return {};
}

auto Harness::resizesWindow() const -> bool
{
    // Both resizes, the first in frame 1, end before stepPresentMode and stepMode act
    return m_window && m_options.frames / 6 > 1 + 2 * resizeWaitFrames;
}

// Between the loop's size check and the render of 'frame': resizes the window, so the frame meets a swapchain that no
// longer fits it, and later back the same way. The renderer must follow the window to each size. Whether the driver calls
// the swapchain out of date or only suboptimal is its own choice, so the check is on the size.
auto Harness::stepResize(std::uint32_t frame) -> std::expected<void, std::string>
{
    if (!resizesWindow() || m_resizeVerified || frame == 0) // verifyWindow's messages may leave a resize for frame 0
        return {};

    GLFWwindow* const window = m_window->glfwWindow();
    if (frame == 1)
    {
        glfwGetWindowSize(window, &m_sizeBeforeResize.first, &m_sizeBeforeResize.second);
        m_extentBeforeResize = m_window->extent();
        m_resizedAt = frame;
        glfwSetWindowSize(window, m_sizeBeforeResize.first + 160, m_sizeBeforeResize.second + 120);
        return {};
    }

    const auto waited = frame - m_resizedAt;
    if (waited < resizeSettleFrames)
        return {};

    const std::pair rendered{ m_renderer->extent().x, m_renderer->extent().y };
    const bool followed = rendered == m_window->extent() && (rendered == m_extentBeforeResize) == m_resizedExtent.has_value();
    if (!followed)
    {
        if (waited >= resizeWaitFrames)
            return std::unexpected{ std::format("{} frames after a resize {} {} the window has {} and the renderer {}",
                waited, m_resizedExtent ? "back to" : "away from", m_extentBeforeResize, m_window->extent(), rendered) };
        // X11 and Wayland resize when the window manager answers: about 2 s in all, as verifyOpensFullscreen waits
        std::this_thread::sleep_for(std::chrono::milliseconds{ 50 });
        return {};
    }

    if (m_resizedExtent)
    {
        m_resizeVerified = true;
        std::println("Window resize verified: {} to {} and back", m_extentBeforeResize, *m_resizedExtent);
        return {};
    }
    m_resizedExtent = rendered;
    m_resizedAt = frame;
    glfwSetWindowSize(window, m_sizeBeforeResize.first, m_sizeBeforeResize.second);
    return {};
}

// After a windowed run's last frame: destroying the renderer must free the image views of its swapchain, of which the
// run knows the ones it drew to.
auto Harness::verifySwapchainViewsFreed() -> std::expected<void, std::string>
{
    const auto alive = [this] {
        return std::ranges::count_if(m_drawnTargets, [this](auto view) { return m_device->isAlive(view); });
    };
    const auto drawn = std::ssize(m_drawnTargets);
    if (drawn == 0 || alive() != drawn)
        return std::unexpected{ std::format("{} of the {} image views drawn to are alive before the renderer's end", alive(), drawn) };

    m_renderer.reset();
    if (const auto left = alive(); left != 0)
        return std::unexpected{ std::format("{} of the {} image views drawn to outlive the renderer", left, drawn) };

    // The device destroys the freed views once a later submission completes: here, so that run() still counts the
    // validation errors of it.
    if (auto result = submitAndWait("SwapchainViewsRetire", [](const auto&) {}); !result)
        return result;
    m_device->setFrameCompleted(m_device->graphicsQueue().lastSubmitted());

    std::println("Swapchain views verified: the {} drawn to were freed with the renderer", drawn);
    return {};
}
}
