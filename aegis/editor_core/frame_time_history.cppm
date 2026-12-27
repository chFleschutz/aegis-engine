export module aegis.editor.core:frame_time_history;
import std;
import aegis.core;

export namespace aegis::editor
{
/// @brief Frames the Profiler panel's graph shows.
inline constexpr std::size_t frameHistoryLength{ 300 };

/// @brief The three times FrameTimeHistory keeps for each frame.
enum class FrameTime
{
    Frame, ///< The whole frame (the profiler's "Frame Time")
    Cpu,   ///< The frame less the time the renderer waited for the GPU and the display and the frame limit's wait ("Frame Wait")
    Gpu,   ///< The frame graph's passes on the GPU, summed
};

/// @brief One pass's time on the GPU in a frame, as the frame graph reports it ("<scope>/<name>" inside a scope).
struct PassTime
{
    std::string_view name;
    double gpuMs{ 0.0 };
};

/// @brief The editor's record of the frame times, for the Profiler panel and the status bar (docs/editor.md): the last
///        frameHistoryLength frames' frame, CPU and GPU times, and a rolling average and maximum over
///        Profiler::AVERAGE_FRAME_COUNT frames of each of them and of each GPU pass, by its name. The shell adds a frame
///        every frame, whether or not a panel shows it; the runtime keeps none of this.
class FrameTimeHistory
{
public:
    using Average = RollingAverage<Profiler::AVERAGE_FRAME_COUNT>;

    /// @brief A pass of the frame graph and its GPU times, kept as long as a frame has a pass of its name.
    struct Pass
    {
        std::string name; ///< As the frame graph names it ("<scope>/<name>" inside a scope)
        Average gpuMs;
    };

    /// @brief The passes of one frame graph scope (a view), or those outside any.
    struct PassGroup
    {
        std::string scope;               ///< Empty for the passes outside any scope
        std::vector<std::size_t> passes; ///< Indices into passes(), in execution order
        double averageMs{ 0.0 };         ///< The passes' averages, summed
    };

    /// @brief Adds a frame: its frame and CPU times and its passes' GPU times, in execution order. A frame without pass
    ///        times (the frame graph has none yet after a rebuild) leaves the GPU times as they were and repeats the last
    ///        GPU time in the graph. Otherwise a pass keeps its times while its name stays, a pass of a new name starts
    ///        with this frame, and a pass that is missing is dropped.
    void add(double frameMs, double cpuMs, std::span<const PassTime> passes);

    /// @brief Frames added, up to frameHistoryLength.
    [[nodiscard]] auto size() const -> std::size_t { return m_size; }
    /// @brief The times of the last frameHistoryLength frames, as a ring that starts at offset(); 0 for the frames
    ///        before the first one (ImGui::PlotLines's values and values_offset).
    [[nodiscard]] auto samples(FrameTime time) const -> std::span<const float>;
    /// @brief Where the oldest frame of samples() is.
    [[nodiscard]] auto offset() const -> std::size_t { return m_next; }
    /// @brief The 'index'th frame of the last frameHistoryLength, the oldest first; 0 for the frames before the first one.
    [[nodiscard]] auto at(FrameTime time, std::size_t index) const -> float;
    /// @brief The largest of the three times over the last frameHistoryLength frames; 0 before the first frame.
    [[nodiscard]] auto peak() const -> float;

    /// @brief The rolling average of 'time' (over Profiler::AVERAGE_FRAME_COUNT frames); 0 before the first frame.
    [[nodiscard]] auto average(FrameTime time) const -> double { return rolling(time).average(); }
    /// @brief The largest of 'time' over the frames average() covers; 0 before the first frame.
    [[nodiscard]] auto max(FrameTime time) const -> double { return rolling(time).max(); }

    /// @brief The passes of the last frame that had pass times, in its execution order.
    [[nodiscard]] auto passes() const -> std::span<const Pass> { return m_passes; }
    /// @brief The passes grouped by their scope: a group per scope in the order of its first pass, its passes in execution
    ///        order.
    [[nodiscard]] auto groups() const -> std::span<const PassGroup> { return m_groups; }

    /// @brief The scope of a pass named 'name' ("Main" of "Main/Lighting"); empty outside any.
    [[nodiscard]] static auto scopeOf(std::string_view name) -> std::string_view;
    /// @brief The name of a pass inside its scope ("Lighting" of "Main/Lighting"); 'name' outside any.
    [[nodiscard]] static auto nameInScope(std::string_view name) -> std::string_view;

private:
    [[nodiscard]] auto rolling(FrameTime time) const -> const Average& { return m_averages[std::to_underlying(time)]; }
    void updatePasses(std::span<const PassTime> passes);
    void updateGroups();

    std::array<std::array<float, frameHistoryLength>, 3> m_samples{}; // By FrameTime
    std::array<Average, 3> m_averages{};                              // By FrameTime
    std::size_t m_next{ 0 };                                          // Where the next frame goes
    std::size_t m_size{ 0 };
    std::vector<Pass> m_passes;
    std::vector<PassGroup> m_groups;
};
}
