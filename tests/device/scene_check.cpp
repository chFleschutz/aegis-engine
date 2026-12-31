module;

#include <cstdio>

module aegis.test;

import std;

namespace aegis::test
{
namespace
{
// Function-local, as the checks register while other files' globals are still being constructed
auto registry() -> std::vector<RegisteredSceneCheck>&
{
    static std::vector<RegisteredSceneCheck> checks;
    return checks;
}

// The name two checks have, which would hide one of them
auto duplicateName() -> std::optional<std::string_view>
{
    const auto twice = std::ranges::adjacent_find(sceneChecks(), {}, [](const auto& check) { return check.info.name; });
    return twice == sceneChecks().end() ? std::nullopt : std::optional{ twice->info.name };
}

// What is wrong with a check whose 'sameFrameAs' names no check that leaves its frame on every path it runs on
auto missingFrame() -> std::optional<std::string>
{
    for (const auto& [info, create] : sceneChecks())
    {
        if (info.sameFrameAs.empty())
            continue;
        const auto* other = findSceneCheck(info.sameFrameAs);
        if (!other || other->info.name == info.name)
            return std::format("The scene check '{}' compares its frame with that of '{}', which is no other check", info.name, info.sameFrameAs);
        for (const bool gpuDriven : { false, true })
        {
            if (info.runsOn(gpuDriven) && !other->info.runsOn(gpuDriven))
                return std::format("The scene check '{}' compares its frame with that of '{}', which doesn't run on the {} path", info.name, info.sameFrameAs,
                    gpuDriven ? "GPU-driven" : "CPU-driven");
        }
    }
    return std::nullopt;
}

// The test of a check on one geometry path
auto testName(std::string_view check, bool gpuDriven) -> std::string
{
    return std::format("aegis-test-{}{}", check, gpuDriven ? "-gpu-driven" : "");
}

// Where that test leaves its frame for the checks that name it (sameFrameAs): beside the CTest file, which expands the path
auto framePath(std::string_view check, bool gpuDriven) -> std::string
{
    return std::format("\"${{CMAKE_CURRENT_LIST_DIR}}/{}.png\"", testName(check, gpuDriven));
}

// 'text' as an argument of a CTest file, whatever it holds
auto bracketed(std::string_view text) -> std::string
{
    return std::format("[==[{}]==]", text);
}

// One check's test on one geometry path, as aegis_add_device_test (tests/CMakeLists.txt) registers one
void printTest(const Options& options, std::string_view program, const SceneCheckInfo& info, bool gpuDriven)
{
    const auto test = testName(info.name, gpuDriven);
    auto arguments = std::format("--headless --check {}", bracketed(info.name));
    std::string labels{ "device" };
    const auto addLabels = [&labels](std::span<const std::string_view> more) {
        for (const auto label : more)
            labels += std::format(";{}", label);
    };
    addLabels(info.labels);
    if (gpuDriven)
    {
        arguments += " --gpu-driven";
        labels += ";mesh-shaders";
        addLabels(info.labelsGpuDriven);
    }
    if (!info.reference.empty() && options.buildType == "Debug")
    {
        arguments += std::format(" --reference {}", bracketed((std::filesystem::path{ options.golden } / info.reference).generic_string()));
        labels += ";golden";
    }
    // A frame that another check compares its own with is that test's fixture
    std::string fixtures;
    if (std::ranges::contains(sceneChecks(), info.name, [](const auto& check) { return check.info.sameFrameAs; }))
    {
        arguments += std::format(" --screenshot {}", framePath(info.name, gpuDriven));
        fixtures += std::format(" FIXTURES_SETUP {}", bracketed(test));
    }
    if (!info.sameFrameAs.empty())
    {
        arguments += std::format(" --compare {} --tolerance 1", framePath(info.sameFrameAs, gpuDriven));
        fixtures += std::format(" FIXTURES_REQUIRED {}", bracketed(testName(info.sameFrameAs, gpuDriven)));
    }
    std::println("add_test({} {} {})", bracketed(test), bracketed(program), arguments);
    std::println("set_tests_properties({} PROPERTIES LABELS {} RESOURCE_LOCK gpu TIMEOUT {} SKIP_RETURN_CODE {}{})",
        bracketed(test), bracketed(labels), deviceTestTimeout, skipExitCode, fixtures);
}
}

auto registerSceneCheck(RegisteredSceneCheck check) -> void
{
    auto& checks = registry();
    const auto at = std::ranges::upper_bound(checks, check.info.name, {}, [](const auto& other) { return other.info.name; });
    checks.insert(at, std::move(check));
}

auto sceneChecks() -> const std::vector<RegisteredSceneCheck>&
{
    return registry();
}

auto findSceneCheck(std::string_view name) -> const RegisteredSceneCheck*
{
    const auto found = std::ranges::find(sceneChecks(), name, [](const auto& check) { return check.info.name; });
    return found == sceneChecks().end() ? nullptr : &*found;
}

auto listSceneChecks(const Options& options, std::string_view program) -> int
{
    if (const auto name = duplicateName())
    {
        std::println(stderr, "Two scene checks are named '{}'", *name);
        return 1;
    }
    if (const auto missing = missingFrame())
    {
        std::println(stderr, "{}", *missing);
        return 1;
    }
    if (options.list == CheckList::CTest)
    {
        if (options.noSamples)
            return 0; // Every check loads a scene of the samples
        for (const auto& check : sceneChecks())
        {
            for (const bool gpuDriven : { false, true })
            {
                if (check.info.runsOn(gpuDriven))
                    printTest(options, program, check.info, gpuDriven);
            }
        }
        return 0;
    }
    for (const auto& [info, create] : sceneChecks())
    {
        // The frames on each path it runs on, once where they are the same
        const auto onCpu = info.framesOn(false);
        const auto onGpu = info.framesOn(true);
        std::string runs;
        if (info.paths == CheckPaths::Both)
            runs = onCpu == onGpu ? std::format("both paths, {} frames", onCpu) : std::format("both paths, {} and {} frames", onCpu, onGpu);
        else
            runs = info.runsOn(true) ? std::format("GPU-driven, {} frames", onGpu) : std::format("CPU-driven, {} frames", onCpu);
        std::println("{:<20} {:<32} {}", info.name, runs, info.summary);
    }
    return 0;
}
}
