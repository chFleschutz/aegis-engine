// What the unit tests of several modules share: the capture of logged warnings and the folder a test writes its
// files into. The module is no engine module, so its name has no `aegis.` prefix (tools/check-imports-linked.py
// reads those).
export module test_support;

import std;

export namespace test_support
{
/// @brief Keeps the warnings logged while it lives (log::Level::Warn only). It replaces the log's sink (log::setSink),
///        so nothing reaches stderr meanwhile, and restores stderr at the end: one at a time.
class LogCapture
{
public:
    LogCapture();
    LogCapture(const LogCapture&) = delete;
    auto operator=(const LogCapture&) -> LogCapture& = delete;
    ~LogCapture();

    /// @brief Whether a warning contains 'text'.
    [[nodiscard]] auto mentions(std::string_view text) const -> bool;
    /// @brief How many warnings contain 'text'.
    [[nodiscard]] auto count(std::string_view text) const -> std::size_t;

    std::vector<std::string> warnings; ///< Their texts, in the order they were logged
};

/// @brief A new folder under the temp directory, removed with everything in it at the end. Its name is 'prefix', the
///        steady clock's time and a count of this process's folders ("aegis-prefs-<time>-<count>").
class TempFolder
{
public:
    explicit TempFolder(std::string_view prefix);
    TempFolder(const TempFolder&) = delete;
    auto operator=(const TempFolder&) -> TempFolder& = delete;
    ~TempFolder();

    [[nodiscard]] auto path() const -> const std::filesystem::path& { return m_path; }

private:
    std::filesystem::path m_path;
};
}
