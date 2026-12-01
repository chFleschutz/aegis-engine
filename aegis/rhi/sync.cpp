module aegis.rhi;
import std;
import :sync;
import :debug;
import :vulkan_conversions;
import vulkan;
import aegis.rhi.types;

namespace aegis::rhi
{
auto Semaphore::create(const vk::raii::Device& device, const Desc& desc) -> std::expected<Semaphore, Error>
{
    auto semaphoreTypeInfo = vk::SemaphoreTypeCreateInfo{
        .semaphoreType = vk::SemaphoreType::eTimeline,
    };

    auto semaphoreInfo = vk::SemaphoreCreateInfo{
        .pNext = desc.type == Type::Timeline ? &semaphoreTypeInfo : nullptr,
    };

    auto semaphore = device.createSemaphore(semaphoreInfo);
    if (!semaphore.has_value())
        return makeError(toRHI(semaphore.error()));

    debug::setName(device, **semaphore, desc.name);

    return Semaphore{ std::move(*semaphore) };
}

Semaphore::Semaphore(vk::raii::Semaphore semaphore) :
    m_semaphore{ std::move(semaphore) }
{
}
}
