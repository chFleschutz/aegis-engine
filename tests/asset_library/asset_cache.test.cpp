#include <doctest/doctest.h>

import std;
import aegis.asset_library;
import aegis.assets;
import aegis.core;

namespace
{
using namespace aegis;

// An asset type a game defines.
struct Dialogue
{
    static constexpr std::string_view assetType{ "Dialogue" };

    std::string text;
};

// Another C++ type that claims the same asset type name.
struct OtherDialogue
{
    static constexpr std::string_view assetType{ "Dialogue" };
};

// An asset whose object holds a reference to a part of another asset type (a model and its meshes).
struct Owner
{
    static constexpr std::string_view assetType{ "Owner" };

    assets::AssetRef<assets::AudioClip> part;
};

constexpr assets::AssetId hello{ 0x1111 };
constexpr assets::AssetId missing{ 0x2222 };

// Loads 'hello' and fails every other ID, counting its calls.
auto dialogueLoader(int& loads) -> AssetLoader<Dialogue>
{
    AssetLoader<Dialogue> loader;
    loader.load = [&loads](assets::AssetId id) -> Loaded<Dialogue> {
        ++loads;
        if (id != hello)
            return makeError(AssetLibraryErrorCode::NotFound, "no such line");
        return std::make_shared<Dialogue>(Dialogue{ .text = "Hello" });
    };
    loader.fallback = [](assets::AssetId) { return std::make_shared<Dialogue>(Dialogue{ .text = "..." }); };
    return loader;
}

// Captures what the cache logs while it lives.
struct LogCapture
{
    std::vector<std::string> messages;
    std::vector<log::Subject> subjects; // By message

    LogCapture()
    {
        log::setSink([this](const log::Message& message) {
            messages.emplace_back(message.text);
            subjects.push_back(message.subject);
        });
    }
    ~LogCapture() { log::setSink({}); }
    LogCapture(const LogCapture&) = delete;
    auto operator=(const LogCapture&) -> LogCapture& = delete;
};
}

TEST_SUITE("AssetCache")
{
    TEST_CASE("A registered asset type loads by ID once")
    {
        AssetCache cache;
        int loads = 0;
        REQUIRE(cache.registerLoader(dialogueLoader(loads)));
        CHECK(cache.hasLoader<Dialogue>());

        const auto first = cache.load<Dialogue>(hello);
        REQUIRE(first.state() == assets::AssetState::Ready);
        CHECK(first->text == "Hello");
        CHECK(first.id() == hello);

        const auto second = cache.load<Dialogue>(hello);
        CHECK(second.slot() == first.slot());
        CHECK(loads == 1);
    }

    TEST_CASE("A failed load holds the fallback, is logged once and is not retried")
    {
        LogCapture log;
        AssetCache cache;
        int loads = 0;
        REQUIRE(cache.registerLoader(dialogueLoader(loads)));

        const auto failed = cache.load<Dialogue>(missing);
        CHECK(failed.state() == assets::AssetState::Failed);
        CHECK(failed.slot()->message == "NotFound: no such line");
        REQUIRE(failed);
        CHECK(failed->text == "...");

        CHECK(cache.load<Dialogue>(missing).slot() == failed.slot());
        CHECK(loads == 1);
        REQUIRE(log.messages.size() == 1);
        CHECK(log.messages.front().starts_with("Failed to load Dialogue "));
        CHECK(log.messages.front().ends_with("no such line; using a fallback"));
    }

    TEST_CASE("What a load or a reload logs is about its asset")
    {
        LogCapture log;
        AssetCache cache;
        int loads = 0;
        auto loader = dialogueLoader(loads);
        loader.load = [inner = std::move(loader.load)](assets::AssetId id) {
            log::info("loading");
            return inner(id);
        };
        REQUIRE(cache.registerLoader(std::move(loader)));

        std::ignore = cache.load<Dialogue>(hello);
        std::ignore = cache.load<Dialogue>(missing);
        CHECK(cache.reload<Dialogue>(hello));
        log::info("after");

        REQUIRE(log.subjects.size() == 5);
        CHECK(log.subjects[0] == log::Subject::asset(hello.value));
        CHECK(log.subjects[1] == log::Subject::asset(missing.value));
        CHECK(log.messages[2].starts_with("Failed to load Dialogue "));
        CHECK(log.subjects[2] == log::Subject::asset(missing.value));
        CHECK(log.subjects[3] == log::Subject::asset(hello.value));
        CHECK_FALSE(log.subjects[4]);
    }

    TEST_CASE("A loader that logs no failures fails silently")
    {
        LogCapture log;
        AssetCache cache;
        int loads = 0;
        auto loader = dialogueLoader(loads);
        loader.logFailures = false;
        REQUIRE(cache.registerLoader(std::move(loader)));

        CHECK(cache.load<Dialogue>(missing).state() == assets::AssetState::Failed);
        CHECK(log.messages.empty());
    }

    TEST_CASE("An asset type without a loader fails to load until one is registered")
    {
        LogCapture log;
        AssetCache cache;
        CHECK_FALSE(cache.hasLoader<Dialogue>());

        const auto ref = cache.load<Dialogue>(hello);
        CHECK(ref.state() == assets::AssetState::Failed);
        CHECK_FALSE(ref);
        CHECK(ref.slot()->message == "Unsupported: no asset loader for the asset type 'Dialogue'");
        CHECK(log.messages.size() == 1);
        CHECK_FALSE(cache.find<Dialogue>(hello));

        int loads = 0;
        REQUIRE(cache.registerLoader(dialogueLoader(loads)));
        CHECK(cache.load<Dialogue>(hello)->text == "Hello");
    }

    TEST_CASE("Registering an asset type twice fails and keeps the first loader")
    {
        AssetCache cache;
        int firstLoads = 0;
        int secondLoads = 0;
        REQUIRE(cache.registerLoader(dialogueLoader(firstLoads)));

        const auto again = cache.registerLoader(dialogueLoader(secondLoads));
        REQUIRE_FALSE(again);
        CHECK(again.error().code == AssetLibraryErrorCode::AlreadyRegistered);

        const auto other = cache.registerLoader(AssetLoader<OtherDialogue>{});
        REQUIRE_FALSE(other);
        CHECK(other.error().code == AssetLibraryErrorCode::AlreadyRegistered);
        CHECK_FALSE(cache.hasLoader<OtherDialogue>());

        (void)cache.load<Dialogue>(hello);
        CHECK(firstLoads == 1);
        CHECK(secondLoads == 0);
    }

    TEST_CASE("A filled slot is found and loads without the loader")
    {
        AssetCache cache;
        int loads = 0;
        REQUIRE(cache.registerLoader(dialogueLoader(loads)));

        CHECK_FALSE(cache.find<Dialogue>(missing));
        const auto filled = cache.fill(missing, std::make_shared<Dialogue>(Dialogue{ .text = "Made at run time" }));
        CHECK(filled.state() == assets::AssetState::Ready);

        const auto found = cache.find<Dialogue>(missing);
        REQUIRE(found);
        CHECK(found->slot() == filled.slot());
        CHECK(cache.load<Dialogue>(missing)->text == "Made at run time");
        CHECK(loads == 0);
    }

    TEST_CASE("A loader may fill the slots of the parts it makes")
    {
        AssetCache cache;
        constexpr assets::AssetId part{ 0x3333 };
        AssetLoader<Dialogue> loader;
        loader.load = [&cache, part](assets::AssetId id) -> Loaded<Dialogue> {
            if (id == part)
                return makeError(AssetLibraryErrorCode::Unsupported, "parts load with their owner");
            (void)cache.fill(part, std::make_shared<Dialogue>(Dialogue{ .text = "Part" }));
            return std::make_shared<Dialogue>(Dialogue{ .text = "Owner" });
        };
        REQUIRE(cache.registerLoader(std::move(loader)));

        CHECK(cache.load<Dialogue>(hello)->text == "Owner");
        const auto loadedPart = cache.load<Dialogue>(part);
        CHECK(loadedPart.state() == assets::AssetState::Ready);
        CHECK(loadedPart->text == "Part");
    }

    TEST_CASE("One ID loads as two asset types into two slots")
    {
        AssetCache cache;
        int loads = 0;
        REQUIRE(cache.registerLoader(dialogueLoader(loads)));
        (void)cache.fill(hello, std::make_shared<assets::AudioClip>());

        CHECK(cache.load<Dialogue>(hello)->text == "Hello");
        CHECK(cache.find<assets::AudioClip>(hello));
        CHECK(loads == 1);
    }

    TEST_CASE("A reload gives every reference to the slot the new contents")
    {
        AssetCache cache;
        std::string source{ "Hello" };
        AssetLoader<Dialogue> loader;
        loader.load = [&source](assets::AssetId) -> Loaded<Dialogue> {
            return std::make_shared<Dialogue>(Dialogue{ .text = source });
        };
        REQUIRE(cache.registerLoader(std::move(loader)));

        const auto ref = cache.load<Dialogue>(hello);
        const auto* before = ref.get();
        source = "Goodbye";
        CHECK(cache.reload(hello) == std::vector<std::string_view>{ "Dialogue" });
        CHECK(ref->text == "Goodbye");
        CHECK(ref.get() != before);
        CHECK(cache.load<Dialogue>(hello).slot() == ref.slot());
    }

    TEST_CASE("A reload that fails holds the fallback and is logged, and a later one recovers")
    {
        LogCapture log;
        AssetCache cache;
        bool broken = false;
        AssetLoader<Dialogue> loader;
        loader.load = [&broken](assets::AssetId) -> Loaded<Dialogue> {
            if (broken)
                return makeError(AssetLibraryErrorCode::ReadFailed, "the file is broken");
            return std::make_shared<Dialogue>(Dialogue{ .text = "Hello" });
        };
        loader.fallback = [](assets::AssetId) { return std::make_shared<Dialogue>(Dialogue{ .text = "..." }); };
        REQUIRE(cache.registerLoader(std::move(loader)));

        const auto ref = cache.load<Dialogue>(hello);
        broken = true;
        CHECK(cache.reload(hello).size() == 1);
        CHECK(ref.state() == assets::AssetState::Failed);
        CHECK(ref->text == "...");
        CHECK(ref.slot()->message == "ReadFailed: the file is broken");
        REQUIRE(log.messages.size() == 1);
        CHECK(log.messages.front().contains("the file is broken"));

        broken = false;
        CHECK(cache.reload(hello).size() == 1);
        CHECK(ref.state() == assets::AssetState::Ready);
        CHECK(ref->text == "Hello");
        CHECK(ref.slot()->message.empty());
    }

    TEST_CASE("An update hook gives the loaded object itself the new contents, or its own fallback")
    {
        AssetCache cache;
        std::optional<std::string> source{ "Hello" };
        AssetLoader<Dialogue> loader;
        loader.load = [&source](assets::AssetId) -> Loaded<Dialogue> {
            if (!source)
                return makeError(AssetLibraryErrorCode::NotFound, "gone");
            return std::make_shared<Dialogue>(Dialogue{ .text = *source });
        };
        loader.fallback = [](assets::AssetId) { return std::make_shared<Dialogue>(Dialogue{ .text = "shared" }); };
        loader.update = [](Dialogue& loaded, std::shared_ptr<Dialogue> fresh) -> std::expected<void, AssetLibraryError> {
            loaded.text = fresh ? fresh->text : "own fallback";
            return {};
        };
        REQUIRE(cache.registerLoader(std::move(loader)));

        const auto ref = cache.load<Dialogue>(hello);
        const auto held = ref.shared(); // What a user holds instead of the slot
        source = "Goodbye";
        (void)cache.reload(hello);
        CHECK(ref.get() == held.get());
        CHECK(held->text == "Goodbye");

        source.reset();
        (void)cache.reload(hello);
        CHECK(ref.state() == assets::AssetState::Failed);
        CHECK(ref.get() == held.get());
        CHECK(held->text == "own fallback");

        // The slot still holds the object of its own, so the next reload updates it in place too
        source = "Back";
        (void)cache.reload(hello);
        CHECK(ref.state() == assets::AssetState::Ready);
        CHECK(ref.get() == held.get());
        CHECK(held->text == "Back");
    }

    TEST_CASE("An update hook never changes the shared fallback of a failed first load")
    {
        AssetCache cache;
        bool broken = true;
        const auto shared = std::make_shared<Dialogue>(Dialogue{ .text = "shared" });
        AssetLoader<Dialogue> loader;
        loader.load = [&broken](assets::AssetId) -> Loaded<Dialogue> {
            if (broken)
                return makeError(AssetLibraryErrorCode::ReadFailed, "broken");
            return std::make_shared<Dialogue>(Dialogue{ .text = "Hello" });
        };
        loader.fallback = [shared](assets::AssetId) { return shared; };
        loader.update = [](Dialogue& loaded, std::shared_ptr<Dialogue> fresh) -> std::expected<void, AssetLibraryError> {
            loaded.text = fresh ? fresh->text : "own fallback";
            return {};
        };
        REQUIRE(cache.registerLoader(std::move(loader)));

        const auto ref = cache.load<Dialogue>(hello);
        CHECK(ref.get() == shared.get());
        broken = false;
        (void)cache.reload(hello);
        CHECK(ref->text == "Hello");
        CHECK(ref.get() != shared.get());
        CHECK(shared->text == "shared");
    }

    TEST_CASE("An ID is loaded once a type has a ready or failed slot of it")
    {
        AssetCache cache;
        int loads = 0;
        REQUIRE(cache.registerLoader(dialogueLoader(loads)));
        CHECK_FALSE(cache.loaded(hello));
        (void)cache.load<Dialogue>(hello);
        (void)cache.load<Dialogue>(missing);
        CHECK(cache.loaded(hello));
        CHECK(cache.loaded(missing));
        CHECK_FALSE(cache.loaded(assets::AssetId{ 0x4444 }));
    }

    TEST_CASE("A reload skips IDs that were not loaded and loaders that do not reload")
    {
        AssetCache cache;
        int loads = 0;
        REQUIRE(cache.registerLoader(dialogueLoader(loads)));

        CHECK(cache.reload(hello).empty());
        CHECK(loads == 0);

        AssetCache kept;
        int keptLoads = 0;
        auto loader = dialogueLoader(keptLoads);
        loader.reloads = false;
        REQUIRE(kept.registerLoader(std::move(loader)));

        const auto loaded = kept.load<Dialogue>(hello);
        const auto* object = &*loaded;
        CHECK(kept.reload(hello).empty());
        CHECK_FALSE(kept.reload<Dialogue>(hello));
        CHECK_FALSE(kept.requestReload<Dialogue>(hello));
        CHECK(keptLoads == 1);
        CHECK(&*loaded == object);
        CHECK(kept.takeReloaded().empty());
    }

    TEST_CASE("A collect erases the slots nothing holds and keeps the held ones")
    {
        AssetCache cache;
        int loads = 0;
        REQUIRE(cache.registerLoader(dialogueLoader(loads)));
        constexpr assets::AssetId other{ 0x3333 };
        const auto held = cache.load<Dialogue>(hello);
        (void)cache.fill(other, std::make_shared<Dialogue>(Dialogue{ .text = "Unused" }));
        REQUIRE(cache.slotCount() == 2);

        CHECK(cache.collect() == 1);
        CHECK(cache.slotCount() == 1);
        CHECK(cache.find<Dialogue>(hello));
        CHECK_FALSE(cache.find<Dialogue>(other));
        CHECK(held->text == "Hello");
        CHECK(cache.collect() == 0);
    }

    TEST_CASE("A collected ID loads again under the same ID, into a new slot")
    {
        AssetCache cache;
        int loads = 0;
        REQUIRE(cache.registerLoader(dialogueLoader(loads)));
        std::weak_ptr<void> before = cache.load<Dialogue>(hello).slot();
        REQUIRE(cache.collect() == 1);
        CHECK(before.expired());
        CHECK_FALSE(cache.loaded(hello));

        const auto again = cache.load<Dialogue>(hello);
        CHECK(again.state() == assets::AssetState::Ready);
        CHECK(again.id() == hello);
        CHECK(again->text == "Hello");
        CHECK(loads == 2);
    }

    TEST_CASE("A ready slot whose asset something else holds survives a collect")
    {
        AssetCache cache;
        int loads = 0;
        REQUIRE(cache.registerLoader(dialogueLoader(loads)));
        const auto value = cache.load<Dialogue>(hello).shared();

        CHECK(cache.collect() == 0);
        const auto found = cache.find<Dialogue>(hello);
        REQUIRE(found);
        CHECK(found->get() == value.get());
    }

    TEST_CASE("A failed slot goes once nothing holds it, though its fallback is shared")
    {
        AssetCache cache;
        const auto fallback = std::make_shared<Dialogue>(Dialogue{ .text = "..." });
        AssetLoader<Dialogue> loader;
        loader.load = [](assets::AssetId) -> Loaded<Dialogue> { return makeError(AssetLibraryErrorCode::NotFound, "no such line"); };
        loader.fallback = [fallback](assets::AssetId) { return fallback; };
        loader.logFailures = false;
        REQUIRE(cache.registerLoader(std::move(loader)));
        REQUIRE(cache.load<Dialogue>(missing).state() == assets::AssetState::Failed);

        CHECK(cache.collect() == 1);
        CHECK_FALSE(cache.loaded(missing));
    }

    TEST_CASE("A held owner keeps the slot of its part, and both go in one collect once it is let go")
    {
        AssetCache cache;
        constexpr assets::AssetId part{ 0x3333 };
        auto owner = cache.fill(hello, std::make_shared<Owner>(Owner{ .part = cache.fill(part, std::make_shared<assets::AudioClip>()) }));
        REQUIRE(cache.slotCount() == 2);

        CHECK(cache.collect() == 0);
        CHECK(cache.slotCount() == 2);

        owner = {};
        CHECK(cache.collect() == 2);
        CHECK(cache.slotCount() == 0);
    }
}

