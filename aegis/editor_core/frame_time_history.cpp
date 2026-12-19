module;

#include <cassert>

module aegis.editor.core;
import std;
import aegis.core;

namespace aegis::editor
{
void FrameTimeHistory::add(double frameMs, double cpuMs, std::span<const PassTime> passes)
{
    const auto previous = (m_next + frameHistoryLength - 1) % frameHistoryLength;
    double gpuMs = m_samples[std::to_underlying(FrameTime::Gpu)][previous];
    if (!passes.empty())
    {
        gpuMs = 0.0;
        for (const auto& pass : passes)
            gpuMs += pass.gpuMs;
        m_averages[std::to_underlying(FrameTime::Gpu)].add(gpuMs);
        updatePasses(passes);
        updateGroups();
    }
    m_averages[std::to_underlying(FrameTime::Frame)].add(frameMs);
    m_averages[std::to_underlying(FrameTime::Cpu)].add(cpuMs);

    m_samples[std::to_underlying(FrameTime::Frame)][m_next] = static_cast<float>(frameMs);
    m_samples[std::to_underlying(FrameTime::Cpu)][m_next] = static_cast<float>(cpuMs);
    m_samples[std::to_underlying(FrameTime::Gpu)][m_next] = static_cast<float>(gpuMs);
    m_next = (m_next + 1) % frameHistoryLength;
    m_size = std::min(m_size + 1, frameHistoryLength);
}

auto FrameTimeHistory::samples(FrameTime time) const -> std::span<const float>
{
    return m_samples[std::to_underlying(time)];
}

auto FrameTimeHistory::at(FrameTime time, std::size_t index) const -> float
{
    assert(index < frameHistoryLength && "A frame of the history is one of the last frameHistoryLength");
    return m_samples[std::to_underlying(time)][(m_next + index) % frameHistoryLength];
}

auto FrameTimeHistory::peak() const -> float
{
    float peak = 0.0f;
    for (const auto& samples : m_samples)
        peak = std::max(peak, std::ranges::max(samples));
    return peak;
}

auto FrameTimeHistory::scopeOf(std::string_view name) -> std::string_view
{
    const auto slash = name.find('/');
    return slash == std::string_view::npos ? std::string_view{} : name.substr(0, slash);
}

auto FrameTimeHistory::nameInScope(std::string_view name) -> std::string_view
{
    const auto slash = name.find('/');
    return slash == std::string_view::npos ? name : name.substr(slash + 1);
}

void FrameTimeHistory::updatePasses(std::span<const PassTime> passes)
{
    // Each pass takes the times of the first pass of its name not taken yet, so two passes of one name keep theirs too
    std::vector<Pass> kept;
    kept.reserve(passes.size());
    std::vector<bool> taken(m_passes.size(), false);
    for (const auto& time : passes)
    {
        std::size_t found = 0;
        while (found < m_passes.size() && (taken[found] || m_passes[found].name != time.name))
            ++found;
        if (found < m_passes.size())
        {
            taken[found] = true;
            kept.push_back(std::move(m_passes[found]));
        }
        else
            kept.push_back(Pass{ .name = std::string{ time.name }, .gpuMs = {} });
        kept.back().gpuMs.add(time.gpuMs);
    }
    m_passes = std::move(kept);
}

void FrameTimeHistory::updateGroups()
{
    m_groups.clear();
    for (std::size_t i = 0; i < m_passes.size(); ++i)
    {
        const auto scope = scopeOf(m_passes[i].name);
        auto group = std::ranges::find(m_groups, scope, &PassGroup::scope);
        if (group == m_groups.end())
        {
            m_groups.push_back(PassGroup{ .scope = std::string{ scope }, .passes = {}, .averageMs = 0.0 });
            group = std::prev(m_groups.end());
        }
        group->passes.push_back(i);
        group->averageMs += m_passes[i].gpuMs.average();
    }
}
}
