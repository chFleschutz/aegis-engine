module aegis.editor.core;
import std;

namespace aegis::editor
{
namespace
{
constexpr std::string_view extentKey{ "Extent=" };
}

auto SettledExtent::update(PixelSize requested) -> PixelSize
{
    requested = { std::max(requested.width, 1u), std::max(requested.height, 1u) };
    if (!m_current || requested == *m_current)
    {
        m_current = requested;
        m_stableFrames = 0;
        return *m_current;
    }

    if (requested == m_pending)
        ++m_stableFrames;
    else
    {
        m_pending = requested;
        m_stableFrames = 1;
    }
    if (m_stableFrames >= settleFrames)
    {
        m_current = requested;
        m_stableFrames = 0;
    }
    return *m_current;
}

void SettledExtent::start(PixelSize size)
{
    m_current = PixelSize{ std::max(size.width, 1u), std::max(size.height, 1u) };
    m_stableFrames = 0;
}

void SettledExtent::reset()
{
    m_current.reset();
    m_stableFrames = 0;
}

auto SettledExtent::settingsLine() const -> std::string
{
    const auto size = m_current ? m_current : m_saved;
    return size ? std::format("{}{},{}", extentKey, size->width, size->height) : std::string{ extentKey };
}

void SettledExtent::readSettingsLine(std::string_view line)
{
    if (!line.starts_with(extentKey))
        return;
    line.remove_prefix(extentKey.size());
    const auto comma = line.find(',');
    if (comma == std::string_view::npos)
        return;
    const auto parse = [](std::string_view text) -> std::optional<std::uint32_t> {
        std::uint32_t value{ 0 };
        const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
        if (error != std::errc{} || end != text.data() + text.size() || value == 0)
            return std::nullopt;
        return value;
    };
    const auto width = parse(line.substr(0, comma));
    const auto height = parse(line.substr(comma + 1));
    if (width && height)
        m_saved = PixelSize{ *width, *height };
}
}