TEST_SUITE("AssetCache::reserve")
{
    TEST_CASE("A reserved slot is pending, found and loaded as it is, and a fill readies every reference to it")
    {
        AssetCache cache;
        int loads = 0;
        REQUIRE(cache.registerLoader(dialogueLoader(loads)));

        const auto reserved = cache.reserve<Dialogue>(hello);
        CHECK(reserved.state() == assets::AssetState::Pending);
        CHECK_FALSE(reserved);
        CHECK(cache.reserve<Dialogue>(hello).slot() == reserved.slot());
        CHECK(cache.load<Dialogue>(hello).slot() == reserved.slot());
        CHECK(loads == 0);
        CHECK_FALSE(cache.loaded(hello));
        CHECK(cache.takeReadied().empty());
        CHECK(cache.pendingCount() == 1);

        (void)cache.fill(hello, std::make_shared<Dialogue>(Dialogue{ .text = "Later" }));
        CHECK(cache.pendingCount() == 0);
        CHECK(reserved.state() == assets::AssetState::Ready);
        CHECK(reserved->text == "Later");
        const auto readied = cache.takeReadied();
        REQUIRE(readied.size() == 1);
        CHECK(readied[0].id == hello);
        CHECK(readied[0].assetType == Dialogue::assetType);
        CHECK(cache.takeReadied().empty());
    }

    TEST_CASE("A fill of a slot that was not pending, or that the fill creates, is not readied")
    {
        AssetCache cache;
        int loads = 0;
        REQUIRE(cache.registerLoader(dialogueLoader(loads)));

        (void)cache.fill(missing, std::make_shared<Dialogue>());
        (void)cache.load<Dialogue>(hello);
        (void)cache.fill(hello, std::make_shared<Dialogue>(Dialogue{ .text = "Again" }));
        CHECK(cache.takeReadied().empty());
    }

    TEST_CASE("A failed load of a reserved slot is readied, and each type of an ID is readied apart")
    {
        AssetCache cache;
        constexpr assets::AssetId part{ 0x3333 };
        // Fails its own ID after giving the reserved slot of a part its clip, as a model's load fills its meshes
        AssetLoader<Dialogue> loader;
        loader.load = [&cache, part](assets::AssetId) -> Loaded<Dialogue> {
            (void)cache.fill(part, std::make_shared<assets::AudioClip>());
            return makeError(AssetLibraryErrorCode::NotFound, "no such line");
        };
        REQUIRE(cache.registerLoader(std::move(loader)));
        (void)cache.reserve<assets::AudioClip>(part);
        (void)cache.reserve<Dialogue>(part);
        const LogCapture log;

        CHECK(cache.load<Dialogue>(hello).state() == assets::AssetState::Failed);
        const auto readied = cache.takeReadied();
        REQUIRE(readied.size() == 1);
        CHECK(readied[0].id == part);
        CHECK(readied[0].assetType == assets::AudioClip::assetType);
        CHECK(cache.find<Dialogue>(part)->state() == assets::AssetState::Pending);
    }

    TEST_CASE("A slot that a load reserves and fills for its own ID is not readied")
    {
        AssetCache cache;
        AssetLoader<Dialogue> loader;
        loader.load = [&cache](assets::AssetId id) -> Loaded<Dialogue> {
            (void)cache.reserve<Dialogue>(id);
            return std::make_shared<Dialogue>(Dialogue{ .text = "Hello" });
        };
        REQUIRE(cache.registerLoader(std::move(loader)));

        CHECK(cache.load<Dialogue>(hello)->text == "Hello");
        CHECK(cache.takeReadied().empty());
    }
}

