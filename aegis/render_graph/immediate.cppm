export module aegis.render_graph:immediate;
import std;
import :error;
import aegis.rhi;

export namespace aegis::render_graph
{
/// @brief Work submitPending submitted on the graphics queue, which the CPU did not wait for: it holds the command
///        buffer and its pool until the GPU is done with them. Main thread only, as the device.
class PendingSubmit
{
public:
    /// @brief 'cmd', from 'pool', submitted on the graphics queue of 'device', signalling 'value'.
    PendingSubmit(rhi::Device& device, rhi::CommandPool pool, rhi::CommandBuffer cmd, rhi::TimelineValue value);
    /// @brief Waits for the work if it has not completed: the command buffer must not go while the GPU runs it.
    ~PendingSubmit();

    PendingSubmit(const PendingSubmit&) = delete;
    auto operator=(const PendingSubmit&) -> PendingSubmit& = delete;
    PendingSubmit(PendingSubmit&& other) noexcept = default;
    /// @brief Waits for this one's work first, as the destructor does.
    auto operator=(PendingSubmit&& other) noexcept -> PendingSubmit&;

    /// @brief Whether the GPU has completed the work, without waiting. A lost device counts as done: nothing would
    ///        complete it, and waiting for it fails at once.
    [[nodiscard]] auto done() const -> bool;
    /// @brief Waits until the GPU has completed the work.
    /// @return False if the wait failed (a lost device).
    auto wait() const -> bool;
    /// @brief The graphics timeline value the work signals.
    [[nodiscard]] auto value() const -> rhi::TimelineValue { return m_value; }

private:
    // Waits for the work, then lets the command buffer and its pool go.
    auto release() -> void;

    struct Work
    {
        rhi::CommandPool pool;
        rhi::CommandBuffer cmd; // After 'pool': it goes first
    };

    rhi::Device* m_device;
    std::unique_ptr<Work> m_work; // Null once released or moved from
    rhi::TimelineValue m_value;
};

/// @brief Records 'record' into a one-time command buffer on the graphics queue and submits it, without waiting
///        for it: the returned PendingSubmit says when it is done. For setup work that may take a few frames on the
///        GPU (an environment's bake), never per frame.
/// @note Flushes pending uploads first: setup work typically reads freshly uploaded resources, and
///       the same queue then orders the upload before it.
template<typename Record>
auto submitPending(rhi::Device& device, std::string_view name, Record&& record) -> std::expected<PendingSubmit, Error>
{
    if (auto flushed = device.flushUploads(); !flushed)
        return makeError(ErrorCode::SubmitFailed, std::format("{}: failed to flush uploads", name), flushed.error());

    auto pool = device.createCommandPool({ .name = name, .queueFamily = device.graphicsQueue().family() });
    if (!pool)
        return makeError(ErrorCode::SubmitFailed, std::format("{}: failed to create command pool", name), pool.error());
    auto cmd = device.createCommandBuffer({ .name = name, .pool = *pool });
    if (!cmd)
        return makeError(ErrorCode::SubmitFailed, std::format("{}: failed to create command buffer", name), cmd.error());

    if (auto begun = cmd->begin(true); !begun)
        return makeError(ErrorCode::SubmitFailed, std::format("{}: failed to begin the command buffer", name), begun.error());
    cmd->beginLabel(name);
    record(*cmd);
    cmd->endLabel();
    if (auto ended = cmd->end(); !ended)
        return makeError(ErrorCode::SubmitFailed, std::format("{}: failed to end the command buffer", name), ended.error());

    auto submitted = device.graphicsQueue().submit(*cmd);
    if (!submitted)
        return makeError(ErrorCode::SubmitFailed, std::format("{}: failed to submit", name), submitted.error());
    return PendingSubmit{ device, std::move(*pool), std::move(*cmd), *submitted };
}

/// @brief Records 'record' into a one-time command buffer on the graphics queue, submits it and
///        waits for it (submitPending, then PendingSubmit::wait). For setup work such as IBL precomputation, never
///        per frame.
/// @note Flushes pending uploads first, as submitPending.
template<typename Record>
auto submitImmediate(rhi::Device& device, std::string_view name, Record&& record) -> std::expected<void, Error>
{
    auto pending = submitPending(device, name, std::forward<Record>(record));
    if (!pending)
        return std::unexpected{ std::move(pending.error()) };
    if (!pending->wait())
        return makeError(ErrorCode::SubmitFailed, std::format("{}: failed to wait for completion", name));
    return {};
}
}
