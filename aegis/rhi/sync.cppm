export module aegis.rhi:sync;
import std;
import :fwd;
import vulkan;
import aegis.rhi.types;

export namespace aegis::rhi
{
class Semaphore
{
    friend class Device;

public:
    enum class Type
    {
        Binary,
        Timeline
    };

    struct Desc
    {
        std::string_view name;
        Type type{ Type::Binary };
    };

    [[nodiscard]] auto operator->() const noexcept -> const vk::raii::Semaphore* { return &m_semaphore; }
    [[nodiscard]] auto operator*() const noexcept -> vk::Semaphore { return *m_semaphore; }
    [[nodiscard]] auto handle() const noexcept -> vk::Semaphore { return *m_semaphore; }

private:
    [[nodiscard]] static auto create(const vk::raii::Device& device, const Desc& desc)
        -> std::expected<Semaphore, Error>;

    explicit Semaphore(vk::raii::Semaphore semaphore);

    vk::raii::Semaphore m_semaphore;
};
}
