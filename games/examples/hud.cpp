import std;
import aegis.game;

namespace
{
/// @brief Counts the times the entity 'ball' names starts touching the one 'goal' names, and writes "Score: <n>" into the
///        Label at 'label' on its entity's canvas: the gameplay scene's HUD
class ScoreCounter : public aegis::scripting::Script
{
public:
    aegis::EntityRef ball;            // A registered field
    aegis::EntityRef goal;            // A registered field
    std::string label{ "Hud/Score" }; // A control path, a registered field

    void onUpdate(aegis::scripting::ScriptContext& context, float) override
    {
        const auto goalEntity = context.find(goal);
        for (const auto& contact : aegis::physics::contactsBegan(context.find(ball)))
        {
            if (contact.other == goalEntity)
                ++m_score;
        }

        // In every update: a hot reload makes new controls, with the document's text
        if (auto* score = aegis::ui::find<aegis::ui::Label>(context.entity(), label))
            score->setText(std::format("Score: {}", m_score));
    }

private:
    std::uint32_t m_score{ 0 };
};

/// @brief Fills the ProgressBar at 'bar' on its entity's canvas with the simulated seconds since 'launchSeconds' (the
///        ball's Launcher's), up to the bar's maximum: from the world's fixed steps, as the Launcher counts, so it stands
///        still while the game is paused
class LaunchTimer : public aegis::scripting::Script
{
public:
    std::string bar{ "Hud/Progress" }; // A control path, a registered field
    float launchSeconds{ 2.0f };       // A registered field

    void onUpdate(aegis::scripting::ScriptContext& context, float) override
    {
        auto* progress = aegis::ui::find<aegis::ui::ProgressBar>(context.entity(), bar);
        if (!progress)
            return;
        const auto& time = context.time();
        const auto simulated = static_cast<double>(time.steps) * time.fixedStepSeconds;
        const auto since = static_cast<float>(simulated - static_cast<double>(launchSeconds));
        progress->setValue(std::clamp(since, progress->minimum(), std::max(progress->minimum(), progress->maximum())));
    }
};
}

namespace examples
{
auto registerHud(aegis::reflect::TypeRegistry& types) -> std::expected<void, aegis::reflect::Error>
{
    return aegis::scripting::registerScript<ScoreCounter>(types, "ScoreCounter")
        .and_then([](auto builder) { return builder.field("ball", &ScoreCounter::ball).field("goal", &ScoreCounter::goal).field("label", &ScoreCounter::label).status(); })
        .and_then([&types] { return aegis::scripting::registerScript<LaunchTimer>(types, "LaunchTimer"); })
        .and_then([](auto builder) { return builder.field("bar", &LaunchTimer::bar).field("launchSeconds", &LaunchTimer::launchSeconds).status(); });
}
}
