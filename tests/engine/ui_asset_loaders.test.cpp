#include <doctest/doctest.h>

import std;
import aegis.asset_library;
import aegis.assets.data;
import aegis.core;
import aegis.engine;
import aegis.paths;
import aegis.reflect;
import aegis.ui;

// The engine's font loader (registerUiAssetLoaders): rendering a font's glyphs takes long, so a request does it on a
// worker and a later update publishes it.

namespace
{
using namespace aegis;
using assets::AssetId;
using assets::AssetState;

// A library with the engine's UI loaders on a scratch project (its assets in content/) beside the engine content,
// which holds Inter (assets::engine::defaultFont). It removes the project, and keeps what the library logs.
class FontLibrary
{
public:
    explicit FontLibrary(core::JobSystem* jobs = nullptr, const std::function<void(const std::filesystem::path&)>& write = {})
    {
        static std::atomic<int> counter{ 0 };
        m_root = std::filesystem::temp_directory_path() / std::format("aegis-font-test-{}-{}", AssetId::generate().toString(), counter++);
        std::filesystem::create_directories(paths::projectContent(m_root));
        if (write)
            write(paths::projectContent(m_root));
        log::setSink([this](const log::Message& message) { m_messages.emplace_back(message.text); });

        auto library = openProjectStore({ .project = m_root, .engineContent = paths::content() }, nullptr).and_then([this, jobs](auto store) {
            return AssetLibrary::create(std::move(store), m_types, jobs);
        });
        REQUIRE_MESSAGE(library, (library ? std::string{} : describe(library.error())));
        // The loaders hold the library and the types: neither moves after this
        m_library.emplace(std::move(*library));
        const auto registered = registerUiAssetLoaders(*m_library, m_types);
        REQUIRE_MESSAGE(registered, (registered ? std::string{} : describe(registered.error())));
    }
    ~FontLibrary()
    {
        m_library.reset();
        log::setSink({});
        std::error_code error;
        std::filesystem::remove_all(m_root, error);
    }
    FontLibrary(const FontLibrary&) = delete;
    auto operator=(const FontLibrary&) -> FontLibrary& = delete;

    [[nodiscard]] auto library() -> AssetLibrary& { return *m_library; }
    [[nodiscard]] auto messages() const -> const std::vector<std::string>& { return m_messages; }

private:
    std::filesystem::path m_root;
    reflect::TypeRegistry m_types;
    std::optional<AssetLibrary> m_library;
    std::vector<std::string> m_messages;
};

// Updates 'library' until 'ref' leaves Pending, or 30 s pass; whether it left
auto updateUntilPublished(AssetLibrary& library, const assets::AssetRef<ui::Font>& ref) -> bool
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{ 30 };
    while (ref.state() == AssetState::Pending && std::chrono::steady_clock::now() < deadline)
    {
        library.update();
        std::this_thread::sleep_for(std::chrono::milliseconds{ 1 });
    }
    return ref.state() != AssetState::Pending;
}
}

TEST_SUITE("registerUiAssetLoaders")
{
    TEST_CASE("a requested font comes back pending and update publishes the font a worker made")
    {
        core::JobSystem jobs{ { .threads = 2 } };
        FontLibrary fonts{ &jobs };
        auto& library = fonts.library();

        const auto font = library.request<ui::Font>(assets::engine::defaultFont);
        // The request started a job instead of rendering the glyphs here
        CHECK(font.state() == AssetState::Pending);
        CHECK(library.jobsInFlight() == 1);

        REQUIRE(updateUntilPublished(library, font));
        REQUIRE(font.state() == AssetState::Ready);
        CHECK(font->lineHeight() > 0.0f);
        CHECK(library.jobsInFlight() == 0);
        CHECK(library.load<ui::Font>(assets::engine::defaultFont).slot() == font.slot());
    }

    TEST_CASE("without a job system a font loads on the calling thread")
    {
        FontLibrary fonts;
        const auto font = fonts.library().request<ui::Font>(assets::engine::defaultFont);
        REQUIRE(font.state() == AssetState::Ready);
        CHECK(font->lineHeight() > 0.0f);
    }

    TEST_CASE("a requested font that cannot be read fails and holds Inter")
    {
        core::JobSystem jobs{ { .threads = 2 } };
        FontLibrary fonts{ &jobs, [](const std::filesystem::path& content) {
                              std::filesystem::create_directories(content / "fonts");
                              std::ofstream{ content / "fonts/broken.ttf", std::ios::binary } << "not a font";
                          } };
        auto& library = fonts.library();
        const auto broken = library.find("fonts/broken.ttf");
        REQUIRE(broken);

        const auto font = library.request<ui::Font>(*broken);
        CHECK(font.state() == AssetState::Pending);
        REQUIRE(updateUntilPublished(library, font));
        CHECK(font.state() == AssetState::Failed);
        CHECK(font.shared() == library.load<ui::Font>(assets::engine::defaultFont).shared());
        // Logged once, naming the font
        const auto named = std::format("cannot read font {}", *broken);
        CHECK(std::ranges::count_if(fonts.messages(), [&named](const std::string& text) { return text.contains(named); }) == 1);
    }
}
