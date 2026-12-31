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

// 'text' as an argument of a CTest file, whatever it holds
auto bracketed(std::string_view text) -> std::string
{
    return std::format("[==[{}]==]", text);
}

// One check's test on one geometry path, as aegis_add_device_test (tests/CMakeLists.txt) registers one
void printTest(const Options& options, std::string_view program, const SceneCheckInfo& info, bool gpuDriven)
{
    const auto test = std::format("aegis-test-{}{}", info.name, gpuDriven ? "-gpu-driven" : "");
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
    std::println("add_test({} {} {})", bracketed(test), bracketed(program), arguments);
    std::println("set_tests_properties({} PROPERTIES LABELS {} RESOURCE_LOCK gpu TIMEOUT {} SKIP_RETURN_CODE {})",
        bracketed(test), bracketed(labels), deviceTestTimeout, skipExitCode);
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
