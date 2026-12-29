#include <doctest/doctest.h>

import std;
import aegis.asset_library;
import aegis.assets;
import aegis.assets.store;
import aegis.core;

// stagedJob on an AssetCache with a job system: the job a loader's prepare hook gives for a file's load in two steps.

namespace
{
using namespace aegis;
using assets::AssetId;
using assets::AssetState;

// An asset a staged load makes from a file.
struct Note
{
    static constexpr std::string_view assetType{ "Note" };

    std::string text; // What its prepare step made of its entry
    std::string path; // Of the entry its upload step found
};

// An asset a note's upload waits for: its job runs once it is let go.
struct Stamp
{
    static constexpr std::string_view assetType{ "Stamp" };
};

constexpr AssetId first{ 0x00000000000000a1 };
constexpr AssetId second{ 0x00000000000000a2 };
constexpr AssetId unknown{ 0x00000000000000af };
constexpr AssetId stamp{ 0x00000000000000b1 };

// An asset store of entries alone, which a test adds and removes. It loads and reads nothing.
class EntryStore final : public assets::AssetStore
{
public:
    auto add(AssetId id, std::string path) -> void
    {
        m_entries.push_back({ .id = id, .path = std::move(path), .type = std::string{ Note::assetType } });
        std::ranges::sort(m_entries, {}, &assets::AssetEntry::id);
    }
    auto remove(AssetId id) -> void
    {
        std::erase_if(m_entries, [id](const assets::AssetEntry& entry) { return entry.id == id; });
    }

    [[nodiscard]] auto find(AssetId id) const -> const assets::AssetEntry* override
    {
        const auto found = std::ranges::find(m_entries, id, &assets::AssetEntry::id);
        return found != m_entries.end() ? &*found : nullptr;
    }
    [[nodiscard]] auto find(std::size_t root, std::string_view path, std::string_view key) const -> std::optional<AssetId> override
    {
        const auto found = std::ranges::find_if(m_entries, [&](const assets::AssetEntry& entry) { return entry.root == root && entry.path == path && entry.key == key; });
        return found != m_entries.end() ? std::optional{ found->id } : std::nullopt;
    }
    [[nodiscard]] auto entries() const -> std::span<const assets::AssetEntry> override { return m_entries; }

    [[nodiscard]] auto loadModel(const assets::AssetEntry& entry, core::JobSystem*) const -> std::expected<assets::ModelLoad, assets::Error> override
    {
        return nothing(entry.path);
    }
    [[nodiscard]] auto modelImages(const assets::AssetEntry& entry) const -> std::expected<std::vector<std::string>, assets::Error> override
    {
        return nothing(entry.path);
    }
    [[nodiscard]] auto loadTexture(const assets::AssetEntry& entry, const assets::TextureImport&) const -> std::expected<assets::TextureLoad, assets::Error> override
    {
        return nothing(entry.path);
    }
    [[nodiscard]] auto loadEmbeddedTexture(std::span<const std::byte>, const assets::TextureImport& import, const assets::ImageData*) const
        -> std::expected<assets::TextureLoad, assets::Error> override
    {
        return nothing(import.name);
    }
    [[nodiscard]] auto loadAudio(const assets::AssetEntry& entry) const -> std::expected<assets::AudioLoad, assets::Error> override
    {
        return nothing(entry.path);
    }
    [[nodiscard]] auto read(const assets::AssetEntry& entry) const -> std::expected<std::string, assets::Error> override
    {
        return nothing(entry.path);
    }
    [[nodiscard]] auto sidecar(const assets::AssetEntry&) const -> std::optional<std::string> override { return std::nullopt; }

private:
    static auto nothing(std::string_view name) -> std::unexpected<assets::Error>
    {
        return assets::makeError(assets::ErrorCode::UnsupportedFormat, std::format("'{}': the entry store holds no data", name));
    }

