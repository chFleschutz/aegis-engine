// aegis.engine:frame_timer: the frame-time log Engine::run writes (AppDesc::frameTimes).
// An implementation partition: the engine's own, kept out of what games import, so a change to it rebuilds only the engine.
module aegis.engine:frame_timer;

import std;
import aegis.game;

namespace aegis
{
/// @brief The frame-time log (AppDesc::frameTimes): frame() marks when each phase of a frame ends, and the frame's row
///        is written when the next one starts. Columns, in microseconds: interval_us from this frame's start to the
///        next's; events_us the window's events and input, up to the shell; shell_us runShell; assets_us the input
///        the worlds see, the cameras' aspects, the canvases' input and the asset library's update (the uploads);
///        worlds_us updateWorlds; flush_us Device::flushUploads; prepare_us FrameGraph::prepare and the frame scene
///        before it; render_us recording, submit and present; limit_us the rest, the wait for the frame limit
///        (AppDesc::frameLimit), next to nothing without one. Then the counters (Counters): wait_us, the part of render_us spent waiting for the GPU or the display; upload_bytes the bytes
///        queued for upload; job_us the time threads spent in jobs that ended in the frame; loading the assets still
///        loading at the frame's end.
struct FrameTimer
{
    using Clock = std::chrono::steady_clock;

    /// @brief The point each mark records: the frame's start, then the end of each phase but the last.
    enum class Mark : std::uint8_t
    {
        Begin,
        Events,
        Shell,
        Assets,
        Worlds,
        Flush,
        Prepare,
        Render,
        Count,
    };

    /// @brief What a rendered frame's row holds besides its phases, read at the frame's end.
    struct Counters
    {
        double waitMs{ 0.0 };                  // Renderer::waitMs, this frame's
        std::uint64_t uploadBytes{ 0 };        // rhi::Device::queuedUploadBytes, a running total
        std::chrono::nanoseconds jobTime{ 0 }; // core::JobSystem::busyTime, a running total
        std::size_t loading{ 0 };              // AssetLibrary::jobsInFlight
    };

    /// @brief Creates 'path' and writes the CSV header; EngineErrorCode::InvalidArguments if it can't be created.
    [[nodiscard]] static auto open(const std::filesystem::path& path) -> std::expected<std::unique_ptr<FrameTimer>, EngineError>;

    auto mark(Mark at) -> void { marks[std::to_underlying(at)] = Clock::now(); }
    /// @brief A frame started at 'start': the last rendered frame's row, if any, ends there.
    auto begin(Clock::time_point start) -> void;
    /// @brief Frame 'index' rendered; its row waits for the next frame's start (begin) or finish. The row holds what
    ///        the running totals grew by since the last rendered frame; the first one's, since the start of the run.
    auto rendered(std::uint32_t index, const Counters& counters) -> void;
    /// @brief The run ended: writes the last frame's row, ending now, and the rows still in memory to the file. A
    ///        failed write is logged.
    auto finish() -> void;

    // The rows not yet written: about 20,000 fit, so a frame writes to memory and the file is written rarely
    static constexpr std::size_t ROWS_SIZE{ std::size_t{ 1 } << 20 };
    static constexpr std::size_t MAX_ROW_SIZE{ 14 * 21 }; // 14 numbers and their separators
    std::string rows;
    std::ofstream file;
    std::array<Clock::time_point, std::to_underlying(Mark::Count)> marks{};
    std::uint32_t frame{ 0 };
    Counters current;      // The last rendered frame's
    Counters previous;     // The one's before it
    bool pending{ false }; // A rendered frame waits for its row

private:
    auto write(Clock::time_point end) -> void;
};

/// @brief Marks 'at' on 'timer'; nothing for a null timer (a run without AppDesc::frameTimes).
inline auto mark(FrameTimer* timer, FrameTimer::Mark at) -> void
{
    if (timer)
        timer->mark(at);
}
}
