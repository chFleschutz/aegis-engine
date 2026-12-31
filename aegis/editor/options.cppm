export module aegis.editor:options;
import std;
import aegis.engine;

export namespace aegis::editor
{
/// @brief The editor's command-line options, which the launcher leaves to the shell (AppDesc::shellOptions). They set
///        up a test or a screenshot.
struct EditorOptions
{
    /// @brief --editor-panels all: open every docked panel at startup (not the ImGui demo) and pin the drawer panels.
    bool allPanels{ false };
    /// @brief --editor-panels <name>,<name>...: pin these drawer panels (Panel::name()) at startup, the first one in
    ///        front of its dock node; empty for none. The shell checks the names, which it knows (EditorShell::onStartup).
    std::vector<std::string> panels;
    /// @brief --editor-select <name>: select the first entity of that Name once the scene has loaded; empty selects none.
    std::string select;
    /// @brief --editor-play: enter play after the first frame.
    bool play{ false };
    /// @brief --editor-stop <frames>: stop play, as a click on Stop does, once it has run that many frames (at least 1).
    std::optional<int> stopAfter;
    /// @brief --editor-full-viewport: start in full viewport.
    bool fullViewport{ false };
    /// @brief --editor-fold: start with the right column folded into the side rail and the Inspector in its flyout.
    bool fold{ false };
    /// @brief --editor-check-stats: check that during play the statistics count the play world (StatisticsCheck).
    bool checkStats{ false };
    /// @brief --editor-check-graph: check that the frame graph was built once, before the first frame: the viewport's
    ///        view the first frame asks for is the one onStartup named (Viewport::firstView). In a run in which an asset
    ///        editor's preview got a view, exactly twice: once more for the view that joined.
    bool checkGraph{ false };
    /// @brief --editor-edit-ui <path>: open the UI document at this asset path on the first frame and enter UI mode on
    ///        the canvas that shows it; the run fails if it isn't a UI document or no canvas shows it. Empty for none.
    std::string editUi;
    /// @brief --editor-edit-skeleton <asset id>: show this skeleton (a model file's Skeleton part, by its 16-digit ID) in its
    ///        asset editor from the first frame; the run fails unless the editor showed it with its joints. None for none.
    std::optional<std::uint64_t> editSkeleton;
    /// @brief --editor-edit-asset <path or asset id>: open the asset at this asset path, or with this 16-digit ID (a part of
    ///        a file), in its asset editor on the first frame; the run fails if it is no asset of the project, nothing opens it or its editor never showed it (a material's, a
    ///        model's or a mesh's: its preview, with something drawn). That frame waits for the assets the editor asks for.
    ///        As typed; empty for none.
    std::string editAsset;
    /// @brief The asset ID editAsset is; none for a path.
    std::optional<std::uint64_t> editAssetId;
    /// @brief --editor-inspect <full name>: preview this frame-graph texture ("Main/Normal", "ShadowAtlas") in the Renderer
    ///        panel, pinned in front, from the start; the run fails unless the preview showed it. Empty for none.
    std::string inspect;
    /// @brief --editor-no-timings: leave the frame rate and the CPU and GPU times out of the status bar, which change
    ///        every run, so a screenshot of the editor repeats (a reference image).
    bool noTimings{ false };
};

/// @brief The editor's options for the help text (helpText's 'shellOptions').
inline constexpr std::array optionsHelp{
    OptionHelp{ "--editor-panels all", "Open every docked panel at startup and pin the drawer panels." },
    OptionHelp{ "--editor-panels <names>", "Pin these drawer panels at startup, the first one in front (a test;\ncomma-separated, e.g. Statistics,Profiler)." },
    OptionHelp{ "--editor-select <name>", "Select the first entity of this name once the scene has loaded." },
    OptionHelp{ "--editor-play", "Enter play after the first frame." },
    OptionHelp{ "--editor-stop <frames>", "Stop play once it has run this many frames (a test, with --editor-play)." },
    OptionHelp{ "--editor-full-viewport", "Start in full viewport." },
    OptionHelp{ "--editor-fold", "Start with the right column folded into the side rail and the Inspector\nin its flyout." },
    OptionHelp{ "--editor-check-stats", "Check that during play the statistics count the play world (a test,\nwith --editor-play)." },
    OptionHelp{ "--editor-edit-ui <path>", "Open the UI document at this asset path and edit it in UI mode on the\ncanvas that shows it (a test)." },
    OptionHelp{ "--editor-edit-skeleton <id>", "Open the skeleton with this asset ID (16 hex digits) in its editor (a test)." },
    OptionHelp{ "--editor-edit-asset <asset>", "Open the asset at this asset path, or with this asset ID (16 hex digits),\nin its editor (a test)." },
    OptionHelp{ "--editor-check-graph", "Check that the frame graph is built once, before the first frame, and once\nmore only for an asset editor's preview (a test)." },
    OptionHelp{ "--editor-inspect <name>", "Preview this frame-graph texture (its full name, e.g. Main/Normal) in the\nRenderer panel, pinned in front (a test)." },
    OptionHelp{ "--editor-no-timings", "Leave the frame rate and the CPU and GPU times out of the status bar\n(a reference image)." },
};

/// @brief Reads the editor's options.
/// @return EngineErrorCode::InvalidArguments naming the first option that is unknown, lacks its value or has one it
///         doesn't take.
[[nodiscard]] auto parseOptions(std::span<const ShellOption> options) -> std::expected<EditorOptions, EngineError>;
}
