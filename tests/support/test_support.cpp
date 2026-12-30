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
}
