import std;
import aegis.game;
import aegis.platform; // The keys, which aegis.game doesn't name

namespace
{
// The items the gallery's list holds: enough that only a list that lays out the visible rows alone keeps up
constexpr std::int32_t galleryItemCount{ 10'000 };

/// @brief Plays the controls gallery (scenes/controls.scene) on its entity's canvas: fills the ItemList at 'items' with
///        galleryItemCount items, and writes into the Label at 'status' the last event of the LineEdit at 'name' (the
///        submitted text), the OptionButton at 'quality' (the picked option) or the list (the activated item), with
///        the count of the W presses its input saw: W typed into the text field must not reach it.
class ControlsGallery : public aegis::scripting::Script
{
public:
    std::string name{ "Fields/Form/Name" };       // Control paths, registered fields
    std::string quality{ "Fields/Form/Quality" }; //
    std::string items{ "Fields/Form/Items" };     //
    std::string status{ "Fields/Form/Status" };   //

    void onUpdate(aegis::scripting::ScriptContext& context, float) override
    {
        const auto canvas = context.entity();
        auto* list = aegis::ui::find<aegis::ui::ItemList>(canvas, items);
        if (list && std::cmp_not_equal(list->items().size(), galleryItemCount))
        {
            std::vector<std::string> filled;
            filled.reserve(galleryItemCount);
            for (std::int32_t index = 1; index <= galleryItemCount; ++index)
                filled.push_back(std::format("Item {:05}", index));
            list->setItems(std::move(filled));
        }

        if (context.input().keyPressed(aegis::platform::Key::W))
            ++m_wPresses;
        if (const auto submitted = aegis::ui::textSubmitted(canvas, name))
            m_last = std::format("Name: {}", *submitted);
        if (const auto picked = aegis::ui::valueChanged(canvas, quality))
        {
            const auto* options = aegis::ui::find<aegis::ui::OptionButton>(canvas, quality);
            const auto index = static_cast<std::size_t>(*picked);
            if (options && index < options->items().size())
                m_last = std::format("Quality: {}", options->items()[index]);
        }
        if (const auto activated = aegis::ui::itemActivated(canvas, items))
        {
            const auto index = static_cast<std::size_t>(*activated);
            if (list && index < list->items().size())
                m_last = std::format("Item: {}", list->items()[index]);
        }
        if (auto* label = aegis::ui::find<aegis::ui::Label>(canvas, status))
            label->setText(std::format("{} | W presses: {}", m_last, m_wPresses));
    }

private:
    std::string m_last{ "Nothing yet" };
    std::uint32_t m_wPresses{ 0 };
};
}

namespace examples
{
auto registerControlsGallery(aegis::reflect::TypeRegistry& types) -> std::expected<void, aegis::reflect::Error>
{
    return aegis::scripting::registerScript<ControlsGallery>(types, "ControlsGallery").and_then([](auto builder) {
        return builder.field("name", &ControlsGallery::name)
            .field("quality", &ControlsGallery::quality)
            .field("items", &ControlsGallery::items)
            .field("status", &ControlsGallery::status)
            .status();
    });
}
}
