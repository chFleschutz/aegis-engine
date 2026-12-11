import std;
import aegis.game;

namespace
{
/// @brief Counts the times the entity 'ball' names starts touching the one 'goal' names (physics::ContactBegin), and
///        writes "Score: <n>" into the Label at 'label' on its entity's canvas: the gameplay scene's HUD
class ScoreCounter : public aegis::scripting::Script
{
public:
    aegis::EntityRef ball;            // A registered field
    aegis::EntityRef goal;            // A registered field
    std::string label{ "Hud/Score" }; // A control path, a registered field

    void onCreate(aegis::scripting::ScriptContext& context) override
    {
        if (!context.has<aegis::UiCanvas>())
            aegis::log::warn("ScoreCounter on '{}' has no UiCanvas to show the score on", context.get<aegis::Name>().name);
    }

    void onUpdate(aegis::scripting::ScriptContext& context, float) override
    {
        const auto ballEntity = context.find(ball);
        const auto goalEntity = context.find(goal);
        if (ballEntity && goalEntity)
        {
            // A contact's 'a' is the entity with the lower ID, so the ball may be either
            for (const auto& contact : context.events<aegis::physics::ContactBegin>())
            {
                if ((contact.a == ballEntity && contact.b == goalEntity) || (contact.a == goalEntity && contact.b == ballEntity))
                    ++m_score;
            }
        }

        // Into this frame's tree, also after a hot reload has made a new one with the document's text
        auto* tree = context.has<aegis::UiCanvas>() ? context.get<aegis::UiCanvas>().tree() : nullptr;
        auto* score = tree ? tree->find<aegis::ui::Label>(label) : nullptr;
        if (!score)
            return;
        if (auto text = std::format("Score: {}", m_score); score->text() != text)
            score->setText(std::move(text));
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
        auto* tree = context.has<aegis::UiCanvas>() ? context.get<aegis::UiCanvas>().tree() : nullptr;
        auto* progress = tree ? tree->find<aegis::ui::ProgressBar>(bar) : nullptr;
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
