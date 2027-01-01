#include <aegis/reflect/field.h>

import std;
import aegis.game;

namespace ui = aegis::ui;

namespace examples
{
/// @brief Counts the presses of the Button at 'button' on its entity's canvas, and writes "Pressed: <n>" into the
///        Label at 'label' after each, in the update after the press (several in one update count as one)
class PressCounter : public aegis::Script
{
public:
    // Control paths
    AEGIS_FIELD(button) std::string button{ "Panel/Press" };
    AEGIS_FIELD(label) std::string label{ "Panel/Count" };

    static void describe(auto& type) { type.template needs<aegis::UiCanvas>(); }

    void onUpdate(float) override
    {
        if (!ui::pressed(entity(), button))
            return;
        ++m_count;
        if (auto* count = ui::find<ui::Label>(entity(), label))
            count->setText(std::format("Pressed: {}", m_count));
    }

private:
    std::uint32_t m_count{ 0 };
};

void registerPressCounter(aegis::GameTypes& types)
{
    types.script<PressCounter>("PressCounter");
}
}
