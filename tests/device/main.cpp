import std;
import aegis.test;

auto main(int argc, char** argv) -> int
{
    const auto options = aegis::test::parseOptions(std::span{ argv, static_cast<std::size_t>(argc) });
    if (!options)
    {
        std::println("{}\nUsage: aegis-test [--headless] [--frames <n>] [--scene] [--scene-file <path>] [--gpu-driven] [--mutate-scene] [--spawn] [--save-game] [--late-ready] [--culling] [--cascades] [--unload] [--reset-during-load] [--mirror] [--unlit] [--blend] [--blend-swap] [--double-sided] [--view] [--views] [--worlds] [--post-process] [--moving-camera] [--auto-exposure] [--material-file] [--hot-reload] [--gameplay] [--ui] [--canvas] [--no-overlay] [--no-samples] [--no-clustered-lights] [--no-ambient-occlusion] [--no-temporal-aa] [--screenshot <png>] [--compare <png> [--tolerance <0-255>]] | --image <png> --compare <png> [--tolerance <0-255>]", options.error());
        return 2;
    }

    if (!options->image.empty())
        return aegis::test::compareImage(*options);
    if (options->gameplay)
        return aegis::test::runGameplay(*options);
    if (options->ui)
        return aegis::test::runUi(*options);
    if (options->canvas)
        return aegis::test::runCanvas(*options);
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