namespace
{
// A part another asset's upload fills (a model's mesh): it does not load by itself.
struct Page
{
    static constexpr std::string_view assetType{ "Page" };

    std::string text;
};

// An asset whose request reserves its pages and whose upload waits for a dialogue line (a model and its textures).
struct Book
{
    static constexpr std::string_view assetType{ "Book" };

    std::string line; // The line's text when the upload ran
};

constexpr assets::AssetId book{ 0x3333 };
constexpr assets::AssetId firstPage{ 0x3334 };
constexpr assets::AssetId lostPage{ 0x3335 }; // Reserved, but the upload does not make it

// An asset whose job fails while one of its pages is held (a model that does not import, and a mesh of it).
struct Binder
{
    static constexpr std::string_view assetType{ "Binder" };
};

constexpr assets::AssetId binder{ 0x3b00 };
constexpr assets::AssetId sheet{ 0x3b01 };

// Registers loaders that load in the background: the line 'hello', and books whose upload waits for it.
auto registerBackgroundLoaders(AssetCache& cache) -> void
{
    REQUIRE(cache.registerLoader<Dialogue>({
        .load = [](assets::AssetId) -> Loaded<Dialogue> { return makeError(AssetLibraryErrorCode::Unsupported, "requested only"); },
        .prepare = [](assets::AssetId) -> std::expected<AssetJob<Dialogue>, AssetLibraryError> {
            return AssetJob<Dialogue>{ .run = []() -> std::expected<AssetUpload<Dialogue>, AssetLibraryError> {
                return AssetUpload<Dialogue>{ .upload = []() -> Loaded<Dialogue> { return std::make_shared<Dialogue>(Dialogue{ .text = "Hello" }); } };
            } };
        },
    }));
    REQUIRE(cache.registerLoader<Page>({
        .load = [](assets::AssetId) -> Loaded<Page> { return makeError(AssetLibraryErrorCode::Unsupported, "a page loads with its book"); },
        .fallback = [](assets::AssetId) { return std::make_shared<Page>(Page{ .text = "blank" }); },
    }));
    REQUIRE(cache.registerLoader<Book>({
        .load = [](assets::AssetId) -> Loaded<Book> { return makeError(AssetLibraryErrorCode::Unsupported, "requested only"); },
        .prepare = [&cache](assets::AssetId) -> std::expected<AssetJob<Book>, AssetLibraryError> {
            (void)cache.reserve<Page>(firstPage);
            (void)cache.reserve<Page>(lostPage);
            return AssetJob<Book>{
                .run = [&cache]() -> std::expected<AssetUpload<Book>, AssetLibraryError> {
                    return AssetUpload<Book>{
                        .request = [&cache] {
                            (void)cache.request<Dialogue>(hello);
                            return std::vector{ TypedAssetId::of<Dialogue>(hello) }; },
                        .upload = [&cache]() -> Loaded<Book> {
                            const auto line = cache.find<Dialogue>(hello);
                            cache.fill<Page>(firstPage, std::make_shared<Page>(Page{ .text = "Once" }));
                            return std::make_shared<Book>(Book{ .line = line && *line ? (*line)->text : "pending" });
                        },
                    };
                },
                .fills = { TypedAssetId::of<Page>(firstPage), TypedAssetId::of<Page>(lostPage) },
            };
        },
    }));
}

// An asset whose upload goes in parts (a model's meshes, textures and materials): it records how many parts its stage
// step uploaded and how many its upload did.
struct Scroll
{
    static constexpr std::string_view assetType{ "Scroll" };

    int staged{ 0 };
    int uploaded{ 0 };
};

constexpr assets::AssetId scroll{ 0x4444 };
constexpr int scrollParts{ 3 };

auto registerScrollLoader(AssetCache& cache) -> void
{
    REQUIRE(cache.registerLoader<Scroll>({
        .load = [](assets::AssetId) -> Loaded<Scroll> { return makeError(AssetLibraryErrorCode::Unsupported, "requested only"); },
        .prepare = [](assets::AssetId) -> std::expected<AssetJob<Scroll>, AssetLibraryError> {
            return AssetJob<Scroll>{ .run = []() -> std::expected<AssetUpload<Scroll>, AssetLibraryError> {
                auto staged = std::make_shared<int>(0);
                return AssetUpload<Scroll>{
                    .stage = [staged] { return ++*staged == scrollParts; },
                    .upload = [staged]() -> Loaded<Scroll> {
                        return std::make_shared<Scroll>(Scroll{ .staged = *staged, .uploaded = scrollParts - *staged });
                    },
                };
            } };
        },
    }));
}

// A budget of one upload or one part per update: update(budget()) asks it, and 'asked' counts how often.
struct OnePartBudget
{
    int asked{ 0 };
    bool given{ false };

    auto budget() -> std::function<bool()>
    {
        asked = 0;
        given = false;
        return [this] {
            ++asked;
            return !std::exchange(given, true);
        };
    }
};

// An asset whose stage step starts work its upload waits for, outside the CPU (an environment's bake on the GPU): its
// upload is ready before the work starts and once the kiln has fired.
struct Pot
{
    static constexpr std::string_view assetType{ "Pot" };

    bool waited{ false }; // Its upload ran before the kiln fired, so it would have waited for it
};

constexpr assets::AssetId pot{ 0x7777 };

// The work of the pots' uploads.
struct Kiln
{
    bool fired{ false }; // The work is done
    int started{ 0 };    // How many pots started it, in their stage step or in their upload
    int stages{ 0 };     // How often a stage step ran
    int uploads{ 0 };
};

// Registers the pots' loader, whose requests have no job (AssetJob::upload).
auto registerPotLoader(AssetCache& cache, Kiln& kiln) -> void
{
    REQUIRE(cache.registerLoader<Pot>({
        .load = [](assets::AssetId) -> Loaded<Pot> { return makeError(AssetLibraryErrorCode::Unsupported, "requested only"); },
        .prepare = [&kiln](assets::AssetId) -> std::expected<AssetJob<Pot>, AssetLibraryError> {
            auto started = std::make_shared<bool>(false);
            const auto start = [&kiln, started] {
                if (!std::exchange(*started, true))
                    ++kiln.started;
            };
            return AssetJob<Pot>{ .upload = AssetUpload<Pot>{
                                      .stage = [&kiln, start] {
                                          ++kiln.stages;
                                          start();
                                          return true; },
                                      .ready = [&kiln, started] { return !*started || kiln.fired; },
                                      .upload = [&kiln, start]() -> Loaded<Pot> {
                                          start();
                                          ++kiln.uploads;
                                          return std::make_shared<Pot>(Pot{ .waited = !kiln.fired });
                                      },
                                  } };
        },
    }));
}

// A budget that never runs out
auto unlimited() -> std::function<bool()>
{
    return [] { return true; };
}

// Loads that set the order of waitForAll's steps: a loose knot, whose job waits for a go, and two tied knots whose
// uploads wait for each other's pages, so that an update publishes neither.
struct Knot
{
    static constexpr std::string_view assetType{ "Knot" };
};

constexpr assets::AssetId looseKnot{ 0x6666 };
constexpr assets::AssetId leftKnot{ 0x6667 };
constexpr assets::AssetId rightKnot{ 0x6668 };
constexpr assets::AssetId leftPage{ 0x6669 };
constexpr assets::AssetId rightPage{ 0x666a };

// Longer than a job's end takes to reach its handle's done(), with room to spare. Too short only makes the test miss
// the moment it sets up and pass without looking at it, never fail.
constexpr auto jobSettles = std::chrono::milliseconds{ 20 };

struct KnotTiming
{
    std::binary_semaphore go{ 0 };       // Lets the loose knot's job finish
    std::atomic<bool> looseRan{ false }; // The loose knot's job is returning
    std::atomic<int> tiedRan{ 0 };       // The tied knots' jobs that are returning
    int uploads{ 0 };
};

// Registers the knots' loaders: the right knot's request step, the last one an update runs, lets the loose knot's
// job finish and waits until it did.
auto registerKnotLoaders(AssetCache& cache, KnotTiming& timing) -> void
{
    REQUIRE(cache.registerLoader<Page>({
        .load = [](assets::AssetId) -> Loaded<Page> { return makeError(AssetLibraryErrorCode::Unsupported, "a page loads with its knot"); },
        .fallback = [](assets::AssetId) { return std::make_shared<Page>(Page{ .text = "blank" }); },
    }));
    REQUIRE(cache.registerLoader<Knot>({
        .load = [](assets::AssetId) -> Loaded<Knot> { return makeError(AssetLibraryErrorCode::Unsupported, "requested only"); },
        .prepare = [&cache, &timing](assets::AssetId id) -> std::expected<AssetJob<Knot>, AssetLibraryError> {
            const auto upload = [&timing]() -> Loaded<Knot> {
                ++timing.uploads;
                return std::make_shared<Knot>();
            };
            if (id == looseKnot)
            {
                return AssetJob<Knot>{ .run = [&timing, upload]() -> std::expected<AssetUpload<Knot>, AssetLibraryError> {
                    // A bounded wait: a test that never gives the go is slow, not stuck
                    (void)timing.go.try_acquire_for(std::chrono::seconds{ 5 });
                    timing.looseRan = true;
                    return AssetUpload<Knot>{ .upload = upload };
                } };
            }
            const bool right = id == rightKnot;
            const auto own = right ? rightPage : leftPage;
            const auto other = right ? leftPage : rightPage;
            (void)cache.reserve<Page>(own);
            return AssetJob<Knot>{
                .run = [&cache, &timing, right, own, other, upload]() -> std::expected<AssetUpload<Knot>, AssetLibraryError> {
                    ++timing.tiedRan;
                    return AssetUpload<Knot>{
                        .request = [&timing, right, other] {
                            if (right)
                            {
                                timing.go.release();
                                while (!timing.looseRan)
                                    std::this_thread::yield();
                                std::this_thread::sleep_for(jobSettles);
                            }
                            return std::vector{ TypedAssetId::of<Page>(other) }; },
                        .upload = [&cache, own, upload]() -> Loaded<Knot> {
                            (void)cache.fill<Page>(own, std::make_shared<Page>(Page{ .text = "tied" }));
                            return upload();
                        },
                    };
                },
                .fills = { TypedAssetId::of<Page>(own) },
            };
        },
    }));
}
}

