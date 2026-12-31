import std;
import aegis.test;

namespace aegis::test
{
namespace
{
// --check: the options its run has, from what the check says of itself.
auto applyCheck(Options& options) -> std::expected<void, std::string>
{
    const auto* check = findSceneCheck(*options.check);
    if (!check)
    {
        std::string names;
        for (const auto& known : sceneChecks())
            names += std::format("{}{}", names.empty() ? "" : ", ", known.info.name);
        return std::unexpected{ std::format("There is no scene check '{}'. The scene checks: {}", *options.check, names) };
    }
    const auto& info = check->info;
    if (!info.runsOn(options.gpuDriven))
        return std::unexpected{ std::format("The scene check '{}' runs {} --gpu-driven only", info.name, options.gpuDriven ? "without" : "with") };
    // With fewer it could end before it checked anything, and pass
    const auto frames = info.framesOn(options.gpuDriven);
    if (options.frames != 0 && options.frames < frames)
        return std::unexpected{ std::format("The scene check '{}' needs at least {} frames", info.name, frames) };
    if (!options.compare.empty() && !options.headless)
        return std::unexpected{ "--reference and --compare need --headless" };
    options.frames = std::max(options.frames, frames);
    options.scene = true;
    options.sceneFile = info.scene;
    options.noOverlay = true;
    return {};
}
}

auto parseOptions(std::span<char*> args) -> std::expected<Options, std::string>
{
    Options options;
    std::vector<std::string_view> given; // The options, without their values
    std::string reference;               // --reference
    bool inspectRangeGiven{ false };
    for (std::size_t i = 1; i < args.size(); ++i)
    {
        const std::string_view arg{ args[i] };
        given.push_back(arg);
        if (arg == "--headless")
        {
            options.headless = true;
        }
        else if (arg == "--scene")
        {
            options.scene = true;
        }
        else if (arg == "--scene-file" && i + 1 < args.size())
        {
            options.scene = true;
            options.sceneFile = args[++i];
        }
        else if (arg == "--check" && i + 1 < args.size())
        {
            options.check = args[++i];
        }
        else if (arg == "--list")
        {
            options.list = CheckList::Table;
        }
        else if (arg == "--list=ctest")
        {
            options.list = CheckList::CTest;
        }
        else if (arg == "--build-type" && i + 1 < args.size())
        {
            options.buildType = args[++i];
        }
        else if (arg == "--golden" && i + 1 < args.size())
        {
            options.golden = args[++i];
        }
        else if (arg == "--gpu-driven")
        {
            options.scene = true;
            options.gpuDriven = true;
        }
        else if (arg == "--mutate-scene")
        {
            options.scene = true;
            options.mutateScene = true;
        }
        else if (arg == "--spawn")
        {
            options.scene = true;
            options.spawn = true;
        }
        else if (arg == "--save-game")
        {
            options.scene = true;
            options.saveGame = true;
        }
        else if (arg == "--late-ready")
        {
            options.scene = true;
            options.lateReady = true;
        }
        else if (arg == "--culling")
        {
            options.scene = true;
            options.culling = true;
        }
        else if (arg == "--cascades")
        {
            options.scene = true;
            options.cascades = true;
        }
        else if (arg == "--shadow-atlas")
        {
            options.scene = true;
            options.shadowAtlas = true;
        }
        else if (arg == "--unload")
        {
            options.scene = true;
            options.unload = true;
        }
        else if (arg == "--reset-during-load")
        {
            options.scene = true;
            options.resetDuringLoad = true;
        }
        else if (arg == "--view")
        {
            options.scene = true;
            options.view = true;
        }
        else if (arg == "--views")
        {
            options.scene = true;
            options.views = true;
        }
        else if (arg == "--moving-camera")
        {
            options.scene = true;
            options.movingCamera = true;
        }
        else if (arg == "--mirror")
        {
            options.scene = true;
            options.mirror = true;
        }
        else if (arg == "--unlit")
        {
            options.scene = true;
            options.unlit = true;
        }
        else if (arg == "--blend")
        {
            options.scene = true;
            options.blend = true;
        }
        else if (arg == "--blend-swap")
        {
            options.scene = true;
            options.blend = true;
            options.blendSwap = true;
        }
        else if (arg == "--blend-additive")
        {
            options.scene = true;
            options.blend = true;
            options.blendAdditive = true;
        }
        else if (arg == "--billboards")
        {
            options.scene = true;
            options.billboards = true;
        }
        else if (arg == "--particles")
        {
            options.scene = true;
            options.particles = true;
        }
        else if (arg == "--view-model")
        {
            options.scene = true;
            options.viewModel = true;
        }
        else if (arg == "--decals")
        {
            options.scene = true;
            options.decals = true;
        }
        else if (arg == "--emissive")
        {
            options.scene = true;
            options.emissive = true;
        }
        else if (arg == "--double-sided")
        {
            options.scene = true;
            options.doubleSided = true;
        }
        else if (arg == "--worlds")
        {
            options.scene = true;
            options.worlds = true;
        }
        else if (arg == "--graph-revision")
        {
            options.scene = true;
            options.graphRevision = true;
        }
        else if (arg == "--post-process")
        {
            options.scene = true;
            options.postProcess = true;
        }
        else if (arg == "--color-grading")
        {
            options.scene = true;
            options.colorGrading = true;
        }
        else if (arg == "--color-lut" && i + 1 < args.size())
        {
            options.scene = true;
            options.colorLut = args[++i];
        }
        else if (arg == "--fog")
        {
            options.scene = true;
            options.fog = true;
        }
        else if (arg == "--post-process-volume")
        {
            options.scene = true;
            options.postProcessVolume = true;
        }
        else if (arg == "--auto-exposure")
        {
            options.scene = true;
            options.autoExposure = true;
        }
        else if (arg == "--canvas")
        {
            options.canvas = true;
        }
        else if (arg == "--memory")
        {
            options.memory = true;
        }
        else if (arg == "--gameplay")
        {
            options.gameplay = true;
        }
        else if (arg == "--movement")
        {
            options.movement = true;
        }
        else if (arg == "--shots")
        {
            options.shots = true;
        }
        else if (arg == "--ui")
        {
            options.ui = true;
        }
        else if (arg == "--controls")
        {
            options.controls = true;
        }
        else if (arg == "--flow")
        {
            options.flow = true;
        }
        else if (arg == "--debug-lines")
        {
            options.debugLines = true;
        }
        else if (arg == "--view-worlds")
        {
            options.viewWorlds = true;
        }
        else if (arg == "--inspect" && i + 1 < args.size())
        {
            options.inspect = args[++i];
        }
        else if ((arg == "--inspect-mip" || arg == "--inspect-layer") && i + 1 < args.size())
        {
            std::uint32_t value{ 0 };
            const std::string_view text{ args[++i] };
            if (std::from_chars(text.data(), text.data() + text.size(), value).ec != std::errc{})
                return std::unexpected{ std::format("{} takes a whole number, not '{}'", arg, text) };
            (arg == "--inspect-mip" ? options.inspectMip : options.inspectLayer) = value;
        }
        else if (arg == "--inspect-range" && i + 2 < args.size())
        {
            const std::string_view low{ args[++i] };
            const std::string_view high{ args[++i] };
            if (std::from_chars(low.data(), low.data() + low.size(), options.inspectRange.first).ec != std::errc{} ||
                std::from_chars(high.data(), high.data() + high.size(), options.inspectRange.second).ec != std::errc{})
                return std::unexpected{ std::format("--inspect-range takes two numbers, not '{}' '{}'", low, high) };
            inspectRangeGiven = true;
        }
        else if (arg == "--screenshot" && i + 1 < args.size())
        {
            options.screenshot = args[++i];
        }
        else if (arg == "--reference" && i + 1 < args.size())
        {
            reference = args[++i];
        }
        else if (arg == "--compare" && i + 1 < args.size())
        {
            options.compare = args[++i];
        }
        else if (arg == "--image" && i + 1 < args.size())
        {
            options.image = args[++i];
        }
        else if (arg == "--tolerance" && i + 1 < args.size())
        {
            const std::string_view value{ args[++i] };
            int tolerance{ 0 };
            const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), tolerance);
            if (error != std::errc{} || end != value.data() + value.size() || tolerance < 0 || tolerance > 255)
                return std::unexpected{ std::format("--tolerance needs an integer from 0 to 255, got '{}'", value) };
            options.tolerance = tolerance;
        }
        else if (arg == "--no-overlay")
        {
            options.noOverlay = true;
        }
        else if (arg == "--material-file")
        {
            options.materialFile = true;
        }
        else if (arg == "--hot-reload")
        {
            options.hotReload = true;
        }
        else if (arg == "--no-samples")
        {
            options.noSamples = true;
        }
        else if (arg == "--no-clustered-lights")
        {
            options.noClusteredLights = true;
        }
        else if (arg == "--no-ambient-occlusion")
        {
            options.noAmbientOcclusion = true;
        }
        else if (arg == "--no-temporal-aa")
        {
            options.noTemporalAa = true;
        }
        else if (arg == "--view-mode" && i + 1 < args.size())
        {
            options.viewMode = std::string{ args[++i] };
        }
        else if (arg == "--frames" && i + 1 < args.size())
        {
            const std::string_view value{ args[++i] };
            const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), options.frames);
            if (error != std::errc{} || end != value.data() + value.size() || options.frames == 0)
                return std::unexpected{ std::format("--frames needs a positive integer, got '{}'", value) };
        }
        else
        {
            return std::unexpected{ std::format("Unknown argument '{}'", arg) };
        }
    }

    // The first option given that is none of 'taken'; empty when there is none
    const auto otherThan = [&given](std::initializer_list<std::string_view> taken) -> std::string_view {
        const auto other = std::ranges::find_if(given, [&](std::string_view arg) { return !std::ranges::contains(taken, arg); });
        return other == given.end() ? std::string_view{} : *other;
    };
    if (options.list != CheckList::None)
    {
        const bool table = options.list == CheckList::Table;
        if (const auto other = table ? otherThan({ "--list" }) : otherThan({ "--list=ctest", "--build-type", "--golden", "--no-samples" }); !other.empty())
            return std::unexpected{ std::format("--list runs nothing, so it takes no option of a run, got '{}'", other) };
        if (!table && (options.buildType.empty() || options.golden.empty()))
            return std::unexpected{ "--list=ctest needs --build-type <type> and --golden <folder>" };
        return options;
    }
    if (!options.buildType.empty() || !options.golden.empty())
        return std::unexpected{ "--build-type and --golden say what --list=ctest prints, so they need it" };

    if (!reference.empty())
    {
        if (!options.compare.empty() || options.tolerance)
            return std::unexpected{ "--reference compares by a rule of its own, so it can't run with --compare or --tolerance" };
        options.compare = std::move(reference);
    }
    else if (!options.tolerance)
        options.tolerance = 0;

    // Two files compared, nothing rendered: no other check's option applies
    if (!options.image.empty())
    {
        if (options.compare.empty())
            return std::unexpected{ "--image compares a file with another, so it needs --reference <png> or --compare <png>" };
        if (const auto other = otherThan({ "--image", "--reference", "--compare", "--tolerance" }); !other.empty())
            return std::unexpected{ std::format("--image renders nothing, so it takes no other option than --reference, --compare and --tolerance, got '{}'", other) };
        return options;
    }
    if (options.check)
    {
        if (const auto other = otherThan({ "--check", "--headless", "--gpu-driven", "--frames", "--screenshot", "--reference", "--compare", "--tolerance" }); !other.empty())
            return std::unexpected{ std::format("--check runs one scene check alone, so it takes no other option than --headless, --gpu-driven, --frames, --screenshot, --reference, --compare and --tolerance, got '{}'", other) };
        if (auto applied = applyCheck(options); !applied)
            return std::unexpected{ applied.error() };
        return options;
    }
    if (options.autoExposure)
    {
        if (options.sceneFile != testSceneFile)
            return std::unexpected{ "--auto-exposure loads a scene of its own, so it can't run with --scene-file" };
        // The last frame reads the one before it back.
        if (options.frames != 0 && options.frames <= 2 * autoExposureHoldFrames + autoExposureMoveFrames)
            return std::unexpected{ std::format("--auto-exposure needs more than {} frames to hold, move and hold again", 2 * autoExposureHoldFrames + autoExposureMoveFrames) };
        options.sceneFile = sponzaSceneFile;
    }
    if (options.gameplay)
    {
        if (!options.headless)
            return std::unexpected{ "--gameplay plays its input into the headless engine, so it needs --headless" };
        if (options.scene || options.materialFile || options.hotReload || options.frames != 0)
            return std::unexpected{ "--gameplay runs a scene of its own for a time of its own, so it can't run with the --scene checks, --material-file, --hot-reload or --frames" };
        if (options.noSamples)
            return std::unexpected{ "--gameplay loads the sample project, so it can't run with --no-samples" };
    }
    if (options.movement)
    {
        if (!options.headless)
            return std::unexpected{ "--movement plays its input into the headless engine, so it needs --headless" };
        if (options.scene || options.gameplay || options.ui || options.controls || options.canvas || options.memory || options.debugLines || !options.inspect.empty() ||
            options.materialFile || options.hotReload || options.frames != 0 || !options.compare.empty())
            return std::unexpected{ "--movement plays a scene of its own for a time of its own, so it can't run with the --scene checks, --gameplay, --ui, --controls, --canvas, --memory, --debug-lines, --inspect, --material-file, --hot-reload, --frames, --reference or --compare" };
        if (options.noSamples)
            return std::unexpected{ "--movement loads the sample project, so it can't run with --no-samples" };
    }
    if (options.ui)
    {
        if (!options.headless)
            return std::unexpected{ "--ui reads its view back from the headless engine, so it needs --headless" };
        if (options.scene || options.gameplay || options.canvas || options.materialFile || options.hotReload || options.frames != 0 || !options.compare.empty())
            return std::unexpected{ "--ui plays a scene of its own for frames of its own, so it can't run with the --scene checks, --gameplay, --canvas, --material-file, --hot-reload, --frames, --reference or --compare" };
        if (options.noSamples)
            return std::unexpected{ "--ui loads the sample project, so it can't run with --no-samples" };
    }
    if (options.controls)
    {
        if (!options.headless)
            return std::unexpected{ "--controls plays its input into the headless engine, so it needs --headless" };
        if (options.scene || options.gameplay || options.ui || options.canvas || options.memory || options.debugLines || !options.inspect.empty() ||
            options.materialFile || options.hotReload || options.frames != 0)
            return std::unexpected{ "--controls plays a scene of its own for frames of its own, so it can't run with the --scene checks, --gameplay, --ui, --canvas, --memory, --debug-lines, --inspect, --material-file, --hot-reload or --frames" };
        if (options.noSamples)
            return std::unexpected{ "--controls loads the sample project, so it can't run with --no-samples" };
    }
    if (options.flow)
    {
        if (!options.headless)
            return std::unexpected{ "--flow plays its scenes in the headless engine, so it needs --headless" };
        if (options.scene || options.gameplay || options.ui || options.controls || options.canvas || options.memory || options.debugLines || !options.inspect.empty() ||
            options.materialFile || options.hotReload || options.frames != 0 || !options.compare.empty() || !options.screenshot.empty())
            return std::unexpected{ "--flow plays scenes of its own until it quits, so it takes no other option than --headless" };
        if (options.noSamples)
            return std::unexpected{ "--flow loads the sample project, so it can't run with --no-samples" };
    }
    if (options.canvas)
    {
        if (!options.headless)
            return std::unexpected{ "--canvas draws into an offscreen target, so it needs --headless" };
        if (options.scene || options.gameplay || options.materialFile || options.hotReload)
            return std::unexpected{ "--canvas draws a draw list of its own, so it can't run with the --scene checks, --gameplay, --material-file or --hot-reload" };
    }
    if (options.memory)
    {
        if (!options.headless)
            return std::unexpected{ "--memory checks a device of its own without a window, so it needs --headless" };
        if (options.scene || options.gameplay || options.ui || options.debugLines || options.canvas || options.materialFile || options.hotReload || !options.compare.empty() || !options.screenshot.empty())
            return std::unexpected{ "--memory renders no frame, so it can't run with the --scene checks, --gameplay, --ui, --debug-lines, --canvas, --material-file, --hot-reload, --reference, --compare or --screenshot" };
    }
    if (!options.compare.empty() && !options.headless)
        return std::unexpected{ "--reference and --compare need --headless" };
    if (!options.colorLut.empty() && (!options.postProcess || options.postProcessVolume))
        return std::unexpected{ "--color-lut names the main camera's lookup table, so it needs --post-process and can't run with --post-process-volume" };
    if (options.postProcessVolume)
    {
        if (options.postProcess || options.view || options.views)
            return std::unexpected{ "--post-process-volume is --post-process's run with its settings on a volume, so it can't run with --post-process, --view or --views" };
        options.postProcess = true; // The run --post-process makes, and the options it refuses
    }
    if (options.colorGrading && !options.postProcess)
        return std::unexpected{ "--color-grading grades --post-process's settings, so it needs --post-process or --post-process-volume" };
    if (options.postProcess && (options.view || options.views))
        return std::unexpected{ "--post-process renders through a view of its own, so it can't run with --view or --views" };
    if (options.movingCamera && (options.view || options.views || options.postProcess))
        return std::unexpected{ "--moving-camera renders through a view of its own, so it can't run with --view, --views or --post-process" };
    if (options.autoExposure && (options.view || options.views || options.postProcess || options.movingCamera))
        return std::unexpected{ "--auto-exposure renders through a view of its own, so it can't run with --view, --views, --post-process or --moving-camera" };
    if (options.movingCamera && options.frames != 0 && options.frames < cameraCutFrame + cameraCutSettleFrames + 2)
        return std::unexpected{ std::format("--moving-camera needs at least {} frames to cut and settle", cameraCutFrame + cameraCutSettleFrames + 2) };
    if (options.view && options.views)
        return std::unexpected{ "--view and --views each pick the views to render, so they can't run together" };
    if (options.graphRevision && (options.views || options.postProcess))
        return std::unexpected{ "--graph-revision counts the frame graph's rebuilds, which --views and --post-process add to, so it can't run with either" };
    if (options.graphRevision && options.frames != 0 && options.frames < graphRevisionFrame + 2)
        return std::unexpected{ std::format("--graph-revision needs at least {} frames to rebuild the frame graph", graphRevisionFrame + 2) };
    if (options.views && options.frames != 0 && options.frames < 50)
        return std::unexpected{ "--views needs at least 50 frames to render the views together and alone" };
    if (options.views && options.unlit)
        return std::unexpected{ "--views adds an unlit cube of its own, so it can't run with --unlit" };
    if (options.doubleSided && (options.unlit || options.views))
        return std::unexpected{ "--double-sided counts the pixels of the unlit colour, as --unlit and --views do, so it can't run with either" };
    if (options.sceneFile != testSceneFile && (options.mirror || options.mutateScene || options.worlds || options.unlit || options.blend || options.billboards || options.particles || options.viewModel || options.decals || options.emissive || options.doubleSided || options.view || options.views || options.shadowAtlas))
        return std::unexpected{ "--mirror, --mutate-scene, --worlds, --unlit, --blend, --blend-swap, --blend-additive, --billboards, --particles, --view-model, --decals, --emissive, --double-sided, --view, --views and --shadow-atlas are written for the test scene, so they can't run with --scene-file" };
    if (options.spawn && options.mutateScene)
        return std::unexpected{ "--spawn and --mutate-scene both count the static instances, so they can't run together" };
    if (options.lateReady && (options.spawn || options.mutateScene))
        return std::unexpected{ "--late-ready counts the static instances, as --spawn and --mutate-scene do, so it can't run with either" };
    if (options.billboards && options.particles)
        return std::unexpected{ "--billboards counts every sprite, which --particles adds to, so they can't run together" };
    if (options.emissive && options.billboards)
        return std::unexpected{ "--emissive puts its cube where the orange square of --billboards is, so they can't run together" };
    if (options.viewModel && (options.spawn || options.mutateScene || options.worlds))
        return std::unexpected{ "--view-model draws a renderer without a DynamicTag as a dynamic instance, which --spawn, --mutate-scene and --worlds count as a static one, so it can't run with them" };
    if (options.viewModel && (options.lateReady || options.unlit || options.doubleSided))
        return std::unexpected{ "--view-model adds a static wall close in front of the camera, which --late-ready would count and which hides what --unlit and --double-sided look for, so it can't run with them" };
    if (options.viewModel && options.frames != 0 && options.frames < 3)
        return std::unexpected{ "--view-model needs at least 3 frames to add the cube and see it drawn" };
    if (options.decals && options.frames != 0 && options.frames < 3)
        return std::unexpected{ "--decals needs at least 3 frames to add the decals and see them drawn" };
    if (options.emissive && options.frames != 0 && options.frames < 3)
        return std::unexpected{ "--emissive needs at least 3 frames to add the cube and see it drawn" };
    if (options.culling && options.frames != 0 && options.frames < 20)
        return std::unexpected{ "--culling needs at least 20 frames to add the cube and wait for its counts" };
    if (options.cascades && options.frames != 0 && options.frames < 5)
        return std::unexpected{ "--cascades needs at least 5 frames to remove the light, give it back and raise its cascade count" };
    if (options.shadowAtlas && options.frames != 0 && options.frames < 6)
        return std::unexpected{ "--shadow-atlas needs at least 6 frames to turn the lights' shadows off, on, off and on again" };
    if (options.lateReady && options.frames != 0 && options.frames < 10)
        return std::unexpected{ "--late-ready needs at least 10 frames to fill the mesh slot and see it drawn" };
    if (options.spawn && options.frames != 0 && options.frames < 30)
        return std::unexpected{ "--spawn needs at least 30 frames to spawn the cube and destroy it again" };
    if (options.saveGame && (options.spawn || options.mutateScene || options.lateReady || options.worlds || options.culling || options.viewModel || options.decals))
        return std::unexpected{ "--save-game replaces the world's entities, so it can't run with --spawn, --mutate-scene, --late-ready, --worlds, --culling, --view-model or --decals" };
    if (options.saveGame && options.frames != 0 && options.frames < 30)
        return std::unexpected{ "--save-game needs at least 30 frames to save the world, change it and load it back" };
    if (options.unload)
    {
        // Every other scene option adds to the scene, or keeps a world of its own, across the switch
        const bool sceneOptions = options.mutateScene || options.spawn || options.mirror || options.unlit ||
                                  options.blend || options.billboards || options.particles || options.viewModel || options.decals || options.emissive || options.doubleSided || options.view || options.views || options.worlds || options.postProcess ||
                                  options.movingCamera || options.autoExposure || options.lateReady || options.cascades || options.shadowAtlas || options.culling ||
                                  options.resetDuringLoad || options.saveGame;
        if (sceneOptions)
            return std::unexpected{ "--unload counts the assets of the scene file alone, so it takes no other scene option than --gpu-driven and --scene-file" };
        if (options.frames != 0 && options.frames < 30)
            return std::unexpected{ "--unload needs at least 30 frames to unload the scene and load it again" };
    }
    if (options.resetDuringLoad)
    {
        // Every other scene option keeps entities of the first load, which the reset destroys
        const bool sceneOptions = options.mutateScene || options.spawn || options.mirror || options.unlit ||
                                  options.blend || options.billboards || options.particles || options.viewModel || options.decals || options.emissive || options.doubleSided || options.view || options.views || options.worlds || options.postProcess ||
                                  options.movingCamera || options.autoExposure || options.lateReady || options.cascades || options.shadowAtlas || options.culling ||
                                  options.saveGame;
        if (sceneOptions)
            return std::unexpected{ "--reset-during-load loads the scene file twice, so it takes no other scene option than --gpu-driven and --scene-file" };
        if (options.frames != 0 && options.frames < 5)
            return std::unexpected{ "--reset-during-load needs at least 5 frames to reset the world twice, load the scene again and wait for it" };
    }
    if (options.materialFile && options.hotReload)
        return std::unexpected{ "--material-file and --hot-reload each render a project of their own, so they can't run together" };
    // --gpu-driven picks the geometry path of --material-file, --hot-reload, --debug-lines, --view-worlds and --shots too; every other scene
    // option is written for --scene's run.
    const bool sceneOptions = options.sceneFile != testSceneFile || options.mutateScene || options.spawn || options.mirror || options.unlit ||
                              options.blend || options.billboards || options.particles || options.viewModel || options.decals || options.emissive || options.doubleSided || options.view || options.views || options.worlds || options.postProcess || options.movingCamera || options.autoExposure ||
                              options.unload || options.resetDuringLoad || options.lateReady || options.cascades || options.shadowAtlas || options.culling || options.saveGame || (options.scene && !options.gpuDriven);
    if (options.materialFile || options.hotReload)
    {
        if (!options.headless || !options.compare.empty() || sceneOptions)
            return std::unexpected{ "--material-file and --hot-reload render a project of their own headless, so they need --headless and take no other scene option than --gpu-driven, nor --reference or --compare" };
        options.scene = false;
    }
    if (options.debugLines)
    {
        if (!options.headless)
            return std::unexpected{ "--debug-lines reads its view back from the headless engine, so it needs --headless" };
        if (sceneOptions || options.gameplay || options.ui || options.canvas || options.materialFile || options.hotReload || options.frames != 0 || !options.compare.empty())
            return std::unexpected{ "--debug-lines renders the test scene for frames of its own, so it takes no other scene option than --gpu-driven, nor --gameplay, --ui, --canvas, --material-file, --hot-reload, --frames, --reference or --compare" };
        if (options.noSamples)
            return std::unexpected{ "--debug-lines loads the sample project, so it can't run with --no-samples" };
        options.scene = false;
    }
    if (options.viewWorlds)
    {
        if (!options.headless)
            return std::unexpected{ "--view-worlds reads its views back from the headless engine, so it needs --headless" };
        if (sceneOptions || options.gameplay || options.movement || options.ui || options.controls || options.flow || options.canvas || options.memory ||
            options.debugLines || options.shots || !options.inspect.empty() || options.materialFile || options.hotReload || options.frames != 0 || !options.compare.empty())
            return std::unexpected{ "--view-worlds renders scenes of its own for frames of its own, so it takes no other option than --headless, --gpu-driven and --screenshot" };
        if (options.noSamples)
            return std::unexpected{ "--view-worlds loads the sample project, so it can't run with --no-samples" };
        options.scene = false;
    }
    if (options.shots)
    {
        if (!options.headless)
            return std::unexpected{ "--shots plays its input into the headless engine, so it needs --headless" };
        if (sceneOptions || options.gameplay || options.movement || options.ui || options.controls || options.flow || options.canvas || options.memory ||
            options.debugLines || !options.inspect.empty() || options.materialFile || options.hotReload || options.frames != 0)
            return std::unexpected{ "--shots plays a scene of its own for frames of its own, so it takes no other scene option than --gpu-driven, nor --gameplay, --movement, --ui, --controls, --flow, --canvas, --memory, --debug-lines, --inspect, --material-file, --hot-reload or --frames" };
        if (options.noSamples)
            return std::unexpected{ "--shots loads the sample project, so it can't run with --no-samples" };
        options.scene = false;
    }
    if (options.inspect.empty() && (options.inspectMip != 0 || options.inspectLayer != 0 || inspectRangeGiven))
        return std::unexpected{ "--inspect-mip, --inspect-layer and --inspect-range pick what --inspect shows, so they need --inspect" };
    if (!options.inspect.empty())
    {
        if (!options.headless)
            return std::unexpected{ "--inspect reads its texture back from the headless engine, so it needs --headless" };
        if (sceneOptions || options.gameplay || options.ui || options.debugLines || options.canvas || options.memory || options.materialFile ||
            options.hotReload || options.frames != 0 || !options.compare.empty())
            return std::unexpected{ "--inspect renders the test scene for frames of its own, so it takes no other scene option than --gpu-driven, nor --gameplay, --ui, --debug-lines, --canvas, --memory, --material-file, --hot-reload, --frames, --reference or --compare" };
        if (options.noSamples)
            return std::unexpected{ "--inspect loads the sample project, so it can't run with --no-samples" };
        options.scene = false;
    }
    if (options.scene && options.noSamples)
        return std::unexpected{ "--scene loads the sample project, so it can't run with --no-samples" };
    if (options.noClusteredLights && !options.scene)
        return std::unexpected{ "--no-clustered-lights turns off a setting of the scene's lighting, so it needs --scene" };
    if (options.noAmbientOcclusion && !options.scene)
        return std::unexpected{ "--no-ambient-occlusion turns off a setting of the scene's ambient occlusion pass, so it needs --scene" };
    if (options.noTemporalAa && !options.scene)
        return std::unexpected{ "--no-temporal-aa turns off a setting of the scene's passes, so it needs --scene" };
    if (options.viewMode && !options.scene)
        return std::unexpected{ "--view-mode sets a setting of the scene's lighting, so it needs --scene" };

    // Headless has no window to close, so it always stops by itself.
    if (options.headless && options.frames == 0)
        options.frames = 600;
    return options;
}
}

