#include <aegis/reflect/field.h>

import std;
import aegis.game;

namespace ui = aegis::ui;

namespace examples
{
/// @brief Counts the times the entity 'ball' names starts touching the one 'goal' names, and writes "Score: <n>" into the
///        Label at 'label' on its entity's canvas: the gameplay scene's HUD
class ScoreCounter : public aegis::Script
{
public:
    AEGIS_FIELD(ball) aegis::EntityRef ball;
    AEGIS_FIELD(goal) aegis::EntityRef goal;
    AEGIS_FIELD(label) std::string label{ "Hud/Score" }; // A control path

    void onUpdate(float) override
    {
        m_score += std::ranges::count(aegis::physics::contactsBegan(find(ball)), find(goal), &aegis::physics::Contact::other);

        // In every update: a hot reload makes new controls, with the document's text
        if (auto* score = ui::find<ui::Label>(entity(), label))
            score->setText(std::format("Score: {}", m_score));
    }

private:
    std::int64_t m_score{ 0 };
};

/// @brief Fills the ProgressBar at 'bar' on its entity's canvas with the simulated seconds since 'launchSeconds' (the
///        ball's Launcher's), up to the bar's maximum: from the world's fixed steps, as the Launcher counts, so it stands
///        still while the game is paused
class LaunchTimer : public aegis::Script
{
public:
    AEGIS_FIELD(bar) std::string bar{ "Hud/Progress" }; // A control path
    AEGIS_FIELD(launchSeconds) float launchSeconds{ 2.0f };

    void onUpdate(float) override
    {
        auto* progress = ui::find<ui::ProgressBar>(entity(), bar);
        if (!progress)
            return;
        const auto simulated = static_cast<double>(time().steps) * time().fixedStepSeconds;
        const auto since = static_cast<float>(simulated - static_cast<double>(launchSeconds));
        progress->setValue(std::clamp(since, progress->minimum(), std::max(progress->minimum(), progress->maximum())));
    }
};

void registerHud(aegis::GameTypes& types)
{
    types.script<ScoreCounter>("ScoreCounter");
    types.script<LaunchTimer>("LaunchTimer");
}
}
