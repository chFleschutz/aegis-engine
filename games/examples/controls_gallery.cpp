#include <aegis/reflect/field.h>

import std;
import aegis.game;

namespace ui = aegis::ui;

namespace examples
{
/// @brief Plays the controls gallery (scenes/controls.scene) on its entity's canvas: fills the ItemList at 'items' with
///        itemCount items, and writes into the Label at 'status' the last event of the LineEdit at 'name' (the submitted
///        text), the OptionButton at 'quality' (the picked option) or the list (the activated item), with the count of
///        the W presses its input saw: W typed into the text field must not reach it.
class ControlsGallery : public aegis::Script
{
public:
    // Control paths
    AEGIS_FIELD(name) std::string name{ "Fields/Form/Name" };
    AEGIS_FIELD(quality) std::string quality{ "Fields/Form/Quality" };
    AEGIS_FIELD(items) std::string items{ "Fields/Form/Items" };
    AEGIS_FIELD(status) std::string status{ "Fields/Form/Status" };

    void onUpdate(float) override
    {
        auto* list = ui::find<ui::ItemList>(entity(), items);
        if (list && std::cmp_not_equal(list->items().size(), itemCount))
            fill(*list);

        if (input().keyPressed(aegis::Key::W))
            ++m_wPresses;
        if (const auto submitted = ui::textSubmitted(entity(), name))
            m_last = std::format("Name: {}", *submitted);
        if (const auto picked = ui::valueChanged(entity(), quality))
        {
            const auto* options = ui::find<ui::OptionButton>(entity(), quality);
            const auto index = static_cast<std::size_t>(*picked);
            if (options && index < options->items().size())
                m_last = std::format("Quality: {}", options->items()[index]);
        }
        if (const auto activated = ui::itemActivated(entity(), items))
        {
            const auto index = static_cast<std::size_t>(*activated);
            if (list && index < list->items().size())
                m_last = std::format("Item: {}", list->items()[index]);
        }
        if (auto* label = ui::find<ui::Label>(entity(), status))
            label->setText(std::format("{} | W presses: {}", m_last, m_wPresses));
    }

private:
    // Enough that only a list that lays out the visible rows alone keeps up
    static constexpr std::int32_t itemCount{ 10'000 };

    static void fill(ui::ItemList& list)
    {
        std::vector<std::string> filled;
        filled.reserve(itemCount);
        for (std::int32_t index = 1; index <= itemCount; ++index)
            filled.push_back(std::format("Item {:05}", index));
        list.setItems(std::move(filled));
    }

    std::string m_last{ "Nothing yet" };
    std::uint32_t m_wPresses{ 0 };
};

void registerControlsGallery(aegis::GameTypes& types)
{
    types.script<ControlsGallery>("ControlsGallery");
}
}
