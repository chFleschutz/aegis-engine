import std;
import aegis.game;

namespace
{
/// @brief Counts the presses of the Button at 'button' on its entity's canvas, and writes "Pressed: <n>" into the
///        Label at 'label' after each, in the update after the press (several in one update count as one)
class PressCounter : public aegis::scripting::Script
{
public:
    std::string button{ "Panel/Press" }; // A control path, a registered field
    std::string label{ "Panel/Count" };  // A control path, a registered field

    void onCreate(aegis::scripting::ScriptContext& context) override
    {
        if (!context.has<aegis::UiCanvas>())
            aegis::log::warn("PressCounter on '{}' has no UiCanvas to count on", context.get<aegis::Name>().name);
    }

    void onUpdate(aegis::scripting::ScriptContext& context, float) override
    {
        if (!aegis::ui::pressed(context.entity(), button))
            return;
        ++m_count;
        if (auto* count = aegis::ui::find<aegis::ui::Label>(context.entity(), label))
            count->setText(std::format("Pressed: {}", m_count));
    }

private:
    std::uint32_t m_count{ 0 };
};
}

namespace examples
{
auto registerPressCounter(aegis::reflect::TypeRegistry& types) -> std::expected<void, aegis::reflect::Error>
{
    return aegis::scripting::registerScript<PressCounter>(types, "PressCounter").and_then([](auto builder) {
        return builder.field("button", &PressCounter::button).field("label", &PressCounter::label).status();
    });
}
}
