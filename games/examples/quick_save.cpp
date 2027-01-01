import std;
import aegis.game;

namespace examples
{
/// @brief Quick save and quick load: F5 saves the world to the save slot "quick", F9 loads it back (saveGame,
///        loadGame), and a save or load that failed is logged
/// @note The load replaces the world, this script included: the restored one reads the load's SaveGameFinished.
class QuickSave : public aegis::Script
{
public:
    void onUpdate(float) override
    {
        for (const auto& finished : events<aegis::SaveGameFinished>())
        {
            if (!finished.ok && finished.slot == slot)
                aegis::log::warn("Quick {} failed: {}", finished.load ? "load" : "save", finished.message);
        }

        if (input().keyPressed(aegis::Key::F5))
            saveGame(slot);
        if (input().keyPressed(aegis::Key::F9))
            loadGame(slot);
    }

private:
    static constexpr std::string_view slot{ "quick" };
};

void registerQuickSave(aegis::GameTypes& types)
{
    types.script<QuickSave>("QuickSave");
}
}
