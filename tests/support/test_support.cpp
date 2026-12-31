module test_support;

import std;
import aegis.core;

namespace test_support
{
LogCapture::LogCapture()
{
    aegis::log::setSink([this](const aegis::log::Message& message) {
        if (message.level == aegis::log::Level::Warn)
            warnings.emplace_back(message.text);
    });
}

LogCapture::~LogCapture()
{
    aegis::log::setSink({});
}

auto LogCapture::mentions(std::string_view text) const -> bool
{
    return std::ranges::any_of(warnings, [&](const std::string& warning) { return warning.contains(text); });
}

auto LogCapture::count(std::string_view text) const -> std::size_t
{
    return static_cast<std::size_t>(std::ranges::count_if(warnings, [&](const std::string& warning) { return warning.contains(text); }));
}

TempFolder::TempFolder(std::string_view prefix)
{
    static std::atomic<int> counter{ 0 };
    m_path = std::filesystem::temp_directory_path() / std::format("{}-{}-{}", prefix, std::chrono::steady_clock::now().time_since_epoch().count(), counter++);
    std::filesystem::create_directories(m_path);
}

TempFolder::~TempFolder()
{
    std::error_code ignored;
    std::filesystem::remove_all(m_path, ignored);
}

auto compareImages(std::span<const std::byte> reference, std::span<const std::byte> frame, std::uint32_t width, std::uint32_t height)
    -> ImageComparison
{
    constexpr std::size_t texelSize{ 4 };
    constexpr std::size_t comparedChannels{ 3 };
    const auto pixelCount = std::size_t{ width } * height;
    ImageComparison result;
    if (pixelCount == 0 || reference.size() != pixelCount * texelSize || frame.size() != reference.size())
        return result;

    std::uint64_t squares{ 0 };
    for (std::size_t pixel = 0; pixel < reference.size(); pixel += texelSize)
    {
        int pixelDifference{ 0 };
        for (std::size_t channel = 0; channel < comparedChannels; ++channel)
        {
            const int difference = std::abs(std::to_integer<int>(reference[pixel + channel]) - std::to_integer<int>(frame[pixel + channel]));
            pixelDifference = std::max(pixelDifference, difference);
            squares += static_cast<std::uint64_t>(difference * difference);
        }
        result.largest = std::max(result.largest, pixelDifference);
        result.visiblePixels += pixelDifference > visibleDifference ? 1 : 0;
    }
    result.rootMeanSquare = std::sqrt(static_cast<double>(squares) / static_cast<double>(pixelCount * comparedChannels));
    result.matches = result.visiblePixels <= maxVisiblePixels && result.rootMeanSquare <= maxRootMeanSquare;
    return result;
}
}
