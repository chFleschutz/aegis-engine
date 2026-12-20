module aegis.render_graph;

import std;
import aegis.rhi;

namespace aegis::render_graph
{
PendingSubmit::PendingSubmit(rhi::Device& device, rhi::CommandPool pool, rhi::CommandBuffer cmd, rhi::TimelineValue value) :
    m_device{ &device },
    m_work{ std::make_unique<Work>(Work{ .pool = std::move(pool), .cmd = std::move(cmd) }) },
    m_value{ value }
{
}

PendingSubmit::~PendingSubmit()
{
    release();
}

auto PendingSubmit::operator=(PendingSubmit&& other) noexcept -> PendingSubmit&
{
    if (this != &other)
    {
        release();
        m_device = other.m_device;
        m_work = std::move(other.m_work);
        m_value = other.m_value;
    }
    return *this;
}

auto PendingSubmit::done() const -> bool
{
    const auto completed = m_device->graphicsQueue().completed();
    return !completed || *completed >= m_value;
}

auto PendingSubmit::wait() const -> bool
{
    return m_device->graphicsQueue().wait(m_value);
}

auto PendingSubmit::release() -> void
{
    if (!m_work)
        return;
    (void)wait(); // A failed wait is a lost device: nothing runs the command buffer any more
    m_work.reset();
}
}
