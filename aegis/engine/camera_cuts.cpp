module aegis.engine;

import std;

namespace aegis::detail
{
void CameraCuts::beginFrame()
{
    m_frame.clear();
}

auto CameraCuts::follow(const std::string& view, const CameraSource& source, bool shellCut) -> bool
{
    if (shellCut)
        m_shellCuts.insert(view);
    m_frame.emplace(view, source);
    const auto last = m_drawn.find(view);
    return last == m_drawn.end() || last->second != source || m_shellCuts.contains(view);
}

void CameraCuts::frameDrawn()
{
    m_drawn = std::exchange(m_frame, {});
    // A view that kept a cut but was not in this frame cuts when it comes back anyway
    m_shellCuts.clear();
}

void CameraCuts::forget(const world::World& world)
{
    std::erase_if(m_drawn, [&world](const auto& last) { return last.second.world == &world; });
}
}
