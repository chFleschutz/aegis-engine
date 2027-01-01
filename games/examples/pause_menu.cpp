#include <aegis/reflect/field.h>

import std;
import aegis.game;

namespace ui = aegis::ui;

namespace examples
{
/// @brief The gameplay scene's pause menu, on the canvas that shows it (hidden, modal). The input action 'action'
///        shows the canvas and sets the world's time scale to 0; the Button at 'resume', or Escape on the canvas,
///        hides it and sets the time scale to the Slider's at 'timeScale', or to 1 without one. The CheckBox at
///        'showHint' shows or hides the control at 'hint' on the canvas of the entity 'hud' names.
/// @note The canvas is shown and hidden through UiCanvas::visible, so its tree and the controls in it stay.
class PauseMenu : public aegis::Script
{
public:
    AEGIS_FIELD(action) std::string action{ "Pause" };
    AEGIS_FIELD(hud) aegis::EntityRef hud; // The HUD's canvas
    // Control paths: 'hint' on the HUD's canvas, the others on the menu's
    AEGIS_FIELD(hint) std::string hint{ "Hud/Hint" };
    AEGIS_FIELD(resume) std::string resume{ "Menu/Items/Resume" };
    AEGIS_FIELD(showHint) std::string showHint{ "Menu/Items/ShowHint" };
    AEGIS_FIELD(timeScale) std::string timeScale{ "Menu/Items/TimeScale" };

    static void describe(auto& type) { type.template needs<aegis::UiCanvas>(); }

    void onUpdate(float) override
    {
        if (const auto shown = ui::valueChanged(entity(), showHint))
        {
            if (auto* control = ui::find(find(hud), hint))
                control->setVisible(*shown != 0.0f);
        }

        auto& canvas = entity().get<aegis::UiCanvas>();
        if (canvas.visible && (ui::pressed(entity(), resume) || ui::cancelled(entity())))
        {
            canvas.visible = false;
            const auto* slider = ui::find<ui::Slider>(entity(), timeScale);
            setTimeScale(slider ? slider->value() : 1.0f);
        }
        // A modal canvas keeps every key from scripts, so this sees no Escape while the menu shows
        else if (!canvas.visible && input().action(action).pressed())
        {
            canvas.visible = true;
            setTimeScale(0.0f);
        }
    }
};

void registerPauseMenu(aegis::GameTypes& types)
{
    types.script<PauseMenu>("PauseMenu");
}
}
