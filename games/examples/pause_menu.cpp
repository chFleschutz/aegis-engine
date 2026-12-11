import std;
import aegis.game;

namespace
{
/// @brief The gameplay scene's pause menu, on the canvas that shows it (hidden, modal). The input action 'action'
///        shows the canvas and sets the world's time scale to 0; the Button at 'resume', or Escape on the canvas
///        (CanvasCancelled), hides it and sets the time scale to the Slider's at 'timeScale'. The CheckBox at
///        'showHint' shows or hides the control at 'hint' on the canvas of the entity 'hud' names.
/// @note The canvas is shown and hidden through UiCanvas::visible, so its tree and the controls in it stay.
class PauseMenu : public aegis::scripting::Script
{
public:
    std::string action{ "Pause" };                   // A registered field
    aegis::EntityRef hud;                            // The HUD's canvas, a registered field
    std::string hint{ "Hud/Hint" };                  // A control path on the HUD's canvas, a registered field
    std::string resume{ "Menu/Items/Resume" };       // A control path, a registered field
    std::string showHint{ "Menu/Items/ShowHint" };   // A control path, a registered field
    std::string timeScale{ "Menu/Items/TimeScale" }; // A control path, a registered field

    void onCreate(aegis::scripting::ScriptContext& context) override
    {
        if (!context.has<aegis::UiCanvas>())
            aegis::log::warn("PauseMenu on '{}' has no UiCanvas to show", context.get<aegis::Name>().name);
    }

    void onUpdate(aegis::scripting::ScriptContext& context, float) override
    {
        if (!context.has<aegis::UiCanvas>())
            return;
        auto& canvas = context.get<aegis::UiCanvas>();

        // The canvas's events of the update before
        bool close{ false };
        for (const auto& pressed : context.events<aegis::ControlPressed>())
            close = close || (pressed.canvas == context.entity() && pressed.path == resume);
        for (const auto& cancelled : context.events<aegis::CanvasCancelled>())
            close = close || cancelled.canvas == context.entity();
        for (const auto& changed : context.events<aegis::ControlValueChanged>())
        {
            if (changed.canvas == context.entity() && changed.path == showHint)
                setHintVisible(context, changed.value != 0.0f);
        }

        if (canvas.visible && close)
        {
            canvas.visible = false;
            context.setTimeScale(resumeScale(canvas));
        }
        // The keys reach scripts only while no canvas has the keyboard, so this sees no Escape while the menu shows
        else if (!canvas.visible && context.input().action(action).pressed())
        {
            canvas.visible = true;
            context.setTimeScale(0.0f);
        }
    }

private:
    // The Slider's value, or 1 without one
    [[nodiscard]] auto resumeScale(aegis::UiCanvas& canvas) const -> float
    {
        auto* tree = canvas.tree();
        const auto* slider = tree ? tree->find<aegis::ui::Slider>(timeScale) : nullptr;
        if (!slider)
        {
            aegis::log::warn("PauseMenu has no Slider at '{}', so it resumes at a time scale of 1", timeScale);
            return 1.0f;
        }
        return slider->value();
    }

    void setHintVisible(aegis::scripting::ScriptContext& context, bool visible) const
    {
        auto& registry = context.registry();
        const auto entity = context.find(hud);
        auto* tree = entity && registry.has<aegis::UiCanvas>(entity) ? registry.get<aegis::UiCanvas>(entity).tree() : nullptr;
        if (auto* control = tree ? tree->find(hint) : nullptr)
            control->setVisible(visible);
        else
            aegis::log::warn("PauseMenu finds no control '{}' on the HUD's canvas to show or hide", hint);
    }
};
}

namespace examples
{
auto registerPauseMenu(aegis::reflect::TypeRegistry& types) -> std::expected<void, aegis::reflect::Error>
{
    return aegis::scripting::registerScript<PauseMenu>(types, "PauseMenu").and_then([](auto builder) {
        return builder.field("action", &PauseMenu::action)
            .field("hud", &PauseMenu::hud)
            .field("hint", &PauseMenu::hint)
            .field("resume", &PauseMenu::resume)
            .field("showHint", &PauseMenu::showHint)
            .field("timeScale", &PauseMenu::timeScale)
            .status();
    });
}
}