auto main(int argc, char** argv) -> int
{
    const auto options = aegis::test::parseOptions(std::span{ argv, static_cast<std::size_t>(argc) });
    if (!options)
    {
        std::println("{}\nUsage: aegis-test [--headless] [--frames <n>] [--scene] [--scene-file <path>] [--gpu-driven] [--mutate-scene] [--spawn] [--save-game] [--late-ready] [--culling] [--cascades] [--shadow-atlas] [--unload] [--reset-during-load] [--mirror] [--unlit] [--blend] [--blend-swap] [--blend-additive] [--billboards] [--particles] [--view-model] [--decals] [--emissive] [--double-sided] [--view] [--views] [--worlds] [--graph-revision] [--post-process] [--post-process-volume] [--color-grading] [--color-lut <path>] [--fog] [--moving-camera] [--auto-exposure] [--material-file] [--hot-reload] [--gameplay] [--movement] [--shots] [--ui] [--controls] [--flow] [--debug-lines] [--view-worlds] [--inspect <full name> [--inspect-mip <n>] [--inspect-layer <n>] [--inspect-range <min> <max>]] [--canvas] [--memory] [--no-overlay] [--no-samples] [--no-clustered-lights] [--no-ambient-occlusion] [--no-temporal-aa] [--view-mode <mode>] [--screenshot <png>] [--reference <png> | --compare <png> [--tolerance <0-255>]] | --check <name> [--headless] [--gpu-driven] [--frames <n>] [--screenshot <png>] [--reference <png> | --compare <png> [--tolerance <0-255>]] | --image <png> (--reference <png> | --compare <png> [--tolerance <0-255>]) | --list | --list=ctest --build-type <type> --golden <folder> [--no-samples]", options.error());
        return 2;
    }

    if (options->list != aegis::test::CheckList::None)
        return aegis::test::listSceneChecks(*options, argv[0]);
    if (!options->image.empty())
        return aegis::test::compareImage(*options);
    if (options->gameplay)
        return aegis::test::runGameplay(*options);
    if (options->movement)
        return aegis::test::runMovement(*options);
    if (options->shots)
        return aegis::test::runShots(*options);
    if (options->ui)
        return aegis::test::runUi(*options);
    if (options->controls)
        return aegis::test::runControls(*options);
    if (options->flow)
        return aegis::test::runFlow();
    if (options->debugLines)
        return aegis::test::runDebugLines(*options);
    if (options->viewWorlds)
        return aegis::test::runViewWorlds(*options);
    if (!options->inspect.empty())
        return aegis::test::runInspect(*options);
    if (options->canvas)
        return aegis::test::runCanvas(*options);
    if (options->memory)
        return aegis::test::runMemory(*options);
    if (options->scene)
        return aegis::test::runScene(*options);
    if (options->materialFile)
        return aegis::test::runMaterialFile(*options);
    if (options->hotReload)
        return aegis::test::runHotReload(*options);

    auto harness = aegis::test::Harness::create(*options);
    if (!harness)
    {
        std::println("Failed to create the harness \n{}", harness.error());
        return 1;
    }
    return harness->run();
}