module aegis.core;

import std;

namespace aegis::core
{
namespace
{
// The whole of 'path' in a container of bytes or chars, read in one piece
template<typename Container>
auto readWhole(const std::filesystem::path& path) -> std::expected<Container, std::string>
{
    std::ifstream stream{ path, std::ios::binary };
    if (!stream)
        return std::unexpected{ std::format("cannot open '{}'", path.generic_string()) };

    // The size from the file system, not from seeking to the end: a folder opens as a stream on Linux and has no end
    std::error_code error;
    const auto size = std::filesystem::file_size(path, error);
    Container data;
    if (!error)
    {
        data.resize(static_cast<std::size_t>(size));
        stream.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size()));
    }
    if (error || !stream)
        return std::unexpected{ std::format("cannot read '{}'", path.generic_string()) };
    return data;
}

// `.<name>.<random>.tmp` beside 'path'
auto temporaryFile(const std::filesystem::path& path) -> std::filesystem::path
{
    std::filesystem::path name{ "." };
    name += path.filename();
    name += std::format(".{:08x}.tmp", std::random_device{}());
    return path.parent_path() / name;
}
}

auto readFile(const std::filesystem::path& path) -> std::expected<std::vector<std::byte>, std::string>
{
    return readWhole<std::vector<std::byte>>(path);
}

auto readText(const std::filesystem::path& path) -> std::expected<std::string, std::string>
{
    return readWhole<std::string>(path);
}

auto writeFileAtomically(const std::filesystem::path& path, std::span<const std::byte> bytes) -> std::expected<void, std::string>
{
    const auto temporary = temporaryFile(path);
    std::error_code ignored;
    std::ofstream stream{ temporary, std::ios::binary | std::ios::trunc };
    stream.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    stream.close();
    if (!stream)
    {
        std::filesystem::remove(temporary, ignored);
        return std::unexpected{ std::format("cannot write '{}'", path.generic_string()) };
    }
    // Replaces 'path' on both platforms (MoveFileEx's MOVEFILE_REPLACE_EXISTING on Windows)
    std::error_code error;
    std::filesystem::rename(temporary, path, error);
    if (error)
    {
        std::filesystem::remove(temporary, ignored);
        return std::unexpected{ std::format("cannot replace '{}': {}", path.generic_string(), error.message()) };
    }
    return {};
}

auto writeFileAtomically(const std::filesystem::path& path, std::string_view text) -> std::expected<void, std::string>
{
    return writeFileAtomically(path, std::as_bytes(std::span{ text }));
}
}