    std::vector<assets::AssetEntry> m_entries; // Sorted by ID
};

// What the notes' steps did. The prepare step runs on a worker.
struct NoteSteps
{
    std::atomic<int> prepares{ 0 };
    int requests{ 0 };
    int uploads{ 0 };
    bool stampReadyAtUpload{ false };   // Whether the stamp the request step named had published when the upload ran
    std::binary_semaphore stampGo{ 0 }; // Lets the stamp's job finish
};

// Registers the notes' loader, built on stagedJob: a note's source is a copy of its entry, its data the entry's path in
// capitals, and its asset that with the path of the entry its upload found. A path that starts with "broken" fails to
// prepare. With 'stamped', a note's upload waits for the stamp, whose job waits for NoteSteps::stampGo.
auto registerNoteLoader(AssetCache& cache, const EntryStore& store, NoteSteps& steps, bool stamped = false) -> void
{
    StagedLoad<Note, assets::AssetEntry, std::string> load{
        .source = [&store](AssetId id) -> std::expected<assets::AssetEntry, AssetLibraryError> {
            const auto* found = store.find(id);
            if (!found)
                return makeError(AssetLibraryErrorCode::NotFound, "no asset has this ID");
            return *found;
        },
        .prepare = [&steps](const assets::AssetEntry& entry) -> std::expected<std::string, AssetLibraryError> {
            ++steps.prepares;
            if (entry.path.starts_with("broken"))
                return makeError(AssetLibraryErrorCode::ReadFailed, std::format("cannot read '{}'", entry.path));
            return entry.path | std::views::transform([](char c) { return static_cast<char>(std::toupper(static_cast<unsigned char>(c))); }) | std::ranges::to<std::string>();
        },
        .upload = [&cache, &steps](const assets::AssetEntry& entry, std::string& text) -> Loaded<Note> {
            ++steps.uploads;
            const auto stamped = cache.find<Stamp>(stamp);
            steps.stampReadyAtUpload = stamped && stamped->state() == AssetState::Ready;
            return std::make_shared<Note>(Note{ .text = text, .path = entry.path });
        },
    };
    if (stamped)
    {
        load.request = [&cache, &steps](std::string&) {
            ++steps.requests;
            (void)cache.request<Stamp>(stamp);
            return std::vector{ TypedAssetId::of<Stamp>(stamp) };
        };
        REQUIRE(cache.registerLoader<Stamp>({
            .prepare = [&steps](AssetId) -> std::expected<AssetJob<Stamp>, AssetLibraryError> {
                return AssetJob<Stamp>{ .run = [&steps]() -> std::expected<AssetUpload<Stamp>, AssetLibraryError> {
                    (void)steps.stampGo.try_acquire_for(std::chrono::seconds{ 30 }); // Bounded: a test that never lets go is slow, not stuck
                    return AssetUpload<Stamp>{ .upload = []() -> Loaded<Stamp> { return std::make_shared<Stamp>(); } };
                } };
            },
        }));
    }
    REQUIRE(cache.registerLoader<Note>({
        .prepare = [&store, load](AssetId id) { return stagedJob(store, id, load); },
        .fallback = [](AssetId) { return std::make_shared<Note>(Note{ .text = "blank" }); },
    }));
}

// Waits until 'done', for 30 s at most: whether it is.
auto waitUntil(const std::function<bool()>& done) -> bool
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{ 30 };
    while (!done() && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds{ 1 });
    return done();
}

// Updates 'cache' until 'ref' leaves Pending, or 30 s pass: whether it left.
auto updateUntilPublished(AssetCache& cache, const assets::AssetRef<Note>& ref) -> bool
{
    return waitUntil([&] {
        (void)cache.update();
        return ref.state() != AssetState::Pending;
    });
}

// Captures what the cache logs while it lives.
struct LogCapture
{
    std::vector<std::string> messages;

    LogCapture()
    {
        log::setSink([this](const log::Message& message) { messages.emplace_back(message.text); });
    }
    ~LogCapture() { log::setSink({}); }
    LogCapture(const LogCapture&) = delete;
    auto operator=(const LogCapture&) -> LogCapture& = delete;
};
}

