import std;
import aegis.game;

namespace
{
/// @brief The gameplay scene's pause menu, on the canvas that shows it (hidden, modal). The input action 'action'
///        shows the canvas and sets the world's time scale to 0; the Button at 'resume', or Escape on the canvas,
///        hides it and sets the time scale to the Slider's at 'timeScale', or to 1 without one. The CheckBox at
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
        const auto menu = context.entity();
        auto& canvas = menu.get<aegis::UiCanvas>();

        if (const auto shown = aegis::ui::valueChanged(menu, showHint))
        {
            if (auto* control = aegis::ui::find(context.find(hud), hint))
                control->setVisible(*shown != 0.0f);
        }

        if (canvas.visible && (aegis::ui::pressed(menu, resume) || aegis::ui::cancelled(menu)))
        {
            canvas.visible = false;
            const auto* slider = aegis::ui::find<aegis::ui::Slider>(menu, timeScale);
            context.setTimeScale(slider ? slider->value() : 1.0f);
        }
        // A modal canvas keeps every key from scripts, so this sees no Escape while the menu shows
        else if (!canvas.visible && context.input().action(action).pressed())
        {
            canvas.visible = true;
            context.setTimeScale(0.0f);
        }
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
