module;

#include <imgui.h>
#include <imgui_internal.h> // The hovered item, the queued input
#include <imgui_test_hooks.h>

module aegis.test;

import std;
import aegis.editor;
import aegis.engine;
import aegis.math;
import aegis.render_graph;
import aegis.render_passes;
import aegis.world;
import :editor_driver;

namespace aegis::test
{
namespace
{
constexpr int dragMoves{ 4 }; // The frames a drag takes from one item to the other

// 'text' without the icon it starts with (a glyph of the private use area, where Lucide's are) and the spaces after it.
auto withoutIcon(std::string_view text) -> std::string_view
{
    const auto byte = [&](std::size_t i) { return static_cast<unsigned char>(text[i]); };
    // U+E000 to U+F8FF: EE 80 80 to EF A3 BF
    while (text.size() >= 3 && (byte(0) == 0xEE || (byte(0) == 0xEF && byte(1) <= 0xA3)))
    {
        text.remove_prefix(3);
        text.remove_prefix(std::min(text.find_first_not_of(' '), text.size()));
    }
    return text;
}

#ifdef IMGUI_ENABLE_TEST_ENGINE
// A label or window title as a script names it: the ID after "###", which stands for the whole label, or what shows,
// without its icon, or the ID after "##" when nothing shows.
auto plainName(std::string_view label) -> std::string_view
{
    if (const auto id = label.find("###"); id != std::string_view::npos)
        return label.substr(id + 3);
    const auto id = label.find("##");
    const auto shown = withoutIcon(label.substr(0, id));
    return shown.empty() && id != std::string_view::npos ? label.substr(id + 2) : shown;
}

// The window as a script names it: a popup or menu, whose own name is an ID, is "Popup".
auto windowName(const ImGuiWindow& window) -> std::string
{
    const ImGuiWindow& root = window.RootWindow ? *window.RootWindow : window;
    const std::string_view name{ root.Name };
    // A menu's is "<label>###Menu_00"
    if ((root.Flags & ImGuiWindowFlags_ChildMenu) != 0 || ((root.Flags & ImGuiWindowFlags_Popup) != 0 && name.starts_with("##")))
        return "Popup";
    return std::string{ plainName(name) };
}

// ImGuiItemHook: keeps what ImGui reports of an item in the EditorItems of the context's driver.
void keepItem(ImGuiContext& context, ImGuiID id, const ImRect* rect, const char* label)
{
    const ImGuiWindow* window = context.CurrentWindow;
    if (!context.TestEngine || !window || id == window->ID) // A window reports itself as an item too
        return;
    auto& item = static_cast<EditorItems*>(context.TestEngine)->at(id);
    if (item.window.empty())
        item.window = windowName(*window);
    if (rect)
    {
        ImRect shown = *rect;
        shown.ClipWithFull(window->ClipRect);
        item.inView = shown.GetWidth() > 0.0f && shown.GetHeight() > 0.0f;
        item.x = std::floor(shown.GetCenter().x); // As ImGui keeps the mouse's position
        item.y = std::floor(shown.GetCenter().y);
        item.disabled = (context.LastItemData.ItemFlags & ImGuiItemFlags_Disabled) != 0;
    }
    if (const auto name = label ? plainName(label) : std::string_view{}; !name.empty())
        item.name = std::format("{}/{}", item.window, name);
}

// Names the close buttons of the windows, which ImGui reports without a label: a docked window's is on its tab, with the
// same ID as on a title bar.
void nameCloseButtons(EditorItems& items)
{
    static constexpr const char* label{ "#CLOSE" };
    for (const ImGuiWindow* window : ImGui::GetCurrentContext()->Windows)
    {
        if (window->Active && window->RootWindow == window)
            items.name(ImHashStr(label, 0, window->ID), windowName(*window), label);
    }
}
#endif

// The modifiers and the key of 'chord' go down or up.
void feedChord(ImGuiKeyChord chord, bool down)
{
    auto& io = ImGui::GetIO();
    for (const auto modifier : { ImGuiMod_Ctrl, ImGuiMod_Shift, ImGuiMod_Alt, ImGuiMod_Super })
    {
        if ((chord & modifier) != 0)
            io.AddKeyEvent(modifier, down);
    }
    io.AddKeyEvent(static_cast<ImGuiKey>(chord & ~ImGuiMod_Mask_), down);
}

void releaseMouse()
{
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
}

// The input that presses the button where the mouse is. The second click of a double click must count as such however long
// the frames take, and a single one never, however soon after the last it comes.
void addPress(std::vector<EditorScript::Input>& inputs, bool second)
{
    inputs.emplace_back([second] {
        auto& io = ImGui::GetIO();
        io.MouseDoubleClickTime = second ? std::numeric_limits<float>::max() : 0.0f;
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    });
}

// The inputs of a click where the mouse is, 'second' as in addPress.
void addClick(std::vector<EditorScript::Input>& inputs, bool second)
{
    addPress(inputs, second);
    inputs.emplace_back(releaseMouse);
}

// The inputs that press the button where the mouse is and move it by 'way' over a few frames.
auto holdInputs(const ImVec2& way) -> std::vector<EditorScript::Input>
{
    std::vector<EditorScript::Input> inputs;
    addPress(inputs, false);
    const ImVec2 start = ImGui::GetIO().MousePos;
    for (int i = 1; i <= dragMoves; ++i)
    {
        const float part = static_cast<float>(i) / static_cast<float>(dragMoves);
        inputs.emplace_back([position = ImVec2{ start.x + way.x * part, start.y + way.y * part }] {
            ImGui::GetIO().AddMousePosEvent(position.x, position.y);
        });
    }
    return inputs;
}

// The inputs that press the button on 'from' and move the mouse to 'to' over a few frames; the error is what they wait for.
auto holdInputs(EditorDriver& editor, std::string_view from, std::string_view to) -> std::expected<std::vector<EditorScript::Input>, std::string>
{
    const auto target = editor.items().find(to);
    if (!target)
        return std::unexpected{ std::format("\"{}\": {}", to, target.error()) };
    if (auto pointed = editor.pointAt(from); !pointed)
        return std::unexpected{ pointed.error() };
    const ImVec2 start = ImGui::GetIO().MousePos;
    return holdInputs(ImVec2{ (*target)->x - start.x, (*target)->y - start.y });
}
}

EditorScript::EditorScript(std::string name) :
    m_name{ std::move(name) }
{
}

auto EditorScript::add(std::string text, std::string item, decltype(Step::begin) begin, bool once) -> EditorScript&
{
    m_steps.push_back({ .text = std::move(text), .item = std::move(item), .begin = std::move(begin), .once = once });
    return *this;
}

auto EditorScript::click(std::string item) -> EditorScript&
{
    return add(std::format("click \"{}\"", item), item, [item](EditorDriver& editor) {
        return editor.pointAt(item).transform([] {
            std::vector<Input> inputs;
            addClick(inputs, false);
            return inputs;
        });
    });
}

auto EditorScript::doubleClick(std::string item) -> EditorScript&
{
    return add(std::format("double click \"{}\"", item), item, [item](EditorDriver& editor) {
        return editor.pointAt(item).transform([] {
            std::vector<Input> inputs;
            addClick(inputs, false);
            addClick(inputs, true);
            return inputs;
        });
    });
}

auto EditorScript::drag(std::string from, std::string to) -> EditorScript&
{
    return add(std::format("drag \"{}\" to \"{}\"", from, to), from, [from, to](EditorDriver& editor) {
        return holdInputs(editor, from, to).transform([](std::vector<Input> inputs) {
            inputs.emplace_back(releaseMouse);
            return inputs;
        });
    });
}

auto EditorScript::hold(std::string from, std::string to) -> EditorScript&
{
    return add(std::format("hold \"{}\" and move to \"{}\"", from, to), from, [from, to](EditorDriver& editor) { return holdInputs(editor, from, to); });
}

auto EditorScript::holdAt(std::string what, Where where, math::Float2 by) -> EditorScript&
{
    return add(std::format("hold {} and move by {}, {}", what, by.x, by.y), {}, [where = std::move(where), by](EditorDriver& editor) -> std::expected<std::vector<Input>, std::string> {
        const auto point = where(editor);
        if (!point)
            return std::unexpected{ std::string{ "it is nowhere in the window" } };
        return editor.pointAt(*point, 0).transform([by] { return holdInputs(ImVec2{ by.x, by.y }); });
    });
}

auto EditorScript::release() -> EditorScript&
{
    return add("release", {}, [](EditorDriver&) -> std::expected<std::vector<Input>, std::string> {
        if (!ImGui::GetIO().MouseDown[ImGuiMouseButton_Left])
            return std::unexpected{ std::string{ "the mouse button is not down" } };
        return std::vector<Input>{ releaseMouse };
    });
}

auto EditorScript::press(int chord) -> EditorScript&
{
    // ImGui's own text for a chord needs a context, which a script is written before
    std::string text{ "press " };
    for (const auto& [modifier, name] : { std::pair{ ImGuiMod_Ctrl, "Ctrl+" }, std::pair{ ImGuiMod_Shift, "Shift+" }, std::pair{ ImGuiMod_Alt, "Alt+" } })
        text += (chord & modifier) != 0 ? name : "";
    text += ImGui::GetKeyName(static_cast<ImGuiKey>(chord & ~ImGuiMod_Mask_));
    return add(std::move(text), {}, [chord](EditorDriver&) {
        return std::vector<Input>{ [chord] { feedChord(chord, true); }, [chord] { feedChord(chord, false); } };
    });
}

auto EditorScript::type(std::string text) -> EditorScript&
{
    return add(std::format("type \"{}\"", text), {}, [text](EditorDriver& editor) -> std::expected<std::vector<Input>, std::string> {
        if (!editor.typing())
            return std::unexpected{ std::string{ "no text field has the keyboard" } };
        return std::vector<Input>{ [text] { ImGui::GetIO().AddInputCharactersUTF8(text.c_str()); } };
    });
}

auto EditorScript::expect(std::string what, Predicate holds) -> EditorScript&
{
    return add(std::format("expect: {}", what), {}, [holds = std::move(holds)](EditorDriver& editor) -> std::expected<std::vector<Input>, std::string> {
        if (!holds(editor))
            return std::unexpected{ std::string{ "it is not so" } };
        return std::vector<Input>{};
    });
}

auto EditorScript::act(std::string what, Action action) -> EditorScript&
{
    const auto begin = [action = std::move(action)](EditorDriver& editor) {
        return action(editor).transform([] { return std::vector<Input>{}; });
    };
    return add(std::format("act: {}", what), {}, begin, true);
}

void EditorItems::clear()
{
    m_items.clear();
    m_index.clear();
}

auto EditorItems::at(std::uint32_t id) -> Item&
{
    const auto [found, added] = m_index.try_emplace(id, m_items.size());
    if (added)
        m_items.push_back({ .id = id });
    return m_items[found->second];
}

void EditorItems::name(std::uint32_t id, std::string_view window, std::string_view label)
{
    const auto found = m_index.find(id);
    if (found == m_index.end())
        return;
    auto& item = m_items[found->second];
    item.window = window; // ImGui reports a tab's button as the dock node's
    item.name = std::format("{}/{}", window, label);
}

auto EditorItems::count(std::string_view name) const -> std::size_t
{
    return static_cast<std::size_t>(std::ranges::count(m_items, name, &Item::name));
}

auto EditorItems::find(std::string_view name) const -> std::expected<const Item*, std::string>
{
    const auto found = std::ranges::find(m_items, name, &Item::name);
    if (found == m_items.end())
        return std::unexpected{ std::string{ "there is no such item" } };
    if (const auto same = count(name); same > 1)
        return std::unexpected{ std::format("{} items have this name", same) };
    if (!found->inView)
        return std::unexpected{ std::string{ "the item is out of view" } };
    return &*found;
}

auto EditorItems::describeWindow(std::string_view name) const -> std::string
{
    std::string_view window;
    for (const auto& item : m_items)
    {
        if (item.window.size() > window.size() && name.starts_with(item.window) && name.substr(item.window.size()).starts_with('/'))
            window = item.window;
    }
    if (window.empty())
        return "its window is not open, or has no items";
    std::string names;
    for (const auto& item : m_items)
    {
        if (item.window == window && !item.name.empty())
            names += std::format("{}\"{}\"{}", names.empty() ? "" : ", ", item.name, item.inView ? "" : " (out of view)");
    }
    return names.empty() ? std::format("the window \"{}\" has no named items", window) : std::format("the window \"{}\" has {}", window, names);
}

auto EditorItems::nameOf(std::uint32_t id) const -> std::string
{
    const auto found = m_index.find(id);
    if (found == m_index.end())
        return "no item";
    const auto& item = m_items[found->second];
    return item.name.empty() ? std::format("an item of \"{}\" without a name", item.window) : std::format("\"{}\"", item.name);
}

auto EditorDriver::available() -> bool
{
#ifdef IMGUI_ENABLE_TEST_ENGINE
    return true;
#else
    return false;
#endif
}

EditorDriver::EditorDriver(const EditorScript& script, std::expected<void, std::string>& outcome) :
    m_script{ script },
    m_outcome{ outcome }
{
    m_outcome = std::unexpected{ std::string{ "the run ended before the script" } };
}

auto EditorDriver::onStartup(Engine& engine, ShellReply& first) -> std::expected<void, EngineError>
{
    m_types = &engine.types();
    if (auto started = m_shell.onStartup(engine, first); !started)
        return started; // onShutdown doesn't run then
#ifdef IMGUI_ENABLE_TEST_ENGINE
    auto& context = *ImGui::GetCurrentContext();
    context.TestEngineHookItems = true;
    context.TestEngine = &m_items;
    GImGuiItemHook = keepItem;
#endif
    return {};
}

void EditorDriver::onFrame(FrameContext& frame)
{
    m_items.clear();
    m_shell.onFrame(frame);
#ifdef IMGUI_ENABLE_TEST_ENGINE
    nameCloseButtons(m_items);
#endif
    if (!m_finished)
        advance(frame.engine);
}

void EditorDriver::onQuitRequested(FrameContext& frame, world::World& world)
{
    m_shell.onQuitRequested(frame, world);
}

auto EditorDriver::canClose() -> bool
{
    return m_shell.canClose();
}

void EditorDriver::buildGraph(render_graph::GraphBuilder& graph, const render_passes::DefaultPassesDesc& desc, const render_passes::ViewContext& view)
{
    m_shell.buildGraph(graph, desc, view);
}

void EditorDriver::onShutdown()
{
#ifdef IMGUI_ENABLE_TEST_ENGINE
    GImGuiItemHook = nullptr;
    auto& context = *ImGui::GetCurrentContext();
    context.TestEngineHookItems = false;
    context.TestEngine = nullptr;
#endif
    m_shell.onShutdown();
}

auto EditorDriver::typing() const -> bool
{
    return ImGui::GetIO().WantTextInput;
}

auto EditorDriver::title(std::string_view window) const -> std::string
{
    const ImGuiWindow* found = ImGui::FindWindowByName(editor::windowName(window).c_str());
    if (!found || !found->Active)
        return {};
    const std::string_view label{ found->Name };
    return std::string{ withoutIcon(label.substr(0, label.find("##"))) };
}

auto EditorDriver::pointAt(std::string_view item) -> std::expected<void, std::string>
{
    const auto found = m_items.find(item);
    if (!found)
        return std::unexpected{ found.error() };
    if ((*found)->disabled)
        return std::unexpected{ std::string{ "the item is disabled" } };
    // Where it is now: what the last step did may still move it
    return pointAt(math::Float2{ (*found)->x, (*found)->y }, (*found)->id);
}

auto EditorDriver::pointAt(const math::Float2& point, std::uint32_t item) -> std::expected<void, std::string>
{
    const ImVec2 target{ std::floor(point.x), std::floor(point.y) }; // As ImGui keeps the mouse's position
    auto& io = ImGui::GetIO();
    const bool there = io.MousePos.x == target.x && io.MousePos.y == target.y;
    io.AddMousePosEvent(target.x, target.y);
    const auto hovered = ImGui::GetCurrentContext()->HoveredId;
    if (!there || hovered != item)
        return std::unexpected{ std::format("the mouse is over {} there", m_items.nameOf(hovered)) };
    return {};
}

void EditorDriver::advance(Engine& engine)
{
    if (!ImGui::GetCurrentContext()->InputEventsQueue.empty())
        return; // ImGui takes some input over several frames
    if (!m_inputs.empty())
    {
        m_inputs.front()();
        m_inputs.pop_front();
        return;
    }

    const auto steps = m_script.steps();
    if (m_step == steps.size())
    {
        m_outcome.emplace();
        m_finished = true;
        engine.quit();
        return;
    }

    auto begun = steps[m_step].begin(*this);
    if (begun)
    {
        m_inputs.insert(m_inputs.end(), std::make_move_iterator(begun->begin()), std::make_move_iterator(begun->end()));
        if (!m_inputs.empty())
            m_inputs.emplace_back([] {}); // A frame at rest: what the last input did shows in the next step's items
        ++m_step;
        m_waited = 0;
        return;
    }
    const auto& step = steps[m_step];
    const auto now = std::chrono::steady_clock::now();
    if (m_waited++ == 0)
        m_waitStart = now;
    const auto waited = now - m_waitStart;
    if (!step.once && (m_waited < maxWait || waited < maxWaitTime))
        return;
    const auto wait = step.once ? std::string{} : std::format(" after {} frames and {:.1f} s", m_waited, std::chrono::duration<double>{ waited }.count());
    m_outcome = std::unexpected{ std::format("step {} of {}, {}: {}{}{}", m_step + 1, steps.size(), step.text, begun.error(), wait,
        step.item.empty() ? "" : std::format("; {}", m_items.describeWindow(step.item))) };
    m_finished = true;
    engine.quit();
}
}