TEST_SUITE("stagedJob")
{
    TEST_CASE("a request prepares on a copy of the source and uploads with the entry found again")
    {
        core::JobSystem jobs{ { .threads = 2 } };
        EntryStore store;
        store.add(first, "notes/first.note");
        NoteSteps steps;
        AssetCache cache{ &jobs };
        registerNoteLoader(cache, store, steps);

        const auto note = cache.request<Note>(first);
        CHECK(note.state() == AssetState::Pending);
        CHECK(cache.jobsInFlight() == 1);
        // The database changes while the job runs: the upload reads the entry as it is then
        store.add(second, "notes/second.note");
        store.remove(first);
        store.add(first, "notes/moved.note");

        REQUIRE(updateUntilPublished(cache, note));
        REQUIRE(note.state() == AssetState::Ready);
        CHECK(note->text == "NOTES/FIRST.NOTE");
        CHECK(note->path == "notes/moved.note");
        CHECK(steps.prepares == 1);
        CHECK(steps.uploads == 1);
        CHECK(steps.requests == 0);
    }

    TEST_CASE("a load runs the same steps at once")
    {
        EntryStore store;
        store.add(first, "notes/first.note");
        NoteSteps steps;
        AssetCache cache;
        registerNoteLoader(cache, store, steps);

        const auto note = cache.load<Note>(first);
        REQUIRE(note.state() == AssetState::Ready);
        CHECK(note->text == "NOTES/FIRST.NOTE");
        CHECK(note->path == "notes/first.note");
    }

    TEST_CASE("a failing source fails the slot at once and submits no job")
    {
        core::JobSystem jobs{ { .threads = 2 } };
        EntryStore store;
        NoteSteps steps;
        LogCapture log;
        AssetCache cache{ &jobs };
        registerNoteLoader(cache, store, steps);

        const auto note = cache.request<Note>(unknown);
        CHECK(note.state() == AssetState::Failed);
        CHECK(note.slot()->message == "NotFound: no asset has this ID");
        REQUIRE(note.get());
        CHECK(note->text == "blank");
        CHECK(cache.jobsInFlight() == 0);
        cache.waitForAll();
        CHECK(steps.prepares == 0);
        CHECK(steps.uploads == 0);
        // Logged once, with the slot's text
        REQUIRE(log.messages.size() == 1);
        CHECK(log.messages.front().ends_with("NotFound: no asset has this ID; using a fallback"));
    }

    TEST_CASE("a failing prepare fails the slot when an update publishes it")
    {
        core::JobSystem jobs{ { .threads = 2 } };
        EntryStore store;
        store.add(first, "broken/first.note");
        NoteSteps steps;
        LogCapture log;
        AssetCache cache{ &jobs };
        registerNoteLoader(cache, store, steps);

        const auto note = cache.request<Note>(first);
        CHECK(note.state() == AssetState::Pending);
        REQUIRE(waitUntil([&] { return steps.prepares == 1; }));
        CHECK(note.state() == AssetState::Pending); // Until the safe point

        REQUIRE(updateUntilPublished(cache, note));
        CHECK(note.state() == AssetState::Failed);
        CHECK(note.slot()->message == "ReadFailed: cannot read 'broken/first.note'");
        CHECK(steps.uploads == 0);
        REQUIRE(log.messages.size() == 1);
        CHECK(log.messages.front().ends_with("ReadFailed: cannot read 'broken/first.note'; using a fallback"));
    }

    TEST_CASE("an entry removed between the request and the update fails with NotFound")
    {
        core::JobSystem jobs{ { .threads = 2 } };
        EntryStore store;
        store.add(first, "notes/first.note");
        NoteSteps steps;
        AssetCache cache{ &jobs };
        registerNoteLoader(cache, store, steps);

        const auto note = cache.request<Note>(first);
        CHECK(note.state() == AssetState::Pending);
        store.remove(first);

        REQUIRE(updateUntilPublished(cache, note));
        CHECK(note.state() == AssetState::Failed);
        CHECK(note.slot()->message == "NotFound: it left the asset database while it loaded");
        // Its job ran on the copy the source step took; its upload step never ran
        CHECK(steps.prepares == 1);
        CHECK(steps.uploads == 0);
    }

    TEST_CASE("an upload with a request step waits for what it names")
    {
        core::JobSystem jobs{ { .threads = 2 } };
        EntryStore store;
        store.add(first, "notes/first.note");
        NoteSteps steps;
        AssetCache cache{ &jobs };
        registerNoteLoader(cache, store, steps, true);

        const auto note = cache.request<Note>(first);
        REQUIRE(waitUntil([&] { return steps.prepares == 1; }));
        // The note's job is done: an update runs its request step, and it waits for the stamp, whose job still runs
        REQUIRE(waitUntil([&] {
            (void)cache.update();
            return steps.requests == 1;
        }));
        for (int update = 0; update < 3; ++update)
            (void)cache.update();
        CHECK(note.state() == AssetState::Pending);
        CHECK(steps.uploads == 0);
        const auto stamped = cache.find<Stamp>(stamp);
        REQUIRE(stamped);
        CHECK(stamped->state() == AssetState::Pending);

        steps.stampGo.release();
        REQUIRE(updateUntilPublished(cache, note));
        CHECK(note.state() == AssetState::Ready);
        CHECK(steps.requests == 1);
        CHECK(steps.uploads == 1);
        CHECK(steps.stampReadyAtUpload);
    }
}
