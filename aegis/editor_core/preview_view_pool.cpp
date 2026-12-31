module aegis.editor.core;
import std;

namespace aegis::editor
{
void PreviewViewPool::drawn(PreviewId preview)
{
    if (!std::ranges::contains(m_drawn, preview))
        m_drawn.push_back(preview);
}

void PreviewViewPool::remove(PreviewId preview)
{
    std::erase(m_drawn, preview);
    for (auto& view : m_views)
    {
        if (view.preview == preview)
            view.preview.reset();
    }
}

void PreviewViewPool::endFrame(bool covered)
{
    auto drawn = std::exchange(m_drawn, {});
    if (covered)
        drawn.clear();

    // All that lost their preview first, so one that came to the front takes over the view of the one behind it
    for (auto& view : m_views)
    {
        if (view.preview && !std::ranges::contains(drawn, *view.preview))
            view.preview.reset();
    }
    for (const auto preview : drawn)
    {
        if (viewOf(preview))
            continue;
        const auto free = std::ranges::find_if(m_views, [](const View& view) { return !view.preview; });
        if (free != m_views.end())
        {
            free->preview = preview;
            free->idle = 0;
        }
        else
            m_views.push_back({ .name = freeName(), .preview = preview });
    }
    if (covered)
        return;
    std::erase_if(m_views, [](const View& view) { return !view.preview && view.idle >= idleFrames; });
    for (auto& view : m_views)
    {
        if (!view.preview)
            ++view.idle;
    }
}

auto PreviewViewPool::viewOf(PreviewId preview) const -> const View*
{
    const auto found = std::ranges::find_if(m_views, [preview](const View& view) { return view.preview == preview; });
    return found == m_views.end() ? nullptr : &*found;
}

auto PreviewViewPool::freeName() const -> std::string
{
    std::string name{ "Preview" };
    for (std::uint32_t number = 2; std::ranges::contains(m_views, name, &View::name); ++number)
        name = std::format("Preview{}", number);
    return name;
}
}
