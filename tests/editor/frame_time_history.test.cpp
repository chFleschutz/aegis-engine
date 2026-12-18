#include <doctest/doctest.h>

import std;
import aegis.core;
import aegis.editor.core;

namespace
{
using aegis::editor::frameHistoryLength;
using aegis::editor::FrameTime;
using aegis::editor::FrameTimeHistory;
using aegis::editor::PassTime;
using doctest::Approx;

// The names of the passes, in order
auto passNames(const FrameTimeHistory& history) -> std::vector<std::string>
{
    std::vector<std::string> names;
    for (const auto& pass : history.passes())
        names.push_back(pass.name);
    return names;
}
}

TEST_SUITE("editor::FrameTimeHistory")
{
    TEST_CASE("is empty before the first frame")
    {
        const FrameTimeHistory history;
        CHECK(history.size() == 0);
        CHECK(history.samples(FrameTime::Frame).size() == frameHistoryLength);
        CHECK(history.at(FrameTime::Frame, frameHistoryLength - 1) == 0.0f);
        CHECK(history.peak() == 0.0f);
        CHECK(history.average(FrameTime::Gpu) == Approx(0.0));
        CHECK(history.max(FrameTime::Gpu) == Approx(0.0));
        CHECK(history.passes().empty());
        CHECK(history.groups().empty());
    }

    TEST_CASE("keeps a frame's frame, CPU and GPU times, the newest last")
    {
        FrameTimeHistory history;
        const std::array passes{ PassTime{ "Main/Geometry", 1.5 }, PassTime{ "Main/Lighting", 2.5 } };
        history.add(16.0, 6.0, passes);
        CHECK(history.size() == 1);
        CHECK(history.at(FrameTime::Frame, frameHistoryLength - 1) == 16.0f);
        CHECK(history.at(FrameTime::Cpu, frameHistoryLength - 1) == 6.0f);
        CHECK(history.at(FrameTime::Gpu, frameHistoryLength - 1) == 4.0f);
        // The frames before the first one are 0, at the left of the graph
        CHECK(history.at(FrameTime::Frame, 0) == 0.0f);
        CHECK(history.peak() == 16.0f);
    }

    TEST_CASE("keeps only the last frameHistoryLength frames as it wraps around")
    {
        FrameTimeHistory history;
        for (std::size_t frame = 0; frame < frameHistoryLength + 2; ++frame)
            history.add(static_cast<double>(frame), 0.0, {});
        CHECK(history.size() == frameHistoryLength);
        CHECK(history.at(FrameTime::Frame, 0) == 2.0f);
        CHECK(history.at(FrameTime::Frame, frameHistoryLength - 1) == static_cast<float>(frameHistoryLength + 1));
        // The ring as ImGui::PlotLines reads it: from offset(), the oldest first
        const auto samples = history.samples(FrameTime::Frame);
        CHECK(samples[history.offset()] == 2.0f);
        CHECK(samples[(history.offset() + frameHistoryLength - 1) % frameHistoryLength] == static_cast<float>(frameHistoryLength + 1));
    }

    TEST_CASE("a hitch stays in the peak until it leaves the history")
    {
        FrameTimeHistory history;
        history.add(250.0, 240.0, {});
        for (std::size_t frame = 1; frame < frameHistoryLength; ++frame)
            history.add(16.0, 5.0, {});
        CHECK(history.peak() == 250.0f);
        history.add(16.0, 5.0, {});
        CHECK(history.peak() == 16.0f);
    }

    TEST_CASE("averages and maxima cover the last frames the profiler averages")
    {
        FrameTimeHistory history;
        history.add(100.0, 90.0, std::array{ PassTime{ "Main/Lighting", 40.0 } });
        for (std::size_t frame = 1; frame < aegis::Profiler::AVERAGE_FRAME_COUNT; ++frame)
            history.add(10.0, 4.0, std::array{ PassTime{ "Main/Lighting", 2.0 } });
        CHECK(history.max(FrameTime::Frame) == Approx(100.0));
        CHECK(history.max(FrameTime::Cpu) == Approx(90.0));
        CHECK(history.max(FrameTime::Gpu) == Approx(40.0));
        CHECK(history.passes()[0].gpuMs.max() == Approx(40.0));

        // One more frame pushes the hitch out of the average and the maximum
        history.add(10.0, 4.0, std::array{ PassTime{ "Main/Lighting", 2.0 } });
        CHECK(history.average(FrameTime::Frame) == Approx(10.0));
        CHECK(history.max(FrameTime::Frame) == Approx(10.0));
        CHECK(history.average(FrameTime::Cpu) == Approx(4.0));
        CHECK(history.average(FrameTime::Gpu) == Approx(2.0));
        CHECK(history.max(FrameTime::Gpu) == Approx(2.0));
        CHECK(history.passes()[0].gpuMs.max() == Approx(2.0));
    }

    TEST_CASE("the GPU time is the passes' times summed")
    {
        FrameTimeHistory history;
        history.add(16.0, 5.0, std::array{ PassTime{ "Shadow Atlas", 0.5 }, PassTime{ "Main/Lighting", 2.0 } });
        history.add(16.0, 5.0, std::array{ PassTime{ "Shadow Atlas", 1.5 }, PassTime{ "Main/Lighting", 4.0 } });
        CHECK(history.at(FrameTime::Gpu, frameHistoryLength - 1) == 5.5f);
        CHECK(history.average(FrameTime::Gpu) == Approx(4.0));
        CHECK(history.max(FrameTime::Gpu) == Approx(5.5));
    }

    TEST_CASE("a pass keeps its times by name when the passes change order")
    {
        FrameTimeHistory history;
        history.add(16.0, 5.0, std::array{ PassTime{ "A", 1.0 }, PassTime{ "B", 3.0 } });
        history.add(16.0, 5.0, std::array{ PassTime{ "B", 5.0 }, PassTime{ "A", 3.0 } });
        CHECK(passNames(history) == std::vector<std::string>{ "B", "A" });
        CHECK(history.passes()[0].gpuMs.average() == Approx(4.0));
        CHECK(history.passes()[1].gpuMs.average() == Approx(2.0));
        CHECK(history.passes()[0].gpuMs.count() == 2);
    }

    TEST_CASE("a pass that disappears is dropped and starts again when it comes back")
    {
        FrameTimeHistory history;
        history.add(16.0, 5.0, std::array{ PassTime{ "A", 1.0 }, PassTime{ "B", 8.0 } });
        history.add(16.0, 5.0, std::array{ PassTime{ "A", 1.0 } });
        CHECK(passNames(history) == std::vector<std::string>{ "A" });
        history.add(16.0, 5.0, std::array{ PassTime{ "A", 1.0 }, PassTime{ "B", 2.0 } });
        CHECK(passNames(history) == std::vector<std::string>{ "A", "B" });
        CHECK(history.passes()[1].gpuMs.count() == 1);
        CHECK(history.passes()[1].gpuMs.max() == Approx(2.0));
    }

    TEST_CASE("two passes of one name keep a time each")
    {
        FrameTimeHistory history;
        history.add(16.0, 5.0, std::array{ PassTime{ "Blur", 1.0 }, PassTime{ "Blur", 3.0 } });
        history.add(16.0, 5.0, std::array{ PassTime{ "Blur", 1.0 }, PassTime{ "Blur", 3.0 } });
        REQUIRE(history.passes().size() == 2);
        CHECK(history.passes()[0].gpuMs.average() == Approx(1.0));
        CHECK(history.passes()[1].gpuMs.average() == Approx(3.0));
    }

    TEST_CASE("a frame without pass times leaves the GPU times as they were")
    {
        FrameTimeHistory history;
        history.add(16.0, 5.0, std::array{ PassTime{ "Main/Lighting", 3.0 } });
        history.add(40.0, 30.0, {});
        CHECK(history.at(FrameTime::Frame, frameHistoryLength - 1) == 40.0f);
        CHECK(history.at(FrameTime::Gpu, frameHistoryLength - 1) == 3.0f);
        CHECK(history.average(FrameTime::Gpu) == Approx(3.0));
        CHECK(passNames(history) == std::vector<std::string>{ "Main/Lighting" });
        CHECK(history.passes()[0].gpuMs.count() == 1);
    }

    TEST_CASE("groups the passes by scope in the order of each scope's first pass")
    {
        FrameTimeHistory history;
        history.add(16.0, 5.0,
            std::array{
                PassTime{ "Light Update", 0.25 },
                PassTime{ "MainShadow0/Depth", 1.0 },
                PassTime{ "Main/Geometry", 2.0 },
                PassTime{ "Shadow Atlas", 0.5 },
                PassTime{ "Main/Lighting", 3.0 },
            });
        const auto groups = history.groups();
        REQUIRE(groups.size() == 3);
        CHECK(groups[0].scope.empty());
        CHECK(groups[0].passes == std::vector<std::size_t>{ 0, 3 });
        CHECK(groups[0].averageMs == Approx(0.75));
        CHECK(groups[1].scope == "MainShadow0");
        CHECK(groups[1].passes == std::vector<std::size_t>{ 1 });
        CHECK(groups[2].scope == "Main");
        CHECK(groups[2].passes == std::vector<std::size_t>{ 2, 4 });
        CHECK(groups[2].averageMs == Approx(5.0));
    }

    TEST_CASE("splits a pass's name into its scope and its name in the scope")
    {
        CHECK(FrameTimeHistory::scopeOf("Main/Lighting") == "Main");
        CHECK(FrameTimeHistory::nameInScope("Main/Lighting") == "Lighting");
        CHECK(FrameTimeHistory::scopeOf("Shadow Atlas").empty());
        CHECK(FrameTimeHistory::nameInScope("Shadow Atlas") == "Shadow Atlas");
    }
}
