module aegis.engine;

import std;
import :frame_timer;

namespace aegis
{
auto FrameTimer::open(const std::filesystem::path& path) -> std::expected<std::unique_ptr<FrameTimer>, EngineError>
{
    auto timer = std::make_unique<FrameTimer>();
    timer->file.open(path, std::ios::out | std::ios::trunc | std::ios::binary);
    if (!timer->file)
        return std::unexpected{ makeError(EngineErrorCode::InvalidArguments, std::format("--frame-times: can't create '{}'", path.string())) };
    timer->rows.reserve(ROWS_SIZE);
    timer->rows = "frame,interval_us,events_us,shell_us,assets_us,worlds_us,flush_us,prepare_us,render_us,limit_us,wait_us,upload_bytes,job_us,loading\n";
    return timer;
}

auto FrameTimer::begin(Clock::time_point start) -> void
{
    if (pending)
        write(start);
    pending = false;
    marks[std::to_underlying(Mark::Begin)] = start;
}

auto FrameTimer::rendered(std::uint32_t index, const Counters& counters) -> void
{
    frame = index;
    previous = std::exchange(current, counters);
    pending = true;
}

auto FrameTimer::finish() -> void
{
    if (pending)
        write(Clock::now());
    pending = false;
    file.write(rows.data(), static_cast<std::streamsize>(rows.size()));
    rows.clear();
    file.flush();
    if (!file)
        log::warn("Failed to write the frame times; the file may be incomplete");
}

auto FrameTimer::write(Clock::time_point end) -> void
{
    const auto us = [](Clock::time_point from, Clock::time_point to) {
        return std::chrono::duration_cast<std::chrono::microseconds>(to - from).count();
    };
    const auto at = [this](Mark mark) { return marks[std::to_underlying(mark)]; };
    const auto waitUs = static_cast<std::int64_t>(current.waitMs * 1000.0);
    const auto jobUs = std::chrono::duration_cast<std::chrono::microseconds>(current.jobTime - previous.jobTime).count();
    std::format_to(std::back_inserter(rows), "{},{},{},{},{},{},{},{},{},{},{},{},{},{}\n", frame, us(at(Mark::Begin), end),
        us(at(Mark::Begin), at(Mark::Events)), us(at(Mark::Events), at(Mark::Shell)), us(at(Mark::Shell), at(Mark::Assets)),
        us(at(Mark::Assets), at(Mark::Worlds)), us(at(Mark::Worlds), at(Mark::Flush)), us(at(Mark::Flush), at(Mark::Prepare)),
        us(at(Mark::Prepare), at(Mark::Render)), us(at(Mark::Render), end), waitUs, current.uploadBytes - previous.uploadBytes, jobUs, current.loading);
    // The file is written once the rows fill the reserved memory: every few thousand frames, never a flush
    if (rows.size() + MAX_ROW_SIZE > ROWS_SIZE)
    {
        file.write(rows.data(), static_cast<std::streamsize>(rows.size()));
        rows.clear();
    }
}
}