TEST_SUITE("AssetCache::request")
{
    TEST_CASE("An upload waits for what it requests, fills its parts and fails the parts it leaves pending")
    {
        LogCapture log;
        core::JobSystem jobs{ { .threads = 2 } };
        AssetCache cache{ &jobs };
        registerBackgroundLoaders(cache);

        const auto requested = cache.request<Book>(book);
        CHECK(requested.state() == assets::AssetState::Pending);
        // Reserved by the book's request: a request returns them as they are
        const auto first = cache.request<Page>(firstPage);
        const auto lost = cache.request<Page>(lostPage);
        CHECK(first.state() == assets::AssetState::Pending);
        CHECK(lost.state() == assets::AssetState::Pending);
        CHECK(cache.jobsInFlight() == 1);
        CHECK(cache.pendingCount() == 3);
        CHECK(cache.loaded(firstPage)); // A reload of a part the book's load fills waits for it

        cache.waitForAll();
        CHECK(cache.jobsInFlight() == 0);
        CHECK(cache.pendingCount() == 0); // The line, published before the book; the lost page failed
        REQUIRE(requested.state() == assets::AssetState::Ready);
        CHECK(requested->line == "Hello"); // The line published before the book's upload ran
        REQUIRE(first.state() == assets::AssetState::Ready);
        CHECK(first->text == "Once");
        REQUIRE(lost.state() == assets::AssetState::Failed);
        CHECK(lost->text == "blank");
        CHECK(std::ranges::any_of(log.messages, [](const std::string& message) { return message.contains("does not have it"); }));
    }

    TEST_CASE("A held part of an asset whose job fails gets that error under its own context, and only the asset is logged")
    {
        const assets::Error cause{ .code = assets::ErrorCode::FileNotFound, .message = "binder.bin" };
        LogCapture log;
        core::JobSystem jobs{ { .threads = 2 } };
        AssetCache cache{ &jobs };
        REQUIRE(cache.registerLoader<Page>({
            .load = [](assets::AssetId) -> Loaded<Page> { return makeError(AssetLibraryErrorCode::Unsupported, "a page loads with its binder"); },
            .fallback = [](assets::AssetId) { return std::make_shared<Page>(Page{ .text = "blank" }); },
        }));
        REQUIRE(cache.registerLoader<Binder>({
            .prepare = [&cache, cause](assets::AssetId) -> std::expected<AssetJob<Binder>, AssetLibraryError> {
                (void)cache.reserve<Page>(sheet);
                return AssetJob<Binder>{
                    .run = [cause]() -> std::expected<AssetUpload<Binder>, AssetLibraryError> {
                        return makeError(AssetLibraryErrorCode::ReadFailed, cause, "cannot load 'binder.bin'");
                    },
                    .fills = { TypedAssetId::of<Page>(sheet) },
                };
            },
        }));

        const auto owner = cache.request<Binder>(binder);
        const auto part = cache.request<Page>(sheet);
        cache.waitForAll();

        REQUIRE(owner.state() == assets::AssetState::Failed);
        CHECK(owner.slot()->message == std::format("ReadFailed: cannot load 'binder.bin' (caused by {})", assets::describe(cause)));
        REQUIRE(part.state() == assets::AssetState::Failed);
        CHECK(part->text == "blank");
        // The binder's code and cause, with the page's context before the binder's message
        CHECK(part.slot()->message == std::format("ReadFailed: the asset {} it is a part of failed to load: cannot load 'binder.bin' (caused by {})", binder, assets::describe(cause)));
        REQUIRE(log.messages.size() == 1);
        CHECK(log.messages[0].contains("Binder"));
        CHECK(log.messages[0].contains(owner.slot()->message));
    }

    TEST_CASE("A part that is held keeps its owner's load, and a dropped load erases its pending parts too")
    {
        core::JobSystem jobs{ { .threads = 2 } };
        AssetCache cache{ &jobs };
        registerBackgroundLoaders(cache);

        // Only a part is held: the book still publishes
        (void)cache.request<Book>(book);
        const auto first = cache.find<Page>(firstPage);
        REQUIRE(first);
        cache.waitForAll();
        CHECK(first->state() == assets::AssetState::Ready);
        CHECK(cache.find<Book>(book));
    }

    TEST_CASE("A load nobody holds is dropped with its pending parts")
    {
        core::JobSystem jobs{ { .threads = 2 } };
        AssetCache cache{ &jobs };
        registerBackgroundLoaders(cache);

        (void)cache.request<Book>(book);
        CHECK(cache.slotCount() == 3);
        cache.waitForAll();
        CHECK(cache.jobsInFlight() == 0);
        CHECK(cache.slotCount() == 0);
        CHECK(cache.takeReadied().empty());
    }

    TEST_CASE("waitForAll drops a load nobody holds whose job finishes while an update runs")
    {
        core::JobSystem jobs{ { .threads = 2 } };
        KnotTiming timing;
        AssetCache cache{ &jobs };
        registerKnotLoaders(cache, timing);

        (void)cache.request<Knot>(looseKnot); // Let go at once; its job waits for the go
        const auto left = cache.request<Knot>(leftKnot);
        const auto right = cache.request<Knot>(rightKnot);
        // The tied knots' jobs are done: waitForAll's first update runs their request steps
        for (int wait = 0; wait < 10'000 && timing.tiedRan < 2; ++wait)
            std::this_thread::sleep_for(std::chrono::milliseconds{ 1 });
        REQUIRE(timing.tiedRan == 2);
        std::this_thread::sleep_for(jobSettles);

        // The update skips the loose knot's running job, then its last request step lets that job finish: every job is
        // done, yet the loose knot was never asked whether anyone wants it
        cache.waitForAll();
        CHECK(cache.jobsInFlight() == 0);
        CHECK_FALSE(cache.find<Knot>(looseKnot));
        CHECK(timing.uploads == 2);
        CHECK(left.state() == assets::AssetState::Ready);
        CHECK(right.state() == assets::AssetState::Ready);
    }

    TEST_CASE("An update with a budget uploads an asset part by part and publishes it with its last part")
    {
        core::JobSystem jobs{ { .threads = 2 } };
        AssetCache cache{ &jobs };
        registerScrollLoader(cache);
        const auto requested = cache.request<Scroll>(scroll);

        // The state after each update that uploaded a part (its job finished), and whether it readied the scroll
        OnePartBudget onePart;
        std::vector<assets::AssetState> states;
        std::vector<bool> readied;
        for (int update = 0; update < 10'000 && states.size() < scrollParts; ++update)
        {
            (void)cache.update(onePart.budget());
            if (onePart.asked == 0)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds{ 1 });
                continue;
            }
            states.push_back(requested.state());
            readied.push_back(!cache.takeReadied().empty());
        }
        CHECK(states == std::vector{ assets::AssetState::Pending, assets::AssetState::Pending, assets::AssetState::Ready });
        CHECK(readied == std::vector{ false, false, true });
        REQUIRE(requested.state() == assets::AssetState::Ready);
        CHECK(requested->staged == scrollParts); // Every part in the stage step, none left for the upload
        CHECK(cache.jobsInFlight() == 0);
    }

    TEST_CASE("A budget that runs out stops the update, and the next request waits for the next one")
    {
        core::JobSystem jobs{ { .threads = 2 } };
        AssetCache cache{ &jobs };
        registerBackgroundLoaders(cache);
        constexpr assets::AssetId other{ 0x5555 };
        const auto first = cache.request<Dialogue>(hello);
        const auto second = cache.request<Dialogue>(other);

        OnePartBudget onePart;
        for (int update = 0; update < 10'000 && cache.jobsInFlight() != 0; ++update)
        {
            (void)cache.update(onePart.budget());
            CHECK(cache.takeReadied().size() <= 1); // One upload per update
            std::this_thread::sleep_for(std::chrono::milliseconds{ 1 });
        }
        CHECK(first.state() == assets::AssetState::Ready);
        CHECK(second.state() == assets::AssetState::Ready);
    }

    TEST_CASE("An update whose budget is spent still drops the loads nobody holds")
    {
        core::JobSystem jobs{ { .threads = 2 } };
        AssetCache cache{ &jobs };
        registerBackgroundLoaders(cache);
        constexpr assets::AssetId other{ 0x5555 };
        const auto held = cache.request<Dialogue>(hello);
        (void)cache.request<Dialogue>(other); // Requested after 'hello', and let go at once

        const auto spent = [] { return false; };
        for (int update = 0; update < 10'000 && cache.find<Dialogue>(other); ++update)
        {
            (void)cache.update(spent);
            std::this_thread::sleep_for(std::chrono::milliseconds{ 1 });
        }
        CHECK_FALSE(cache.find<Dialogue>(other)); // Dropped behind a job the budget held back
        CHECK(held.state() == assets::AssetState::Pending);
        CHECK(cache.jobsInFlight() == 1);
    }

    TEST_CASE("waitForAll and a load ignore the budget and upload the parts left at once")
    {
        core::JobSystem jobs{ { .threads = 2 } };
        AssetCache cache{ &jobs };
        registerScrollLoader(cache);

        SUBCASE("waitForAll")
        {
            const auto requested = cache.request<Scroll>(scroll);
            cache.waitForAll();
            REQUIRE(requested.state() == assets::AssetState::Ready);
            CHECK(requested->staged == 0);
            CHECK(requested->uploaded == scrollParts);
        }
        SUBCASE("A load of a partly uploaded asset")
        {
            const auto requested = cache.request<Scroll>(scroll);
            OnePartBudget onePart;
            for (int update = 0; update < 10'000 && onePart.asked == 0; ++update)
            {
                (void)cache.update(onePart.budget());
                if (onePart.asked == 0)
                    std::this_thread::sleep_for(std::chrono::milliseconds{ 1 });
            }
            CHECK(requested.state() == assets::AssetState::Pending);
            const auto loaded = cache.load<Scroll>(scroll);
            REQUIRE(loaded.state() == assets::AssetState::Ready);
            CHECK(loaded.get() == requested.get());
            CHECK(loaded->staged == 1);
            CHECK(loaded->uploaded == scrollParts - 1);
            CHECK(cache.jobsInFlight() == 0);
        }
    }

    TEST_CASE("An update skips a request whose upload is not ready, publishes the ones behind it, and publishes it once ready")
    {
        core::JobSystem jobs{ { .threads = 1 } };
        AssetCache cache{ &jobs };
        Kiln kiln;
        registerPotLoader(cache, kiln);
        registerBackgroundLoaders(cache);
        const auto requested = cache.request<Pot>(pot);
        const auto behind = cache.request<Dialogue>(hello);

        for (int update = 0; update < 10'000 && behind.state() == assets::AssetState::Pending; ++update)
        {
            (void)cache.update(unlimited());
            std::this_thread::sleep_for(std::chrono::milliseconds{ 1 });
        }
        CHECK(behind.state() == assets::AssetState::Ready);
        CHECK(requested.state() == assets::AssetState::Pending);
        CHECK(kiln.started == 1);
        CHECK(kiln.stages == 1); // Not asked again while it is not ready
        CHECK(kiln.uploads == 0);
        CHECK(cache.jobsInFlight() == 1); // Still in the queue, so it shows as loading

        // Staged already: it publishes without staging again, so a budget that is spent doesn't hold it back
        kiln.fired = true;
        CHECK(cache.update([] { return false; }) == 1);
        REQUIRE(requested.state() == assets::AssetState::Ready);
        CHECK_FALSE(requested->waited);
        CHECK(kiln.stages == 1);
        CHECK(kiln.started == 1);
        CHECK(kiln.uploads == 1);
        CHECK(cache.jobsInFlight() == 0);
    }

    TEST_CASE("A load, waitForAll and an update without a budget publish an upload that is not ready, which waits itself")
    {
        core::JobSystem jobs{ { .threads = 1 } };
        AssetCache cache{ &jobs };
        Kiln kiln;
        registerPotLoader(cache, kiln);
        const auto requested = cache.request<Pot>(pot);

        SUBCASE("waitForAll")
        {
            (void)cache.update(unlimited()); // Starts the work
            REQUIRE(kiln.started == 1);
            cache.waitForAll();
        }
        SUBCASE("A load")
        {
            (void)cache.update(unlimited());
            REQUIRE(kiln.started == 1);
            const auto loaded = cache.load<Pot>(pot);
            CHECK(loaded.get() == requested.get());
        }
        SUBCASE("An update without a budget, which skips the stage step: the upload starts the work")
        {
            CHECK(cache.update() == 1);
            CHECK(kiln.stages == 0);
        }
        REQUIRE(requested.state() == assets::AssetState::Ready);
        CHECK(requested->waited);
        CHECK(kiln.started == 1);
        CHECK(kiln.uploads == 1);
        CHECK(cache.jobsInFlight() == 0);
    }

    TEST_CASE("A request whose upload is not ready is dropped once nobody holds it")
    {
        core::JobSystem jobs{ { .threads = 1 } };
        AssetCache cache{ &jobs };
        Kiln kiln;
        registerPotLoader(cache, kiln);
        {
            const auto requested = cache.request<Pot>(pot);
            (void)cache.update(unlimited());
            REQUIRE(kiln.started == 1);
        }
        CHECK(cache.update(unlimited()) == 1);
        CHECK(cache.jobsInFlight() == 0);
        CHECK(kiln.uploads == 0);
        CHECK_FALSE(cache.find<Pot>(pot));
    }

    TEST_CASE("A request whose prepare step gives an upload starts no job, and an update publishes it")
    {
        core::JobSystem jobs{ { .threads = 1 } };
        AssetCache cache{ &jobs };
        int prepares = 0;
        REQUIRE(cache.registerLoader<Dialogue>({
            .load = [](assets::AssetId) -> Loaded<Dialogue> { return makeError(AssetLibraryErrorCode::Unsupported, "requested only"); },
            .prepare = [&prepares](assets::AssetId) -> std::expected<AssetJob<Dialogue>, AssetLibraryError> {
                ++prepares;
                return AssetJob<Dialogue>{ .upload = AssetUpload<Dialogue>{
                                               .upload = []() -> Loaded<Dialogue> { return std::make_shared<Dialogue>(Dialogue{ .text = "Hello" }); } } };
            },
        }));

        // The only worker is busy until the end of the case, and an update never runs a job: a job of the request
        // would leave it pending
        std::binary_semaphore release{ 0 };
        std::atomic<bool> busy{ false };
        const auto blocker = jobs.submit([&release, &busy] {
            busy = true;
            (void)release.try_acquire_for(std::chrono::seconds{ 5 }); // Bounded: a failed case is slow, not stuck
        });
        for (int wait = 0; wait < 10'000 && !busy; ++wait)
            std::this_thread::sleep_for(std::chrono::milliseconds{ 1 });
        REQUIRE(busy);

        const auto requested = cache.request<Dialogue>(hello);
        CHECK(prepares == 1);
        CHECK(requested.state() == assets::AssetState::Pending);
        CHECK(cache.jobsInFlight() == 1);
        CHECK(cache.update() == 1);
        REQUIRE(requested.state() == assets::AssetState::Ready);
        CHECK(requested->text == "Hello");
        CHECK(cache.jobsInFlight() == 0);
        CHECK(cache.takeReadied().size() == 1);

        release.release();
        jobs.wait(blocker);
    }

    TEST_CASE("Without a job system a request is a load")
    {
        AssetCache cache;
        int loads = 0;
        REQUIRE(cache.registerLoader(dialogueLoader(loads)));
        CHECK(cache.request<Dialogue>(hello).state() == assets::AssetState::Ready);
        CHECK(loads == 1);
        CHECK(cache.jobsInFlight() == 0);
    }
}

namespace
{
// A loader of lines with a prepare step only, as the engine's are: its job's upload makes the line 'source' held when the
// job ran, and its update hook gives a loaded line the new text in place. 'ran' records the threads its jobs ran on.
auto preparedDialogueLoader(const std::string& source, std::vector<std::thread::id>& ran) -> AssetLoader<Dialogue>
{
    return {
        .prepare = [&source, &ran](assets::AssetId id) -> std::expected<AssetJob<Dialogue>, AssetLibraryError> {
            if (id == missing)
                return makeError(AssetLibraryErrorCode::NotFound, "no such line");
            return AssetJob<Dialogue>{ .run = [&source, &ran]() -> std::expected<AssetUpload<Dialogue>, AssetLibraryError> {
                ran.push_back(std::this_thread::get_id());
                return AssetUpload<Dialogue>{ .upload = [text = source]() -> Loaded<Dialogue> { return std::make_shared<Dialogue>(Dialogue{ .text = text }); } };
            } };
        },
        .fallback = [](assets::AssetId) { return std::make_shared<Dialogue>(Dialogue{ .text = "..." }); },
        .update = [](Dialogue& loaded, std::shared_ptr<Dialogue> fresh) -> std::expected<void, AssetLibraryError> {
            loaded.text = fresh ? fresh->text : "own fallback";
            return {};
        },
    };
}
}

TEST_SUITE("AssetCache::load")
{
    TEST_CASE("A load runs its loader's job on the calling thread and publishes it at once")
    {
        core::JobSystem jobs{ { .threads = 2 } };
        AssetCache cache{ &jobs };
        const std::string source{ "Hello" };
        std::vector<std::thread::id> ran;
        REQUIRE(cache.registerLoader(preparedDialogueLoader(source, ran)));

        // Idle workers would take a submitted job at once: several loads, so one would land on a worker
        constexpr int lines = 16;
        for (std::uint64_t line = 1; line <= lines; ++line)
        {
            const auto loaded = cache.load<Dialogue>(assets::AssetId{ line });
            REQUIRE(loaded.state() == assets::AssetState::Ready);
            CHECK(loaded->text == "Hello");
        }
        CHECK(ran.size() == lines);
        CHECK(std::ranges::all_of(ran, [](std::thread::id thread) { return thread == std::this_thread::get_id(); }));
        CHECK(cache.jobsInFlight() == 0);
        CHECK(cache.takeReadied().empty());

        const auto failed = cache.load<Dialogue>(missing);
        CHECK(failed.state() == assets::AssetState::Failed);
        CHECK(failed->text == "...");
        CHECK(failed.slot()->message == "NotFound: no such line");
    }

    TEST_CASE("A load finishes what its upload waits for, fills its parts and erases the ones nobody holds that it leaves pending")
    {
        core::JobSystem jobs{ { .threads = 2 } };
        std::optional<AssetCache> cache;
        SUBCASE("With a job system")
        {
            cache.emplace(&jobs);
        }
        SUBCASE("Without one")
        {
            cache.emplace();
        }
        registerBackgroundLoaders(*cache);

        const auto loaded = cache->load<Book>(book);
        REQUIRE(loaded.state() == assets::AssetState::Ready);
        CHECK(loaded->line == "Hello"); // Its request step's line was finished before its upload
        const auto first = cache->find<Page>(firstPage);
        REQUIRE(first);
        REQUIRE(first->state() == assets::AssetState::Ready);
        CHECK((*first)->text == "Once");
        CHECK_FALSE(cache->find<Page>(lostPage)); // As if the load had never reserved it
        CHECK(cache->jobsInFlight() == 0);
        CHECK(cache->pendingCount() == 0);
        CHECK(cache->takeReadied().empty()); // Nothing it made was handed out pending
    }

    TEST_CASE("A held part that a load leaves pending fails and is readied")
    {
        core::JobSystem jobs{ { .threads = 2 } };
        AssetCache cache{ &jobs };
        registerBackgroundLoaders(cache);

        const auto lost = cache.reserve<Page>(lostPage);
        (void)cache.load<Book>(book);
        REQUIRE(lost.state() == assets::AssetState::Failed);
        CHECK(lost->text == "blank");
        const auto readied = cache.takeReadied();
        REQUIRE(readied.size() == 1);
        CHECK(readied.front().id == lostPage);
    }

    TEST_CASE("A reload goes through the prepare step on the calling thread, into the slot it had")
    {
        core::JobSystem jobs{ { .threads = 2 } };
        AssetCache cache{ &jobs };
        std::string source{ "Hello" };
        std::vector<std::thread::id> ran;
        REQUIRE(cache.registerLoader(preparedDialogueLoader(source, ran)));

        const auto ref = cache.load<Dialogue>(hello);
        const auto held = ref.shared();
        source = "Goodbye";
        CHECK(cache.reload(hello) == std::vector<std::string_view>{ "Dialogue" });
        CHECK(ref.get() == held.get()); // The update hook
        CHECK(held->text == "Goodbye");
        REQUIRE(ran.size() == 2);
        CHECK(ran.back() == std::this_thread::get_id());
        CHECK(cache.jobsInFlight() == 0);
    }

    TEST_CASE("A reload finishes what its upload waits for and keeps the parts it does not make out of the cache")
    {
        core::JobSystem jobs{ { .threads = 2 } };
        AssetCache cache{ &jobs };
        registerBackgroundLoaders(cache);

        const auto loaded = cache.load<Book>(book);
        (void)cache.collect(); // The line and the page go: nothing holds them
        REQUIRE_FALSE(cache.find<Dialogue>(hello));
        CHECK(cache.reload(book) == std::vector<std::string_view>{ "Book" });
        CHECK(loaded->line == "Hello");
        CHECK(cache.find<Page>(firstPage));
        CHECK_FALSE(cache.find<Page>(lostPage));
        CHECK(cache.pendingCount() == 0);
        CHECK(cache.takeReadied().empty());
    }

    TEST_CASE("A prepare step that gives no work loads through the load step, or fails without one")
    {
        core::JobSystem jobs{ { .threads = 1 } };
        AssetCache cache{ &jobs };
        AssetLoader<Dialogue> loader{
            .prepare = [](assets::AssetId) -> std::expected<AssetJob<Dialogue>, AssetLibraryError> { return AssetJob<Dialogue>{}; },
        };
        SUBCASE("With a load step")
        {
            loader.load = [](assets::AssetId) -> Loaded<Dialogue> { return std::make_shared<Dialogue>(Dialogue{ .text = "Hello" }); };
            REQUIRE(cache.registerLoader(std::move(loader)));
            const auto requested = cache.request<Dialogue>(hello);
            REQUIRE(requested.state() == assets::AssetState::Ready);
            CHECK(requested->text == "Hello");
            CHECK(cache.reload(hello).size() == 1);
        }
        SUBCASE("Without one")
        {
            LogCapture log;
            REQUIRE(cache.registerLoader(std::move(loader)));
            const auto loaded = cache.load<Dialogue>(hello);
            CHECK(loaded.state() == assets::AssetState::Failed);
            CHECK(loaded.slot()->message.contains("no load step"));
            CHECK(log.messages.size() == 1);
        }
        CHECK(cache.jobsInFlight() == 0);
    }
}

namespace
{
// An asset whose job holds its CPU data until it is let go (a decoded texture): it records how many jobs run at once
// and the order the jobs and the uploads ran in.
struct Line
{
    static constexpr std::string_view assetType{ "Line" };
};

constexpr std::uint64_t firstLine{ 0x7000 };
constexpr std::uint64_t firstFreeLine{ 0x7f00 }; // The jobs of this line and the ones after never wait for the go
constexpr assets::AssetId freeLine{ 0x7ffe };
constexpr assets::AssetId freeReload{ 0x7fff };

struct LineTiming
{
    std::atomic<bool> held{ true }; // The jobs wait until it is false
    std::atomic<int> running{ 0 };
    std::atomic<int> mostRunning{ 0 };
    // The free lines' jobs wait until this many of them ran at once (0: never), or one of them gave up waiting
    std::atomic<int> freeTogether{ 0 };
    std::atomic<int> freeRunning{ 0 };
    std::atomic<int> mostFreeRunning{ 0 };
    std::atomic<bool> gaveUp{ false };
    std::mutex mutex;
    std::vector<assets::AssetId> ran;      // The jobs, in the order they began; guarded by 'mutex'
    std::vector<assets::AssetId> uploaded; // The uploads, in the order they ran (main thread)

    auto started() -> std::size_t
    {
        const std::scoped_lock lock{ mutex };
        return ran.size();
    }
    auto hasRun(assets::AssetId id) -> bool
    {
        const std::scoped_lock lock{ mutex };
        return std::ranges::contains(ran, id);
    }
};

// Raises 'most' to 'now' if that is more.
auto raiseTo(std::atomic<int>& most, int now) -> void
{
    for (int seen = most; now > seen && !most.compare_exchange_weak(seen, now);)
    {
    }
}

auto registerLineLoader(AssetCache& cache, LineTiming& timing) -> void
{
    REQUIRE(cache.registerLoader<Line>({
        .load = [](assets::AssetId) -> Loaded<Line> { return makeError(AssetLibraryErrorCode::Unsupported, "requested only"); },
        .prepare = [&timing](assets::AssetId id) -> std::expected<AssetJob<Line>, AssetLibraryError> {
            return AssetJob<Line>{ .run = [&timing, id]() -> std::expected<AssetUpload<Line>, AssetLibraryError> {
                {
                    const std::scoped_lock lock{ timing.mutex };
                    timing.ran.push_back(id);
                }
                raiseTo(timing.mostRunning, ++timing.running);
                const bool free = id.value >= firstFreeLine;
                if (free)
                    raiseTo(timing.mostFreeRunning, ++timing.freeRunning);
                const auto waits = [&timing, free] {
                    if (!free)
                        return timing.held.load();
                    return timing.mostFreeRunning < timing.freeTogether && !timing.gaveUp;
                };
                // A bounded wait: a test that never lets go is slow, not stuck
                const auto until = std::chrono::steady_clock::now() + std::chrono::seconds{ 5 };
                while (waits() && std::chrono::steady_clock::now() < until)
                    std::this_thread::sleep_for(std::chrono::milliseconds{ 1 });
                if (free)
                {
                    if (waits())
                        timing.gaveUp = true; // The rest do not wait: a test that fails is slow once, not for each
                    --timing.freeRunning;
                }
                --timing.running;
                return AssetUpload<Line>{ .upload = [&timing, id]() -> Loaded<Line> {
                    timing.uploaded.push_back(id);
                    return std::make_shared<Line>();
                } };
            } };
        },
    }));
}

// The IDs of 'count' lines, in the order they are requested.
auto lineIds(std::uint64_t count) -> std::vector<assets::AssetId>
{
    std::vector<assets::AssetId> ids;
    for (std::uint64_t line = 0; line < count; ++line)
        ids.push_back(assets::AssetId{ firstLine + line });
    return ids;
}

// Longer than the jobs a test runs take, with room to spare: a test that runs out of it fails its checks instead of
// timing out.
constexpr auto linesSettle = std::chrono::seconds{ 2 };

// Waits until 'started' jobs began, then a while longer, so that a job that should not start would have.
auto settleStarted(LineTiming& timing, std::size_t started) -> void
{
    const auto until = std::chrono::steady_clock::now() + linesSettle;
    while (timing.started() < started && std::chrono::steady_clock::now() < until)
        std::this_thread::sleep_for(std::chrono::milliseconds{ 1 });
    std::this_thread::sleep_for(jobSettles);
}

// Updates, as frames do, until no request is in flight: never a finish out of order, as waitForAll's.
auto updateUntilPublished(AssetCache& cache) -> void
{
    const auto until = std::chrono::steady_clock::now() + linesSettle;
    while (cache.jobsInFlight() != 0 && std::chrono::steady_clock::now() < until)
    {
        (void)cache.update();
        std::this_thread::sleep_for(std::chrono::milliseconds{ 1 });
    }
}

// An asset whose upload waits for the free lines its request step requests (a model and its textures).
struct Chapter
{
    static constexpr std::string_view assetType{ "Chapter" };
};

constexpr assets::AssetId chapter{ 0x7e00 };
constexpr std::uint64_t chapterLines{ 6 };

auto registerChapterLoader(AssetCache& cache) -> void
{
    REQUIRE(cache.registerLoader<Chapter>({
        .load = [](assets::AssetId) -> Loaded<Chapter> { return makeError(AssetLibraryErrorCode::Unsupported, "requested only"); },
        .prepare = [&cache](assets::AssetId) -> std::expected<AssetJob<Chapter>, AssetLibraryError> {
            return AssetJob<Chapter>{ .run = [&cache]() -> std::expected<AssetUpload<Chapter>, AssetLibraryError> {
                return AssetUpload<Chapter>{
                    .request = [&cache] {
                        std::vector<TypedAssetId> lines;
                        for (std::uint64_t line = 0; line < chapterLines; ++line)
                        {
                            (void)cache.request<Line>(assets::AssetId{ firstFreeLine + line });
                            lines.push_back(TypedAssetId::of<Line>(assets::AssetId{ firstFreeLine + line }));
                        }
                        return lines; },
                    .upload = []() -> Loaded<Chapter> { return std::make_shared<Chapter>(); },
                };
            } };
        },
    }));
}
}

TEST_SUITE("AssetCache loads in flight")
{
    TEST_CASE("No more requests than the limit run their jobs at once, and the rest wait queued")
    {
        core::JobSystem jobs{ { .threads = 4 } };
        LineTiming timing;
        AssetCache cache{ &jobs, 2 };
        CHECK(cache.loadsInFlight() == 2);
        registerLineLoader(cache, timing);

        const auto ids = lineIds(6);
        std::vector<assets::AssetRef<Line>> lines;
        for (const auto id : ids)
            lines.push_back(cache.request<Line>(id));
        settleStarted(timing, 2);
        CHECK(timing.started() == 2); // Four idle workers: only the limit keeps the others from starting
        CHECK(cache.jobsInFlight() == 6);
        CHECK(cache.pendingCount() == 6);

        timing.held = false;
        cache.waitForAll(); // Ends: the queued requests count as in flight until they publish
        CHECK(timing.mostRunning <= 2);
        CHECK(timing.started() == 6);
        CHECK(cache.jobsInFlight() == 0);
        CHECK(std::ranges::all_of(lines, [](const auto& line) { return line.state() == assets::AssetState::Ready; }));
    }

    TEST_CASE("Queued requests run and publish in the order they were requested")
    {
        core::JobSystem jobs{ { .threads = 2 } };
        LineTiming timing;
        timing.held = false;
        AssetCache cache{ &jobs, 1 };
        registerLineLoader(cache, timing);

        const auto ids = lineIds(5);
        std::vector<assets::AssetRef<Line>> lines;
        for (const auto id : ids)
            lines.push_back(cache.request<Line>(id));
        // Each update starts the next once the one before published
        updateUntilPublished(cache);
        CHECK(cache.jobsInFlight() == 0);
        CHECK(timing.mostRunning == 1);
        CHECK(timing.ran == ids);
        CHECK(timing.uploaded == ids);
    }

    TEST_CASE("A queued request nothing holds any more is dropped without running its job")
    {
        core::JobSystem jobs{ { .threads = 2 } };
        LineTiming timing;
        AssetCache cache{ &jobs, 1 };
        registerLineLoader(cache, timing);

        const auto ids = lineIds(2);
        const auto kept = cache.request<Line>(ids[0]);
        (void)cache.request<Line>(ids[1]); // Let go at once, while the first one's job holds the only room
        settleStarted(timing, 1);
        CHECK(cache.jobsInFlight() == 2);

        timing.held = false;
        cache.waitForAll();
        CHECK(kept.state() == assets::AssetState::Ready);
        CHECK_FALSE(timing.hasRun(ids[1]));
        CHECK_FALSE(cache.find<Line>(ids[1]));
        CHECK(cache.jobsInFlight() == 0);
    }

    TEST_CASE("A load or a reload of a queued request runs its job at once and returns it ready")
    {
        core::JobSystem jobs{ { .threads = 2 } };
        LineTiming timing;
        AssetCache cache{ &jobs, 1 };
        registerLineLoader(cache, timing);

        const auto ids = lineIds(1);
        const auto first = cache.request<Line>(ids[0]); // Its job holds the only room until the end
        const auto queued = cache.request<Line>(freeLine);
        const auto reloaded = cache.request<Line>(freeReload);
        settleStarted(timing, 1);
        CHECK_FALSE(timing.hasRun(freeLine));

        const auto loaded = cache.load<Line>(freeLine);
        CHECK(loaded.slot() == queued.slot());
        CHECK(loaded.state() == assets::AssetState::Ready);
        CHECK(timing.running == 1); // It did not wait for the job that holds the room
        CHECK(first.state() == assets::AssetState::Pending);

        // A reload finishes the queued request first, then loads it anew, neither waiting for room
        CHECK(cache.reload<Line>(reloaded.id()));
        CHECK(reloaded.state() == assets::AssetState::Ready);
        CHECK(timing.running == 1);
        CHECK(first.state() == assets::AssetState::Pending);

        timing.held = false;

        cache.waitForAll();
        CHECK(first.state() == assets::AssetState::Ready);
        CHECK(cache.jobsInFlight() == 0);
    }

    TEST_CASE("A load starts the queued requests it waits for on the workers, past the limit")
    {
        core::JobSystem jobs{ { .threads = 3 } };
        LineTiming timing;
        AssetCache cache{ &jobs, 1 };
        registerLineLoader(cache, timing);
        registerChapterLoader(cache);

        const auto first = cache.request<Line>(lineIds(1)[0]); // Its job holds the only room until the end
        settleStarted(timing, 1);

        // The chapter's lines queue behind the room: the load submits them all, so the two idle workers run them at
        // once. Run one after another on this thread, two never run at once. Each waits (bounded) until two ran at once,
        // so a worker that is scheduled late, or this thread running one no worker took yet, changes nothing.
        timing.freeTogether = 2;
        const auto loaded = cache.load<Chapter>(chapter);
        CHECK(loaded.state() == assets::AssetState::Ready);
        CHECK(timing.started() == chapterLines + 1);
        CHECK(timing.mostFreeRunning.load() >= 2);
        CHECK_FALSE(timing.gaveUp.load());
        CHECK(first.state() == assets::AssetState::Pending);

        timing.held = false;
        cache.waitForAll();
        CHECK(cache.jobsInFlight() == 0);
    }

    TEST_CASE("A request that waits for what its request step requests leaves room for it")
    {
        core::JobSystem jobs{ { .threads = 2 } };
        AssetCache cache{ &jobs, 1 };
        registerBackgroundLoaders(cache);

        // The book's upload waits for the line its request step requests, which the book's room would otherwise hold
        // back: updates alone, which never finish a load out of order, publish both
        const auto requested = cache.request<Book>(book);
        updateUntilPublished(cache);
        CHECK(cache.jobsInFlight() == 0);
        REQUIRE(requested.state() == assets::AssetState::Ready);
        CHECK(requested->line == "Hello");
    }
}

namespace
{
constexpr assets::AssetId otherLine{ 0x5555 };
constexpr assets::AssetId thirdLine{ 0x5556 };

// What the reloaded lines' loader read and published. Its prepare step reads 'text' on the main thread, as a loader
// reads the database; the job of 'slowText' waits while 'held', for a few seconds at most.
struct ReloadedLines
{
    std::string text{ "Hello" };
    std::string slowText;
    std::atomic<bool> held{ false };
    std::atomic<int> started{ 0 };    // Jobs that began
    std::vector<std::string> uploads; // The texts uploaded, in order (main thread)
};

// Lines whose reload keeps the loaded object (an update hook, as a texture's). A text "unreadable" fails the prepare
// step, "broken" the upload, and "direct" gives no work, so the load step reads it.
auto reloadedLineLoader(ReloadedLines& lines) -> AssetLoader<Dialogue>
{
    return {
        .load = [&lines](assets::AssetId) -> Loaded<Dialogue> { return std::make_shared<Dialogue>(Dialogue{ .text = lines.text }); },
        .prepare = [&lines](assets::AssetId) -> std::expected<AssetJob<Dialogue>, AssetLibraryError> {
            if (lines.text == "unreadable")
                return makeError(AssetLibraryErrorCode::ReadFailed, "the file cannot be read");
            if (lines.text == "direct")
                return AssetJob<Dialogue>{};
            return AssetJob<Dialogue>{ .run = [&lines, text = lines.text, slow = lines.text == lines.slowText]() -> std::expected<AssetUpload<Dialogue>, AssetLibraryError> {
                ++lines.started;
                const auto until = std::chrono::steady_clock::now() + std::chrono::seconds{ 5 };
                while (slow && lines.held && std::chrono::steady_clock::now() < until)
                    std::this_thread::sleep_for(std::chrono::milliseconds{ 1 });
                return AssetUpload<Dialogue>{ .upload = [&lines, text]() -> Loaded<Dialogue> {
                    lines.uploads.push_back(text);
                    if (text == "broken")
                        return makeError(AssetLibraryErrorCode::ReadFailed, "the file is broken");
                    return std::make_shared<Dialogue>(Dialogue{ .text = text });
                } };
            } };
        },
        .fallback = [](assets::AssetId) { return std::make_shared<Dialogue>(Dialogue{ .text = "..." }); },
        .update = [](Dialogue& loaded, std::shared_ptr<Dialogue> fresh) -> std::expected<void, AssetLibraryError> {
            loaded.text = fresh ? fresh->text : "own fallback";
            return {};
        },
    };
}

// Waits until 'count' of the lines' jobs began, for a few seconds at most.
auto waitStarted(const ReloadedLines& lines, int count) -> void
{
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds{ 5 };
    while (lines.started < count && std::chrono::steady_clock::now() < until)
        std::this_thread::sleep_for(std::chrono::milliseconds{ 1 });
}
}

TEST_SUITE("AssetCache::requestReload")
{
    TEST_CASE("A reload in the background keeps the slot ready with the old value until an update publishes it")
    {
        core::JobSystem jobs{ { .threads = 2 } };
        AssetCache cache{ &jobs };
        ReloadedLines lines;
        REQUIRE(cache.registerLoader(reloadedLineLoader(lines)));
        const auto ref = cache.load<Dialogue>(hello);
        const auto* object = ref.get();

        lines.text = "Goodbye";
        const auto request = cache.requestReload(hello);
        CHECK(request.requested == std::vector<std::string_view>{ "Dialogue" });
        CHECK(request.reloaded.empty());
        CHECK(cache.jobsInFlight() == 1);
        waitStarted(lines, 2);
        std::this_thread::sleep_for(jobSettles); // Its job is done: only an update publishes it
        CHECK(ref.state() == assets::AssetState::Ready);
        CHECK(ref->text == "Hello");
        CHECK(cache.takeReloaded().empty());
        // A load returns the slot as it is, without waiting for the reload
        CHECK(cache.load<Dialogue>(hello)->text == "Hello");
        CHECK(cache.jobsInFlight() == 1);

        updateUntilPublished(cache);
        CHECK(ref.state() == assets::AssetState::Ready);
        CHECK(ref->text == "Goodbye");
        CHECK(ref.get() == object); // The update hook
        const auto reloaded = cache.takeReloaded();
        REQUIRE(reloaded.size() == 1);
        CHECK(reloaded.front().id == hello);
        CHECK(reloaded.front().assetType == "Dialogue");
        CHECK(cache.takeReadied().empty()); // It never left Ready
    }

    TEST_CASE("A reload whose prepare step or upload fails publishes the fallback in order")
    {
        LogCapture log;
        core::JobSystem jobs{ { .threads = 2 } };
        AssetCache cache{ &jobs };
        ReloadedLines lines;
        REQUIRE(cache.registerLoader(reloadedLineLoader(lines)));
        const auto ref = cache.load<Dialogue>(hello);

        for (const auto* text : { "unreadable", "broken" })
        {
            CAPTURE(text);
            lines.text = text;
            CHECK(cache.requestReload<Dialogue>(hello));
            CHECK(ref.state() == assets::AssetState::Ready);
            cache.waitForAll();
            CHECK(ref.state() == assets::AssetState::Failed);
            CHECK(ref->text == "own fallback");
            CHECK(cache.takeReloaded().size() == 1);

            lines.text = "Hello";
            CHECK(cache.reload<Dialogue>(hello));
            CHECK(ref.state() == assets::AssetState::Ready);
            CHECK(cache.takeReloaded().size() == 1);
        }
        CHECK(log.messages.size() == 2);
    }

    TEST_CASE("A retry loads only a failed slot again, also of a loader that does not reload")
    {
        LogCapture log;
        core::JobSystem jobs{ { .threads = 2 } };
        AssetCache cache{ &jobs };
        ReloadedLines lines;
        auto loader = reloadedLineLoader(lines);
        loader.reloads = false;
        REQUIRE(cache.registerLoader(std::move(loader)));
        CHECK_FALSE(cache.retryFailed<Dialogue>(hello)); // No slot

        lines.text = "broken";
        const auto ref = cache.request<Dialogue>(hello);
        CHECK_FALSE(cache.retryFailed<Dialogue>(hello)); // Pending
        cache.waitForAll();
        REQUIRE(ref.state() == assets::AssetState::Failed);
        CHECK_FALSE(cache.requestReload<Dialogue>(hello));

        // Broken still, then fixed
        CHECK(cache.retryFailed<Dialogue>(hello));
        CHECK(cache.jobsInFlight() == 1);
        cache.waitForAll();
        CHECK(ref.state() == assets::AssetState::Failed);
        CHECK(cache.takeReloaded().size() == 1);
        lines.text = "Hello";
        CHECK(cache.retryFailed<Dialogue>(hello));
        CHECK(ref.state() == assets::AssetState::Failed); // Until an update publishes it
        cache.waitForAll();
        REQUIRE(ref.state() == assets::AssetState::Ready);
        CHECK(ref->text == "Hello");
        CHECK(ref.slot()->message.empty());
        CHECK(cache.takeReloaded().size() == 1);

        lines.text = "Goodbye";
        CHECK_FALSE(cache.retryFailed<Dialogue>(hello)); // Ready
        CHECK(cache.jobsInFlight() == 0);
        CHECK(ref->text == "Hello");
    }

    TEST_CASE("A retry of a type that does not reload leaves the hook before a reload to the reloads after it")
    {
        LogCapture log;
        core::JobSystem jobs{ { .threads = 2 } };
        AssetCache cache{ &jobs };
        ReloadedLines lines;
        REQUIRE(cache.registerLoader(reloadedLineLoader(lines)));
        bool broken = true;
        AssetLoader<Line> kept;
        kept.load = [&broken](assets::AssetId) -> Loaded<Line> {
            if (broken)
                return makeError(AssetLibraryErrorCode::ReadFailed, "broken");
            return std::make_shared<Line>();
        };
        kept.reloads = false;
        REQUIRE(cache.registerLoader(std::move(kept)));
        int prepared = 0;
        cache.setBeforeReload([&prepared] { ++prepared; });
        const auto line = cache.load<Line>(otherLine);
        const auto ref = cache.load<Dialogue>(hello);
        REQUIRE(line.state() == assets::AssetState::Failed);

        // Between two updates, as the library retries a scene: a frame may be drawn before the next one
        broken = false;
        CHECK(cache.retryFailed<Line>(otherLine));
        CHECK(line.state() == assets::AssetState::Ready);
        CHECK(prepared == 0);
        lines.text = "Goodbye";
        CHECK(cache.requestReload<Dialogue>(hello));
        updateUntilPublished(cache);
        CHECK(ref->text == "Goodbye");
        CHECK(prepared == 1);
    }

    TEST_CASE("A second reload supersedes the first, which publishes nothing once its job is done")
    {
        core::JobSystem jobs{ { .threads = 2 } };
        AssetCache cache{ &jobs };
        ReloadedLines lines;
        REQUIRE(cache.registerLoader(reloadedLineLoader(lines)));
        const auto ref = cache.load<Dialogue>(hello);

        lines.slowText = "First";
        lines.held = true;
        lines.text = "First";
        CHECK(cache.requestReload<Dialogue>(hello));
        waitStarted(lines, 2); // The first reload's job runs, and waits
        lines.text = "Second";
        CHECK(cache.requestReload<Dialogue>(hello));
        CHECK(cache.jobsInFlight() == 2);
        waitStarted(lines, 3);
        std::this_thread::sleep_for(jobSettles);
        (void)cache.update(); // The second publishes; the first still runs
        CHECK(ref->text == "Second");
        CHECK(cache.jobsInFlight() == 1);

        lines.held = false;
        updateUntilPublished(cache);
        CHECK(cache.jobsInFlight() == 0);
        CHECK(ref->text == "Second");
        CHECK(lines.uploads == std::vector<std::string>{ "Hello", "Second" });
        CHECK(cache.takeReloaded().size() == 1);
    }

    TEST_CASE("A reload at once supersedes one in the background")
    {
        core::JobSystem jobs{ { .threads = 2 } };
        AssetCache cache{ &jobs };
        ReloadedLines lines;
        REQUIRE(cache.registerLoader(reloadedLineLoader(lines)));
        const auto ref = cache.load<Dialogue>(hello);

        lines.slowText = "Second";
        lines.held = true;
        lines.text = "Second";
        CHECK(cache.requestReload<Dialogue>(hello));
        lines.text = "Third";
        CHECK(cache.reload(hello) == std::vector<std::string_view>{ "Dialogue" });
        CHECK(ref->text == "Third");

        lines.held = false;
        cache.waitForAll();
        CHECK(ref->text == "Third");
        CHECK(lines.uploads == std::vector<std::string>{ "Hello", "Third" });
        CHECK(cache.takeReloaded().size() == 1);
    }

    TEST_CASE("A reload of an ID whose request is in flight publishes after the request")
    {
        core::JobSystem jobs{ { .threads = 2 } };
        AssetCache cache{ &jobs };
        ReloadedLines lines;
        REQUIRE(cache.registerLoader(reloadedLineLoader(lines)));

        lines.slowText = "Hello";
        lines.held = true;
        const auto ref = cache.request<Dialogue>(hello);
        lines.text = "Goodbye";
        CHECK(cache.requestReload(hello).requested == std::vector<std::string_view>{ "Dialogue" });
        CHECK(cache.jobsInFlight() == 2);
        waitStarted(lines, 2);
        std::this_thread::sleep_for(jobSettles);
        (void)cache.update(); // The reload's job is done, but the request's still runs
        CHECK(ref.state() == assets::AssetState::Pending);
        CHECK(lines.uploads.empty());

        lines.held = false;
        updateUntilPublished(cache);
        CHECK(ref.state() == assets::AssetState::Ready);
        CHECK(ref->text == "Goodbye");
        CHECK(lines.uploads == std::vector<std::string>{ "Hello", "Goodbye" });
        CHECK(cache.takeReadied().size() == 1);
        CHECK(cache.takeReloaded().size() == 1);
    }

    TEST_CASE("A reload whose prepare step gives no work, of an ID whose request is in flight, loads after the request")
    {
        core::JobSystem jobs{ { .threads = 2 } };
        AssetCache cache{ &jobs };
        ReloadedLines lines;
        REQUIRE(cache.registerLoader(reloadedLineLoader(lines)));

        const auto ref = cache.request<Dialogue>(hello);
        lines.text = "direct";
        CHECK(cache.requestReload(hello).reloaded == std::vector<std::string_view>{ "Dialogue" });
        updateUntilPublished(cache);
        CHECK(ref.state() == assets::AssetState::Ready);
        CHECK(ref->text == "direct"); // Not the request's older contents
        CHECK(lines.uploads == std::vector<std::string>{ "Hello" });
        CHECK(cache.takeReloaded().size() == 1);
    }

    TEST_CASE("A reload is dropped once nothing outside the cache holds its slot or its asset")
    {
        core::JobSystem jobs{ { .threads = 2 } };
        AssetCache cache{ &jobs };
        ReloadedLines lines;
        REQUIRE(cache.registerLoader(reloadedLineLoader(lines)));
        (void)cache.load<Dialogue>(hello);                          // Nothing holds it
        const auto held = cache.load<Dialogue>(otherLine).shared(); // What a material holds of a texture: its object
        // A failed slot whose object of its own (its update hook's fallback) is held
        const auto failedHeld = cache.load<Dialogue>(thirdLine).shared();
        lines.text = "broken";
        CHECK(cache.reload<Dialogue>(thirdLine));
        REQUIRE(cache.find<Dialogue>(thirdLine)->state() == assets::AssetState::Failed);
        (void)cache.takeReloaded();

        lines.text = "Goodbye";
        CHECK(cache.requestReload(hello).requested.size() == 1);
        CHECK(cache.requestReload(otherLine).requested.size() == 1);
        CHECK(cache.requestReload(thirdLine).requested.size() == 1);
        cache.waitForAll();
        CHECK(cache.find<Dialogue>(hello).value()->text == "Hello");
        CHECK(held->text == "Goodbye");
        CHECK(failedHeld->text == "Goodbye");
        CHECK(cache.find<Dialogue>(thirdLine)->state() == assets::AssetState::Ready);
        const auto reloaded = cache.takeReloaded();
        REQUIRE(reloaded.size() == 2);
        // In either order: a job that finishes first may publish in an earlier update
        CHECK(std::ranges::contains(reloaded, otherLine, &ReadiedAsset::id));
        CHECK(std::ranges::contains(reloaded, thirdLine, &ReadiedAsset::id));
    }

    TEST_CASE("The hook before a reload runs once until the end of an update")
    {
        core::JobSystem jobs{ { .threads = 2 } };
        AssetCache cache{ &jobs };
        ReloadedLines lines;
        REQUIRE(cache.registerLoader(reloadedLineLoader(lines)));
        int idles = 0;
        cache.setBeforeReload([&idles] { ++idles; });
        const auto first = cache.load<Dialogue>(hello);
        const auto second = cache.load<Dialogue>(otherLine);
        CHECK(idles == 0);

        lines.text = "Goodbye";
        (void)cache.requestReload(hello);
        (void)cache.requestReload(otherLine);
        CHECK(idles == 0);
        cache.waitForAll();
        CHECK(idles == 1);
        CHECK(first->text == "Goodbye");
        CHECK(second->text == "Goodbye");

        // Reloads at once between two updates idle once
        (void)cache.reload(hello);
        (void)cache.reload(otherLine);
        CHECK(idles == 2);
        (void)cache.update();
        (void)cache.reload(hello);
        CHECK(idles == 3);
    }

    TEST_CASE("Without a job system a reload in the background is one at once")
    {
        AssetCache cache;
        ReloadedLines lines;
        REQUIRE(cache.registerLoader(reloadedLineLoader(lines)));
        const auto ref = cache.load<Dialogue>(hello);
        lines.text = "Goodbye";
        const auto request = cache.requestReload(hello);
        CHECK(request.reloaded == std::vector<std::string_view>{ "Dialogue" });
        CHECK(request.requested.empty());
        CHECK(ref->text == "Goodbye");
        CHECK(cache.jobsInFlight() == 0);
        CHECK(cache.takeReloaded().size() == 1);
    }
}
