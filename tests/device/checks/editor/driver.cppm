// aegis.test:editor_driver: an editor script, the steps of a user at the editor, and the shell that plays one on an
// EditorShell in a headless run (tests/README.md, "Editor scripts"). An implementation partition: only checks/editor/
// imports it. ImGui's types appear only in the .cpp files.
module aegis.test:editor_driver;

import std;
import aegis.editor;
import aegis.engine;
import aegis.math;
import aegis.reflect;
import aegis.render_graph;
import aegis.render_passes;
import aegis.world;

namespace aegis::test
{
class EditorDriver;

// The files of the temporary project the scripts run on (run.cpp), by path in its content folder, and the asset IDs the
// scripts open them by. Each script finds them as written there, whatever the script before it did.
namespace fixture
{
// A camera, a cube "Cube" at the origin, which falls in play, and "Hud", whose UiCanvas shows uiDocumentFile.
inline constexpr std::string_view sceneFile{ "scenes/editor.scene" };
// A PBR material, the cube's, which sets its albedo and its roughness.
inline constexpr std::string_view materialFile{ "materials/red.material" };
inline constexpr std::uint64_t material{ 0x3f9a51c7e20b8d64 };
// The model of tests/assets/skinned_gltf.h, which no scene uses. Its skeleton has the socket "Hat" on the joint "tip".
inline constexpr std::string_view modelFile{ "models/skinned.gltf" };
inline constexpr std::uint64_t model{ 0x81d4b6f05a9c2e37 };
inline constexpr std::uint64_t mesh{ 0x5c0e97a3d8f1426b };
inline constexpr std::uint64_t skeleton{ 0xa672e8190d4bc5f3 };
// A root control with the Button "Start", placed by its offsets.
inline constexpr std::string_view uiDocumentFile{ "ui/hud.ui" };
inline constexpr std::uint64_t uiDocument{ 0x1be8d3705f6ac942 };
}

// What a user does at the editor and must then see, one step per call. A step names an item by its window and its label,
// "Hierarchy/Cube": the label as it shows, without the icon before it, the name the editor gives an item that shows none
// (editor::theme::nameItem), or the ID after "##" of one that has neither. The window is named by its title, an asset
// editor's by editor::assetWindowTitle; an open popup or menu is "Popup". A window's close button, also
// the one on its tab, is "<window>/#CLOSE", ImGui's own ID for it. A step waits until it can act, and fails the script
// once it has waited both EditorDriver::maxWait frames and EditorDriver::maxWaitTime.
class EditorScript
{
public:
    // A frame's input, given to ImGui once the frame's UI is built; the next frame acts on it.
    using Input = std::function<void()>;
    struct Step
    {
        std::string text; // What a failure calls it: `click "Hierarchy/Cube"`
        std::string item; // The item it acts on, whose window's items a failure lists; empty for none
        // Asked once a frame until it returns the step's inputs, one per frame; the error is what the step waits for.
        std::function<std::expected<std::vector<Input>, std::string>(EditorDriver& editor)> begin;
        bool once{ false }; // An error of 'begin' fails the script at once
    };
    using Predicate = std::function<bool(EditorDriver& editor)>;
    using Action = std::function<std::expected<void, std::string>(EditorDriver& editor)>;
    // A point of the editor's window in pixels; none while there is none.
    using Where = std::function<std::optional<math::Float2>(EditorDriver& editor)>;

    explicit EditorScript(std::string name);

    auto click(std::string item) -> EditorScript&;
    auto doubleClick(std::string item) -> EditorScript&;
    // Presses the mouse on 'from', moves it to 'to' over a few frames and releases it there.
    auto drag(std::string from, std::string to) -> EditorScript&;
    // A drag that keeps the button down until release(). Between the two come only steps that leave the mouse alone:
    // press, act and expect.
    auto hold(std::string from, std::string to) -> EditorScript&;
    // A hold of what is no item (the viewport's gizmo), which 'what' names for a failure: it presses the mouse on the point
    // 'where' gives, once no item has the mouse there, and moves it by 'by' pixels.
    auto holdAt(std::string what, Where where, math::Float2 by) -> EditorScript&;
    // Releases the button where the mouse is.
    auto release() -> EditorScript&;
    // A key with its modifiers, an ImGuiKeyChord: press(ImGuiMod_Ctrl | ImGuiKey_Z).
    auto press(int chord) -> EditorScript&;
    // Types 'text' into the text field that has the keyboard.
    auto type(std::string text) -> EditorScript&;
    // 'what' must become true: it says what the script expects, for a failure, and 'holds' checks it.
    auto expect(std::string what, Predicate holds) -> EditorScript&;
    // Calls 'action' once, between two frames' UI: it changes a file, or asks the editor for what no item does
    // (EditorDriver::openAsset, rescan). 'what' says what it does, for a failure; an error it returns fails the script.
    auto act(std::string what, Action action) -> EditorScript&;

    [[nodiscard]] auto name() const -> const std::string& { return m_name; }
    [[nodiscard]] auto steps() const -> std::span<const Step> { return m_steps; }

private:
    auto add(std::string text, std::string item, decltype(Step::begin) begin, bool once = false) -> EditorScript&;

