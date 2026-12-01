module;
#include <cassert>

module aegis.rhi;
import std;
import :queue;
import :vulkan_conversions;
import vulkan;
import aegis.rhi.types;

namespace aegis::rhi
{
Queue::Queue(vk::raii::Queue queue, Semaphore semaphore, std::uint32_t queueFamily) :
    m_queue{ std::move(queue) },
    m_timeline{ std::move(semaphore) },
    m_queueFamily{ queueFamily }
{
}

auto Queue::submit(const SubmitInfo& info) -> std::expected<TimelineValue, Error>
{
    // Committed only once the submit succeeds: a failed submit signals nothing, so lastSubmitted()
    // must not name its value (a wait on it would never return).
    const TimelineValue signalValue = m_currentValue + 1;

    vk::SemaphoreSubmitInfo waitInfo{
        .semaphore = *info.waitSemaphore,
        .value = 0,
        .stageMask = vk::PipelineStageFlagBits2::eColorAttachmentOutput,
    };

    vk::CommandBufferSubmitInfo cmdInfo{
        .commandBuffer = *info.commandBuffer,
    };

    auto signalInfos = std::array{
        // All commands, not all graphics: the timeline value retires staging memory and deleted
        // resources, so copies and compute work must be complete when it is signalled.
        vk::SemaphoreSubmitInfo{
            .semaphore = *m_timeline,
            .value = signalValue,
            .stageMask = vk::PipelineStageFlagBits2::eAllCommands,
        },
        vk::SemaphoreSubmitInfo{
            .semaphore = *info.signalSemaphore,
            .value = 0,
            .stageMask = vk::PipelineStageFlagBits2::eAllCommands,
        },
    };

    vk::SubmitInfo2 submitInfo{
        .waitSemaphoreInfoCount = 1,
        .pWaitSemaphoreInfos = &waitInfo,
        .commandBufferInfoCount = 1,
        .pCommandBufferInfos = &cmdInfo,
        .signalSemaphoreInfoCount = static_cast<std::uint32_t>(signalInfos.size()),
        .pSignalSemaphoreInfos = signalInfos.data(),
    };

    if (auto result = m_queue.submit2(submitInfo); !result.has_value())
        return makeError(toRHI(result.error()));

    m_currentValue = signalValue;
    return m_currentValue;
}

auto Queue::submit(const CommandBuffer& cmd) -> std::expected<TimelineValue, Error>
{
    const TimelineValue signalValue = m_currentValue + 1;

    vk::CommandBufferSubmitInfo cmdInfo{
        .commandBuffer = *cmd,
    };

    vk::SemaphoreSubmitInfo signalInfo{
        .semaphore = *m_timeline,
        .value = signalValue,
        .stageMask = vk::PipelineStageFlagBits2::eAllCommands,
    };

    vk::SubmitInfo2 submitInfo{
        .waitSemaphoreInfoCount = 0,
        .pWaitSemaphoreInfos = nullptr,
        .commandBufferInfoCount = 1,
        .pCommandBufferInfos = &cmdInfo,
        .signalSemaphoreInfoCount = 1,
        .pSignalSemaphoreInfos = &signalInfo,
    };

    if (auto result = m_queue.submit2(submitInfo); !result.has_value())
        return makeError(toRHI(result.error()));

    m_currentValue = signalValue;
    return m_currentValue;
}

auto Queue::wait(TimelineValue timePoint) const -> bool
{
    assert(*m_timeline);

    vk::Semaphore waitSem = *m_timeline;
    auto waitInfo = vk::SemaphoreWaitInfo{}
                        .setSemaphores(waitSem)
                        .setValues(timePoint);

    auto result = m_timeline->getDevice().waitSemaphores(waitInfo,
        std::numeric_limits<std::uint64_t>::max(),
        *m_timeline->getDispatcher());
    return result == vk::Result::eSuccess;
}

auto Queue::completed() const -> std::optional<TimelineValue>
{
    auto value = m_timeline->getCounterValue();
    if (!value.has_value())
        return std::nullopt;
    return *value;
}
}
