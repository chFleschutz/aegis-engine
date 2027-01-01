import std;
import aegis.game;
import aegis.platform; // The keys, which aegis.game doesn't name

namespace
{
/// @brief Quick save and quick load: F5 saves the world to the save slot "quick", F9 loads it back (saveGame,
///        loadGame), and a save or load that failed is logged
/// @note The load replaces the world, this script included: the restored one reads the load's SaveGameFinished.
class QuickSave : public aegis::scripting::Script
{
public:
    void onUpdate(float) override
    {
        for (const auto& finished : events<aegis::scripting::SaveGameFinished>())
        {
            if (!finished.ok && finished.slot == slot)
                aegis::log::warn("Quick {} failed: {}", finished.load ? "load" : "save", finished.message);
        }

        if (input().keyPressed(aegis::platform::Key::F5))
            saveGame(slot);
        if (input().keyPressed(aegis::platform::Key::F9))
            loadGame(slot);
    }

private:
    static constexpr std::string_view slot{ "quick" };
};
}

namespace examples
{
auto registerQuickSave(aegis::reflect::TypeRegistry& types) -> std::expected<void, aegis::reflect::Error>
{
    return aegis::scripting::registerScript<QuickSave>(types, "QuickSave").and_then([](auto builder) { return builder.status(); });
}
}
