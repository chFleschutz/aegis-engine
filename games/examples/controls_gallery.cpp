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

    void onCreate(aegis::scripting::ScriptContext& context) override
    {
        if (!context.has<aegis::UiCanvas>())
            aegis::log::warn("ControlsGallery on '{}' has no UiCanvas to play", context.get<aegis::Name>().name);
    }

    void onUpdate(aegis::scripting::ScriptContext& context, float) override
    {
        // The tree of this frame: another document, or a hot reload, makes a new one
        auto* tree = context.has<aegis::UiCanvas>() ? context.get<aegis::UiCanvas>().tree() : nullptr;
        if (!tree)
            return;
        auto* list = tree->find<aegis::ui::ItemList>(items);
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
        const auto entity = context.entity();
        for (const auto& submitted : context.events<aegis::ControlTextSubmitted>())
        {
            if (submitted.canvas == entity && submitted.path == name)
                m_last = std::format("Name: {}", submitted.text);
        }
        for (const auto& picked : context.events<aegis::ControlValueChanged>())
        {
            const auto* options = picked.canvas == entity && picked.path == quality ? tree->find<aegis::ui::OptionButton>(quality) : nullptr;
            const auto index = static_cast<std::size_t>(picked.value);
            if (options && index < options->items().size())
                m_last = std::format("Quality: {}", options->items()[index]);
        }
        for (const auto& activated : context.events<aegis::ControlItemActivated>())
        {
            const auto index = static_cast<std::size_t>(activated.index);
            if (activated.canvas == entity && activated.path == items && list && index < list->items().size())
                m_last = std::format("Item: {}", list->items()[index]);
        }
        if (auto* label = tree->find<aegis::ui::Label>(status); label && label->text() != text())
            label->setText(text());
    }

private:
    [[nodiscard]] auto text() const -> std::string { return std::format("{} | W presses: {}", m_last, m_wPresses); }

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
