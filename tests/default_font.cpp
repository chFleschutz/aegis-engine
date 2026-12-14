// Gives the UI's default theme the engine content's Inter, as the engine does at startup with its font asset
// (assets::engine::defaultFont): the tests that lay out or draw text measure it in that font. An object library
// (aegis-test-default-font), so its initializer runs before main in every test executable that links it.
import std;
import aegis.assets.data;
import aegis.paths;
import aegis.ui;

namespace
{
auto readInter() -> std::shared_ptr<aegis::ui::Font>
{
    std::ifstream file{ aegis::paths::content() / "fonts/Inter-Regular.ttf", std::ios::binary };
    if (!file)
        return nullptr;
    std::vector<std::byte> bytes;
    for (auto it = std::istreambuf_iterator<char>{ file }; it != std::istreambuf_iterator<char>{}; ++it)
        bytes.push_back(static_cast<std::byte>(*it));
    auto font = aegis::ui::Font::create(std::move(bytes));
    return font ? *std::move(font) : nullptr;
}

// Without Inter the default font stays null, and the checks that measure text fail
const bool defaultFontGiven = [] {
    auto font = readInter();
    if (!font)
        return false;
    aegis::ui::ControlTree::setDefaultFont(aegis::assets::AssetRef<aegis::ui::Font>::ready(aegis::assets::engine::defaultFont, std::move(font)));
    return true;
}();
}
