// What the unit tests of several modules share: the capture of logged warnings and the folder a test writes its
// files into; and the rule by which aegis-test compares a frame with its reference image. The module is no engine
// module, so its name has no `aegis.` prefix (tools/check-imports-linked.py reads those).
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

/// @brief Makes a folder that nothing else has: creates the path 'nextPath' returns and asks for another while that
///        fails, as it does for a folder that exists already, whoever made it. The parent folder must exist. Throws
///        std::filesystem::filesystem_error with the last try's error after 100 tries.
[[nodiscard]] auto createNewFolder(const std::function<std::filesystem::path()>& nextPath) -> std::filesystem::path;

/// @brief A new folder under the temp directory (createNewFolder), removed with everything in it at the end. Its name is
///        'prefix', the steady clock's time and a count of this process's folders ("aegis-prefs-<time>-<count>").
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

// The rule a frame matches its reference image by (docs/adr/0010-local-reference-images.md): both limits hold at once.
inline constexpr int visibleDifference{ 8 };         ///< Of 255: a pixel is visible when a channel is off by more
inline constexpr std::size_t maxVisiblePixels{ 48 }; ///< The most visible pixels a matching frame has
inline constexpr double maxRootMeanSquare{ 0.25 };   ///< Over the red, green and blue differences of every pixel

/// @brief How a frame differs from its reference image (compareImages), in red, green and blue; alpha is ignored.
struct ImageComparison
{
    std::size_t visiblePixels{ 0 }; ///< Pixels with a channel off by more than visibleDifference
    double rootMeanSquare{ 0.0 };   ///< Of all channel differences
    int largest{ 0 };               ///< The largest channel difference
    bool matches{ false };          ///< The verdict: within maxVisiblePixels and maxRootMeanSquare
};

/// @brief Compares two images of 'width' x 'height' RGBA8 pixels by the rule above. Images of another size, or of no
///        pixels, don't match.
[[nodiscard]] auto compareImages(std::span<const std::byte> reference, std::span<const std::byte> frame, std::uint32_t width, std::uint32_t height)
    -> ImageComparison;
}