    std::string m_name;
    std::vector<Step> m_steps;
};

// The items ImGui reported in one frame, by window and label.
class EditorItems
{
public:
    struct Item
    {
        std::uint32_t id{ 0 }; // ImGui's
        std::string name;      // "<window>/<label>"; empty while the item has no label
        std::string window;    // As the name has it
        float x{ 0.0f };       // The middle of the part in view
        float y{ 0.0f };
        bool inView{ false }; // Some of it is
        bool disabled{ false };
    };

    void clear();
    // The item 'id', a new one unless it was reported before.
    auto at(std::uint32_t id) -> Item&;
    // Gives the item 'id' of 'window' the label 'label', if it was reported.
    void name(std::uint32_t id, std::string_view window, std::string_view label);

    [[nodiscard]] auto count(std::string_view name) const -> std::size_t;
    // The one item of this name, which must be in view; the error is why there is none.
    [[nodiscard]] auto find(std::string_view name) const -> std::expected<const Item*, std::string>;
    // The named items of the window of the item 'name', for a message. A window's name may hold slashes itself
    // ("Asset/3f9a51c7e20b8d64"), so it is that of the items' windows which 'name' begins with, the longest one.
    [[nodiscard]] auto describeWindow(std::string_view name) const -> std::string;
    // The name of the item 'id', for a message.
    [[nodiscard]] auto nameOf(std::uint32_t id) const -> std::string;

private:
    std::vector<Item> m_items; // As reported
    std::unordered_map<std::uint32_t, std::size_t> m_index;
};

// Plays a script on an EditorShell: each frame it lets the editor build its UI, keeps the items ImGui reports meanwhile
// and gives ImGui the script's next input. The run ends with the script, or at the step that fails.
class EditorDriver final : public Shell
{
public:
    // How long a step waits for what it needs: both must have passed, since a headless frame is much shorter than a
    // rescan of the files or a model's import, and a frame on a software driver much longer than most steps need.
    static constexpr int maxWait{ 60 }; // Frames
    static constexpr std::chrono::seconds maxWaitTime{ 5 };

    // Whether ImGui reports its items in this build (Debug and Development): without them no script can run.
    [[nodiscard]] static auto available() -> bool;

    // 'outcome' gets how the script ended: nothing when every step ran, else the step that failed and why. Both outlive
    // the driver.
    EditorDriver(const EditorScript& script, std::expected<void, std::string>& outcome);

    auto onStartup(Engine& engine, ShellReply& first) -> std::expected<void, EngineError> override;
    void onFrame(FrameContext& frame) override;
    void onQuitRequested(FrameContext& frame, world::World& world) override;
    [[nodiscard]] auto canClose() -> bool override;
    void buildGraph(render_graph::GraphBuilder& graph, const render_passes::DefaultPassesDesc& desc, const render_passes::ViewContext& view) override;
    void onShutdown() override;

    // What a script's predicates read.
    [[nodiscard]] auto context() -> editor::EditorContext& { return m_shell.context(); }
    // The world the panels show: the play world while playing.
    [[nodiscard]] auto registry() -> world::Registry& { return context().world()->registry(); }
    [[nodiscard]] auto types() const -> const reflect::TypeRegistry& { return *m_types; }
    // Where the viewport's image is in the editor's window; none while the viewport is hidden.
    [[nodiscard]] auto viewportImage() const -> std::optional<editor::Viewport::Rect> { return m_shell.viewportImage(); }
    // How many items of this name the editor drew in the last frame. A list draws only the rows in view, and ImGui reports
    // the label only of an item in view.
    [[nodiscard]] auto count(std::string_view item) const -> std::size_t { return m_items.count(item); }
    // Whether a text field has the keyboard.
    [[nodiscard]] auto typing() const -> bool;
    // The title that the window a script calls 'window' shows, without its icon ("red.material*"); empty while it isn't open.
    [[nodiscard]] auto title(std::string_view window) const -> std::string;

    // For act: what the editor does in its next frames.
    // Opens the asset 'id' in its asset editor, or focuses the one open for it.
    void openAsset(std::uint64_t id) { context().requestOpenAsset(id); }
    // Looks for changed files now, and reloads what changed.
    void rescan() { context().requestRescan(); }

    // For the steps: moves the mouse onto the item. It is there once ImGui says that the item has the mouse; the error is
    // why not yet (none of that name, two of them, out of view, disabled, covered).
    auto pointAt(std::string_view item) -> std::expected<void, std::string>;
    // Moves the mouse to 'point', as above, where the item with the ID 'item' must have it, or none for 0.
    auto pointAt(const math::Float2& point, std::uint32_t item) -> std::expected<void, std::string>;
    [[nodiscard]] auto items() const -> const EditorItems& { return m_items; }

private:
    // Gives the next input, or begins the next step once the last one's inputs have acted.
    void advance(Engine& engine);

    editor::EditorShell m_shell;
    const EditorScript& m_script;
    std::expected<void, std::string>& m_outcome;
    const reflect::TypeRegistry* m_types{ nullptr }; // The engine's
    EditorItems m_items;
    std::deque<EditorScript::Input> m_inputs;          // Of the step begun last
    std::size_t m_step{ 0 };                           // The next one to begin
    int m_waited{ 0 };                                 // The frames it has waited
    std::chrono::steady_clock::time_point m_waitStart; // When it began to wait
    bool m_finished{ false };
};

// scripts.cpp: the scripts aegis-test --editor plays, each on a fresh engine with the scene of the files of 'fixture',
// which are in the folder 'content'.
auto editorScripts(const std::filesystem::path& content) -> std::vector<EditorScript>;
}
